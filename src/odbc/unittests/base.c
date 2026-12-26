/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2008  Frediano Ziglio */

#include "common.h"

/* TODO place comment here */

TEST_MAIN()
{
	/* TODO remove if not neeeded */
	odbc_use_version3 = false;
	odbc_connect();

	/* TODO write your test */

	odbc_disconnect();
	return 0;
}
