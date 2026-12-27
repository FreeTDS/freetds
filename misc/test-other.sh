#!/bin/sh
# SPDX-License-Identifier: LGPL-2.0-or-later
# Copyright (C) 2004-2026  Frediano Ziglio

# Additional make check test
# check other tools (like Perl)
# odbc MUST be configured to point to source driver

# stop on errors
set -e

verbose=no
do_perl=no

# check for perl existence
if perl -e 'exit 0' > /dev/null 2>&1; then
	do_perl=yes
fi

for param
do
	case $param in
	--verbose)
		verbose=yes ;;
	--no-perl)
		do_perl=no ;;
	--perl-only)
		do_perl=yes
		;;
	--help)
		echo "Usage: $0 [OPTION]..."
		echo '  --help          this help'
		echo '  --verbose       verbose output'
		echo '  --no-perl       do not execute Perl test'
		echo '  --perl-only     only Perl test'
		exit 0
		;;
	*)
		echo 'Option not supported!' 1>&2
		exit 1
		;;
	esac
done

log () {
        echo "@!@!@!@!@!@!@!@!@!@!@!@!@!@!@!@- $1 -@!@!@!@!@!@!@!@!@!@!@!@!@!@!@!@"
}

# set correct directory
DIR=`dirname $0`
cd "$DIR/.."

# save directory
ORIGDIR="$PWD"

# init log
LOG="$PWD/test-other.log"
rm -f "$LOG"
echo "log started" >> "$LOG"

## assure make
#make all
#echo "make all ok" >> "$LOG"

tUID=`cat PWD | grep '^UID=' | sed 's,^....,,g'`
tPWD=`cat PWD | grep '^PWD=' | sed 's,^....,,g'`
tSRV=`cat PWD | grep '^SRV=' | sed 's,^....,,g'`
tDB=`cat PWD | grep '^DB=' | sed 's,^...,,g'`

# prepare odbc.ini redirection
rm -f odbc.ini
for f in .libs/libtdsodbc.so .libs/libtdsodbc.sl .libs/libtdsodbc.dll .libs/libtdsodbc.dylib; do
	if test -r "$PWD/src/odbc/$f"; then
		echo "[$tSRV]
Driver = $PWD/src/odbc/$f
Database = $tDB
Servername = $tSRV

[xx_$tSRV]
Driver = $PWD/src/odbc/$f
Database = $tDB
Servername = $tSRV" > odbc.ini
		ODBCINI="$PWD/odbc.ini"
		SYSODBCINI="$PWD/odbc.ini"
		export ODBCINI SYSODBCINI
		break;
	fi
done

# Perl
if test $do_perl = yes; then
	DBI_DSN="dbi:ODBC:$tSRV"
	DBI_USER="$tUID"
	DBI_PASS="$tPWD"
	export DBI_DSN DBI_USER DBI_PASS
	# TODO better way
	ODBCHOME=/usr
	export ODBCHOME
	for f in DBD-ODBC-*.tar.gz; do
		DIR=`echo "$f" | sed s,.tar.gz$,,g`
		echo Testing $DIR
		if ! test -d "$DIR"; then
			tar zxvf "$DIR.tar.gz"
			cd "$DIR"
			cd t
			patch -p0 <<EOF || echo "WARNING: patch for $DIR not applied"
--- 20SqlServer.t.orig  2005-08-09 13:33:30.000000000 +0200
+++ 20SqlServer.t       2005-08-09 13:37:36.000000000 +0200
@@ -419,7 +419,7 @@

    \$dbh->{odbc_async_exec} = 1;
    # print "odbc_async_exec is: \$dbh->{odbc_async_exec}\\n";
-   is(\$dbh->{odbc_async_exec}, 1, "test odbc_async_exec attribute set");
+   is(\$dbh->{odbc_async_exec}, 0, "test odbc_async_exec attribute NOT set");

    # not sure if this should be a test.  May have permissions problems, but it's the only sample
    # of the error handler stuff I have.
EOF
			cd ../..
		fi
		test -d "$DIR"
		cd "$DIR"
		grep -v 'prompt(' Makefile.PL > Makefile.PL.tmp
		cat Makefile.PL.tmp > Makefile.PL
		test -r Makefile || LANG=C perl Makefile.PL
		LANG=C make clean
		RES=0
		log "START DBD::ODBC make"
		test -r Makefile || LANG=C classifier perl Makefile.PL || RES=$?
		if test $RES = 0; then
			LANG=C classifier make || RES=$?
		fi
		log "RESULT $RES"
		log "END DBD::ODBC make"
		if test $RES = 0; then
			log "START DBD::ODBC test"
			if test $verbose = yes; then
				LANG=C classifier make test TEST_VERBOSE=1 || RES=$?
			else
				LANG=C classifier make test || RES=$?
			fi
			log "RESULT $RES"
			log "END DBD::ODBC test"
		fi
		if test $RES != 0; then
			exit $RES
		fi
		cd "$ORIGDIR"
	done
fi

echo "all tests ok!!!" >> "$LOG"
exit 0

