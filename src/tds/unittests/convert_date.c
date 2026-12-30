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

/* expected values for errors, other values are days from 1900-01-01 */
#define ERR_SYNTAX   (-10000000)
#define ERR_OVERFLOW (-20000000)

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
	else if (res == TDS_CONVERT_OVERFLOW)
		days = ERR_OVERFLOW;
	else if (res < 0)
		days = res;
	else if (desttype == SYBDATETIME)
		days = cr.dt.dtdays;
	else if (desttype == SYBDATE)
		days = cr.date;
	else if (desttype == SYBDATETIME4)
		days = cr.dt4.days;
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

	/* a year with four digits is not a short one */
	test("0001-01-01", SYBMSDATE, -693595);
	test("0099-05-06", SYBMSDATE, -657676);
	test("00990506", SYBMSDATE, -657676);
	test("05/06/0099", SYBMSDATE, -657676);
	test("06-May-0099", SYBMSDATE, -657676);
	test("May 6 0099", SYBMSDATE, -657676);
	test("6 May 0099", SYBMSDATE, -657676);
	test("0000-01-01", SYBMSDATE, ERR_SYNTAX);
	test("01/01/00", SYBMSDATE, 36524);

	/* limits of the types */
	test("1752-12-31", SYBMSDATE, -53691);
	test("1752-12-31", SYBMSDATETIME2, -53691);
	test("1752-12-31", SYBDATE, -53691);
	test("1752-12-31", SYBDATETIME, ERR_OVERFLOW);
	test("1753-01-01", SYBDATETIME, -53690);
	test("1899-12-31", SYBDATETIME4, ERR_OVERFLOW);
	test("1900-01-01", SYBDATETIME4, 0);
	test("2079-06-06", SYBDATETIME4, 65535);
	test("2079-06-07", SYBDATETIME4, ERR_OVERFLOW);

	tds_free_context(ctx);
	return 0;
}
