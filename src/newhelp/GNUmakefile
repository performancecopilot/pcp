#
# Copyright (c) 2015 Red Hat.
# Copyright (c) 2000,2004 Silicon Graphics, Inc.  All Rights Reserved.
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

TOPDIR = ../..
include	$(TOPDIR)/src/include/builddefs
include	$(TOPDIR)/src/libpcp/src/GNUlibrarydefs

TARGETS = newhelp$(EXECSUFFIX) chkhelp$(EXECSUFFIX)
ifeq "$(HAVE_SQLITE3)" "true"
SEARCH_SQLITE = search_sqlite.c
LCFLAGS += $(SQLITE3CFLAGS)
else
SEARCH_SQLITE = search_sqlite_stub.c
endif
CFILES = newhelp.c chkhelp.c $(SEARCH_SQLITE)
LLDFLAGS = $(WARN_OFF)
LLDLIBS = $(PCP_PMDALIB)

ifneq "$(CROSS_COMPILING)" "yes"
STATICTARGETS = newhelp.static$(EXECSUFFIX)
STATIC_LIBPCP = $(TOPDIR)/src/libpcp_static/src/libpcp_static.a
STATIC_LDLIBS = $(PCPLIB_EXTRAS) $(LIBPCP_LDLIBS) $(LIB_FOR_BACKTRACE)
endif

LDIRT = $(TARGETS) $(STATICTARGETS)

.NOTPARALLEL:

default:	$(TARGETS) $(STATICTARGETS)

install:	default
	$(INSTALL) -m 755 $(TARGETS) $(PCP_BINADM_DIR)

include $(BUILDRULES)

newhelp.o:	search_sqlite.h

newhelp$(EXECSUFFIX):	newhelp.o $(SEARCH_SQLITE) search_sqlite.h
	$(CCF) -o $@ $(LDFLAGS) newhelp.o $(SEARCH_SQLITE) $(LDLIBS) $(LIB_FOR_SQLITE3)
	$(LINKER_MAKERULE)

newhelp.static$(EXECSUFFIX):	newhelp.c $(SEARCH_SQLITE) search_sqlite.h $(STATIC_LIBPCP)
	$(STATIC_CCF) -DPCP_STATIC -o $@ $(STATIC_LDFLAGS) newhelp.c $(SEARCH_SQLITE) $(STATIC_LIBPCP) $(STATIC_LDLIBS) $(LIB_FOR_SQLITE3)

chkhelp$(EXECSUFFIX):	chkhelp.o
	$(CCF) -o $@ $(LDFLAGS) chkhelp.o $(LDLIBS)
	$(LINKER_MAKERULE)

default_pcp:	default

install_pcp:	install

chkhelp.o newhelp.o:	$(TOPDIR)/src/include/pcp/libpcp.h
