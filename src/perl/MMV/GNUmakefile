#
# Copyright (c) 2009 Aconex.  All Rights Reserved.
# 
# This program is free software; you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the
# Free Software Foundation; either version 2 of the License, or (at your
# option) any later version.
# 
# This program is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
# or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
# for more details.
# 

TOPDIR = ../../..
include $(TOPDIR)/src/include/builddefs

PERLMOD   = MMV.pm
INTERFACE = MMV.xs typemap
TESTCODE  = test.pl server.pl
PERLDOCS  = Changes MANIFEST
LSRCFILES = Makefile.PL $(PERLDOCS) $(PERLMOD) $(INTERFACE) $(TESTCODE)

LPKGDIRT = PCP-MMV-*.tar.gz MYMETA.yml MYMETA.json
LDIRDIRT = PCP-MMV-*
LDIRT = Makefile COPYING MMV.bs MMV.c MMV.o pm_to_blib blib \
	Makefile.old $(LPKGDIRT) linker_fixup_done

default: dist

MAKEMAKER_OPTIONS = INSTALLDIRS=$(PERL_INSTALLDIRS) INSTALLVENDORMAN3DIR=$(PCP_MAN_DIR)/man3
INSTALLER_OPTIONS = DESTDIR=$$DIST_ROOT

PERLMAKE = $(MAKE)

MMV.o: Makefile MMV.xs
	$(PERLMAKE) -f Makefile

# sed post-processing is to remove this nonsense ...
# LD_RUN_PATH = /somepath/src/libpcp_pmda/src:/somepath/src/libpcp/src:/lib64
# that MakeMaker adds from the -L's in the LIBS setting and removing the
# -L's there leads to build and/or packaging breakage
#
Makefile: COPYING Makefile.PL $(TOPDIR)/src/include/builddefs
	$(call PERL_MAKE_MAKEFILE)
	sed <Makefile >Makefile.tmp -e '/^LD_RUN_PATH /s/=.*/=/'
	mv Makefile.tmp Makefile

COPYING:
	$(LN_S) $(TOPDIR)/COPYING COPYING

test dist: MMV.o linker_fixup_done
	rm -f $(LPKGDIRT)
	$(PERLMAKE) -f Makefile $@

include $(BUILDRULES)

install: default
ifneq "$(PACKAGE_DISTRIBUTION)" "debian"
ifeq "$(PACKAGE_DISTRIBUTION)" "openbsd"
	$(call PERL_GET_FILELIST,pure_perl_install,$(TOPDIR)/perl-pcp-mmv.list,MMV)
else
	$(call PERL_GET_FILELIST,install,$(TOPDIR)/perl-pcp-mmv.list,MMV)
endif
endif

install_perl:
	$(PERLMAKE) -f Makefile pure_install $(INSTALLER_OPTIONS)

default_pcp: default

install_pcp: install

ifeq "$(PACKAGE_DISTRIBUTION)" "macos"
BUNDLE=blib/arch/auto/PCP/MMV/MMV.bundle
# $(BUNDLE) is made by the MMV.o rule; say so, for make -j, and
# relink (or fail) if it is missing while MMV.o is current
$(BUNDLE): MMV.o
	@test -f $@ || $(PERLMAKE) -f Makefile
	@test -f $@ || { echo "$@ not built" >&2; exit 1; }

# this is the equivalent for $(LINKER_MAKERULE)
#
linker_fixup_done: $(BUNDLE)
	for lib in `otool -L $(BUNDLE) | ${AWK} '/libpcp/ {print $$1}'`; do \
	    install_name_tool -change $$lib $(PCP_LIB_DIR)/$$lib $(BUNDLE); \
	done
	touch linker_fixup_done
else
.PHONY: linker_fixup_done
linker_fixup_done:
endif
