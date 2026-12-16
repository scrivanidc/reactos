#ifndef GLOBALS_INCLUDED
#define GLOBALS_INCLUDED

extern int __cardwidth;
extern int __cardheight;

/* Set before the first card window: narrower cards, scaled down, for a
   screen too small for the game (ReactOS on the Dreamcast: 640x480) */
extern int __cardmaxwidth;

extern HDC     __hdcCardBitmaps;
extern HBITMAP __hbmCardBitmaps;

extern HDC		__hdcPlaceHolder;
extern HBITMAP  __hbmPlaceHolder;

extern HPALETTE __hPalette;

#endif /* GLOBALS_INCLUDED */
