/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Alignment fixup: emulation of misaligned data references
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SH-4 raises an address error for a word or longword access that is
 * not naturally aligned. NT code written for x86 does such accesses through
 * UNALIGNED pointers, which tell the compiler to split them on alignment
 * machines; GCC has no __unaligned qualifier, so the code it generates
 * does them as single accesses. As NT did on MIPS and Alpha, the trap
 * handler emulates the reference byte by byte and resumes the program.
 *
 * Handled: every MOV.W and MOV.L load and store (all addressing modes),
 * also in the delay slot of a branch, which is then emulated as well
 * (SPC holds the address of the branch in that case). Anything else is
 * left to the exception dispatcher (STATUS_DATATYPE_MISALIGNMENT).
 */

#include <ntoskrnl.h>
#include "ki_sh4.h"

#define NDEBUG
#include <debug.h>

/* Number of references emulated, and how many of them were reported */
ULONG KiSh4AlignmentFixupCount;
KI_SH4_ADDRESS_ERROR KiSh4LastAddressError;
#define KI_SH4_ALIGNMENT_REPORTS    4

#define REG(TrapFrame, Index)       ((&(TrapFrame)->R0)[(Index)])

static
ULONG
KiSh4ReadUnaligned(
    _In_ ULONG_PTR Address,
    _In_ ULONG Size)
{
    volatile UCHAR *Byte = (volatile UCHAR *)Address;
    ULONG Value = 0, i;

    /* A 32-bit reference at an even address is split in halfwords, which
       every memory takes; video RAM takes no byte accesses */
    if (!(Address & 1))
    {
        volatile USHORT *Half = (volatile USHORT *)Address;

        for (i = 0; i < Size / 2; i++)
            Value |= (ULONG)Half[i] << (i * 16);
        if (Size == 2)
            Value = (ULONG)(LONG)(SHORT)Value;
        return Value;
    }

    for (i = 0; i < Size; i++)
        Value |= (ULONG)Byte[i] << (i * 8);

    /* MOV.W loads sign-extend */
    if (Size == 2)
        Value = (ULONG)(LONG)(SHORT)Value;
    return Value;
}

static
VOID
KiSh4WriteUnaligned(
    _In_ ULONG_PTR Address,
    _In_ ULONG Size,
    _In_ ULONG Value)
{
    volatile UCHAR *Byte = (volatile UCHAR *)Address;
    ULONG i;

    /* Halfwords at an even address, as in KiSh4ReadUnaligned: a byte
       written to video RAM is dropped or garbles its neighbours */
    if (!(Address & 1))
    {
        volatile USHORT *Half = (volatile USHORT *)Address;

        for (i = 0; i < Size / 2; i++)
            Half[i] = (USHORT)(Value >> (i * 16));
        return;
    }

    for (i = 0; i < Size; i++)
        Byte[i] = (UCHAR)(Value >> (i * 8));
}

/*
 * Decode a delayed branch at Pc. Returns FALSE if Instruction is not one;
 * otherwise sets the address execution continues at after the delay slot
 * (computed from the registers before the slot runs, as the CPU does) and
 * whether the branch is a call (PR = Pc + 4).
 */
static
BOOLEAN
KiSh4DecodeDelayedBranch(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ USHORT Instruction,
    _In_ ULONG Pc,
    _Out_ PULONG Target,
    _Out_ PBOOLEAN Call)
{
    ULONG Rm = (Instruction >> 8) & 0x0F;
    LONG Displacement;

    *Call = FALSE;

    switch (Instruction & 0xF000)
    {
        case 0xA000: /* BRA disp */
        case 0xB000: /* BSR disp */
            Displacement = (LONG)((ULONG)(Instruction & 0x0FFF) << 20) >> 19;
            *Target = Pc + 4 + Displacement;
            *Call = ((Instruction & 0xF000) == 0xB000);
            return TRUE;
    }

    switch (Instruction & 0xFF00)
    {
        case 0x8D00: /* BT/S disp */
        case 0x8F00: /* BF/S disp */
        {
            BOOLEAN Taken = (TrapFrame->Ssr & SH4_SR_T) ? TRUE : FALSE;

            if ((Instruction & 0xFF00) == 0x8F00)
                Taken = !Taken;
            Displacement = (LONG)(CHAR)(Instruction & 0xFF) * 2;
            *Target = Taken ? (Pc + 4 + Displacement) : (Pc + 4);
            return TRUE;
        }
    }

    switch (Instruction & 0xF0FF)
    {
        case 0x0023: /* BRAF Rm */
            *Target = Pc + 4 + REG(TrapFrame, Rm);
            return TRUE;
        case 0x0003: /* BSRF Rm */
            *Target = Pc + 4 + REG(TrapFrame, Rm);
            *Call = TRUE;
            return TRUE;
        case 0x402B: /* JMP @Rm */
            *Target = REG(TrapFrame, Rm);
            return TRUE;
        case 0x400B: /* JSR @Rm */
            *Target = REG(TrapFrame, Rm);
            *Call = TRUE;
            return TRUE;
    }

    if (Instruction == 0x000B) /* RTS */
    {
        *Target = TrapFrame->PR;
        return TRUE;
    }

    return FALSE;
}

/* A decoded MOV.W/MOV.L data reference */
typedef struct _KI_SH4_MOVE
{
    ULONG_PTR Address;      /* Effective address */
    ULONG Size;             /* 2 or 4 */
    BOOLEAN Store;
    ULONG Register;         /* Loaded or stored register */
    LONG Adjust;            /* @Rm+ / @-Rn: added to register Base after */
    ULONG Base;
} KI_SH4_MOVE, *PKI_SH4_MOVE;

/* Decode one MOV.W/MOV.L instruction; FALSE if it is not one */
static
BOOLEAN
KiSh4DecodeMove(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ USHORT Instruction,
    _Out_ PKI_SH4_MOVE Move)
{
    ULONG N = (Instruction >> 8) & 0x0F;
    ULONG M = (Instruction >> 4) & 0x0F;
    ULONG Disp4 = Instruction & 0x0F;
    ULONG Disp8 = Instruction & 0xFF;
    ULONG Low = Instruction & 0x000F;

    Move->Adjust = 0;
    Move->Base = 0;

    switch (Instruction & 0xF00F)
    {
        /* Loads */
        case 0x6001: /* MOV.W @Rm,Rn */
        case 0x6002: /* MOV.L @Rm,Rn */
            Move->Size = (Low == 0x1) ? 2 : 4;
            Move->Store = FALSE;
            Move->Register = N;
            Move->Address = REG(TrapFrame, M);
            return TRUE;

        case 0x6005: /* MOV.W @Rm+,Rn */
        case 0x6006: /* MOV.L @Rm+,Rn */
            Move->Size = (Low == 0x5) ? 2 : 4;
            Move->Store = FALSE;
            Move->Register = N;
            Move->Address = REG(TrapFrame, M);
            if (N != M)
            {
                Move->Base = M;
                Move->Adjust = Move->Size;
            }
            return TRUE;

        case 0x000D: /* MOV.W @(R0,Rm),Rn */
        case 0x000E: /* MOV.L @(R0,Rm),Rn */
            Move->Size = (Low == 0xD) ? 2 : 4;
            Move->Store = FALSE;
            Move->Register = N;
            Move->Address = TrapFrame->R0 + REG(TrapFrame, M);
            return TRUE;

        case 0x5000: case 0x5001: case 0x5002: case 0x5003:
        case 0x5004: case 0x5005: case 0x5006: case 0x5007:
        case 0x5008: case 0x5009: case 0x500A: case 0x500B:
        case 0x500C: case 0x500D: case 0x500E: case 0x500F:
            /* MOV.L @(disp,Rm),Rn */
            Move->Size = 4;
            Move->Store = FALSE;
            Move->Register = N;
            Move->Address = REG(TrapFrame, M) + Disp4 * 4;
            return TRUE;

        /* Stores */
        case 0x2001: /* MOV.W Rm,@Rn */
        case 0x2002: /* MOV.L Rm,@Rn */
            Move->Size = (Low == 0x1) ? 2 : 4;
            Move->Store = TRUE;
            Move->Register = M;
            Move->Address = REG(TrapFrame, N);
            return TRUE;

        case 0x2005: /* MOV.W Rm,@-Rn */
        case 0x2006: /* MOV.L Rm,@-Rn */
            Move->Size = (Low == 0x5) ? 2 : 4;
            Move->Store = TRUE;
            Move->Register = M;
            Move->Address = REG(TrapFrame, N) - Move->Size;
            Move->Base = N;
            Move->Adjust = -(LONG)Move->Size;
            return TRUE;

        case 0x0005: /* MOV.W Rm,@(R0,Rn) */
        case 0x0006: /* MOV.L Rm,@(R0,Rn) */
            Move->Size = (Low == 0x5) ? 2 : 4;
            Move->Store = TRUE;
            Move->Register = M;
            Move->Address = TrapFrame->R0 + REG(TrapFrame, N);
            return TRUE;

        case 0x1000: case 0x1001: case 0x1002: case 0x1003:
        case 0x1004: case 0x1005: case 0x1006: case 0x1007:
        case 0x1008: case 0x1009: case 0x100A: case 0x100B:
        case 0x100C: case 0x100D: case 0x100E: case 0x100F:
            /* MOV.L Rm,@(disp,Rn) */
            Move->Size = 4;
            Move->Store = TRUE;
            Move->Register = M;
            Move->Address = REG(TrapFrame, N) + Disp4 * 4;
            return TRUE;
    }

    /* The remaining forms move R0 */
    Move->Register = 0;

    switch (Instruction & 0xFF00)
    {
        case 0x8500: /* MOV.W @(disp,Rm),R0 */
            Move->Size = 2;
            Move->Store = FALSE;
            Move->Address = REG(TrapFrame, M) + Disp4 * 2;
            return TRUE;
        case 0x8100: /* MOV.W R0,@(disp,Rn) */
            Move->Size = 2;
            Move->Store = TRUE;
            Move->Address = REG(TrapFrame, M) + Disp4 * 2;
            return TRUE;
        case 0xC500: /* MOV.W @(disp,GBR),R0 */
            Move->Size = 2;
            Move->Store = FALSE;
            Move->Address = TrapFrame->GBR + Disp8 * 2;
            return TRUE;
        case 0xC600: /* MOV.L @(disp,GBR),R0 */
            Move->Size = 4;
            Move->Store = FALSE;
            Move->Address = TrapFrame->GBR + Disp8 * 4;
            return TRUE;
        case 0xC100: /* MOV.W R0,@(disp,GBR) */
            Move->Size = 2;
            Move->Store = TRUE;
            Move->Address = TrapFrame->GBR + Disp8 * 2;
            return TRUE;
        case 0xC200: /* MOV.L R0,@(disp,GBR) */
            Move->Size = 4;
            Move->Store = TRUE;
            Move->Address = TrapFrame->GBR + Disp8 * 4;
            return TRUE;
    }

    return FALSE;
}

/*
 * Called for a data address error with interrupts enabled as in the
 * interrupted code. Returns TRUE if the reference was emulated and the
 * trap frame now resumes after it.
 *
 * The decoded effective address must be the one the CPU reported (TEA):
 * anything else means the instruction or the registers are not what this
 * code thinks, and emulating it would touch the wrong memory.
 */
BOOLEAN
NTAPI
KiSh4FixAlignment(
    _Inout_ PKTRAP_FRAME TrapFrame)
{
    ULONG_PTR Address = TrapFrame->FaultAddress;
    ULONG Pc = TrapFrame->Spc;
    ULONG Next, Target;
    USHORT Instruction = 0;
    BOOLEAN Delayed, Call = FALSE;
    KI_SH4_MOVE Move;

    KiSh4LastAddressError.EventCode = TrapFrame->EventCode;
    KiSh4LastAddressError.Pc = Pc;
    KiSh4LastAddressError.Address = Address;
    KiSh4LastAddressError.Ssr = TrapFrame->Ssr;
    KiSh4LastAddressError.Instruction = 0;
    KiSh4LastAddressError.Emulated = FALSE;

    /* A misaligned instruction fetch is not a data reference */
    if ((Pc & 1) || (Address == Pc))
        return FALSE;

    /* The code must be readable; user code may only touch user memory */
    if (KiUserTrap(TrapFrame))
    {
        if ((Pc >= (ULONG_PTR)MmUserProbeAddress) ||
            (Address + 3 >= (ULONG_PTR)MmUserProbeAddress) ||
            !MmIsAddressValid((PVOID)Pc) ||
            !MmIsAddressValid((PVOID)(Pc + 2)) ||
            !MmIsAddressValid((PVOID)Address) ||
            !MmIsAddressValid((PVOID)(Address + 3)))
        {
            return FALSE;
        }
    }

    Instruction = *(volatile USHORT *)Pc;
    Delayed = KiSh4DecodeDelayedBranch(TrapFrame, Instruction, Pc, &Target, &Call);
    if (Delayed)
    {
        /* The faulting reference is in the delay slot */
        Instruction = *(volatile USHORT *)(Pc + 2);
        KiSh4LastAddressError.Pc = Pc + 2;
        Next = Target;
    }
    else
    {
        Next = Pc + 2;
    }
    KiSh4LastAddressError.Instruction = Instruction;

    if (!KiSh4DecodeMove(TrapFrame, Instruction, &Move) ||
        (Move.Address != Address))
    {
        DPRINT1("Address error not emulated: instruction %04x at %08lx, tea %08lx\n",
                Instruction, KiSh4LastAddressError.Pc, Address);
        return FALSE;
    }

    if (Move.Store)
    {
        KiSh4WriteUnaligned(Move.Address, Move.Size, REG(TrapFrame, Move.Register));
    }
    else
    {
        ULONG Value = KiSh4ReadUnaligned(Move.Address, Move.Size);

        REG(TrapFrame, Move.Register) = Value;
    }
    if (Move.Adjust)
        REG(TrapFrame, Move.Base) += Move.Adjust;

    if (Call)
        TrapFrame->PR = Pc + 4;
    TrapFrame->Spc = Next;
    KiSh4LastAddressError.Emulated = TRUE;

    if (KiSh4AlignmentFixupCount++ < KI_SH4_ALIGNMENT_REPORTS)
    {
        DPRINT1("Alignment fixup: instruction %04x at %08lx, address %08lx\n",
                Instruction, KiSh4LastAddressError.Pc, Address);
    }
    return TRUE;
}

/* EOF */
