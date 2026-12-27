#!/bin/sh
# SPDX-License-Identifier: LGPL-2.0-or-later
# Copyright (C) 2013  Marc Abramowitz

# do not overwrite the file with empty values
if test "$TDSPWDUID" = "" -o "$TDSPWDSRV" = ""; then
	echo "TDSPWDUID and TDSPWDSRV must be set" >&2
	exit 1
fi

# file contains a password
umask 077

cat <<__EOF__ > PWD
UID=${TDSPWDUID}
PWD=${TDSPWDPWD}
SRV=${TDSPWDSRV}
DB=${TDSPWDDB}
__EOF__
