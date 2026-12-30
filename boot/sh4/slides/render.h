/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: drawing a slide
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

#include <windows.h>
#include "slides.h"

/* The largest rectangle of the slide's proportions centered in an area */
void render_fit(const RECT *area, RECT *rc);
/* A slide drawn in rc (the proportions of the slide); hints: the empty
   boxes are shown, for the slide being edited */
void render_slide(HDC hdc, DOC *d, const SLIDE *s, const RECT *rc, BOOL hints);
/* A small drawing of what a slide has, for the list of slides */
void render_sketch(HDC hdc, const SLIDE *s, const RECT *rc);
/* TRUE when a point of the slide (in its units) is on its title */
BOOL render_on_title(const SLIDE *s, int x, int y);
/* The pictures drawn are forgotten: a presentation was opened or made */
void render_forget(void);
/* The percent of its size the title (text 0) or the text (1) of a slide is
   drawn at, to fit its box (a PPTX_FIT) */
int render_text_fit(const SLIDE *s, int text);
