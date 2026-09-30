AC_DEFUN([GP_CHECK_AI_SIDEKICK],
[
    GP_ARG_DISABLE([AISidekick], [auto])

    GP_CHECK_PLUGIN_DEPS([AISidekick], AI_SIDEKICK,
                         [libsoup-3.0 json-glib-1.0])

    GP_COMMIT_PLUGIN_STATUS([AISidekick])

    AC_CONFIG_FILES([
        ai-sidekick/Makefile
        ai-sidekick/src/Makefile
        ai-sidekick/data/Makefile
    ])
])
