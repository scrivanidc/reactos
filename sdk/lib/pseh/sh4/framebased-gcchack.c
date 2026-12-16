/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     PSEH2 (GCC, frame based) exception and unwind handlers for SH-4
 * COPYRIGHT:   Copyright 2008 KJK::Hyperion (i386 original)
 *              Copyright 2026 ReactOS SH-4 port contributors
 *
 * The SH-4 port uses the i386 frame-based SEH model: the registration list
 * is NT_TIB.ExceptionList, and GBR points to the NT_TIB in both modes (the
 * TEB in user mode, the PCR NtTib in kernel mode). This is the i386 GCC
 * PSEH2 runtime (i386/framebased-gcchack.c) with the machine parts
 * replaced: filters and __finally bodies are GCC nested functions, called
 * through __SEH2CallNested with the static chain read from their
 * trampoline, and __SEH2Handle resumes in the __except block.
 */

#define _NTSYSTEM_ /* removes dllimport attribute from RtlUnwind */

#define STRICT
#include <windef.h>
#include <stdarg.h>

#include <pseh/pseh2.h>
#include <excpt.h>

#ifndef EXCEPTION_EXIT_UNWIND
#define EXCEPTION_EXIT_UNWIND 4
#endif

#ifndef EXCEPTION_UNWINDING
#define EXCEPTION_UNWINDING 2
#endif

NTSYSAPI VOID NTAPI RtlUnwind(PVOID, PVOID, PEXCEPTION_RECORD, PVOID);

/* Referenced by the dummy PSEH that C++ code uses on SH (no nested
   functions in G++, see pseh2.h) */
int _SEH2_Volatile0 = 0;
int _SEH2_VolatileExceptionCode = 0;

extern DECLSPEC_NORETURN void __SEH2Handle(volatile _SEH2HandleTryLevel_t *);
extern long __SEH2CallNested(void *, void *, void *, void *);

/*
 * GCC trampoline for a nested function on SH (little endian):
 *     mov.l @(8,pc),r2 ; mov.l @(4,pc),r3 ; jmp @r2 ; nop
 *     .long static chain ; .long function
 */
typedef struct __SEHTrampoline
{
	unsigned short STR_Code[4];
	void * STR_Closure;
	void * STR_Function;
}
_SEHTrampoline_t;

static inline
int _SEHIsTrampoline(_SEHTrampoline_t * trampoline_)
{
	return (((unsigned long)trampoline_ & 3) == 0) &&
	       trampoline_->STR_Code[0] == 0xd202 &&
	       trampoline_->STR_Code[1] == 0xd301 &&
	       trampoline_->STR_Code[2] == 0x422b &&
	       trampoline_->STR_Code[3] == 0x0009;
}

static inline
_SEH2Registration_t * _SEH2CurrentRegistration(void)
{
	_SEH2Registration_t ** list;

	__asm__ __volatile__("stc gbr, %0" : "=r" (list));
	return *list;
}

static inline
void _SEH2SetCurrentRegistration(_SEH2Registration_t * frame)
{
	_SEH2Registration_t ** list;

	__asm__ __volatile__("stc gbr, %0" : "=r" (list));
	*list = frame;
}

#ifdef _SEH2_SH4_CHECK_FRAMES
/*
 * Bring-up check (user mode, sh4_um_pseh): the head of the registration
 * list must be a live frame, above the stack pointer of the code that
 * enters a new frame below it or leaves its own. A head below it is the
 * frame of a function that returned without leaving it (its stack slot
 * gets reused). The first reports of each module go to the debug port
 * through the debug service (no import of DbgPrint), with the caller and
 * the first words of the dead frame (Prev, Handler, SF_TopTryLevel, SF_Code).
 */
#define _SEH2_SH4_MAX_REPORTS 8
#define _SEH2_SH4_CHAIN_END ((_SEH2Registration_t *)~0UL)

static volatile long _SEH2Sh4Reports;

static
char * _SEH2Sh4Text(char * p, const char * text)
{
	while(*text)
		*p++ = *text++;
	return p;
}

static
char * _SEH2Sh4Hex(char * p, unsigned long value)
{
	int i;

	for(i = 7; i >= 0; i--)
	{
		p[i] = "0123456789abcdef"[value & 15];
		value >>= 4;
	}
	return p + 8;
}

static
void _SEH2Sh4Print(const char * text, unsigned long length)
{
	/* DebugService(BREAKPOINT_PRINT, text, length, ComponentId -1,
	   DPFLTR_ERROR_LEVEL), as DbgPrint: r4-r7 and r1, trapa #0x23 */
	register unsigned long service __asm__("r4") = 1;
	register const char * buffer __asm__("r5") = text;
	register unsigned long size __asm__("r6") = length;
	register unsigned long component __asm__("r7") = ~0UL;
	register unsigned long level __asm__("r1") = 0;

	__asm__ __volatile__("trapa #0x23"
	                     :
	                     : "r" (service), "r" (buffer), "r" (size), "r" (component), "r" (level)
	                     : "r0", "memory");
}

void _SEH2Sh4ReportFrame(const char * where, void * caller, _SEH2Registration_t * head, void * sp)
{
	char line[192];
	char * p = line;
	int i;

	if(_SEH2Sh4Reports >= _SEH2_SH4_MAX_REPORTS)
		return;
	_SEH2Sh4Reports++;

	p = _SEH2Sh4Text(p, "PSEH ");
	p = _SEH2Sh4Text(p, where);
	p = _SEH2Sh4Text(p, ": list head ");
	p = _SEH2Sh4Hex(p, (unsigned long)head);
	p = _SEH2Sh4Text(p, " below sp ");
	p = _SEH2Sh4Hex(p, (unsigned long)sp);
	p = _SEH2Sh4Text(p, ", caller ");
	p = _SEH2Sh4Hex(p, (unsigned long)caller);

	/* A dead frame is still in committed stack memory, just below */
	if((((unsigned long)head & 3) == 0) &&
	   ((unsigned long)head < (unsigned long)sp) &&
	   ((unsigned long)sp - (unsigned long)head < 0x10000))
	{
		p = _SEH2Sh4Text(p, ", dead frame");
		for(i = 0; i < 4; i++)
		{
			*p++ = ' ';
			p = _SEH2Sh4Hex(p, ((unsigned long *)head)[i]);
		}
	}
	*p++ = '\n';
	*p = 0;

	_SEH2Sh4Print(line, (unsigned long)(p - line));
}

static inline
void _SEH2Sh4CheckHead(const char * where, void * caller, _SEH2Registration_t * head, void * sp)
{
	if(head != _SEH2_SH4_CHAIN_END &&
	   ((((unsigned long)head & 3) != 0) || ((unsigned long)head < (unsigned long)sp)))
	{
		_SEH2Sh4ReportFrame(where, caller, head, sp);
	}
}
#endif

static inline
void __SEH2EnterFrame(_SEH2Registration_t * frame)
{
	frame->SER_Prev = _SEH2CurrentRegistration();
	__asm__ __volatile__("" ::: "memory");
	_SEH2SetCurrentRegistration(frame);
}

static inline
void __SEH2LeaveFrame(void)
{
	_SEH2SetCurrentRegistration(_SEH2CurrentRegistration()->SER_Prev);
}

/* Call a filter or a __finally body, by its trampoline if it has one */
static
long _SEH2CallHandler(void * function, void * arg1, void * arg2)
{
	void * context = NULL;

	if(_SEHIsTrampoline((_SEHTrampoline_t *)function))
	{
		context = ((_SEHTrampoline_t *)function)->STR_Closure;
		function = ((_SEHTrampoline_t *)function)->STR_Function;
	}

	return __SEH2CallNested(function, context, arg1, arg2);
}

static
__SEH_EXCEPT_RET _SEH2Except(_SEH2Frame_t * frame, volatile _SEH2TryLevel_t * trylevel, struct _EXCEPTION_POINTERS * ep)
{
	void * filter = trylevel->ST_Filter;

	if(filter == (void *)0)
		return 0;

	if(filter == (void *)1)
		return 1;

	if(filter == (void *)-1)
		return -1;

	return _SEH2CallHandler(filter, frame, ep);
}

static
void _SEH2Finally(_SEH2Frame_t * frame, volatile _SEH2TryLevel_t * trylevel)
{
	if(trylevel->ST_Filter == NULL && trylevel->ST_Body != NULL)
		_SEH2CallHandler(trylevel->ST_Body, NULL, NULL);
}

typedef struct __SEH2UnwindFrame
{
	_SEH2Registration_t SUF_Registration;
	_SEH2Frame_t * SUF_Frame;
	volatile _SEH2TryLevel_t * SUF_TargetTryLevel;
}
_SEH2UnwindFrame_t;

static void _SEH2LocalUnwind(_SEH2Frame_t *, volatile _SEH2TryLevel_t *);

static
int _SEH2UnwindHandler
(
	struct _EXCEPTION_RECORD * ExceptionRecord,
	void * EstablisherFrame,
	struct _CONTEXT * ContextRecord,
	void * DispatcherContext
)
{
	if(ExceptionRecord->ExceptionFlags & (EXCEPTION_EXIT_UNWIND | EXCEPTION_UNWINDING))
	{
		_SEH2UnwindFrame_t * unwindframe = CONTAINING_RECORD(EstablisherFrame, _SEH2UnwindFrame_t, SUF_Registration);
		_SEH2LocalUnwind(unwindframe->SUF_Frame, unwindframe->SUF_TargetTryLevel);
		*((void **)DispatcherContext) = EstablisherFrame;
		return ExceptionCollidedUnwind;
	}

	return ExceptionContinueSearch;
}

static
void _SEH2LocalUnwind(_SEH2Frame_t * frame, volatile _SEH2TryLevel_t * dsttrylevel)
{
	volatile _SEH2TryLevel_t * trylevel;
	_SEH2UnwindFrame_t unwindframe;

	unwindframe.SUF_Frame = frame;
	unwindframe.SUF_TargetTryLevel = dsttrylevel;

	unwindframe.SUF_Registration.SER_Handler = &_SEH2UnwindHandler;
	__SEH2EnterFrame(&unwindframe.SUF_Registration);

	for(trylevel = frame->SF_TopTryLevel; trylevel && trylevel != dsttrylevel; trylevel = trylevel->ST_Next)
	{
		frame->SF_TopTryLevel = trylevel->ST_Next;
		_SEH2Finally(frame, trylevel);
	}

	__SEH2LeaveFrame();
}

static DECLSPEC_NORETURN
void _SEH2Handle(_SEH2Frame_t * frame, volatile _SEH2TryLevel_t * trylevel)
{
	volatile _SEH2HandleTryLevel_t * fulltrylevel = CONTAINING_RECORD(trylevel, _SEH2HandleTryLevel_t, SHT_Common);

	/* Run the handlers of the frames above this one (RtlUnwind returns
	   here with the preserved registers intact), then the __finally
	   blocks of the inner try levels of this frame */
	RtlUnwind(frame, NULL, NULL, NULL);
	_SEH2LocalUnwind(frame, &fulltrylevel->SHT_Common);
	frame->SF_TopTryLevel = fulltrylevel->SHT_Common.ST_Next;

	__SEH2Handle(fulltrylevel);
}

static
int _SEH2FrameHandler
(
	struct _EXCEPTION_RECORD * ExceptionRecord,
	void * EstablisherFrame,
	struct _CONTEXT * ContextRecord,
	void * DispatcherContext
)
{
	_SEH2Frame_t * frame;

	frame = EstablisherFrame;

	/* Unwinding */
	if(ExceptionRecord->ExceptionFlags & (EXCEPTION_EXIT_UNWIND | EXCEPTION_UNWINDING))
	{
		_SEH2LocalUnwind(frame, NULL);
	}
	/* Handling */
	else
	{
		int ret = 0;
		volatile _SEH2TryLevel_t * trylevel;
		EXCEPTION_POINTERS ep;

		ep.ExceptionRecord = ExceptionRecord;
		ep.ContextRecord = ContextRecord;

		frame->SF_Code = ExceptionRecord->ExceptionCode;

		for(trylevel = frame->SF_TopTryLevel; trylevel != NULL; trylevel = trylevel->ST_Next)
		{
			ret = _SEH2Except(frame, trylevel, &ep);

			if(ret < 0)
				return ExceptionContinueExecution;
			else if(ret > 0)
				_SEH2Handle(frame, trylevel);
		}
	}

	return ExceptionContinueSearch;
}

void _SEH2EnterFrame(_SEH2Frame_t * frame)
{
	frame->SF_Registration.SER_Handler = (_SEH2FrameHandler_t)_SEH2FrameHandler;
	frame->SF_Code = 0;
	__SEH2EnterFrame(&frame->SF_Registration);
}

int _SEH2EnterFrameAndTrylevel(_SEH2Frame_t * frame, volatile _SEH2TryLevel_t * trylevel)
{
#ifdef _SEH2_SH4_CHECK_FRAMES
	/* The new frame lies in the stack of the code entering it (called
	   directly or through _SEH2EnterFrameAndHandleTrylevel's jump, so the
	   return address is that code's) */
	_SEH2Sh4CheckHead("enter", __builtin_return_address(0), _SEH2CurrentRegistration(), frame);
#endif
	frame->SF_TopTryLevel = trylevel;
	_SEH2EnterFrame(frame);
	return 0;
}

#ifndef _SEH2_SH4_CHECK_FRAMES
void _SEH2LeaveFrame(void)
{
	__SEH2LeaveFrame();
}
#else
/* _SEH2LeaveFrame is in framebased-gcchack-asm.S: it checks the head
   against its caller's stack pointer, which C cannot see */
void _SEH2Sh4ReportLeave(void * caller, _SEH2Registration_t * head, void * sp)
{
	_SEH2Sh4ReportFrame("leave", caller, head, sp);
}
#endif

void _SEH2Return(void)
{
	_SEH2LocalUnwind(CONTAINING_RECORD(_SEH2CurrentRegistration(), _SEH2Frame_t, SF_Registration), NULL);
	_SEH2LeaveFrame();
}

/* EOF */
