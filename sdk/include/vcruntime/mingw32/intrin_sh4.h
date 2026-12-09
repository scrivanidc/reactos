/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     GCC implementations of the MSVC intrinsics for the Hitachi SH-4
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * Design notes (see PORTING-SH4.md for the full rationale):
 *
 * - The SH-4 of the Dreamcast (SH7091) has no atomic instructions: movli.l and
 *   movco.l only exist on the SH-4A. 8/16/32-bit interlocked operations use the
 *   GCC "soft-gusa" atomic model: GCC emits short restartable sequences
 *   (r0 = end of sequence, r15 = minus the sequence length) and the kernel's
 *   exception entry rolls an interrupted sequence back to its start. This works
 *   in kernel mode and in user mode alike, so every SH-4 module MUST be built
 *   with -matomic-model=soft-gusa.
 *
 * - A gUSA sequence can only commit with a single store, so 64-bit operations
 *   cannot use it. _InterlockedCompareExchange64 traps into the kernel
 *   (trapa #__SH4_TRAPA_CMPXCHG64), which performs the operation with
 *   interrupts masked. All other 64-bit interlocked operations are built on it.
 *
 * - SR.IMASK is the hardware IRQL: IRQL 3..15 map 1:1 to IMASK 3..15, and
 *   PASSIVE/APC/DISPATCH (software levels) all run with IMASK 0. _disable()
 *   raises IMASK to 15. _enable() restores the IMASK that matches the current
 *   IRQL; the kernel keeps that value, already shifted into SR position, in the
 *   first field of the KPCR, which lives at a fixed P1 address.
 *   SR.BL is never used to disable interrupts: with BL set, a TLB miss resets
 *   the CPU.
 *
 * - The Dreamcast is uniprocessor and the SH-4 executes memory accesses in
 *   program order, so memory barriers only need to stop compiler reordering.
 */

#ifndef KJK_INTRIN_SH4_H_
#define KJK_INTRIN_SH4_H_

#ifndef __GNUC__
#error Unsupported compiler
#endif

/* User-mode modules use gUSA sequences; kernel-mode modules mask interrupts
   (soft-imask), which keeps r15 a valid stack pointer at every instruction
   so the exception entry never has to repair it. */
#if !defined(__SH_ATOMIC_MODEL_SOFT_GUSA__) && !defined(__SH_ATOMIC_MODEL_SOFT_IMASK__)
#error SH-4 modules must use -matomic-model=soft-gusa (user) or soft-imask (kernel)
#endif

#ifndef __INTRIN_INLINE
#  define __INTRIN_INLINE extern __inline__ __attribute__((__always_inline__,__gnu_inline__,artificial))
#endif

/*** Kernel interface constants (must match ntoskrnl/include/internal/sh4) ***/

/* trapa vectors reserved by the SH-4 port */
#define __SH4_TRAPA_SYSTEM_SERVICE  0x20 /* NT system call */
#define __SH4_TRAPA_CMPXCHG64       0x21 /* 64-bit compare-exchange */
#define __SH4_TRAPA_BREAKPOINT      0x22 /* __debugbreak / DbgBreakPoint */
#define __SH4_TRAPA_DEBUG_SERVICE   0x23 /* DbgPrint and friends (x86 int 2Dh) */
#define __SH4_TRAPA_FAST_FAIL       0x24 /* __fastfail (x86 int 29h) */

/* Fixed P1 address of the processor control region (KIP0PCRADDRESS) */
#define __SH4_PCR_ADDRESS           0x8C00F000UL

/* First KPCR field: SR.IMASK bits (SR[7:4]) matching the current IRQL */
#define __SH4_PCR_IRQL_SR_IMASK     (*(volatile unsigned long *)__SH4_PCR_ADDRESS)

#define __SH4_SR_IMASK_MASK         0x000000F0UL
#define __SH4_SR_FD                 0x00008000UL
#define __SH4_SR_BL                 0x10000000UL
#define __SH4_SR_RB                 0x20000000UL
#define __SH4_SR_MD                 0x40000000UL

#define __SH4_STRINGIFY_(x) #x
#define __SH4_STRINGIFY(x) __SH4_STRINGIFY_(x)

/*** Compiler and memory barriers ***/

#define _ReturnAddress() (__builtin_return_address(0))
#define _AddressOfReturnAddress() (&(((void **)(__builtin_frame_address(0)))[1]))

__INTRIN_INLINE void _ReadWriteBarrier(void)
{
    __asm__ __volatile__("" : : : "memory");
}

#define _ReadBarrier _ReadWriteBarrier
#define _WriteBarrier _ReadWriteBarrier

__INTRIN_INLINE void __dmb(unsigned int Type)
{
    (void)Type;
    __asm__ __volatile__("" : : : "memory");
}

/*** Miscellaneous instructions ***/

__INTRIN_INLINE void __nop(void)
{
    __asm__ __volatile__("nop");
}

__INTRIN_INLINE void __yield(void)
{
    __asm__ __volatile__("nop");
}

/* Enter the SH-4 sleep state until the next interrupt (x86 hlt) */
__INTRIN_INLINE void __halt(void)
{
    __asm__ __volatile__("sleep" : : : "memory");
}

__INTRIN_INLINE void __debugbreak(void)
{
    __asm__ __volatile__("trapa #" __SH4_STRINGIFY(__SH4_TRAPA_BREAKPOINT) : : : "memory");
}

/* x86 int 2Ch (assertion failure): a breakpoint here */
__INTRIN_INLINE void __int2c(void)
{
    __debugbreak();
}

__INTRIN_INLINE void __break(unsigned int value)
{
    (void)value;
    __debugbreak();
}

__INTRIN_INLINE __attribute__((noreturn)) void __fastfail(unsigned int Code)
{
    register unsigned int r4 __asm__("r4") = Code;
    __asm__ __volatile__("trapa #" __SH4_STRINGIFY(__SH4_TRAPA_FAST_FAIL) : : "r" (r4) : "memory");
    __builtin_unreachable();
}

/*** Byte swapping and rotation ***/

__INTRIN_INLINE unsigned short _byteswap_ushort(unsigned short value)
{
    return __builtin_bswap16(value);
}

__INTRIN_INLINE unsigned long _byteswap_ulong(unsigned long value)
{
    return __builtin_bswap32(value);
}

__INTRIN_INLINE unsigned long long _byteswap_uint64(unsigned long long value)
{
    return __builtin_bswap64(value);
}

#ifndef __MSVCRT__
__INTRIN_INLINE unsigned int _rotl(unsigned int value, int shift)
{
    shift &= 31;
    return shift ? ((value << shift) | (value >> (32 - shift))) : value;
}

__INTRIN_INLINE unsigned int _rotr(unsigned int value, int shift)
{
    shift &= 31;
    return shift ? ((value >> shift) | (value << (32 - shift))) : value;
}

__INTRIN_INLINE unsigned long _lrotl(unsigned long value, int shift)
{
    return _rotl(value, shift);
}

__INTRIN_INLINE unsigned long _lrotr(unsigned long value, int shift)
{
    return _rotr(value, shift);
}
#endif

__INTRIN_INLINE unsigned char _rotl8(unsigned char value, unsigned char shift)
{
    shift &= 7;
    return shift ? (unsigned char)((value << shift) | (value >> (8 - shift))) : value;
}

__INTRIN_INLINE unsigned char _rotr8(unsigned char value, unsigned char shift)
{
    shift &= 7;
    return shift ? (unsigned char)((value >> shift) | (value << (8 - shift))) : value;
}

__INTRIN_INLINE unsigned short _rotl16(unsigned short value, unsigned char shift)
{
    shift &= 15;
    return shift ? (unsigned short)((value << shift) | (value >> (16 - shift))) : value;
}

__INTRIN_INLINE unsigned short _rotr16(unsigned short value, unsigned char shift)
{
    shift &= 15;
    return shift ? (unsigned short)((value >> shift) | (value << (16 - shift))) : value;
}

/*** Bit scanning ***/

__INTRIN_INLINE unsigned int _CountLeadingZeros(unsigned long Mask)
{
    return Mask ? (unsigned int)__builtin_clz(Mask) : 32;
}

__INTRIN_INLINE unsigned int _CountTrailingZeros(unsigned long Mask)
{
    return Mask ? (unsigned int)__builtin_ctz(Mask) : 32;
}

__INTRIN_INLINE unsigned int _CountLeadingZeros64(unsigned long long Mask)
{
    return Mask ? (unsigned int)__builtin_clzll(Mask) : 64;
}

__INTRIN_INLINE unsigned int _CountTrailingZeros64(unsigned long long Mask)
{
    return Mask ? (unsigned int)__builtin_ctzll(Mask) : 64;
}

__INTRIN_INLINE unsigned char _BitScanForward(unsigned long * const Index, const unsigned long Mask)
{
    if (!Mask)
        return 0;
    *Index = (unsigned long)__builtin_ctz(Mask);
    return 1;
}

__INTRIN_INLINE unsigned char _BitScanReverse(unsigned long * const Index, const unsigned long Mask)
{
    if (!Mask)
        return 0;
    *Index = 31 - (unsigned long)__builtin_clz(Mask);
    return 1;
}

__INTRIN_INLINE unsigned char _bittest(const long * const a, const long b)
{
    return (unsigned char)((*a >> (b & 31)) & 1);
}

/*** Interlocked operations, 8/16/32 bits (gUSA) ***/

__INTRIN_INLINE char _InterlockedCompareExchange8(volatile char * const Destination, const char Exchange, const char Comperand)
{
    char Expected = Comperand;
    __atomic_compare_exchange_n(Destination, &Expected, Exchange, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return Expected;
}

__INTRIN_INLINE short _InterlockedCompareExchange16(volatile short * const Destination, const short Exchange, const short Comperand)
{
    short Expected = Comperand;
    __atomic_compare_exchange_n(Destination, &Expected, Exchange, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return Expected;
}

__INTRIN_INLINE long _InterlockedCompareExchange(volatile long * const Destination, const long Exchange, const long Comperand)
{
    long Expected = Comperand;
    __atomic_compare_exchange_n(Destination, &Expected, Exchange, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return Expected;
}

__INTRIN_INLINE void * _InterlockedCompareExchangePointer(void * volatile * const Destination, void * const Exchange, void * const Comperand)
{
    void *Expected = Comperand;
    __atomic_compare_exchange_n(Destination, &Expected, Exchange, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return Expected;
}

__INTRIN_INLINE char _InterlockedExchange8(volatile char * const Target, const char Value)
{
    return __atomic_exchange_n(Target, Value, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE short _InterlockedExchange16(volatile short * const Target, const short Value)
{
    return __atomic_exchange_n(Target, Value, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE long _InterlockedExchange(volatile long * const Target, const long Value)
{
    return __atomic_exchange_n(Target, Value, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE void * _InterlockedExchangePointer(void * volatile * const Target, void * const Value)
{
    return __atomic_exchange_n(Target, Value, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE char _InterlockedExchangeAdd8(volatile char * const Addend, const char Value)
{
    return __atomic_fetch_add(Addend, Value, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE short _InterlockedExchangeAdd16(volatile short * const Addend, const short Value)
{
    return __atomic_fetch_add(Addend, Value, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE long _InterlockedExchangeAdd(volatile long * const Addend, const long Value)
{
    return __atomic_fetch_add(Addend, Value, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE char _InterlockedAnd8(volatile char * const Value, const char Mask)
{
    return __atomic_fetch_and(Value, Mask, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE short _InterlockedAnd16(volatile short * const Value, const short Mask)
{
    return __atomic_fetch_and(Value, Mask, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE long _InterlockedAnd(volatile long * const Value, const long Mask)
{
    return __atomic_fetch_and(Value, Mask, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE char _InterlockedOr8(volatile char * const Value, const char Mask)
{
    return __atomic_fetch_or(Value, Mask, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE short _InterlockedOr16(volatile short * const Value, const short Mask)
{
    return __atomic_fetch_or(Value, Mask, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE long _InterlockedOr(volatile long * const Value, const long Mask)
{
    return __atomic_fetch_or(Value, Mask, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE char _InterlockedXor8(volatile char * const Value, const char Mask)
{
    return __atomic_fetch_xor(Value, Mask, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE short _InterlockedXor16(volatile short * const Value, const short Mask)
{
    return __atomic_fetch_xor(Value, Mask, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE long _InterlockedXor(volatile long * const Value, const long Mask)
{
    return __atomic_fetch_xor(Value, Mask, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE long _InterlockedIncrement(volatile long * const Addend)
{
    return __atomic_add_fetch(Addend, 1, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE long _InterlockedDecrement(volatile long * const Addend)
{
    return __atomic_sub_fetch(Addend, 1, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE short _InterlockedIncrement16(volatile short * const Addend)
{
    return __atomic_add_fetch(Addend, 1, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE short _InterlockedDecrement16(volatile short * const Addend)
{
    return __atomic_sub_fetch(Addend, 1, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE unsigned char _interlockedbittestandset(volatile long * a, const long b)
{
    return (unsigned char)((_InterlockedOr(a, 1L << (b & 31)) >> (b & 31)) & 1);
}

__INTRIN_INLINE unsigned char _interlockedbittestandreset(volatile long * a, const long b)
{
    return (unsigned char)((_InterlockedAnd(a, ~(1L << (b & 31))) >> (b & 31)) & 1);
}

/*** Interlocked operations, 64 bits (kernel-assisted) ***/

/*
 * Kernel interface of trapa #__SH4_TRAPA_CMPXCHG64:
 *   in:  r4 = Destination (8-byte aligned)
 *        r5 = Exchange low,  r6 = Exchange high
 *        r7 = Comperand low, r1 = Comperand high
 *   out: r0 = initial *Destination low, r1 = initial *Destination high
 * The kernel performs the compare-exchange with SR.IMASK = 15 and resumes
 * after the trapa instruction. All other registers are preserved.
 */
#ifdef __SH_ATOMIC_MODEL_SOFT_IMASK__

/* Kernel mode: mask interrupts around the two 32-bit accesses */
__INTRIN_INLINE long long _InterlockedCompareExchange64(volatile long long * const Destination, const long long Exchange, const long long Comperand)
{
    unsigned long sr, masked;
    long long Initial;

    __asm__ __volatile__("stc sr, %0" : "=r" (sr));
    masked = sr | __SH4_SR_IMASK_MASK;
    __asm__ __volatile__("ldc %0, sr" : : "r" (masked) : "memory");
    Initial = *Destination;
    if (Initial == Comperand)
        *Destination = Exchange;
    __asm__ __volatile__("ldc %0, sr" : : "r" (sr) : "memory");

    return Initial;
}

#else /* __SH_ATOMIC_MODEL_SOFT_GUSA__ */

__INTRIN_INLINE long long _InterlockedCompareExchange64(volatile long long * const Destination, const long long Exchange, const long long Comperand)
{
    register volatile long long *r4 __asm__("r4") = Destination;
    register unsigned long r5 __asm__("r5") = (unsigned long)(unsigned long long)Exchange;
    register unsigned long r6 __asm__("r6") = (unsigned long)((unsigned long long)Exchange >> 32);
    register unsigned long r7 __asm__("r7") = (unsigned long)(unsigned long long)Comperand;
    register unsigned long r1 __asm__("r1") = (unsigned long)((unsigned long long)Comperand >> 32);
    register unsigned long r0 __asm__("r0");

    __asm__ __volatile__("trapa #" __SH4_STRINGIFY(__SH4_TRAPA_CMPXCHG64)
                         : "=r" (r0), "+r" (r1)
                         : "r" (r4), "r" (r5), "r" (r6), "r" (r7)
                         : "memory");

    return (long long)(((unsigned long long)r1 << 32) | r0);
}

#endif /* __SH_ATOMIC_MODEL_SOFT_IMASK__ */

__INTRIN_INLINE long long _InterlockedExchange64(volatile long long * const Target, const long long Value)
{
    long long Old = *Target;
    long long Seen;
    while ((Seen = _InterlockedCompareExchange64(Target, Value, Old)) != Old)
        Old = Seen;
    return Old;
}

__INTRIN_INLINE long long _InterlockedExchangeAdd64(volatile long long * const Addend, const long long Value)
{
    long long Old = *Addend;
    long long Seen;
    while ((Seen = _InterlockedCompareExchange64(Addend, Old + Value, Old)) != Old)
        Old = Seen;
    return Old;
}

__INTRIN_INLINE long long _InterlockedAdd64(volatile long long * const Addend, const long long Value)
{
    return _InterlockedExchangeAdd64(Addend, Value) + Value;
}

__INTRIN_INLINE long _InterlockedAdd(volatile long * const Addend, const long Value)
{
    return __atomic_add_fetch(Addend, Value, __ATOMIC_SEQ_CST);
}

__INTRIN_INLINE long long _InterlockedAnd64(volatile long long * const Value, const long long Mask)
{
    long long Old = *Value;
    long long Seen;
    while ((Seen = _InterlockedCompareExchange64(Value, Old & Mask, Old)) != Old)
        Old = Seen;
    return Old;
}

__INTRIN_INLINE long long _InterlockedOr64(volatile long long * const Value, const long long Mask)
{
    long long Old = *Value;
    long long Seen;
    while ((Seen = _InterlockedCompareExchange64(Value, Old | Mask, Old)) != Old)
        Old = Seen;
    return Old;
}

__INTRIN_INLINE long long _InterlockedXor64(volatile long long * const Value, const long long Mask)
{
    long long Old = *Value;
    long long Seen;
    while ((Seen = _InterlockedCompareExchange64(Value, Old ^ Mask, Old)) != Old)
        Old = Seen;
    return Old;
}

__INTRIN_INLINE long long _InterlockedIncrement64(volatile long long * const Addend)
{
    return _InterlockedExchangeAdd64(Addend, 1) + 1;
}

__INTRIN_INLINE long long _InterlockedDecrement64(volatile long long * const Addend)
{
    return _InterlockedExchangeAdd64(Addend, -1) - 1;
}

__INTRIN_INLINE long _InterlockedAddLargeStatistic(volatile long long * const Addend, const long Value)
{
    _InterlockedExchangeAdd64(Addend, Value);
    return Value;
}

/*** Status register and interrupt control (privileged) ***/

__INTRIN_INLINE unsigned long __sh4_read_sr(void)
{
    unsigned long sr;
    __asm__ __volatile__("stc sr, %0" : "=r" (sr));
    return sr;
}

__INTRIN_INLINE void __sh4_write_sr(unsigned long sr)
{
    __asm__ __volatile__("ldc %0, sr" : : "r" (sr) : "memory");
}

/* Mask all maskable interrupts (x86 cli) */
__INTRIN_INLINE void _disable(void)
{
    __sh4_write_sr(__sh4_read_sr() | __SH4_SR_IMASK_MASK);
}

/* Unmask the interrupts allowed at the current IRQL (x86 sti) */
__INTRIN_INLINE void _enable(void)
{
    __sh4_write_sr((__sh4_read_sr() & ~__SH4_SR_IMASK_MASK) |
                   (__SH4_PCR_IRQL_SR_IMASK & __SH4_SR_IMASK_MASK));
}

/*** Control registers (privileged except GBR) ***/

__INTRIN_INLINE unsigned long __sh4_read_vbr(void)
{
    unsigned long vbr;
    __asm__ __volatile__("stc vbr, %0" : "=r" (vbr));
    return vbr;
}

__INTRIN_INLINE void __sh4_write_vbr(unsigned long vbr)
{
    __asm__ __volatile__("ldc %0, vbr" : : "r" (vbr) : "memory");
}

/* GBR holds the TEB address in user mode */
__INTRIN_INLINE unsigned long __sh4_read_gbr(void)
{
    unsigned long gbr;
    __asm__ __volatile__("stc gbr, %0" : "=r" (gbr));
    return gbr;
}

__INTRIN_INLINE void __sh4_write_gbr(unsigned long gbr)
{
    __asm__ __volatile__("ldc %0, gbr" : : "r" (gbr) : "memory");
}

__INTRIN_INLINE unsigned long __sh4_read_fpscr(void)
{
    unsigned long fpscr;
    __asm__ __volatile__("sts fpscr, %0" : "=r" (fpscr));
    return fpscr;
}

__INTRIN_INLINE void __sh4_write_fpscr(unsigned long fpscr)
{
    __asm__ __volatile__("lds %0, fpscr" : : "r" (fpscr));
}

/*** Cache and TLB maintenance (privileged) ***/

/* Write back the operand cache line holding Address */
__INTRIN_INLINE void __sh4_ocbwb(const volatile void *Address)
{
    __asm__ __volatile__("ocbwb @%0" : : "r" (Address) : "memory");
}

/* Invalidate the operand cache line holding Address, discarding dirty data */
__INTRIN_INLINE void __sh4_ocbi(const volatile void *Address)
{
    __asm__ __volatile__("ocbi @%0" : : "r" (Address) : "memory");
}

/* Write back and invalidate the operand cache line holding Address */
__INTRIN_INLINE void __sh4_ocbp(const volatile void *Address)
{
    __asm__ __volatile__("ocbp @%0" : : "r" (Address) : "memory");
}

__INTRIN_INLINE void __sh4_pref(const volatile void *Address)
{
    __asm__ __volatile__("pref @%0" : : "r" (Address));
}

/* Load PTEH/PTEL/PTEA into the UTLB entry selected by MMUCR.URC */
__INTRIN_INLINE void __sh4_ldtlb(void)
{
    __asm__ __volatile__("ldtlb\n\tnop" : : : "memory");
}

#endif /* KJK_INTRIN_SH4_H_ */

/* EOF */
