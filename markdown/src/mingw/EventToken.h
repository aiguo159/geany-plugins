/*
 * EventToken.h - For WebView2.h, which includes it with the case of the
 * Windows SDK: the header of mingw-w64 is eventtoken.h, which matters when
 * cross-compiling on a case-sensitive file system.  (#include_next: on a
 * case-insensitive one, eventtoken.h is this file too.)
 */
#ifndef MARKDOWN_MINGW_EVENTTOKEN_H
#define MARKDOWN_MINGW_EVENTTOKEN_H
#include_next <eventtoken.h>
#endif
