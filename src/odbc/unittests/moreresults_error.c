/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026  Frediano Ziglio */

/*
 * Test SQLMoreResults returns the error raised after a recordset
 * (cfr GitHub issue #230).
 * Application can call SQLMoreResults before reading all rows or
 * after reading all rows but before SQLFetch returned SQL_NO_DATA.
 */
#include "common.h"

enum fetch_mode
{
	FETCH_ONE,		/* fetch only first row */
	FETCH_ROWS,		/* fetch all rows, SQLFetch do not return SQL_NO_DATA */
	FETCH_ALL		/* fetch all rows till SQLFetch returns SQL_NO_DATA */
};

static const char *const mode_names[] = { "one row", "all rows", "all rows and no data" };

static void
check_error(void)
{
	odbc_read_error();
	if (strstr(odbc_err, "no es bueno") == NULL) {
		fprintf(stderr, "Unexpected error message: %s\n", odbc_err);
		exit(1);
	}
}

static void
test(int num_rows, enum fetch_mode mode, bool prepare)
{
	char sql[256];
	int i, n;

	printf("ODBC %d %s %d rows, fetch %s\n", odbc_use_version3 ? 3 : 2, prepare ? "prepared" : "direct",
	       num_rows, mode_names[mode]);

	sprintf(sql, "SELECT i FROM #rows WHERE i <= %d ORDER BY i RAISERROR('no es bueno', 16, 1)", num_rows);
	if (prepare) {
		CHKPrepare(T(sql), SQL_NTS, "S");
		CHKExecute("S");
	} else {
		CHKExecDirect(T(sql), SQL_NTS, "S");
	}

	n = mode == FETCH_ONE ? 1 : num_rows;
	for (i = 0; i < n; ++i)
		CHKFetch("S");

	if (mode == FETCH_ALL) {
		/* FreeTDS using ODBC 2 returns the error on prepared statements, MS drivers do not */
		if (odbc_driver_is_freetds() && !odbc_use_version3 && prepare) {
			CHKFetch("E");
			check_error();
			CHKMoreResults("No");
			ODBC_FREE();
			return;
		}
		CHKFetch("No");
	}

	/* the error must be returned, not an empty recordset */
	CHKMoreResults("E");
	check_error();

	CHKMoreResults("No");

	ODBC_FREE();
}

static void
all_tests(bool version3)
{
	int i;

	odbc_use_version3 = version3;
	odbc_connect();

	/*
	 * Insert 100 rows (1-100) doubling them at every step.
	 * NOCOUNT must be OFF again for the tests, the bug requires
	 * a DONE with count after the rows.
	 */
	odbc_command("CREATE TABLE #rows(i INT)");
	odbc_command(NOINDENT("SET NOCOUNT ON\n")
		     NOINDENT("INSERT INTO #rows VALUES(1)\n")
		     NOINDENT("INSERT INTO #rows SELECT i + 1 FROM #rows\n")
		     NOINDENT("INSERT INTO #rows SELECT i + 2 FROM #rows\n")
		     NOINDENT("INSERT INTO #rows SELECT i + 4 FROM #rows\n")
		     NOINDENT("INSERT INTO #rows SELECT i + 8 FROM #rows\n")
		     NOINDENT("INSERT INTO #rows SELECT i + 16 FROM #rows\n")
		     NOINDENT("INSERT INTO #rows SELECT i + 32 FROM #rows\n")
		     NOINDENT("INSERT INTO #rows SELECT i + 64 FROM #rows WHERE i <= 36\n")
		     NOINDENT("SET NOCOUNT OFF"));

	for (i = 0; i < 2; ++i) {
		const bool prepare = (i != 0);

		test(1, FETCH_ONE, prepare);
		test(1, FETCH_ALL, prepare);
		test(100, FETCH_ONE, prepare);
		test(100, FETCH_ROWS, prepare);
		test(100, FETCH_ALL, prepare);
	}

	odbc_disconnect();
}

TEST_MAIN()
{
	odbc_connect();
	/* RAISERROR syntax is different on Sybase */
	if (!odbc_db_is_microsoft()) {
		odbc_disconnect();
		odbc_test_skipped();
		return 0;
	}
	odbc_disconnect();

	all_tests(false);
	all_tests(true);

	printf("Done.\n");
	return 0;
}
