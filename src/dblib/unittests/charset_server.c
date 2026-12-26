/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026  Frediano Ziglio */

/*
 * Purpose: Test data are converted between client and server character sets.
 * Same data sent by clients using different character sets must be stored in
 * the same way.
 */

#include "common.h"

#include <freetds/bool.h>

static const char file_name[] = "charset_server.dat";

/* "cafe" with an acute accent on the last letter, for every client */
typedef struct
{
	const char *charset;
	const char *value;
} client;

static const client clients[] = {
	{"ISO-8859-1", "caf\xe9"},
	{"UTF-8", "caf\xc3\xa9"},
};

static bool charset_message = false;

static int
msg_handler(DBPROCESS *dbproc, DBINT msgno, int state, int severity, char *text, char *server, char *proc, int line)
{
	if (msgno == 5704)
		charset_message = true;
	return syb_msg_handler(dbproc, msgno, state, severity, text, server, proc, line);
}

static void
exec_sql(DBPROCESS *dbproc, const char *sql)
{
	printf("exec: %s\n", sql);
	if (dbcmd(dbproc, sql) != SUCCEED || dbsqlexec(dbproc) != SUCCEED) {
		fprintf(stderr, "error: command failed\n");
		exit(1);
	}
	while (dbresults(dbproc) == SUCCEED)
		while (dbnextrow(dbproc) == REG_ROW)
			continue;
}

/* get first column of the only row, as a string */
static void
get_value(DBPROCESS *dbproc, const char *sql, char *buf, size_t buf_len)
{
	DBINT len;

	if (dbcmd(dbproc, sql) != SUCCEED || dbsqlexec(dbproc) != SUCCEED
	    || dbresults(dbproc) != SUCCEED || dbnextrow(dbproc) != REG_ROW) {
		fprintf(stderr, "error: no row from: %s\n", sql);
		exit(1);
	}
	len = dbdatlen(dbproc, 1);
	assert(len >= 0 && (size_t) len < buf_len);
	memcpy(buf, dbdata(dbproc, 1), len);
	buf[len] = 0;
	dbcancel(dbproc);
}

/* check value in the table, both the one read by the client and the one in the server */
static void
check_value(DBPROCESS *dbproc, const client *c, const char *how)
{
	/* bytes stored in the server, must be the same for all tests */
	static char expected[64] = "";
	char buf[64];

	get_value(dbproc, "select x from #charset_server", buf, sizeof(buf));
	if (strcmp(buf, c->value) != 0) {
		fprintf(stderr, "error: %s using %s: read '%s' expected '%s'\n", how, c->charset, buf, c->value);
		exit(1);
	}

	get_value(dbproc, "select convert(varbinary(20), x) from #charset_server", buf, sizeof(buf));
	if (!expected[0])
		strcpy(expected, buf);
	if (strcmp(buf, expected) != 0) {
		fprintf(stderr, "error: %s using %s: stored '%s' expected '%s'\n", how, c->charset, buf, expected);
		exit(1);
	}
	exec_sql(dbproc, "truncate table #charset_server");
}

static void
bcp_file(DBPROCESS *dbproc, int direction)
{
	DBINT rows = 0;

	assert(bcp_init(dbproc, "#charset_server", file_name, NULL, direction) == SUCCEED);
	assert(bcp_columns(dbproc, 1) == SUCCEED);
	assert(bcp_colfmt(dbproc, 1, SYBCHAR, 0, -1, (const BYTE *) "\n", 1, 1) == SUCCEED);
	assert(bcp_exec(dbproc, &rows) == SUCCEED);
	assert(rows == 1);
}

static bool
test(const client *c)
{
	LOGINREC *login;
	DBPROCESS *dbproc;
	char buf[64];
	size_t len;
	FILE *f;

	printf("Testing client character set %s\n", c->charset);

	login = dblogin();
	assert(login);
	DBSETLPWD(login, PASSWORD);
	DBSETLUSER(login, USER);
	DBSETLAPP(login, "charset_server");
	DBSETLCHARSET(login, c->charset);
	DBSETLCHARCONV(login, TRUE);
	BCP_SETL(login, TRUE);

	dbproc = dbopen(login, SERVER);
	dbloginfree(login);
	if (!dbproc) {
		fprintf(stderr, "error: unable to connect\n");
		exit(1);
	}
	if (strlen(DATABASE))
		dbuse(dbproc, DATABASE);

	/* TDS 4.x servers do not report their character set */
	if (dbtds(dbproc) < DBTDS_5_0) {
		dbclose(dbproc);
		return false;
	}

	exec_sql(dbproc, "create table #charset_server (x varchar(20) null)");

	/* SQL command */
	sprintf(buf, "insert into #charset_server values('%s')", c->value);
	exec_sql(dbproc, buf);
	check_value(dbproc, c, "insert");

	/* bulk copy from a file */
	f = fopen(file_name, "wb");
	assert(f);
	fprintf(f, "%s\n", c->value);
	fclose(f);
	bcp_file(dbproc, DB_IN);
	check_value(dbproc, c, "bcp in");

	/* bulk copy to a file */
	sprintf(buf, "insert into #charset_server values('%s')", c->value);
	exec_sql(dbproc, buf);
	bcp_file(dbproc, DB_OUT);
	f = fopen(file_name, "rb");
	assert(f);
	len = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	unlink(file_name);
	buf[len] = 0;
	if (len != strlen(c->value) + 1 || memcmp(buf, c->value, len - 1) != 0) {
		fprintf(stderr, "error: bcp out using %s: wrote '%s' expected '%s'\n", c->charset, buf, c->value);
		exit(1);
	}

	dbclose(dbproc);
	return true;
}

TEST_MAIN()
{
	unsigned i;

	set_malloc_options();

	read_login_info(argc, argv);

	dbinit();

	/* use a recent protocol with Sybase */
	dbsetversion(DBVERSION_100);

	dberrhandle(syb_err_handler);
	dbmsghandle(msg_handler);

	for (i = 0; i < TDS_VECTOR_SIZE(clients); ++i) {
		if (!test(&clients[i])) {
			printf("Protocol not supported by this test\n");
			dbexit();
			return 77;
		}
	}

	dbexit();

	if (charset_message) {
		fprintf(stderr, "error: character set change message received\n");
		return 1;
	}

	printf("OK\n");
	return 0;
}
