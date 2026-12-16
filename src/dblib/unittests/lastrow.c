/*
 * Purpose: Test DBCURROW, DBFIRSTROW and DBLASTROW, also with an empty row buffer.
 * Clearing the buffer after each row with dbclrbuf(dbproc, DBLASTROW(dbproc))
 * is the way PHP mssql extension fetched rows.
 * Expected values were checked with Sybase DB-Library.
 * Functions: dbclrbuf dbclropt dbcurrow dbfirstrow dblastrow dbsetopt
 */

#include "common.h"
#include <freetds/bool.h>

static bool failed = false;

static void
check_rows(DBPROCESS *dbproc, int line, DBINT curr, DBINT first, DBINT last)
{
	DBINT got_curr = DBCURROW(dbproc);
	DBINT got_first = DBFIRSTROW(dbproc);
	DBINT got_last = DBLASTROW(dbproc);

	if (got_curr == curr && got_first == first && got_last == last)
		return;

	fprintf(stderr, "Line %d: got current %d first %d last %d, expected current %d first %d last %d\n",
		line, (int) got_curr, (int) got_first, (int) got_last, (int) curr, (int) first, (int) last);
	failed = true;
}

#define check_rows(curr, first, last) check_rows(dbproc, __LINE__, curr, first, last)

static void
no_rows_query(DBPROCESS *dbproc, const char *sql)
{
	RETCODE erc;

	dbcmd(dbproc, sql);
	dbsqlexec(dbproc);
	while ((erc = dbresults(dbproc)) != NO_MORE_RESULTS) {
		assert(erc == SUCCEED);
		check_rows(0, 0, 0);
		assert(dbnextrow(dbproc) == NO_MORE_ROWS);
		check_rows(0, 0, 0);
	}
}

/*
 * Fetch some result sets with 5, 0 and 3 rows, check first and last row
 * numbers while clearing the buffer after every row.
 */
static void
fetch_rows(DBPROCESS *dbproc, bool buffered)
{
	static const int expected_rows[] = { 5, 0, 3 };
	int n_result;

	dbcmd(dbproc, "select n from #lastrow order by n "
	      "select n from #lastrow where n > 10 select n from #lastrow where n <= 3 order by n");
	dbsqlexec(dbproc);

	for (n_result = 0; n_result < 3; ++n_result) {
		int n_row = 0;
		STATUS row_code;

		/* a new result set has no current row */
		assert(dbresults(dbproc) == SUCCEED);
		check_rows(0, 0, 0);

		while ((row_code = dbnextrow(dbproc)) != NO_MORE_ROWS) {
			assert(row_code == REG_ROW);
			++n_row;
			/* clearing the buffer keeps the last row, so the previous one is still there */
			check_rows(n_row, buffered && n_row > 1 ? n_row - 1 : n_row, n_row);
			dbclrbuf(dbproc, DBLASTROW(dbproc));
			check_rows(n_row, n_row, n_row);
		}
		if (n_row != expected_rows[n_result]) {
			fprintf(stderr, "Result %d: got %d rows, expected %d\n", n_result + 1, n_row, expected_rows[n_result]);
			failed = true;
		}
		check_rows(n_row, n_row, n_row);
	}
	assert(dbresults(dbproc) == NO_MORE_RESULTS);
	check_rows(3, 3, 3);
}

TEST_MAIN()
{
	LOGINREC *login;
	DBPROCESS *dbproc;

	set_malloc_options();

	read_login_info(argc, argv);

	printf("Starting %s\n", argv[0]);

	dbinit();

	dberrhandle(syb_err_handler);
	dbmsghandle(syb_msg_handler);

	printf("About to logon\n");

	login = dblogin();
	DBSETLPWD(login, PASSWORD);
	DBSETLUSER(login, USER);
	DBSETLAPP(login, "lastrow");

	printf("About to open\n");

	dbproc = dbopen(login, SERVER);
	if (!dbproc) {
		fprintf(stderr, "Unable to connect to %s\n", SERVER);
		return 1;
	}
	dbloginfree(login);
	if (strlen(DATABASE))
		dbuse(dbproc, DATABASE);

	/* no rows read yet */
	check_rows(0, 0, 0);

	printf("buffering 2 rows\n");
	dbsetopt(dbproc, DBBUFFER, "2", 0);
	check_rows(0, 0, 0);

	no_rows_query(dbproc, "create table #lastrow (n int) "
		      "insert into #lastrow values(1) insert into #lastrow values(2) insert into #lastrow values(3) "
		      "insert into #lastrow values(4) insert into #lastrow values(5)");
	fetch_rows(dbproc, true);

	printf("no buffering\n");
	dbclropt(dbproc, DBBUFFER, "0");
	fetch_rows(dbproc, false);

	dbclose(dbproc);
	dbexit();

	printf("%s %s\n", __FILE__, (failed ? "failed!" : "OK"));
	return failed ? 1 : 0;
}
