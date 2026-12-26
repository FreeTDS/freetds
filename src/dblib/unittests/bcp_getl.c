/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Copyright (C) 2017  Frediano Ziglio
 * Copyright (C) 2024  Aaron M. Ucko
 */

#include "common.h"

TEST_MAIN()
{
	LOGINREC *c = dblogin();

	BCP_SETL(c, TRUE);
	assert(bcp_getl(c));
	dbloginfree(c);
	return 0;
}
