AC_DEFUN([GP_CHECK_AI_SIDEKICK],
[
    GP_ARG_DISABLE([AISidekick], [auto])

    dnl AI-Sidekick builds on the Markdown plugin: it compiles its Markdown
    dnl pre-processing and links its Markdown library (GP_CHECK_MARKDOWN
    dnl must come first).  Without it (e.g. no WebKitGTK on Windows), no
    dnl AI-Sidekick either.
    if test "$enable_markdown" != "yes"; then
        if test "$enable_aisidekick" = "yes"; then
            AC_MSG_ERROR([AI-Sidekick needs the Markdown plugin])
        fi
        enable_aisidekick=no
    fi

    GP_CHECK_PLUGIN_DEPS([AISidekick], AI_SIDEKICK,
                         [libsoup-3.0 json-glib-1.0])

    GP_COMMIT_PLUGIN_STATUS([AISidekick])

    AC_CONFIG_FILES([
        ai-sidekick/Makefile
        ai-sidekick/src/Makefile
        ai-sidekick/data/Makefile
    ])
])
