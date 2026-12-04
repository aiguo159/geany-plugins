AC_DEFUN([GP_CHECK_MARKDOWN],
[
    GP_ARG_DISABLE([markdown], [auto])

    dnl The Markdown parser (also of AI-Sidekick): the bundled cmark-gfm, or
    dnl the bundled peg-markdown, kept for reference only (not built by
    dnl default, not maintained nor tested; no Windows: its parser generator
    dnl cannot run when cross-compiling)
    AC_ARG_ENABLE([peg-markdown],
                  [AS_HELP_STRING([--enable-peg-markdown],
                                  [Use the bundled peg-markdown instead of cmark-gfm as Markdown parser (not on Windows; kept for reference only, not maintained nor tested) [[default=no]]])],
                  [enable_peg_markdown=$enableval],
                  [enable_peg_markdown=no])
    if test "x$enable_peg_markdown" = xyes; then
        case "${host}" in
            *mingw*) AC_MSG_ERROR([peg-markdown is not supported on Windows, use cmark-gfm]) ;;
        esac
        markdown_parser=peg-markdown
    else
        markdown_parser=cmark-gfm
    fi
    AM_CONDITIONAL([MARKDOWN_PEG_MARKDOWN], [test "x$enable_peg_markdown" = xyes])
    GP_STATUS_FEATURE_ADD([Markdown parser], [$markdown_parser])

    GTK_VERSION=3.0
    WEBKIT_VERSION=2.30

    dnl The web engine of the preview (see markdown/src/md_webview.h):
    dnl WebKitGTK, or on Windows Microsoft Edge WebView2 (WebView2.h of the
    dnl WebView2 SDK, see build/ci_mingw64_geany_plugins.sh; its
    dnl WebView2Loader.dll is loaded at run time)
    case "${host}" in
        *mingw*) markdown_engine=webview2 ;;
        *) markdown_engine=webkit ;;
    esac

    if test "$markdown_engine" = webview2; then
        GP_CHECK_PLUGIN_DEPS([markdown], [MARKDOWN],
                             [$GP_GTK_PACKAGE >= ${GTK_VERSION}
                              gthread-2.0])
        if test "$enable_markdown" != no; then
            markdown_save_CPPFLAGS=$CPPFLAGS
            dnl (markdown/src/mingw: EventToken.h for WebView2.h)
            CPPFLAGS="$CPPFLAGS $MARKDOWN_CFLAGS -I${srcdir}/markdown/src/mingw"
            AC_CHECK_HEADER([WebView2.h], [],
                            [AS_IF([test "x$enable_markdown" = xyes],
                                   [AC_MSG_ERROR([WebView2.h not found (WebView2 SDK, NuGet package Microsoft.Web.WebView2)])],
                                   [enable_markdown=no])],
                            [#include <windows.h>])
            CPPFLAGS=$markdown_save_CPPFLAGS
        fi
    else
        dnl Support both webkit2gtk 4.0 and 4.1, as the only difference is
        dnl the libsoup version in the API, which we don't use.
        dnl Prefer the 4.1 version, but use the 4.0 version as fallback if
        dnl available -- yet still ask for the 4.1 if neither are available
        webkit_package=webkit2gtk-4.1
        PKG_CHECK_EXISTS([${webkit_package} >= ${WEBKIT_VERSION}],,
                         [PKG_CHECK_EXISTS([webkit2gtk-4.0 >= ${WEBKIT_VERSION}],
                                           [webkit_package=webkit2gtk-4.0])])

        GP_CHECK_PLUGIN_DEPS([markdown], [MARKDOWN],
                             [$GP_GTK_PACKAGE >= ${GTK_VERSION}
                              $webkit_package >= ${WEBKIT_VERSION}
                              gthread-2.0])
    fi
    AM_CONDITIONAL([MARKDOWN_WEBVIEW2], [test "$markdown_engine" = webview2])

    GP_COMMIT_PLUGIN_STATUS([Markdown])
    GP_STATUS_FEATURE_ADD([Markdown preview engine], [$markdown_engine])

    AC_CONFIG_FILES([
        markdown/Makefile
        markdown/src/Makefile
        markdown/docs/Makefile
        markdown/cmark-gfm/Makefile
        markdown/peg-markdown/Makefile
        markdown/peg-markdown/peg-0.1.9/Makefile
    ])
])
