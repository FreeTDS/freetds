/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2003-2026  Frediano Ziglio */

#include "common.h"

/* Test if SQLExecDirect return error if a error in row is returned */

TEST_MAIN()
{
	odbc_use_version3 = false;
	odbc_connect();

	/* issue print statement and test message returned */
	odbc_command2("SELECT DATEADD(dd,-200000,getdate())", "E");

	odbc_disconnect();

	printf("Done.\n");
	return 0;
}
