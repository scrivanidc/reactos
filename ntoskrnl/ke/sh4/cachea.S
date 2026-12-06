/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Cache, TLB and MMU control routines that must run uncached
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * CCR, MMUCR and the cache/TLB address arrays may only be changed by code
 * running from the uncached P2 area. These leaf routines only use
 * PC-relative addressing, so cache.c calls them through their P2 alias and
 * they return straight to the cached caller.
 */

#define SH4_PTEH                0xFF000000
#define SH4_TTB                 0xFF000008
#define SH4_MMUCR               0xFF000010
#define SH4_PTEA                0xFF000034
#define SH4_CCR                 0xFF00001C

#define MMUCR_AT                0x00000001  /* Address translation on */
#define MMUCR_TI                0x00000004  /* Invalidate all TLB entries */
#define MMUCR_SQMD              0x00000200  /* Store queues: privileged only */

#define CCR_ICI                 0x00000800  /* Invalidate the I-cache */

#define ITLB_ADDRESS_ARRAY      0xF2000000
#define OC_ADDRESS_ARRAY        0xF4000000
#define UTLB_ADDRESS_ARRAY      0xF6000000
#define ARRAY_ASSOCIATIVE       0x00000080

    .text
    .align  2

/* VOID KiSh4EnableMmuUncached(ULONG PageDirectory)
   TTB holds the P2 (uncached) address of the current page directory for
   the TLB-miss handler; ASID 0; translation on with an empty TLB. */
    .global _KiSh4EnableMmuUncached
_KiSh4EnableMmuUncached:
    mov.l   TtbAddress, r1
    mov.l   r4, @r1
    mov.l   PtehAddress, r1
    mov     #0, r0
    mov.l   r0, @r1
    /* ldtlb also loads PTEA (PCMCIA space attributes): keep it zero */
    mov.l   PteaAddress, r1
    mov.l   r0, @r1
    mov.l   MmucrAddress, r1
    mov.l   MmucrEnable, r0
    mov.l   r0, @r1
    /* No translated access for 8 instructions after an MMUCR write */
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    rts
    nop

/* VOID KiSh4FlushTlbUncached(VOID) */
    .global _KiSh4FlushTlbUncached
_KiSh4FlushTlbUncached:
    mov.l   MmucrAddress, r1
    mov.l   @r1, r0
    or      #MMUCR_TI, r0
    mov.l   r0, @r1
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    rts
    nop

/* VOID KiSh4FlushTlbEntryUncached(ULONG VpnAndAsid)
   An associative write with V = 0 drops the matching UTLB entry. The ITLB
   has no associative write, so its four entries are all dropped. */
    .global _KiSh4FlushTlbEntryUncached
_KiSh4FlushTlbEntryUncached:
    mov.l   UtlbAssociative, r1
    mov.l   r4, @r1
    mov.l   ItlbAddressArray, r1
    mov     #0, r0
    mov.w   ItlbEntryStep, r2
    mov.l   r0, @r1                 /* Entry 0 */
    add     r2, r1
    mov.l   r0, @r1                 /* Entry 1 */
    add     r2, r1
    mov.l   r0, @r1                 /* Entry 2 */
    add     r2, r1
    mov.l   r0, @r1                 /* Entry 3 */
    nop
    nop
    nop
    nop
    nop
    nop
    rts
    nop

/* VOID KiSh4InvalidateIcacheUncached(VOID) */
    .global _KiSh4InvalidateIcacheUncached
_KiSh4InvalidateIcacheUncached:
    mov.l   CcrAddress, r1
    mov.l   @r1, r0
    mov.w   CcrIci, r2
    or      r2, r0
    mov.l   r0, @r1
    /* No cached access for 8 instructions after a CCR write */
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    rts
    nop

/* VOID KiSh4FlushDcacheUncached(VOID)
   Write back and invalidate every valid operand cache line. The line
   address is rebuilt from the tag (physical address bits 28:10) and the
   entry index (bits 9:5 of the array address); cache colors keep the
   virtual and physical bits 13:12 equal, so the rebuilt P1 address selects
   the same line. */
    .global _KiSh4FlushDcacheUncached
_KiSh4FlushDcacheUncached:
    mov.l   OcAddressArray, r1      /* Array address of entry 0 */
    mov.w   OcEntries, r3           /* 512 lines of 32 bytes */
    mov.l   OcTagMask, r5
    mov.l   P1Base, r6
    mov.w   OcIndexMask, r7
1:
    mov.l   @r1, r0                 /* Tag, U (bit 1), V (bit 0) */
    tst     #1, r0
    bt      2f                      /* Line not valid */
    and     r5, r0                  /* Physical bits 28:10 */
    mov     r1, r2
    and     r7, r2                  /* Bits 9:5 from the entry index */
    or      r2, r0
    or      r6, r0                  /* P1 address of the line */
    ocbp    @r0
2:
    add     #32, r1
    dt      r3
    bf      1b
    rts
    nop

    .align  2
TtbAddress:
    .long   SH4_TTB
PtehAddress:
    .long   SH4_PTEH
PteaAddress:
    .long   SH4_PTEA
MmucrAddress:
    .long   SH4_MMUCR
MmucrEnable:
    .long   MMUCR_AT | MMUCR_TI | MMUCR_SQMD
UtlbAssociative:
    .long   UTLB_ADDRESS_ARRAY | ARRAY_ASSOCIATIVE
ItlbAddressArray:
    .long   ITLB_ADDRESS_ARRAY
CcrAddress:
    .long   SH4_CCR
OcAddressArray:
    .long   OC_ADDRESS_ARRAY
OcTagMask:
    .long   0x1FFFFC00
P1Base:
    .long   0x80000000
ItlbEntryStep:
    .word   0x0100
CcrIci:
    .word   CCR_ICI
OcEntries:
    .word   512
OcIndexMask:
    .word   0x03E0

/* EOF */
