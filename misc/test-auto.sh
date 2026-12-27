#!/bin/sh
# SPDX-License-Identifier: LGPL-2.0-or-later
# Copyright (C) 2005-2026  Frediano Ziglio

# automatic test and report

# set -e

HEADER=yes
CONFIGURE=no
BUILD=yes
TEST=yes
for param
do
	case $param in
	--help)
		echo $0 [--help] [--no-header] [--configure] [--no-build] [--no-test]
		exit 0
		;;
	--no-build)
		BUILD=no
		;;
	--no-test)
		TEST=no
		;;
	--no-header)
		HEADER=no
		;;
	--configure)
		CONFIGURE=yes
		;;
	*)
		echo "Option '$param' not supported! Try --help" 1>&2
		exit 1
		;;
	esac
done

# go to main distro dir
DIR="$(dirname "$0")"
cd "$DIR/.."

DIR="$PWD/misc"
LANG=C
export LANG

log () {
	echo "@!@!@!@!@!@!@!@!@!@!@!@!@!@!@!@- $1 -@!@!@!@!@!@!@!@!@!@!@!@!@!@!@!@"
}

# function to save output
output_save () {
	COMMENT=$1
	shift
	OUT=$1
	shift
	log "START $OUT"
	classifier "$@"
	RES=$?
	log "RESULT $RES"
	log "END $OUT"
}

# output information
if test $HEADER = yes; then
	log "INFO HOSTNAME $(hostname)"
	VER="$(gcc --version 2> /dev/null | grep -iw gcc)"
	log "INFO GCC $VER"
	log "INFO UNAME $(uname -a)"
	log "INFO DATE $(date '+%Y-%m-%d  %H:%M')"
fi

MAKE=make
if gmake --help 2> /dev/null > /dev/null; then
	MAKE=gmake
fi

# execute configure
if test $CONFIGURE = yes; then
	BUILD=yes
	output_save "configuration" conf ./configure --enable-extra-checks $TDS_AUTO_CONFIG
	if test $RES != 0; then
		echo "error during configure"
		exit 1
	fi
fi

if test $BUILD = yes; then

	echo Making ...
	$MAKE clean > /dev/null 2> /dev/null
	output_save "make" make $MAKE
	if test $RES != 0; then
		echo "error during make"
		exit 1
	fi

	echo Making tests ...
	output_save "make tests" maketest $MAKE check TESTS=
	if  test $RES != 0; then
		echo "error during make test"
		exit 1;
	fi
fi

if test $TEST = yes; then
	echo Testing ...
	$MAKE check LOG_COMPILE="$DIR/full-test.sh" 2> /dev/null
	if  test $? != 0; then
		echo "error during make check"
		exit 1;
	fi
fi

exit 0
