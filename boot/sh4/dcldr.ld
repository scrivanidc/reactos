/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Linker script for the Dreamcast boot stub
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The boot ROM loads 1ST_READ.BIN at 0x8C010000 (P1, cached). Memory below
 * that belongs to the boot ROM (0x8C000000-0x8C007FFF) and IP.BIN
 * (0x8C008000-0x8C00FFFF).
 */

OUTPUT_FORMAT("elf32-shl")
OUTPUT_ARCH(sh)
ENTRY(_start)

MEMORY
{
    ram (rwx) : ORIGIN = 0x8C010000, LENGTH = 0x00FF0000
}

SECTIONS
{
    .text :
    {
        KEEP(*(.text.start))
        *(.text .text.*)
        /* ReactOS CODE_SEG() sections: initialization and pageable code */
        *(INIT INIT$* PAGE PAGE$* PAGE*)
    } > ram

    .rodata :
    {
        *(.rodata .rodata.*)
        *(.rdata .rdata$*)
    } > ram

    .data :
    {
        *(.data .data.*)
        /* ReactOS DATA_SEG() sections */
        *(INITDATA PAGEDATA .data$*)
    } > ram

    .bss (NOLOAD) : ALIGN(4)
    {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > ram

    /* Images carried by the stub (payload.S). Last, so the memory they
       occupy can be given back once the stub has loaded them. */
    .payload : ALIGN(4096)
    {
        __payload_start = .;
        KEEP(*(.payload))
        . = ALIGN(4096);
        __payload_end = .;
    } > ram

    __image_end = .;

    /* Top of the 16 MB of main memory, in P1 */
    __stack_top = 0x8D000000;

    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame_hdr)
    }
}
