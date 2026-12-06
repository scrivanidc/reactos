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
	frame->SF_TopTryLevel = trylevel;
	_SEH2EnterFrame(frame);
	return 0;
}

void _SEH2LeaveFrame(void)
{
	__SEH2LeaveFrame();
}

void _SEH2Return(void)
{
	_SEH2LocalUnwind(CONTAINING_RECORD(_SEH2CurrentRegistration(), _SEH2Frame_t, SF_Registration), NULL);
	_SEH2LeaveFrame();
}

/* EOF */
