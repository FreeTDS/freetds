/* FreeTDS - Library of routines accessing Sybase and Microsoft databases
 * Copyright (C) 2026  Spilios Dimakopoulos
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 59 Temple Place - Suite 330,
 * Boston, MA 02111-1307, USA.
 */

/*
 * Purpose: test conversion of strings to date types, no server is needed.
 */
#include "common.h"
#include <assert.h>
#include <freetds/tds/convert.h>

/* expected value for syntax errors, other values are days from 1900-01-01 */
#define ERR_SYNTAX   (-10000000)

static TDSCONTEXT *ctx;

static void
test(const char *str, int desttype, int expected)
{
	CONV_RESULT cr;
	TDS_INT res;
	int days;

	memset(&cr, 0, sizeof(cr));
	res = tds_convert(ctx, SYBVARCHAR, str, (TDS_UINT) strlen(str), desttype, &cr);
	if (res == TDS_CONVERT_SYNTAX)
		days = ERR_SYNTAX;
	else if (res < 0)
		days = ERR_SYNTAX + res;
	else if (desttype == SYBDATETIME)
		days = cr.dt.dtdays;
	else if (desttype == SYBDATE)
		days = cr.date;
	else
		days = cr.dta.date;

	if (days != expected) {
		fprintf(stderr, "'%s' to %s: got %d expected %d\n", str, tds_prtype(desttype), days, expected);
		exit(1);
	}
}

TEST_MAIN()
{
	ctx = tds_alloc_context(NULL);
	assert(ctx);

	/* valid dates */
	test("1900-01-01", SYBMSDATE, 0);
	test("1753-01-01", SYBMSDATE, -53690);
	test("9999-12-31", SYBMSDATE, 2958463);
	test("12/31/1999", SYBMSDATE, 36523);
	test("12/31/99", SYBMSDATE, 36523);
	test("31-Dec-1999", SYBMSDATE, 36523);
	test("31DEC99", SYBMSDATE, 36523);
	test("Dec 31 1999", SYBMSDATE, 36523);
	test("31 Dec 99", SYBMSDATE, 36523);
	test("19991231", SYBMSDATE, 36523);
	test("991231", SYBMSDATE, 36523);
	test("10:20:30", SYBMSDATETIME2, 0);

	/* parts of the date not valid, they must not be ignored */
	test("31/12/2020", SYBMSDATE, ERR_SYNTAX);
	test("2020-1-1", SYBMSDATE, ERR_SYNTAX);
	test("2020-13-01", SYBDATETIME, ERR_SYNTAX);
	test("2020-12-32", SYBDATETIME, ERR_SYNTAX);
	test("32-Dec-1999", SYBDATETIME, ERR_SYNTAX);
	test("Dec 32 1999", SYBDATETIME, ERR_SYNTAX);
	test("32 Dec 1999", SYBDATETIME, ERR_SYNTAX);

	tds_free_context(ctx);
	return 0;
}
