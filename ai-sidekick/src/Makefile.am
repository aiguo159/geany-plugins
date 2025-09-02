include $(top_srcdir)/build/vars.build.mk
plugin = ai_sidekick

geanyplugins_LTLIBRARIES = ai_sidekick.la

ai_sidekick_la_SOURCES = ai_sidekick.c
ai_sidekick_la_CPPFLAGS = \
	$(AM_CPPFLAGS) \
	-DGEANY_VERSION=\"$(GEANY_VERSION)\" \
	-DG_LOG_DOMAIN=\"AI-Sidekick\"
ai_sidekick_la_CFLAGS = \
	$(AM_CFLAGS) \
	$(AI_SIDEKICK_CFLAGS)
ai_sidekick_la_LIBADD = \
	$(COMMONLIBS) \
	$(AI_SIDEKICK_LIBS)

include $(top_srcdir)/build/cppcheck.mk


