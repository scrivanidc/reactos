/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Sega Dreamcast and SH7091 hardware register definitions
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * Register addresses and values were cross-checked against KallistiOS
 * (kernel/arch/dreamcast), which is BSD licensed.
 *
 * This header only contains preprocessor definitions so it can be shared by
 * the boot stub, the HAL, drivers and assembly files.
 */

#pragma once

/*
 * SH-4 address space
 *   P0/U0  0x00000000-0x7FFFFFFF  user, translated by the MMU
 *   P1     0x80000000-0x9FFFFFFF  privileged, physical, cached
 *   P2     0xA0000000-0xBFFFFFFF  privileged, physical, uncached
 *   P3     0xC0000000-0xDFFFFFFF  privileged, translated by the MMU
 *   P4     0xE0000000-0xFFFFFFFF  on-chip control registers, store queues
 */
#define SH4_P1_BASE                 0x80000000UL
#define SH4_P2_BASE                 0xA0000000UL
#define SH4_P3_BASE                 0xC0000000UL
#define SH4_P4_BASE                 0xE0000000UL
#define SH4_PHYS_MASK               0x1FFFFFFFUL

#define SH4_P1(phys)                (((phys) & SH4_PHYS_MASK) | SH4_P1_BASE)
#define SH4_P2(phys)                (((phys) & SH4_PHYS_MASK) | SH4_P2_BASE)

/* Status register bits */
#define SH4_SR_T                    0x00000001UL
#define SH4_SR_S                    0x00000002UL
#define SH4_SR_IMASK                0x000000F0UL
#define SH4_SR_IMASK_SHIFT          4
#define SH4_SR_Q                    0x00000100UL
#define SH4_SR_M                    0x00000200UL
#define SH4_SR_FD                   0x00008000UL
#define SH4_SR_BL                   0x10000000UL
#define SH4_SR_RB                   0x20000000UL
#define SH4_SR_MD                   0x40000000UL

/* FPSCR bits */
#define SH4_FPSCR_RM_ZERO           0x00000001UL
#define SH4_FPSCR_DN                0x00040000UL
#define SH4_FPSCR_PR                0x00080000UL
#define SH4_FPSCR_SZ                0x00100000UL
#define SH4_FPSCR_FR                0x00200000UL

/* SH7091 on-chip registers (P4) */
#define SH4_REG_PTEH                0xFF000000UL
#define SH4_REG_PTEL                0xFF000004UL
#define SH4_REG_TTB                 0xFF000008UL
#define SH4_REG_TEA                 0xFF00000CUL
#define SH4_REG_MMUCR               0xFF000010UL
#define SH4_REG_CCR                 0xFF00001CUL
#define SH4_REG_TRA                 0xFF000020UL
#define SH4_REG_EXPEVT              0xFF000024UL
#define SH4_REG_INTEVT              0xFF000028UL
#define SH4_REG_PTEA                0xFF000034UL
#define SH4_REG_QACR0               0xFF000038UL
#define SH4_REG_QACR1               0xFF00003CUL

#define SH4_REG_BSC_PCTRA           0xFF80002CUL /* Port control A */
#define SH4_REG_BSC_PDTRA           0xFF800030UL /* Port data A (16 bits) */

/* SCIF (serial port, used for debug output) */
#define SH4_REG_SCIF_SCSMR2         0xFFE80000UL /* 16 bits: serial mode */
#define SH4_REG_SCIF_SCBRR2         0xFFE80004UL /*  8 bits: bit rate */
#define SH4_REG_SCIF_SCSCR2         0xFFE80008UL /* 16 bits: serial control */
#define SH4_REG_SCIF_SCFTDR2        0xFFE8000CUL /*  8 bits: transmit FIFO */
#define SH4_REG_SCIF_SCFSR2         0xFFE80010UL /* 16 bits: serial status */
#define SH4_REG_SCIF_SCFRDR2        0xFFE80014UL /*  8 bits: receive FIFO */
#define SH4_REG_SCIF_SCFCR2         0xFFE80018UL /* 16 bits: FIFO control */
#define SH4_REG_SCIF_SCFDR2         0xFFE8001CUL /* 16 bits: FIFO data count */
#define SH4_REG_SCIF_SCSPTR2        0xFFE80020UL /* 16 bits: port */
#define SH4_REG_SCIF_SCLSR2         0xFFE80024UL /* 16 bits: line status */

#define SH4_SCIF_SCFSR2_TEND        0x0040
#define SH4_SCIF_SCFSR2_TDFE        0x0020
#define SH4_SCIF_SCSCR2_TE          0x0020
#define SH4_SCIF_SCSCR2_RE          0x0010
#define SH4_PERIPHERAL_CLOCK        50000000UL

/* Watchdog timer: 16-bit writes, high byte is a password */
#define SH4_REG_WDT_WTCNT           0xFFC00008UL
#define SH4_REG_WDT_WTCSR           0xFFC0000CUL
#define SH4_WDT_WTCNT_PASSWORD      0x5A00
#define SH4_WDT_WTCSR_PASSWORD      0xA500
#define SH4_WDT_WTCSR_TME           0x80

#define SH4_REG_INTC_ICR            0xFFD00000UL
#define SH4_REG_INTC_IPRA           0xFFD00004UL
#define SH4_REG_INTC_IPRB           0xFFD00008UL
#define SH4_REG_INTC_IPRC           0xFFD0000CUL

#define SH4_REG_TMU_TOCR            0xFFD80000UL
#define SH4_REG_TMU_TSTR            0xFFD80004UL
#define SH4_REG_TMU_TCOR0           0xFFD80008UL
#define SH4_REG_TMU_TCNT0           0xFFD8000CUL
#define SH4_REG_TMU_TCR0            0xFFD80010UL
#define SH4_REG_TMU_TCOR1           0xFFD80014UL
#define SH4_REG_TMU_TCNT1           0xFFD80018UL
#define SH4_REG_TMU_TCR1            0xFFD8001CUL
#define SH4_REG_TMU_TCOR2           0xFFD80020UL
#define SH4_REG_TMU_TCNT2           0xFFD80024UL
#define SH4_REG_TMU_TCR2            0xFFD80028UL

/* CCR bits */
#define SH4_CCR_OCE                 0x00000001UL /* Operand cache enable */
#define SH4_CCR_WT                  0x00000002UL /* Write-through for P0/U0/P3 */
#define SH4_CCR_CB                  0x00000004UL /* Copy-back for P1 */
#define SH4_CCR_OCI                 0x00000008UL /* Operand cache invalidate */
#define SH4_CCR_ORA                 0x00000020UL /* Operand cache RAM mode */
#define SH4_CCR_OIX                 0x00000080UL /* Operand cache index mode */
#define SH4_CCR_ICE                 0x00000100UL /* Instruction cache enable */
#define SH4_CCR_ICI                 0x00000800UL /* Instruction cache invalidate */
#define SH4_CCR_IIX                 0x00008000UL /* Instruction cache index mode */

#define SH4_CACHE_LINE_SIZE         32

/* Main memory */
#define DC_RAM_PHYS_BASE            0x0C000000UL
#define DC_RAM_SIZE_RETAIL          0x01000000UL /* 16 MB */
#define DC_RAM_SIZE_DEVKIT          0x02000000UL /* 32 MB on some dev units */

/*
 * Low memory used by the boot ROM, which keeps its system call vectors and
 * work area there. IP.BIN is loaded at 0x8C008000 and 1ST_READ.BIN at
 * 0x8C010000.
 */
#define DC_BOOTROM_AREA_P1          0x8C000000UL
#define DC_IPBIN_P1                 0x8C008000UL
#define DC_1ST_READ_P1              0x8C010000UL

/* PowerVR2 (Holly) video registers */
#define PVR_REG_BASE                0xA05F8000UL
#define PVR_REG(off)                (PVR_REG_BASE + (off))

#define PVR_ID                      0x0000
#define PVR_REVISION                0x0004
#define PVR_RESET                   0x0008
#define PVR_BORDER_COLOR            0x0040
#define PVR_FB_CFG_1                0x0044
#define PVR_FB_CFG_2                0x0048
#define PVR_RENDER_MODULO           0x004C
#define PVR_FB_ADDR                 0x0050
#define PVR_FB_IL_ADDR              0x0054
#define PVR_FB_SIZE                 0x005C
#define PVR_VPOS_IRQ                0x00CC
#define PVR_IL_CFG                  0x00D0
#define PVR_BORDER_X                0x00D4
#define PVR_SCAN_CLK                0x00D8
#define PVR_BORDER_Y                0x00DC
#define PVR_VIDEO_CFG               0x00E8
#define PVR_BITMAP_X                0x00EC
#define PVR_BITMAP_Y                0x00F0
#define PVR_SYNC_STATUS             0x010C

/* PVR_FB_CFG_1 */
#define PVR_FB_CFG_1_ENABLE         0x00000001UL
#define PVR_FB_CFG_1_LINEDOUBLE     0x00000002UL
#define PVR_FB_CFG_1_DEPTH_SHIFT    2
#define PVR_FB_CFG_1_VCLK_DIV1      0x00800000UL /* 27 MHz pixel clock (VGA) */

/* Framebuffer pixel formats for PVR_FB_CFG_1 */
#define PVR_FB_DEPTH_RGB555         0
#define PVR_FB_DEPTH_RGB565         1
#define PVR_FB_DEPTH_RGB888         2
#define PVR_FB_DEPTH_RGB0888        3

/* Render pixel formats for PVR_FB_CFG_2 */
#define PVR_RENDER_XRGB8888         5

/* PVR_VIDEO_CFG */
#define PVR_VIDEO_CFG_BLANK         0x00000008UL
#define PVR_VIDEO_CFG_PIXELDOUBLE   0x00000100UL

/* PVR_IL_CFG */
#define PVR_IL_CFG_BASE             0x00000100UL
#define PVR_IL_CFG_INTERLACE        0x00000010UL
#define PVR_IL_CFG_NTSC             0x00000040UL
#define PVR_IL_CFG_PAL              0x00000080UL

/* Video RAM: 8 MB, 32-bit access path */
#define PVR_VRAM_PHYS_BASE          0x05000000UL
#define PVR_VRAM_SIZE               0x00800000UL

/* AICA register selecting the video output type (bits 9:8 = cable type) */
#define DC_REG_VIDEO_OUTPUT         0xA0702C00UL

/* Cable types read from port A bits 9:8 */
#define DC_CABLE_VGA                0
#define DC_CABLE_NONE               1
#define DC_CABLE_RGB                2
#define DC_CABLE_COMPOSITE          3

/* Holly ASIC interrupt controller */
#define ASIC_REG_BASE               0xA05F6900UL
#define ASIC_ACK_A                  (ASIC_REG_BASE + 0x00)
#define ASIC_ACK_B                  (ASIC_REG_BASE + 0x04)
#define ASIC_ACK_C                  (ASIC_REG_BASE + 0x08)
#define ASIC_IRQD_A                 (ASIC_REG_BASE + 0x10) /* level 13 masks */
#define ASIC_IRQD_B                 (ASIC_REG_BASE + 0x14)
#define ASIC_IRQD_C                 (ASIC_REG_BASE + 0x18)
#define ASIC_IRQB_A                 (ASIC_REG_BASE + 0x20) /* level 11 masks */
#define ASIC_IRQB_B                 (ASIC_REG_BASE + 0x24)
#define ASIC_IRQB_C                 (ASIC_REG_BASE + 0x28)
#define ASIC_IRQ9_A                 (ASIC_REG_BASE + 0x30) /* level 9 masks */
#define ASIC_IRQ9_B                 (ASIC_REG_BASE + 0x34)
#define ASIC_IRQ9_C                 (ASIC_REG_BASE + 0x38)

/* EOF */
