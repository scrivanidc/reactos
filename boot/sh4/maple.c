/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Boot stub: is a controller button or a key held?
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * One GETCOND for the controller function and one for the keyboard
 * function to the main unit of each Maple port, by DMA, polled (the
 * kernel's dcmaple driver sets the bus up again for itself). A port
 * without such a device answers with an error or not at all.
 */

#include "dcldr.h"

#define MAPLE_REGISTER(Offset)      (0xA05F6C00UL + (Offset))
#define MAPLE_DMA_ADDRESS           MAPLE_REGISTER(0x04)
#define MAPLE_DMA_TRIGGER           MAPLE_REGISTER(0x10)
#define MAPLE_ENABLE                MAPLE_REGISTER(0x14)
#define MAPLE_STATE                 MAPLE_REGISTER(0x18)
#define MAPLE_SPEED                 MAPLE_REGISTER(0x80)
#define MAPLE_DMA_PROTECTION        MAPLE_REGISTER(0x8C)

#define MAPLE_STATE_BUSY            0x00000001
#define MAPLE_SPEED_2MBPS_TIMEOUT   ((50000UL << 16) | 0x0000)
#define MAPLE_DMA_PROTECTION_RAM    0x6155404FUL
#define HOLLY_MAPLE_EVENTS          ((1UL << 12) | (1UL << 13))  /* DMA end, error */

#define MAPLE_COMMAND_GETCOND       9
#define MAPLE_RESPONSE_DATATRF      8
#define MAPLE_FUNCTION_CONTROLLER   0x01000000UL
#define MAPLE_FUNCTION_KEYBOARD     0x40000000UL

/* Controller buttons (active low in the condition): C, B, A, Start, Y, X */
#define CONT_BUTTONS                0x060F

#define MAPLE_PORTS                 4
#define MAPLE_TABLE_WORDS           (MAPLE_PORTS * 4)
#define MAPLE_REPLY_OFFSET(Port)    (0x40 + (Port) * 0x40)     /* bytes */
#define MAPLE_BUFFER_SIZE           (0x40 + MAPLE_PORTS * 0x40)

static uint32_t MapleBuffer[MAPLE_BUFFER_SIZE / 4] __attribute__((aligned(32)));
static int MapleReady;

/* The buffer is used through P2 (uncached): drop whatever the cache holds
   of it, so no dirty line is written back over what the DMA writes */
static void DcMaplePurgeBuffer(void)
{
    uintptr_t Line;

    for (Line = (uintptr_t)MapleBuffer; Line < (uintptr_t)MapleBuffer + sizeof(MapleBuffer); Line += 32)
        __asm__ __volatile__("ocbp @%0" : : "r" (Line) : "memory");
}

static int DcMapleWaitIdle(void)
{
    uint32_t Spin;

    for (Spin = 0; Spin < 2000000; Spin++)
    {
        if (!(DcRead32(MAPLE_STATE) & MAPLE_STATE_BUSY))
            return 1;
    }
    return 0;
}

static void DcMapleInit(void)
{
    DcWrite32(MAPLE_DMA_TRIGGER, 0);    /* Started by software */
    DcMapleWaitIdle();
    DcWrite32(MAPLE_DMA_PROTECTION, MAPLE_DMA_PROTECTION_RAM);
    DcWrite32(MAPLE_SPEED, MAPLE_SPEED_2MBPS_TIMEOUT);
    DcWrite32(MAPLE_ENABLE, 1);
    DcMaplePurgeBuffer();
    MapleReady = 1;
}

/* GETCOND of Function on every port: is anything held? */
static int DcMapleConditionHeld(uint32_t Function)
{
    uint32_t Physical = (uintptr_t)MapleBuffer & SH4_PHYS_MASK;
    volatile uint32_t *Buffer = (volatile uint32_t *)SH4_P2(Physical);
    volatile uint32_t *Table = Buffer;
    uint32_t Port, Address, Header, Words, Condition0, Condition1;
    int Held = 0;

    for (Port = 0; Port < MAPLE_PORTS; Port++)
    {
        Buffer[MAPLE_REPLY_OFFSET(Port) / 4] = 0;     /* No reply: no device */

        Address = (Port << 6) | 0x20;                   /* Main unit of the port */
        Table[0] = 1 | (Port << 16) | ((Port == MAPLE_PORTS - 1) ? 0x80000000UL : 0);
        Table[1] = Physical + MAPLE_REPLY_OFFSET(Port);
        Table[2] = MAPLE_COMMAND_GETCOND | (Address << 8) | ((Port << 6) << 16) | (1UL << 24);
        Table[3] = Function;
        Table += 4;
    }

    DcWrite32(MAPLE_DMA_ADDRESS, Physical);
    DcWrite32(MAPLE_STATE, MAPLE_STATE_BUSY);
    if (!DcMapleWaitIdle())
        return 0;
    DcWrite32(ASIC_ACK_A, HOLLY_MAPLE_EVENTS);

    for (Port = 0; Port < MAPLE_PORTS; Port++)
    {
        volatile uint32_t *Reply = &Buffer[MAPLE_REPLY_OFFSET(Port) / 4];

        Header = Reply[0];
        Words = Header >> 24;
        if ((Header & 0xFF) != MAPLE_RESPONSE_DATATRF || Words < 3 || Reply[1] != Function)
            continue;

        Condition0 = Reply[2];
        Condition1 = Reply[3];
        if (Function == MAPLE_FUNCTION_CONTROLLER)
        {
            /* Buttons: the first two bytes, active low */
            if (~Condition0 & CONT_BUTTONS)
                Held = 1;
        }
        else
        {
            /* Modifiers, LEDs, then six key codes (1-3: errors) */
            uint8_t Keys[6];
            unsigned i;

            Keys[0] = (uint8_t)(Condition0 >> 16);
            Keys[1] = (uint8_t)(Condition0 >> 24);
            Keys[2] = (uint8_t)Condition1;
            Keys[3] = (uint8_t)(Condition1 >> 8);
            Keys[4] = (uint8_t)(Condition1 >> 16);
            Keys[5] = (uint8_t)(Condition1 >> 24);
            if ((uint8_t)Condition0 != 0)
                Held = 1;
            for (i = 0; i < 6; i++)
            {
                if (Keys[i] > 3)
                    Held = 1;
            }
        }
    }
    return Held;
}

int DcMapleInputHeld(void)
{
    if (!MapleReady)
        DcMapleInit();
    return DcMapleConditionHeld(MAPLE_FUNCTION_CONTROLLER) ||
           DcMapleConditionHeld(MAPLE_FUNCTION_KEYBOARD);
}

/* EOF */
