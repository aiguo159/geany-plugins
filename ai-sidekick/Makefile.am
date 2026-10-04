include $(top_srcdir)/build/vars.auxfiles.mk

SUBDIRS = src data
plugin = ai_sidekick

EXTRA_DIST += test

check-local:
	$(MAKE) -C $(srcdir)/test BUILD_DIR=$(abs_builddir)/test check

clean-local:
	-$(MAKE) -C $(srcdir)/test BUILD_DIR=$(abs_builddir)/test clean
