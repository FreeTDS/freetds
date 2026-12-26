/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Copyright (C) 2001-2002  Brian Bruns
 * Copyright (C) 2002-2026  Frediano Ziglio
 */

/* try login and logout multiple times in a row */

#include "common.h"

TEST_MAIN()
{
	CS_CONTEXT *ctx;
	CS_CONNECTION *conn;
	CS_COMMAND *cmd;
	bool verbose = false;
	int i;

	printf("%s: Testing login, logout\n", __FILE__);

	for (i = 0; i < 100; ++i) {

		if (verbose)
			printf("Trying login\n");

		check_call(try_ctlogin, (&ctx, &conn, &cmd, verbose));

		if (verbose)
			printf("Trying logout\n");

		check_call(try_ctlogout, (ctx, conn, cmd, verbose));
	}

	if (verbose)
		printf("Test succeeded\n");

	return 0;
}
