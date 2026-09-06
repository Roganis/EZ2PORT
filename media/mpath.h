/* THE PATH FFMPEG TAKES ON WINDOWS IS UTF-8, AND OURS IS NOT.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * libavformat's file protocol converts its path from UTF-8 to UTF-16 before
 * opening it (utf8towchar), while every path this port builds on Windows
 * comes from the narrow C library - readdir, argv, getenv - in the ANSI code
 * page. The two agree on ASCII and on nothing else, so a bmson folder named
 * "TOKYO-RHYTHM No.524 - âtâHçm" converted its charts (read through fopen,
 * ANSI) and not one of its 250 samples or its jacket (read through ffmpeg,
 * which could not find the folder): "no keysounds still" on the cabinet,
 * 2026-09-05. Convert at the boundary. On any other system the path passes
 * through untouched. */
#ifndef EZ2_MEDIA_MPATH_H
#define EZ2_MEDIA_MPATH_H

#include <stddef.h>

#ifdef _WIN32
#include <windows.h>
static const char *ez2_media_path(const char *path, char *buf, size_t n)
{
    wchar_t wide[2048];
    int wn, un;

    if (!path || !buf || n == 0)
        return path;
    wn = MultiByteToWideChar(CP_ACP, 0, path, -1, wide, (int)(sizeof wide / sizeof wide[0]));
    if (wn <= 0)
        return path;
    un = WideCharToMultiByte(CP_UTF8, 0, wide, -1, buf, (int)n, 0, 0);
    if (un <= 0)
        return path;
    return buf;
}
#else
static const char *ez2_media_path(const char *path, char *buf, size_t n)
{
    (void)buf; (void)n;
    return path;
}
#endif

#endif
