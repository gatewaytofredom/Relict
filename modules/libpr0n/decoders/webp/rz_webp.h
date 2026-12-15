/* ***** BEGIN LICENSE BLOCK *****
 * Version: MPL 1.1/GPL 2.0/LGPL 2.1
 *
 * The contents of this file are subject to the Mozilla Public License Version
 * 1.1 (the "License"); you may not use this file except in compliance with
 * the License. You may obtain a copy of the License at
 * http://www.mozilla.org/MPL/
 *
 * Software distributed under the License is distributed on an "AS IS" basis,
 * WITHOUT WARRANTY OF ANY KIND, either express or implied. See the License
 * for the specific language governing rights and limitations under the
 * License.
 *
 * The Original Code is the RetroZilla WebP decoder.
 *
 * The Initial Developer of the Original Code is
 * the RetroZilla project.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"), or
 * the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above. If you wish to allow use of your version of this file only
 * under the terms of either the GPL or the LGPL, and not to allow others to
 * use your version of this file under the terms of the MPL, indicate your
 * decision by deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

/* Self-contained, decode-only WebP (RFC 6386 VP8 + VP8L) decoder core.
 *
 * Written in strict C89 so it also compiles with VC6 SP5 / MinGW-w64 for
 * Pentium II (no SSE, no C99). The entropy tables in rz_webp_tables.c are
 * taken from the BSD-licensed libwebp 1.3.2 (Copyright 2010 Google Inc.);
 * the algorithms follow RFC 6386 and the WebP container specification.
 *
 * Output is always 32-bit ARGB, one rz_u32 per pixel, A in the top byte,
 * row-major, top row first: 0xAARRGGBB.
 */

#ifndef RZ_WEBP_H
#define RZ_WEBP_H

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed-width-ish types that exist on VC6 (no stdint.h there). */
typedef unsigned char  rz_u8;
typedef signed   char  rz_s8;
typedef unsigned short rz_u16;
typedef signed   short rz_s16;
typedef unsigned int   rz_u32;
typedef signed   int   rz_s32;

/* Hard safety caps: the format allows up to 16383x16383 (VP8L) or
 * 2^24 (VP8X canvas), but we refuse anything that could exhaust a
 * Pentium II / Windows 95 era machine. Malformed or oversized inputs
 * fail cleanly with NULL. */
#define RZ_WEBP_MAX_DIMENSION 16384
#define RZ_WEBP_MAX_PIXELS    (16 * 1024 * 1024)  /* 64 MB of ARGB */

/* Returns 1 if the buffer looks like a WebP file and fills in the canvas
 * size and alpha flag. Returns 0 otherwise. */
int RzWebPGetInfo(const rz_u8* data, rz_u32 size,
                  int* width, int* height, int* has_alpha);

/* Decodes a complete WebP file (RIFF container) to a freshly malloc'd
 * ARGB32 buffer of width*height pixels. Returns NULL on any error
 * (malformed, truncated, unsupported or oversized input). The caller
 * owns the returned buffer and must free() it. On success *width and
 * *height are set; *has_alpha (if non-NULL) reports whether the image
 * carries an alpha channel. */
rz_u32* RzWebPDecode(const rz_u8* data, rz_u32 size,
                     int* width, int* height, int* has_alpha);

#ifdef __cplusplus
}
#endif

#endif /* RZ_WEBP_H */
