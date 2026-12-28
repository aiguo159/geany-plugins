include $(top_srcdir)/build/vars.auxfiles.mk

SUBDIRS = src data
plugin = ai_sidekick

EXTRA_DIST += test

# The tests are built in test-build: "make dist" would also copy a "test"
# directory of the build tree.  They load the plugin modules of this build
# (not installed ones).
if MINGW
module_ext = dll
else
module_ext = so
endif

check-local:
	$(MAKE) -C $(srcdir)/test BUILD_DIR=$(abs_builddir)/test-build \
		AI_SIDEKICK_SO=$(abs_builddir)/src/.libs/ai_sidekick.$(module_ext) \
		AI_SIDEKICK_WEBKIT_SO=$(abs_builddir)/src/.libs/ai_sidekick_webkit.$(module_ext) \
		check

clean-local:
	-$(MAKE) -C $(srcdir)/test BUILD_DIR=$(abs_builddir)/test-build clean
