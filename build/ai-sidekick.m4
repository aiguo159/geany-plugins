AC_DEFUN([GP_CHECK_AI_SIDEKICK],
[
    GP_ARG_DISABLE([AISidekick], [auto])

    dnl AI-Sidekick uses the Markdown parser and pre-processing of the
    dnl Markdown plugin (also when that is disabled, e.g. on Windows without
    dnl WebKitGTK; GP_CHECK_MARKDOWN must come first)
    GP_CHECK_PLUGIN_DEPS([AISidekick], AI_SIDEKICK,
                         [libsoup-3.0 json-glib-1.0 sqlite3])

    dnl The optional rich preview module needs WebKitGTK (4.1 or 4.0); its
    dnl chat view is native GTK, and without the module messages open in
    dnl the web browser
    ai_sidekick_webkit=no
    if test "$enable_aisidekick" != no; then
        ai_sidekick_webkit_package=webkit2gtk-4.1
        PKG_CHECK_EXISTS([$ai_sidekick_webkit_package],,
                         [PKG_CHECK_EXISTS([webkit2gtk-4.0],
                                           [ai_sidekick_webkit_package=webkit2gtk-4.0])])
        PKG_CHECK_MODULES([AI_SIDEKICK_WEBKIT], [$ai_sidekick_webkit_package],
                          [ai_sidekick_webkit=yes], [ai_sidekick_webkit=no])
    fi
    AM_CONDITIONAL([AI_SIDEKICK_WEBKIT], [test "$ai_sidekick_webkit" = yes])

    GP_COMMIT_PLUGIN_STATUS([AISidekick])
    GP_STATUS_FEATURE_ADD([AI-Sidekick WebKit preview], [$ai_sidekick_webkit])

    AC_CONFIG_FILES([
        ai-sidekick/Makefile
        ai-sidekick/src/Makefile
        ai-sidekick/data/Makefile
    ])
])
