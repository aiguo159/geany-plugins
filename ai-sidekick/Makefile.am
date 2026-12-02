include $(top_srcdir)/build/vars.auxfiles.mk

SUBDIRS = src data
plugin = ai_sidekick

EXTRA_DIST += test

# The tests are built in test-build: "make dist" would also copy a "test"
# directory of the build tree.  They load the plugin modules of this build
# (not installed ones).
check-local:
	$(MAKE) -C $(srcdir)/test BUILD_DIR=$(abs_builddir)/test-build \
		AI_SIDEKICK_SO=$(abs_builddir)/src/.libs/ai_sidekick.so \
		AI_SIDEKICK_WEBKIT_SO=$(abs_builddir)/src/.libs/ai_sidekick_webkit.so \
		check

clean-local:
	-$(MAKE) -C $(srcdir)/test BUILD_DIR=$(abs_builddir)/test-build clean
