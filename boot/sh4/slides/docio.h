/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Presentation: the files and archives of doc.c, for pptx.c
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

#pragma once

#include "unzip.h"
#include "zip.h"
#include "slides.h"

FILE *doc_open_path(const wchar_t *path, const char *mode);
void doc_remove_path(const wchar_t *path);
/* from replaces to: 0, else -1 */
int doc_replace_path(const wchar_t *from, const wchar_t *to);
/* A new temporary file, open for reading and writing; path is what to
   remove once it is closed ("" when it goes by itself) */
FILE *doc_scratch_file(wchar_t *path);

/* minizip through a FILE: the FILE is given as the file name */
void doc_io_fill(zlib_filefunc64_def *io);
/* An entry of the archive whole, 0-terminated: DOC_OK or an error */
int doc_read_entry(unzFile uf, const char *name, int casesens, unsigned char **data,
                   size_t *length);
int doc_write_entry(zipFile zf, const char *name, const void *data, size_t length,
                    int compress);

/* A picture of a file opened (from its start), as doc_add_picture */
int doc_add_picture_file(DOC *d, FILE *f);
