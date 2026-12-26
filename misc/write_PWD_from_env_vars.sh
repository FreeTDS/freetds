#!/bin/sh
# SPDX-License-Identifier: LGPL-2.0-or-later
# Copyright (C) 2013  Marc Abramowitz

cat <<__EOF__ > PWD
UID=${TDSPWDUID}
PWD=${TDSPWDPWD}
SRV=${TDSPWDSRV}
DB=${TDSPWDDB}
__EOF__
