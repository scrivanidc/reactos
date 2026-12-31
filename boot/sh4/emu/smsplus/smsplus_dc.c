/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SMS Plus GX (Master System, Game Gear, SG-1000) on the
 *              emulators' front end
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The core draws 256 pixels wide lines in RGB565 into SmsScreen, of which
 * bitmap.viewport is the picture (Game Gear: 160x144 from x 48). The
 * battery RAM of a game is kept next to it (<game>.sav). No BIOS is
 * loaded: bios.rom only takes the cartridge when a game maps itself
 * there (memz80.c), so it is as big as the cartridge, not 1 MB.
 */

#include "shared.h"
#include "emufront.h"

t_config option;

static uint16_t SmsScreen[VIDEO_WIDTH_SMS * 267];
static char SmsSramPath[PATH_MAX];

/* The battery RAM of the game (system_poweron and system_poweroff) */
void system_manage_sram(uint8_t *sram, uint8_t slot_number, uint8_t mode)
{
    FILE *File;

    switch (mode)
    {
        case SRAM_SAVE:
            if (sms.save && SmsSramPath[0])
            {
                File = fopen(SmsSramPath, "wb");
                if (File)
                {
                    fwrite(sram, 0x8000, 1, File);
                    fclose(File);
                }
            }
            break;

        case SRAM_LOAD:
            File = SmsSramPath[0] ? fopen(SmsSramPath, "rb") : NULL;
            if (File)
            {
                sms.save = 1;
                fread(sram, 0x8000, 1, File);
                fclose(File);
            }
            else
            {
                memset(sram, 0x00, 0x8000);
            }
            break;
    }
}

static int SmsHasExtension(const char *Path, const char *Extension)
{
    const char *Dot = strrchr(Path, '.');

    return Dot && (_stricmp(Dot, Extension) == 0);
}

static int SmsLoad(const char *Path)
{
    char *Dot;

    memset(&option, 0, sizeof(option));
    option.fm = 0;
    option.spritelimit = 1;
    option.tms_pal = 2;
    option.soundlevel = 2;
    option.sndrate = SOUND_FREQUENCY;
    /* The machine is found by load_rom (the header, the games' database:
       some Game Gear games run in its Master System mode), as in the
       libretro port; a .gg it does not know is a Game Gear one (below) */
    if (SmsHasExtension(Path, ".sg"))
        option.console = 5;
    else if (SmsHasExtension(Path, ".col"))
        option.console = 6;
    snprintf(option.game_name, sizeof(option.game_name), "%s", Path);

    if (!load_rom((char *)Path))
        return 0;
    if (SmsHasExtension(Path, ".gg") &&
        (sms.console != CONSOLE_GG) && (sms.console != CONSOLE_GGMS))
        sms.console = CONSOLE_GG;
    /* No FM unit (the Japanese add-on): its YM2413 costs some 5 ms a frame,
       and the games that know it (the games' database turns it on for
       them) play their PSG music without it */
    sms.use_fm = 0;

    /* <game>.sav */
    snprintf(SmsSramPath, sizeof(SmsSramPath) - 4, "%s", Path);
    Dot = strrchr(SmsSramPath, '.');
    if (Dot && !strchr(Dot, '\\'))
        *Dot = 0;
    strcat(SmsSramPath, ".sav");

    bios.enabled = 0;
    bios.rom = malloc(cart.size > 0x4000 ? cart.size : 0x4000);
    if (!bios.rom)
    {
        free_rom();
        return 0;
    }

    memset(SmsScreen, 0, sizeof(SmsScreen));
    bitmap.width = VIDEO_WIDTH_SMS;
    bitmap.height = 240;
    bitmap.depth = 16;
    bitmap.data = (uint8_t *)SmsScreen;
    bitmap.pitch = VIDEO_WIDTH_SMS * sizeof(uint16_t);
    bitmap.viewport.w = VIDEO_WIDTH_SMS;
    bitmap.viewport.h = VIDEO_HEIGHT_SMS;
    bitmap.viewport.x = 0;
    bitmap.viewport.y = 0;

    system_poweron();
    return 1;
}

static void SmsUnload(void)
{
    system_poweroff();
    system_shutdown();
    /* SMSPLUS_sound_shutdown leaves snd.enabled set: the next
       SMSPLUS_sound_init would then save the freed FM context and free
       it again */
    snd.enabled = 0;
    free_rom();
    free(bios.rom);
    bios.rom = NULL;
}

static void SmsReset(void)
{
    system_reset();
}

static void SmsFrame(uint32_t Buttons, int Skip)
{
    uint8_t Pad = 0;

    if (Buttons & EMU_UP)
        Pad |= INPUT_UP;
    if (Buttons & EMU_DOWN)
        Pad |= INPUT_DOWN;
    if (Buttons & EMU_LEFT)
        Pad |= INPUT_LEFT;
    if (Buttons & EMU_RIGHT)
        Pad |= INPUT_RIGHT;
    if (Buttons & EMU_A)
        Pad |= INPUT_BUTTON1;
    if (Buttons & EMU_B)
        Pad |= INPUT_BUTTON2;
    input.pad[0] = Pad;
    input.system = 0;
    if (Buttons & EMU_START)
        input.system |= (sms.console == CONSOLE_GG) ? INPUT_START : INPUT_PAUSE;
    if (Buttons & EMU_SELECT)
        input.system |= INPUT_RESET;

    system_frame(Skip ? 1 : 0);

    if (!Skip)
    {
        EmuVideo(SmsScreen + bitmap.viewport.x, VIDEO_WIDTH_SMS,
                 bitmap.viewport.w, bitmap.viewport.h);
    }
    EmuAudio(snd.output, snd.sample_count);
}

static uint32_t SmsFrameRate(void)
{
    return (sms.display == DISPLAY_PAL) ? 49701 : 59923;
}

const EMU_CORE EmuCore =
{
    "SMS Plus",
    "Master System and Game Gear games (*.sms, *.gg, *.sg, *.zip)\0*.sms;*.gg;*.sg;*.zip\0"
    "All files (*.*)\0*.*\0",
    "SMS Plus GX (snapshot ebb3fe1): Sega Master System, Game Gear and SG-1000.\n"
    "By Charles MacDonald, Eke-Eke, gameblabla and others "
    "(github.com/libretro/smsplus-gx), under the GNU GPL version 2 or later.\n\n"
    "On the Dreamcast through the ReactOS emulators' front end.",
    "Master System: A is button 1, B is button 2, Start is Pause, Select is Reset.\n"
    "Game Gear: A is button 1, B is button 2, Start is Start.",
    SmsLoad,
    SmsUnload,
    SmsReset,
    SmsFrame,
    SmsFrameRate,
};
