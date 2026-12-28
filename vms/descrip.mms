# FreeTDS - Library of routines accessing Sybase and Microsoft databases
# Copyright (C) 2003  Craig A. Berry   craigberry@mac.com      23-JAN-2003
# 
# This library is free software; you can redistribute it and/or
# modify it under the terms of the GNU Library General Public
# License as published by the Free Software Foundation; either
# version 2 of the License, or (at your option) any later version.
# 
# This library is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
# Library General Public License for more details.
# 
# You should have received a copy of the GNU Library General Public
# License along with this library; if not, write to the
# Free Software Foundation, Inc., 59 Temple Place - Suite 330,
# Boston, MA 02111-1307, USA.
# 

# OpenVMS description file for FreeTDS

# To build with ODBC support, add ODBC = 1 to user.mms
#
# This presupposes the existence of unixODBC v2.3.8b include files
# in the location pointed to by ODBC_INCDIR; and logical names
# LIBODBC and LIBODBCINST pointing to shareable images.
#
# Other options that can be added to user.mms:
#   To enable MARS, add ODBC_MARS = 1
#   To build ODBC UTF-16 API (as well as UTF-8 API), add ODBC_WIDE = 1
#   To test the UTF-16 API (instead of UTF-8), add ODBC_WIDETEST = 1
#   To build in debug, add __DEBUG__ = 1
#   To build with MSDBLIB-compatible dblib structures, add MSDBLIB = 1
#   To static link against OpenSSL , add OPENSSL_STATIC = 1
#
# Other notes:
#  - CC/INCLUDE paths need to be Unix-style path, otherwise a #include
#    directive inside a header will fail if that directive uses Unix-style

OBJ = .OBJ
E = .EXE
OLB = .OLB

.SUFFIXES :
.SUFFIXES : $(E) $(OLB) $(OBJ) .C .H

TTDIR = [.src.tds.unittests]
CTDIR = [.src.ctlib.unittests]
DTDIR = [.src.dblib.unittests]
OTDIR = [.src.odbc.unittests]
UTDIR = [.src.utils.unittests]
ATDIR = [.src.apps.unittests]

all : prelim _all
	@ continue

prelim :
	@ type user.mms

.IFDEF ODBC
ODBC_INC=,"./src/odbc",ODBC_INCDIR
TDSODBCSHR=[]libtdsodbc$(E)
TDSODBCCHECK=TDSODBCCHECK
ODBCTESTS=ODBCTESTS
.ENDIF

.IFDEF SYBASE_COMPAT
DBOPENOBJ = , [.src.dblib]dbopen$(OBJ)
.ENDIF

.IFDEF MSDBLIB
DBLIB_DEFINE = define MSDBLIB 1
.ELSE
DBLIB_DEFINE = define SYBDBLIB 1
.ENDIF

CC = CC/DECC

.IF $(ENABLE_THREAD_SAFE) .EQ 1
PTHREAD_CDEFINE = _THREAD_SAFE=1
PTHREAD_LINK_FLAGS = /THREADS=UPCALLS
.ENDIF

.IF $(D_OPENSSL) .EQ 1
OPENSSL_TEST = ,[]openssl.opt/OPT
.IF $(OPENSSL_STATIC) .EQ 1
OPENSSL_OPTIONS = ,[]openssl_static.opt/OPT
.ELSE
OPENSSL_OPTIONS = ,[]openssl.opt/OPT
.ENDIF
.ENDIF

.IF $(D_STDINT) .EQ 1
STDINT_H = [.vms]discard.tmp
.ELSE
STDINT_H = [.include]stdint.h
.ENDIF

.IFDEF ODBC
.IFDEF ODBC_WIDE
ODBC_WIDE_CDEFINE = ,ENABLE_ODBC_WIDE
ODBC_AXP = [.vms]odbc_server_axp_wide.opt/options
.ELSE
ODBC_AXP = [.vms]odbc_server_axp.opt/options
.ENDIF
.IFDEF ODBC_MARS
ODBC_MARS_CDEFINE = ,ENABLE_ODBC_MARS
.ENDIF
ODBC_CDEFINE = UNIXODBC$(ODBC_WIDE_CDEFINE)$(ODBC_MARS_CDEFINE)
CODBCFLAGS = /NAMES=(AS_IS,SHORTENED)
.ELSE
CODBCFLAGS = /NAMES=SHORTENED
.ENDIF

.IFDEF ODBC_WIDETEST
ODBC_WIDETEST_CDEFINE = UNICODE=1,_UNICODE=1,
.ENDIF

.IFDEF ODBC_CDEFINE
.IFDEF PTHREAD_CDEFINE
CDEFINE=$(PTHREAD_CDEFINE),$(ODBC_CDEFINE)
.ELSE
CDEFINE=$(ODBC_CDEFINE)
.ENDIF
.ELSE
CDEFINE=$(PTHREAD_CDEFINE)
.ENDIF

.IFDEF CDEFINE
CDEFINE_QUAL_BASE = /DEFINE=($(CDEFINE))
CDEFINE_QUAL_WIDETEST = /DEFINE=($(ODBC_WIDETEST_CDEFINE)$(CDEFINE))
.ENDIF
CDEFINE_QUAL = $(CDEFINE_QUAL_BASE)

CPREFIX = ALL
CINCLUDE = "./include"$(ODBC_INC)

.IFDEF __DEBUG__
CDBGFLAGS = /DEBUG/NOOPTIMIZE/LIST=$(MMS$TARGET_NAME)/SHOW=(EXPANSION,INCLUDE)
LDBGFLAGS = /DEBUG/MAP
.ELSE
CDBGFLAGS =
LDBGFLAGS = /NOTRACE
.ENDIF

CFLAGS = /PREFIX=($(CPREFIX))/MAIN=POSIX_EXIT/FLOAT=IEEE/IEEE=DENORM/OBJECT=$(MMS$TARGET_NAME)$(OBJ) $(CODBCFLAGS) $(CDBGFLAGS)
LINKFLAGS = $(LDBGFLAGS)$(PTHREAD_LINK_FLAGS)

CC_COMMAND = $(CC) $(CDEFINE_QUAL)$(CFLAGS)/INCLUDE=(${LOCALINCLUDE}$(CINCLUDE)) $(MMS$SOURCE)

.c$(OBJ) :
	$(CC_COMMAND)

$(OBJ)$(OLB) :
	@ IF F$SEARCH("$(MMS$TARGET)") .EQS. "" -
		THEN LIBRARY/CREATE/LOG $(MMS$TARGET)
	@ LIBRARY /REPLACE /LOG $(MMS$TARGET) $(MMS$SOURCE)

# This rule must exist in order for MMK dir-specific rule to override it,
$(OBJ)$(EXE) :
	dummy

# Objects that are only included if configure.com detected they were needed
# (Several of these are always present on OpenVMS versions still in support)
.IF $(D_ASPRINTF) .NE 1
ASPRINTFOBJ = [.src.replacements]asprintf$(OBJ)
.ENDIF
.IF $(D_VASPRINTF) .NE 1
VASPRINTFOBJ = [.src.replacements]vasprintf$(OBJ)
.ENDIF
.IF $(D_STRTOK_R) .NE 1
STRTOK_ROBJ = [.src.replacements]strtok_r$(OBJ)
.ENDIF
.IF $(D_ICONV) .NE 1
LIBICONVOBJ = [.src.replacements]libiconv$(OBJ)
$(LIBICONVOBJ) : [.src.replacements]libiconv.c
.ENDIF
.IF $(D_SNPRINTF) .NE 1
SNPRINTFOBJ = [.src.replacements]snprintf$(OBJ)
.ENDIF
.IF $(D_SOCKETPAIR) .NE 1
SOCKETPAIROBJ = [.src.replacements]socketpair$(OBJ)
.ENDIF

maintainer-clean-extra : maintainer-clean
	#! Files needed to manually import, since we don't have VMS gperf
	@[.vms]clean_delete [.include.freetds]encodings.h;*
	@[.vms]clean_delete [.include.freetds]charset_lookup.h;*

maintainer-clean : distclean
	#! Files created by configure_trunk.com
	@[.vms]clean_delete [.include.freetds]version.h;*
	@[.vms]clean_delete [.src.tds]tds_willconvert.h;*
	@[.vms]clean_delete [.src.tds]num_limits.h;*
	@[.vms]clean_delete [.src.tds]ucs2_upper.h;*
	@[.vms]clean_delete [.src.tds]tds_types.h;*
	@[.vms]clean_delete [.src.replacements]iconv_charsets.h;*
	@[.vms]clean_delete [.src.odbc]odbc_export.h;*
	@[.vms]clean_delete [.src.odbc]error_export.h;*
	@[.vms]clean_delete [.src.odbc]catalog_export.h;*

distclean : clean
	#! Files created by configure.com (including descrip.mms)
	@[.vms]clean_delete [.src.odbc]config.h;*
	@[.vms]clean_delete []config.mms;*
	@[.vms]clean_delete []user.mms;*
	@[.vms]clean_delete []descrip.mms;*
	@[.vms]clean_delete []openssl.opt;*

clean :
	#! Files created by descrip.mms
	@[.vms]clean_delete [.include.freetds]sysconfdir.h;*
	@[.vms]clean_delete $(STDINT_H);*
	@[.vms]clean_delete [.include]tds_sysdep_public.h_in;*
	@[.vms]clean_delete [.include]tds_sysdep_public.h;*
	@[.vms]clean_delete [.include]tds_sysdep_types.h_in;*
	@[.vms]clean_delete [.include]tds_sysdep_types.h;*
	@[.vms]clean_delete [.include.readline]readline.h;*
	@[.vms]clean_delete [.include.readline]history.h;*
	@[.vms]clean_delete [.src.utils]util_net.c;*
	@[.vms]clean_delete [.src.replacements]libiconv.c;*
	@[.vms]clean_delete []stage.com;*
	#! Build output and artifacts; test artifacts
	@[.vms]clean_delete [...]*$(OBJ);*
	@[.vms]clean_delete [...]*.LIS;*
	@[.vms]clean_delete [...]*$(OLB);*
	if f$search("[...]*$(E)") .nes. "" then delete/noconfirm [...]*$(E);*/exclude=[.misc...]$(E)
	@[.vms]clean_delete [...unittests]*.ini;*
	@[.vms]clean_delete [...unittests]*.out;*
	@[.vms]clean_delete [...unittests]*.log;*
	if f$search("[...]*.MAP") .nes. "" then delete/noconfirm [...]*.MAP;*/exclude=[.doc...]*.MAP

TDSOBJS = [.src.tds]bulk$(OBJ), [.src.tds]challenge$(OBJ), [.src.tds]config$(OBJ), \
	[.src.tds]convert$(OBJ), [.src.tds]data$(OBJ), [.src.tds]getmac$(OBJ), \
	[.src.tds]gssapi$(OBJ), [.src.tds]iconv$(OBJ), [.src.tds]locale$(OBJ), \
	[.src.tds]login$(OBJ), [.src.tds]mem$(OBJ), [.src.tds]numeric$(OBJ), \
	[.src.tds]query$(OBJ), [.src.tds]read$(OBJ), [.src.utils]tdsstring$(OBJ), \
	[.src.tds]token$(OBJ), [.src.tds]util$(OBJ), \
	[.src.tds]vstrbuild$(OBJ), [.src.tds]write$(OBJ), \
	[.src.tds]net$(OBJ), [.src.tds]tls$(OBJ), [.src.tds]log$(OBJ), [.src.tds]packet$(OBJ), \
	[.src.tds]stream$(OBJ), [.src.tds]random$(OBJ), [.src.tds]sec_negotiate$(OBJ), \
	[.src.replacements]strlcpy$(OBJ), \
	[.src.replacements]strlcat$(OBJ), \
	[.src.replacements]strsep$(OBJ), \
	[.src.utils]des$(OBJ), [.src.utils]md4$(OBJ), [.src.utils]md5$(OBJ), \
	[.src.utils]sleep$(OBJ), \
	[.src.utils]hmac_md5$(OBJ), \
	[.src.utils]getpassarg$(OBJ), \
	[.src.utils]threadsafe$(OBJ), \
	[.src.utils]net$(OBJ), \
	[.src.utils]bjoern-utf8$(OBJ), \
	[.src.utils]smp$(OBJ), \
	[.src.utils]path$(OBJ), \
	[.src.utils]strndup$(OBJ), \
	[.src.utils]tds_cond$(OBJ), \
	[.src.utils]util_net$(OBJ), \
	[.src.utils]ascii$(OBJ), \
	[.src.utils]xstrdup$(OBJ), \
	$(ASPRINTFOBJ) $(VASPRINTFOBJ) $(SNPRINTFOBJ) $(STRTOK_ROBJ) $(LIBICONVOBJ) $(SOCKETPAIROBJ) \
	[.vms]getpass$(OBJ)

CTLIBOBJS = [.src.ctlib]blk$(OBJ), [.src.ctlib]cs$(OBJ), [.src.ctlib]ct$(OBJ), \
	[.src.ctlib]ctutil$(OBJ)

DBLIBOBJS = [.src.dblib]bcp$(OBJ), [.src.dblib]dblib$(OBJ), [.src.dblib]dbpivot$(OBJ) \
	[.src.dblib]dbutil$(OBJ), [.src.dblib]rpc$(OBJ), [.src.dblib]xact$(OBJ) $(DBOPENOBJ)

TDSSRVOBJS = [.src.server]query$(OBJ), [.src.server]server$(OBJ), [.src.server]login$(OBJ)

TDSPOOLOBJS = [.src.pool]config$(OBJ), [.src.pool]main$(OBJ), [.src.pool]member$(OBJ), \
	[.src.pool]user$(OBJ), [.src.pool]util$(OBJ)

TDSODBCOBJS = \
    [.src.odbc]bcp$(OBJ), \
    [.src.odbc]catalog$(OBJ), \
    [.src.odbc]connectparams$(OBJ), \
    [.src.odbc]convert_tds2sql$(OBJ), \
    [.src.odbc]descriptor$(OBJ), \
    [.src.odbc]error$(OBJ), \
    [.src.odbc]info$(OBJ), \
    [.src.odbc]native$(OBJ), \
    [.src.odbc]odbc$(OBJ), \
    [.src.odbc]odbc_checks$(OBJ), \
    [.src.odbc]odbc_data$(OBJ), \
    [.src.odbc]odbc_util$(OBJ), \
    [.src.odbc]prepare_query$(OBJ), \
    [.src.odbc]sql2tds$(OBJ), \
    [.src.odbc]sqlwchar$(OBJ), \
    [.src.odbc]unixodbc$(OBJ)

# This is the top-level target

_all : libs apps buildchecks stage.com
	@ write sys$output " "
	@ QUALIFIERS := $(MMSQUALIFIERS)
	@ QUALIFIERS = QUALIFIERS - """" - """"
	@ write sys$output " "
	@ write sys$output " Everything is up to date. '$(MMS)''QUALIFIERS' check' to run test suite."

# Configuration dependencies

CONFIGS = [.include]config.h [.include.freetds]sysconfdir.h [.include]tds_sysdep_public.h \
	[.include.readline]readline.h [.include.readline]history.h [.include.freetds]sysdep_types.h

$(TDSOBJS) : $(CONFIGS)

$(CTLIBOBJS) : $(CONFIGS)

$(DBLIBOBJS) : $(CONFIGS)

$(TDSSRVOBJS) : $(CONFIGS)

$(TDSPOOLOBJS) : $(CONFIGS)

$(TDSODBCOBJS) : $(CONFIGS)

[.include]config.h : [.vms]config_h.vms 
	@ write sys$output "Run @[.vms]configure to generate config.h"
	@ exit

[.include.freetds]sysconfdir.h :
	@ open/write sysconfh [.include.freetds]sysconfdir.h
	@ write sysconfh "#define FREETDS_SYSCONFDIR ""/FREETDS_ROOT"""
	@ close sysconfh

$(STDINT_H) :
	@ IF F$SEARCH("$(MMS$TARGET)") .EQS. "" THEN COPY [.vms]stdint.h $(MMS$TARGET)

[.include]tds_sysdep_public.h_in :
	@ IF F$SEARCH("$(MMS$TARGET)") .EQS. "" THEN COPY [.include]tds_sysdep_public^.h.in $(MMS$TARGET)

[.include]tds_sysdep_public.h : [.include]tds_sysdep_public.h_in $(STDINT_H)
	@ open/write vmsconfigtmp vmsconfigtmp.com
	@ write vmsconfigtmp "$ define/user_mode/nolog SYS$OUTPUT _NLA0:"
	@ write vmsconfigtmp "$ edit/tpu/nodisplay/noinitialization -"
	@ write vmsconfigtmp "/section=sys$library:eve$section.tpu$section -"
	@ write vmsconfigtmp "/command=sys$input/output=$(MMS$TARGET) $(MMS$SOURCE)"
	@ write vmsconfigtmp "input_file := GET_INFO (COMMAND_LINE, ""file_name"");"
	@ write vmsconfigtmp "main_buffer:= CREATE_BUFFER (""main"", input_file);"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_int16_type@"",""short"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_int32_type@"",""int"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_int64_type@"",""__int64"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_real32_type@"",""float"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_real64_type@"",""double"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_intptr_type@"",""int"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@dblib_define@"",""#$(DBLIB_DEFINE)"");"
	@ write vmsconfigtmp "out_file := GET_INFO (COMMAND_LINE, ""output_file"");"
	@ write vmsconfigtmp "WRITE_FILE (main_buffer, out_file);"
	@ write vmsconfigtmp "quit;"
	@ write vmsconfigtmp "$ exit"
	@ close vmsconfigtmp
	@ @vmsconfigtmp.com
	@ delete/noconfirm/nolog vmsconfigtmp.com;

[.include.freetds]sysdep_types.h_in :
	@ IF F$SEARCH("$(MMS$TARGET)") .EQS. "" THEN COPY [.include.freetds]sysdep_types^.h.in $(MMS$TARGET)

[.include.freetds]sysdep_types.h : [.include.freetds]sysdep_types.h_in $(STDINT_H)
	@ open/write vmsconfigtmp vmsconfigtmp.com
	@ write vmsconfigtmp "$ define/user_mode/nolog SYS$OUTPUT _NLA0:"
	@ write vmsconfigtmp "$ edit/tpu/nodisplay/noinitialization -"
	@ write vmsconfigtmp "/section=sys$library:eve$section.tpu$section -"
	@ write vmsconfigtmp "/command=sys$input/output=$(MMS$TARGET) $(MMS$SOURCE)"
	@ write vmsconfigtmp "input_file := GET_INFO (COMMAND_LINE, ""file_name"");"
	@ write vmsconfigtmp "main_buffer:= CREATE_BUFFER (""main"", input_file);"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_int16_type@"",""short"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_int32_type@"",""int"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_int64_type@"",""__int64"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_real32_type@"",""float"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_real64_type@"",""double"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@tds_sysdep_intptr_type@"",""int"");"
	@ write vmsconfigtmp "POSITION (BEGINNING_OF (main_buffer));"
	@ write vmsconfigtmp "eve_global_replace(""@dblib_define@"",""#$(DBLIB_DEFINE)"");"
	@ write vmsconfigtmp "out_file := GET_INFO (COMMAND_LINE, ""output_file"");"
	@ write vmsconfigtmp "WRITE_FILE (main_buffer, out_file);"
	@ write vmsconfigtmp "quit;"
	@ write vmsconfigtmp "$ exit"
	@ close vmsconfigtmp
	@ @vmsconfigtmp.com
	@ delete/noconfirm/nolog vmsconfigtmp.com;

[.include.readline]readline.h :
	@ open/write readlineh $(MMS$TARGET)
	@ write readlineh "char *readline(char *prompt);"
	@ write readlineh "int rl_inhibit_completion;"
	@ write readlineh "/* The following are needed for fisql. */"
	@ write readlineh "FILE **rl_outstream_get_addr(void);"
	@ write readlineh "#define rl_outstream (*rl_outstream_get_addr())"
	@ write readlineh "FILE **rl_instream_get_addr(void);"
	@ write readlineh "#define rl_instream (*rl_instream_get_addr())"
	@ write readlineh "static const char *rl_readline_name = NULL;"
	@ write readlineh "#define rl_bind_key(c,f)      do {} while(0)"
	@ write readlineh "#define rl_reset_line_state() do {} while(0)"
	@ write readlineh "#define rl_on_new_line()      do {} while(0)"
	@ close readlineh 

[.include.readline]history.h :
	@ open/write historyh $(MMS$TARGET)
	@ write historyh "void add_history(const char *s);"
	@ close historyh

# Work around MMS bug that confuses these with files in different
# directories having the same names.

[.src.tds]util$(OBJ) : [.src.tds]util.c

[.src.tds]log$(OBJ) : [.src.tds]log.c

[.src.tds]config$(OBJ) : [.src.tds]config.c

[.src.tds]convert$(OBJ) : [.src.tds]convert.c

[.src.tds]data$(OBJ) : [.src.tds]data.c

[.src.dblib]bcp$(OBJ) : [.src.dblib]bcp.c

[.src.dblib]rpc$(OBJ) : [.src.dblib]rpc.c

[.src.odbc]error$(OBJ) : [.src.odbc]error.c

[.src.tds]login$(OBJ) : [.src.tds]login.c

[.src.server]login$(OBJ) : [.src.server]login.c

[.src.tds]query$(OBJ) : [.src.tds]query.c

[.src.server]query$(OBJ) : [.src.server]query.c

# Hack to avoid having two modules named net in the same library
[.src.utils]util_net.c : [.src.utils]net.c
	COPY $(MMS$SOURCE) $(MMS$TARGET)

[.src.replacements]libiconv.c : [.src.replacements]iconv.c
	copy [.src.replacements]iconv.c [.src.replacements]libiconv.c

# Build the libraries

[]libtds$(OLB) : libtds$(OLB)( $(TDSOBJS) )
	LIBRARY /COMPRESS $(MMS$TARGET) /OUTPUT=$(MMS$TARGET)

[]libct$(OLB) : libct$(OLB)( $(CTLIBOBJS) )
	LIBRARY /COMPRESS $(MMS$TARGET) /OUTPUT=$(MMS$TARGET)

[]libsybdb$(OLB) : libsybdb$(OLB)( $(DBLIBOBJS) )
	LIBRARY /COMPRESS $(MMS$TARGET) /OUTPUT=$(MMS$TARGET)

[]libtdssrv$(OLB) : libtdssrv$(OLB)( $(TDSSRVOBJS) )
	LIBRARY /COMPRESS $(MMS$TARGET) /OUTPUT=$(MMS$TARGET)

[]libtdsodbc$(OLB) : libtdsodbc$(OLB)( $(TDSODBCOBJS), $(TDSOBJS) )
	LIBRARY /COMPRESS $(MMS$TARGET) /OUTPUT=$(MMS$TARGET)

$(TDSODBCSHR) : []libtdsodbc$(OLB)
	link$(LINKFLAGS) $(MMS$SOURCE)/include="odbc"/library -
	,[.vms]odbc_driver_axp.opt/options -
	$(OPENSSL_OPTIONS) -
	/share=$(MMS$TARGET)

.IFDEF ODBC
ODBCLIBS = []libtdsodbc$(OLB) $(TDSODBCSHR)
.ENDIF
LIBS = []libtds$(OLB) []libct$(OLB) []libsybdb$(OLB) []libtdssrv$(OLB) $(ODBCLIBS)

libs : $(LIBS)
	@ continue

#
# Build the utility programs and the pool server
#
apps : freebcp$(E) tsql$(E) bsqldb$(E) datacopy$(E) defncopy$(E) tdspool$(E) fisql$(E)
	@ continue

# Generate a script to stage the apps
# (VMS does not allow pushing symbols to parent; caller must run script after)
stage.com :
	@ open/write staging stage.com
	@ write staging "$ freebcp  :== $''f$environment("DEFAULT")'freebcp.exe"
	@ write staging "$ tsql     :== $''f$environment("DEFAULT")'tsql.exe"
	@ write staging "$ bsqldb   :== $''f$environment("DEFAULT")'bsqldb.exe"
	@ write staging "$ datacopy :== $''f$environment("DEFAULT")'datacopy.exe"
	@ write staging "$ defncopy :== $''f$environment("DEFAULT")'defncopy.exe"
	@ write staging "$ tdspool  :== $''f$environment("DEFAULT")'tdspool.exe"
	@ write staging "$ fisql    :== $''f$environment("DEFAULT")'fisql.exe"
	@ close staging
	@ write sys$output "Now run @stage.com to define foreign commands."


FREEBCP_OBJS = [.src.apps]freebcp$(OBJ), [.vms]vmsarg_mapping_bcp$(OBJ), [.vms]vmsarg_command_bcp$(OBJ), [.vms]vmsarg_parse$(OBJ)
$(FREEBCP_OBJS) : $(CONFIGS)

freebcp$(E) : []libsybdb$(OLB) []libtds$(OLB) $(FREEBCP_OBJS)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(FREEBCP_OBJS),[]libsybdb$(OLB)/library, []libtds$(OLB)/library $(OPENSSL_OPTIONS)

[.src.apps]freebcp$(OBJ) : [.src.apps]freebcp.c

[.vms]vmsarg_command_bcp$(OBJ) : [.vms]vmsarg_command_bcp.cld
       SET COMMAND/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)


tsql$(E) : [.src.apps]tsql$(OBJ) []libsybdb$(OLB) []libtds$(OLB)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE),[]libsybdb$(OLB)/library, []libtds$(OLB)/library $(OPENSSL_OPTIONS)

[.src.apps]tsql$(OBJ) : [.src.apps]tsql.c $(CONFIGS)

bsqldb$(E) : [.src.apps]bsqldb$(OBJ) []libsybdb$(OLB) []libtds$(OLB)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE),[]libsybdb$(OLB)/library, []libtds$(OLB)/library $(OPENSSL_OPTIONS)

[.src.apps]bsqldb$(OBJ) : [.src.apps]bsqldb.c $(CONFIGS)

datacopy$(E) : [.src.apps]datacopy$(OBJ) []libsybdb$(OLB) []libtds$(OLB)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE),[]libsybdb$(OLB)/library, []libtds$(OLB)/library $(OPENSSL_OPTIONS)

[.src.apps]datacopy$(OBJ) : [.src.apps]datacopy.c $(CONFIGS)


DEFNCOPY_OBJS = [.src.apps]defncopy$(OBJ), [.vms]vmsarg_mapping_defncopy$(OBJ), \
				 [.vms]vmsarg_command_defncopy$(OBJ), [.vms]vmsarg_parse$(OBJ)
$(DEFNCOPY_OBJS) : $(CONFIGS)

defncopy$(E) : []libsybdb$(OLB) []libtds$(OLB) $(DEFNCOPY_OBJS)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(DEFNCOPY_OBJS),[]libsybdb$(OLB)/library, []libtds$(OLB)/library $(OPENSSL_OPTIONS)
 
[.src.apps]defncopy$(OBJ) : [.src.apps]defncopy.c []libsybdb$(OLB) []libtds$(OLB)

[.vms]vmsarg_command_defncopy$(OBJ) : [.vms]vmsarg_command_defncopy.cld
       SET COMMAND/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)


tdspool$(E) : []libtdssrv$(OLB) []libtds$(OLB) $(TDSPOOLOBJS)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(TDSPOOLOBJS), []libtdssrv$(OLB)/library, []libtds$(OLB)/library $(OPENSSL_OPTIONS)


FISQL_OBJS = [.src.apps.fisql]fisql$(OBJ), [.src.apps.fisql]interrupt$(OBJ), \
			 [.src.apps.fisql]handlers$(OBJ), [.vms]edit$(OBJ), \
			 [.vms]vmsarg_mapping_isql$(OBJ), [.vms]vmsarg_command_isql$(OBJ), [.vms]vmsarg_parse$(OBJ)
$(FISQL_OBJS) : $(CONFIGS)

fisql$(E) : []libsybdb$(OLB), []libtds$(OLB), $(FISQL_OBJS)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(FISQL_OBJS),[]libsybdb$(OLB)/library, []libtds$(OLB)/library $(OPENSSL_OPTIONS)
 
[.src.apps.fisql]fisql$(OBJ) : [.src.apps.fisql]fisql.c []libsybdb$(OLB) []libtds$(OLB)

[.src.apps.fisql]interrupt$(OBJ) : [.src.apps.fisql]interrupt.c

[.src.apps.fisql]handlers$(OBJ) : [.src.apps.fisql]handlers.c

[.vms]vmsarg_command_isql$(OBJ) : [.vms]vmsarg_command_isql.cld
       SET COMMAND/OBJECT=$(MMS$TARGET) $(MMS$SOURCE)

# Run the test suite

check : buildchecks libtdscheck ctlibcheck dblibcheck appscheck $(tdsodbccheck)
	@ write sys$output ""
	@ write sys$output "Test run complete."

PWD : PWD.in
	copy $(MMS$SOURCE) $(MMS$TARGET).

FREETDSCONF :
	@ if f$trnlnm("FREETDSCONF") .EQS. "" THEN WRITE SYS$OUTPUT "Point logical FREETDSCONF to freetds.conf for testing."
	@ if f$trnlnm("FREETDSCONF") .EQS. "" THEN RETURN 44

libtdscheck : PWD FREETDSCONF
	@ write sys$output "Starting $(MMS$TARGET)..."
	@ @[.vms]run_tests_in.com $(TTDIR)

ctlibcheck : PWD FREETDSCONF
	@ write sys$output "Starting $(MMS$TARGET)..."
	@ @[.vms]run_tests_in.com $(CTDIR)

dblibcheck : PWD FREETDSCONF
	@ write sys$output "Starting $(MMS$TARGET)..."
	@ @[.vms]run_tests_in.com $(DTDIR)

appscheck : PWD FREETDSCONF
	@ write sys$output "Starting $(MMS$TARGET)..."
	@ @[.vms]run_tests_in.com $(ATDIR)

tdsodbccheck : PWD FREETDSCONF $(TDSODBCSHR)
	@ write sys$output "Starting $(MMS$TARGET)..."
	@ write sys$output "Configure odbc.ini & odbcinst.ini as required for the LIBODBC build you are using."
	@ write sys$output "Make sure odbc.ini and odbcinst.ini are world-readable, since the tests run under minimal privileges."
	@ create/directory/nolog [.src.odbc._libs]
	@ copy $(TDSODBCSHR) [.src.odbc._libs]
.IFDEF ODBC_WIDE
.IFNDEF ODBC_WIDETEST
	@ write sys$output "Running narrow ODBC API tests. Add ODBC_WIDETEST to user.mms to build wide tests instead."
.ENDIF
.ENDIF
	@ @[.vms]run_tests_in.com $(OTDIR)

libtdsrecheck :
	@ @[.vms]recheck_tests_in $(TTDIR)

ctlibrecheck :
	@ @[.vms]recheck_tests_in $(CTDIR)

dblibrecheck :
	@ @[.vms]recheck_tests_in $(DTDIR)

tdsodbcrecheck :
	@ copy $(TDSODBCSHR) [.src.odbc._libs]
	@ @[.vms]recheck_tests_in $(OTDIR)

recheck : libtdsrecheck ctlibrecheck dblibrecheck tdsodbcrecheck
	@ continue

buildchecks : $(CONFIGS) libtdstests ctlibtests dblibtests apptests $(TDSODBCSHR) $(ODBCTESTS)
	@ continue

LIBTDSTEST_NAMES = t0001 t0002 t0003 t0004 t0005 t0006 t0007 t0008 dynamic1 \
	convert dataread utf8_1 utf8_2 utf8_3 numeric iconv_fread toodynamic \
	readconf charconv nulls corrupt declarations portconf \
	parsing freeze strftime log_elision convert_bounds convert_date tls sec_negotiate \
	file_stream addrinfo2str bcp_row_size unexpected_rows

# omitting libtds test "collations" as it takes 10 minutes to run.

CTLIBTEST_NAMES = t0001 t0002 t0003 t0004 \
	t0005 cs_convert t0007 t0008 \
	t0009 connect_fail ct_options \
	lang_ct_param array_bind cs_diag \
	get_send_data rpc_ct_param rpc_ct_setparam \
	ct_diagclient ct_diagserver ct_diagall \
	cs_config cancel blk_in \
	blk_out ct_cursor ct_cursors \
	ct_dynamic blk_in2 blk_cancel blk_textxfer blk_in_array data datafmt rpc_fail row_count \
	all_types long_binary will_convert \
	variant errors ct_command timeout has_for_update \
	cs_convert_date

DBLIBTEST_NAMES = t0001 t0002 t0003 t0004 t0005 t0006 t0007 t0008 t0009 \
	t0011 t0012 t0013 t0014 t0015 t0016 t0017 t0018 t0019 t0020 \
	dbsafestr t0022 t0023 rpc dbmorecmds bcp thread text_buffer \
	done_handling timeout hang null null2 setnull numeric pending \
	cancel spid canquery batch_stmt_ins_sel batch_stmt_ins_upd bcp_getl \
	empty_rowsets string_bind colinfo bcp2 proc_limit strbuild iconv_partial charset_error \
	bcp_bind charset_server

APPTEST_NAMES = datacopy defncopy freebcp

ODBCTEST_NAMES = \
	all_types array array_error array_out \
	attributes bcp binary_test \
	blob1 cancel closestmt \
	compute connect connect2 \
	connection_string_parse const_params convert_error \
	copydesc cursor1 cursor2 cursor3 \
	cursor4 cursor5 cursor6 cursor7 \
	data data_at_exec date descrec describecol \
	describecol2 describeparam earlybind empty_query \
	error freeclose funccall \
	genparams getdata hidden insert_speed \
	lang_error long_error mars1 moreandcount \
	moreresults moreresults_error norowset offset_ptr oldpwd \
	paramcore params peter \
	prepare_results prepare_warn prepclose preperror \
	print putdata qn raiserror \
	rebindpar reexec rowset \
	rpc scroll stats t0001 \
	t0002 t0003 tables test64 \
	testodbc timeout timeout2 timeout3 \
	timeout4 tokens transaction transaction2 \
	transaction3 transaction4 trigger_count tvp type \
	typeinfo utf8 utf8_2 utf8_3 \
	utf8_4 warning wchar

LIBTDSTEST_TARGETS ~= $(ADDPREFIX $(TTDIR),$(ADDSUFFIX $(E),$(LIBTDSTEST_NAMES)))
CTLIBTEST_TARGETS ~= $(ADDPREFIX $(CTDIR),$(ADDSUFFIX $(E),$(CTLIBTEST_NAMES)))
DBLIBTEST_TARGETS ~= $(ADDPREFIX $(DTDIR),$(ADDSUFFIX $(E),$(DBLIBTEST_NAMES)))
APPTEST_TARGETS ~= $(ADDPREFIX $(ATDIR),$(ADDSUFFIX $(E),$(APPTEST_NAMES)))
ODBCTEST_TARGETS ~= $(ADDPREFIX $(OTDIR),$(ADDSUFFIX $(E),$(ODBCTEST_NAMES)))

libtdstests : []libtds$(OLB) $(LIBTDSTEST_TARGETS)
	@ continue

ctlibtests : []libtds$(OLB) []libct$(OLB) $(CTLIBTEST_TARGETS)
	@ continue

dblibtests : []libtds$(OLB) []libsybdb$(OLB) $(DBLIBTEST_TARGETS)
	@ continue

apptests : []libtds$(OLB) $(APPTEST_TARGETS)
	@ continue

odbctests : []libtds$(OLB) []libtdsodbc$(OLB) $(ODBCTEST_TARGETS)
	@ continue

#
# libtds test rules
#
# Easier to link common objects into all tests, than to
# specify exactly which tests uses which of the common objects.
#
LIBTDSTEST_COMMON_OBJS = $(TTDIR)common$(OBJ) $(TTDIR)utf8$(OBJ) $(TTDIR)allcolumns$(OBJ)
LIBTDSTEST_OBJS = $(LIBTDSTEST_TARGETS:$(E)=$(OBJ)) $(LIBTDSTEST_COMMON_OBJS)
$(LIBTDSTEST_OBJS) : $(TTDIR)common.h $(CONFIGS)
$(LIBTDSTEST_TARGETS) : $(UTDIR)test_base$(OBJ) $(LIBTDSTEST_COMMON_OBJS)

{$(TTDIR)}$(OBJ){$(TTDIR)}$(E)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE_LIST),[]libtds$(OLB)/library $(OPENSSL_TEST)

# "parsing" and "tls" tests #include ../file.c to test private functions,
# so we need to put that location on the include path. (by default, VMS CC
# will only search relative to the source file, if it's a .H file)
{$(TTDIR)}.c{$(TTDIR)}$(OBJ)
	$(CC) $(CDEFINE_QUAL)$(CFLAGS)/INCLUDE=("./src/tds/unittests",$(CINCLUDE)) $(MMS$SOURCE)

# ctlib test extra dependencies
$(CTDIR)all_types$(E) : $(CTDIR)all_types$(OBJ) $(TTDIR)allcolumns$(OBJ)

#
# ctlib test rules
#
CTLIBTEST_COMMON_OBJS = $(CTDIR)common$(OBJ)
CTLIBTEST_OBJS = $(CTLIBTEST_TARGETS:$(E)=$(OBJ)) $(CTLIBTEST_COMMON_OBJS)
$(CTLIBTEST_OBJS) : $(CTDIR)common.h $(CONFIGS)
$(CTLIBTEST_TARGETS) : $(UTDIR)test_base$(OBJ) $(CTLIBTEST_COMMON_OBJS)

{$(CTDIR)}$(OBJ){$(CTDIR)}$(E)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE_LIST),[]libct$(OLB)/library,[]libtds$(OLB)/library $(OPENSSL_TEST)

#
# dblib test rules
#
DBLIBTEST_COMMON_OBJS = $(DTDIR)common$(OBJ)
DBLIBTEST_OBJS = $(DBLIBTEST_TARGETS:$(E)=$(OBJ)) $(DBLIBTEST_COMMON_OBJS)
$(DBLIBTEST_OBJS) : $(DTDIR)common.h $(CONFIGS)
$(DBLIBTEST_TARGETS) : $(UTDIR)test_base$(OBJ) $(DBLIBTEST_COMMON_OBJS)

{$(DTDIR)}$(OBJ){$(DTDIR)}$(E)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE_LIST),[]libsybdb$(OLB)/library,[]libtds$(OLB)/library $(OPENSSL_TEST)

#
# app test rules
#
APPTEST_COMMON_OBJS = $(ATDIR)common$(OBJ)
APPTEST_OBJS = $(APPTEST_TARGETS:$(E)=$(OBJ)) $(APPTEST_COMMON_OBJS)
$(APPTEST_OBJS) : $(ATDIR)common.h $(CONFIGS)
$(APPTEST_TARGETS) : $(UTDIR)test_base$(OBJ) $(APPTEST_COMMON_OBJS)

{$(ATDIR)}$(OBJ){$(ATDIR)}$(E)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE_LIST),[]libsybdb$(OLB)/library,[]libtds$(OLB)/library $(OPENSSL_TEST)

#
# tdsodbc test rules
#
ODBCTEST_COMMON_OBJS = $(OTDIR)common$(OBJ) $(OTDIR)c2string$(OBJ) $(OTDIR)parser$(OBJ)
$(ODBCTEST_TARGETS) : $(UTDIR)test_base$(OBJ) $(ODBCTEST_COMMON_OBJS)
ODBCTEST_OBJS = $(ODBCTEST_TARGETS:$(E)=$(OBJ)) $(ODBCTEST_COMMON_OBJS) $(OTDIR)fake_thread$(OBJ)
$(ODBCTEST_OBJS) : $(OTDIR)common.h $(CONFIGS)

{$(OTDIR)}$(OBJ){$(OTDIR)}$(E)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE_LIST),[]libtds$(OLB)/lib,[.vms]libodbc.opt/options $(OPENSSL_TEST)

# Test Wide API for ODBC tests
{$(OTDIR)}.c{$(OTDIR)}$(OBJ)
	$(CC) $(CDEFINE_QUAL_WIDETEST)$(CFLAGS)/INCLUDE=($(CINCLUDE)) $(MMS$SOURCE)

#
# tdsodbc test extra dependencies
#
# note: the Windows build makes various static libraries that the VMS
# build doesn't, so these rules look a bit different.
#
# timeout3 and cancel need tds_sleep_s which is in libtdsodbc
# Unfortunately we cannot just add the .OLB to the dependencies because
# MMS$SOURCE_LIST doesn't add the /LIBRARY switch to the link command.
$(OTDIR)timeout3$(E) : $(OTDIR)timeout3$(OBJ) $(OTDIR)fake_thread$(OBJ)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE_LIST),[.vms]libodbc.opt/options,[]libtdsodbc$(OLB)/lib $(OPENSSL_TEST)

$(OTDIR)cancel$(E) : $(OTDIR)cancel$(OBJ)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE_LIST),[.vms]libodbc.opt/options,[]libtdsodbc$(OLB)/lib $(OPENSSL_TEST)

# some of these tests link statically
# libodbcinst provides SQLGetPrivateProfileString
STATIC_ODBC_TARGETS = $(OTDIR)all_types$(E) $(OTDIR)utf8_4$(E) $(OTDIR)connection_string_parse$(E)
STATIC_ODBC_LIBS = ,[]libtds$(OLB)/lib,[]libtdsodbc$(OLB)/lib,[.vms]libodbcinst.opt/options

$(OTDIR)all_types$(E) : $(OTDIR)all_types$(OBJ)
$(OTDIR)utf8_4$(E) : $(OTDIR)utf8_4$(OBJ)
$(OTDIR)connection_string_parse$(E) : $(OTDIR)connection_string_parse$(OBJ)

$(STATIC_ODBC_TARGETS) : $(TTDIR)allcolumns$(OBJ)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE_LIST) $(STATIC_ODBC_LIBS) $(OPENSSL_TEST)

# tokens test uses server emulation
$(OTDIR)tokens$(E) : $(OTDIR)tokens$(OBJ), $(OTDIR)fake_thread$(OBJ),\
		[.src.server]query$(OBJ), [.src.server]server$(OBJ), [.src.server]login$(OBJ)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) $(MMS$SOURCE_LIST) -
		,[.vms]libodbc.opt/options,[]libtds$(OLB)/lib $(OPENSSL_TEST)

# utf8 test does not want common.obj
# (it #include "common.c" to control unicode settings)
$(OTDIR)utf8$(E) : $(OTDIR)utf8$(OBJ)
	link$(LINKFLAGS)/exe=$(MMS$TARGET) -
		$(MMS$TARGET_NAME)$(OBJ) -
		,$(UTDIR)test_base$(OBJ) -
		,[.vms]libodbc.opt/options,[]libtds$(OLB)/lib $(OPENSSL_TEST)

