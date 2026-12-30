/* Notepad++ includes it by its Visual C++ name (boot/sh4/notepadpp): no
   structured exceptions become C++ ones on the SH-4 build, as in its own
   GCC build (PowerEditor/gcc/include/eh.h) */
#ifndef NPP_SH4_EH_H
#define NPP_SH4_EH_H
typedef void (*_se_translator_function)(unsigned int, struct _EXCEPTION_POINTERS *);
static inline _se_translator_function _set_se_translator(_se_translator_function f)
{
    (void)f;
    return 0;
}
#endif
