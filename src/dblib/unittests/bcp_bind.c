/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026  Frediano Ziglio */

/*
 * Purpose: Test bcp_bind argument checks, results were compared with Sybase library (DBVERSION_100)
 * and MS ODBC bcp functions
 * Functions: bcp_batch bcp_bind bcp_colfmt bcp_collen bcp_columns bcp_done bcp_exec bcp_init bcp_options bcp_sendrow
 */

#include "common.h"

#include <assert.h>

static DBPROCESS *dbproc;

static void
exec_sql(const char *sql)
{
	RETCODE rc;

	printf("exec: %s\n", sql);
	dbcmd(dbproc, sql);
	if (dbsqlexec(dbproc) == FAIL) {
		fprintf(stderr, "failed: %s\n", sql);
		exit(1);
	}
	while ((rc = dbresults(dbproc)) == SUCCEED)
		while (dbnextrow(dbproc) != NO_MORE_ROWS)
			continue;
	assert(rc == NO_MORE_RESULTS);
}

/* return value read back from table, "NULL" for null, "none" if no rows */
static const char *
read_back(const char *table)
{
	static char buf[64];
	char sql[128];
	int rows = 0;

	sprintf(sql, "select convert(varchar(40), x) from %s", table);
	dbcmd(dbproc, sql);
	if (dbsqlexec(dbproc) == FAIL)
		return "error";
	strcpy(buf, "none");
	while (dbresults(dbproc) == SUCCEED) {
		while (dbnextrow(dbproc) == REG_ROW) {
			BYTE *data = dbdata(dbproc, 1);
			DBINT len = dbdatlen(dbproc, 1);

			if (data == NULL)
				strcpy(buf, "NULL");
			else
				sprintf(buf, "%.*s", (int) len, (const char *) data);
			++rows;
		}
	}
	if (rows > 1)
		return "too many rows";
	return buf;
}

typedef struct
{
	int line;
	const char *table;
	int vartype;
	const void *varaddr;
	int prefixlen;
	DBINT varlen;
	const char *terminator;
	int termlen;
	/* error expected from bcp_bind or bcp_sendrow, 0 if none */
	int bind_err;
	int send_err;
	/* data expected in the table, if row inserted */
	const char *result;
} test_case;

static void
test(const test_case *t)
{
	char table_name[64];
	int msgno;
	RETCODE rc;
	DBINT rows;

	printf("Test from line %d\n", t->line);

	sprintf(table_name, "truncate table %s", t->table);
	exec_sql(table_name);

	sprintf(table_name, "%s", t->table);
	rc = bcp_init(dbproc, table_name, NULL, NULL, DB_IN);
	assert(rc == SUCCEED);

	msgno = t->bind_err;
	dbsetuserdata(dbproc, (BYTE *) & msgno);
	rc = bcp_bind(dbproc, (BYTE *) t->varaddr, t->prefixlen, t->varlen, (BYTE *) t->terminator, t->termlen, t->vartype, 1);
	dbsetuserdata(dbproc, NULL);
	if (t->bind_err) {
		assert(rc == FAIL);
		assert(msgno == 0);
		bcp_done(dbproc);
		return;
	}
	assert(rc == SUCCEED);

	msgno = t->send_err;
	dbsetuserdata(dbproc, (BYTE *) & msgno);
	rc = bcp_sendrow(dbproc);
	dbsetuserdata(dbproc, NULL);
	if (t->send_err) {
		assert(rc == FAIL);
		assert(msgno == 0);
	} else {
		assert(rc == SUCCEED);
	}
	rows = bcp_done(dbproc);
	assert(rows == (t->send_err ? 0 : 1));

	if (t->result && strcmp(read_back(t->table), t->result) != 0) {
		fprintf(stderr, "line %d: wrong result '%s' expected '%s'\n", t->line, read_back(t->table), t->result);
		exit(1);
	}
}

/* load a single value from a native file, data must be converted to the encoding of the column */
static void
test_file(const char *table, int type, const void *value, size_t len, const char *expected)
{
	static const char file_name[] = "bcp_bind.dat";
	char sql[64];
	DBINT rows = 0;
	FILE *f;

	printf("Test file, table %s type %d\n", table, type);

	sprintf(sql, "truncate table %s", table);
	exec_sql(sql);

	f = fopen(file_name, "wb");
	assert(f);
	assert(fwrite(value, 1, len, f) == len);
	fclose(f);

	assert(bcp_init(dbproc, table, file_name, NULL, DB_IN) == SUCCEED);
	assert(bcp_columns(dbproc, 1) == SUCCEED);
	assert(bcp_colfmt(dbproc, 1, type, 0, -1, NULL, 0, 1) == SUCCEED);
	assert(bcp_exec(dbproc, &rows) == SUCCEED);
	assert(rows == 1);
	unlink(file_name);

	if (strcmp(read_back(table), expected) != 0) {
		fprintf(stderr, "file type %d: wrong result '%s' expected '%s'\n", type, read_back(table), expected);
		exit(1);
	}
}

/* SQL Server applies defaults to missing fields, even for NOT NULL columns. */
static void
test_defaults(void)
{
	static const char hint[] = "KEEP_NULLS";
	DBINT x = 42;
	DBINT i = 9;
	int msgno;

	exec_sql("create table #defaults (i int not null default 7, x int not null, "
		 "dt datetime not null default getdate(), d decimal(5,2) not null default 1.25, "
		 "n numeric(10,2) not null default 2.50)");
	assert(bcp_init(dbproc, "#defaults", NULL, NULL, DB_IN) == SUCCEED);
	assert(bcp_bind(dbproc, (BYTE *) &x, 0, -1, NULL, 0, SYBINT4, 2) == SUCCEED);
	assert(bcp_sendrow(dbproc) == SUCCEED);
	assert(bcp_batch(dbproc) == 1);

	/* A value bound in a later batch still overrides the default. */
	x = 43;
	assert(bcp_bind(dbproc, (BYTE *) &i, 0, -1, NULL, 0, SYBINT4, 1) == SUCCEED);
	assert(bcp_sendrow(dbproc) == SUCCEED);

	/* A bound column set to NULL gets the default too. */
	x = 45;
	assert(bcp_collen(dbproc, 0, 1) == SUCCEED);
	assert(bcp_sendrow(dbproc) == SUCCEED);
	assert(bcp_done(dbproc) == 2);

	assert(strcmp(read_back("#defaults where i = 7 and dt is not null and d = 1.25 and n = 2.50 and x = 42"), "42") == 0);
	assert(strcmp(read_back("#defaults where i = 9 and dt is not null and d = 1.25 and n = 2.50 and x = 43"), "43") == 0);
	assert(strcmp(read_back("#defaults where i = 7 and dt is not null and d = 1.25 and n = 2.50 and x = 45"), "45") == 0);

	/* A NOT NULL INT without a default is still checked by the client. */
	assert(bcp_init(dbproc, "#defaults", NULL, NULL, DB_IN) == SUCCEED);
	assert(bcp_bind(dbproc, (BYTE *) &i, 0, -1, NULL, 0, SYBINT4, 1) == SUCCEED);
	msgno = SYBEBCNN;
	dbsetuserdata(dbproc, (BYTE *) &msgno);
	assert(bcp_sendrow(dbproc) == FAIL);
	dbsetuserdata(dbproc, NULL);
	assert(msgno == 0);
	assert(bcp_done(dbproc) == 0);

	/* KEEP_NULLS must leave the NOT NULL check to SQL Server. */
	x = 44;
	assert(bcp_init(dbproc, "#defaults", NULL, NULL, DB_IN) == SUCCEED);
	assert(bcp_options(dbproc, BCPHINTS, (BYTE *) hint, sizeof(hint) - 1) == SUCCEED);
	assert(bcp_bind(dbproc, (BYTE *) &x, 0, -1, NULL, 0, SYBINT4, 2) == SUCCEED);
	assert(bcp_sendrow(dbproc) == SUCCEED);
	msgno = 515;
	dbsetuserdata(dbproc, (BYTE *) &msgno);
	assert(bcp_done(dbproc) == -1);
	dbsetuserdata(dbproc, NULL);
	assert(msgno == 0);
	assert(strcmp(read_back("#defaults where x = 44"), "none") == 0);
	exec_sql("drop table #defaults");
}

static DBINT int_value = 123456;
static DBINT int_value256 = 256;
static DBFLT8 flt_value = 1234.0;
static DBDATETIME dt_value;
static DBDECIMAL dec_value;
static unsigned char int_prefix4[5];
static unsigned char int_prefix8[9];
static char str_value[] = "hello world";
static const unsigned char str_prefix[] = "\005hello world";

static const test_case tests[] = {
	/* fixed type, varlen must be -1, 0 (NULL) or type size, checked when sending */
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value, 0, -1, NULL, 0, 0, 0, "123456"},
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value, 0, 0, NULL, 0, 0, 0, "NULL"},
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value, 0, 4, NULL, 0, 0, 0, "123456"},
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value, 0, 1, NULL, 0, 0, SYBEBCIS, NULL},
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value, 0, 10, NULL, 0, 0, SYBEBCIS, NULL},
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value, 0, -1, NULL, -1, 0, 0, "123456"},

	/* fixed type with prefix, a bigger length is accepted */
	{__LINE__, "bcp_bind_int", SYBINT4, int_prefix4, 1, -1, NULL, 0, 0, 0, "123456"},
	{__LINE__, "bcp_bind_int", SYBINT4, int_prefix8, 1, -1, NULL, 0, 0, 0, "123456"},
	{__LINE__, "bcp_bind_int", SYBINT4, int_prefix4, 1, 10, NULL, 0, 0, 0, "123456"},
	{__LINE__, "bcp_bind_int", SYBINT4, int_prefix8, 1, 4, NULL, 0, 0, 0, "123456"},
	{__LINE__, "bcp_bind_int", SYBINT4, int_prefix4, 1, 2, NULL, 0, 0, SYBEBCIS, NULL},

	/*
	 * terminators are allowed for all types, for types other than
	 * character and binary they are ignored
	 */
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value, 0, -1, "", 1, 0, 0, "123456"},
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value256, 0, -1, "", 1, 0, 0, "256"},
	{__LINE__, "bcp_bind_int", SYBFLT8, &flt_value, 0, -1, "", 1, 0, 0, "1234"},
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value, 0, -1, NULL, 1, SYBEBCIT, 0, NULL},
	{__LINE__, "bcp_bind_int", SYBINT4, &int_value, 0, -1, "", 0, 0, 0, "123456"},
	{__LINE__, "bcp_bind_dt", SYBDATETIME, &dt_value, 0, -1, "", 1, 0, 0, "Nov 10 2026 12:00PM"},
	{__LINE__, "bcp_bind_dt", SYBDATETIME, &dt_value, 0, -1, NULL, 1, SYBEBCIT, 0, NULL},
	{__LINE__, "bcp_bind_num", SYBDECIMAL, &dec_value, 0, -1, "", 1, 0, 0, "123.45"},
	{__LINE__, "bcp_bind_num", SYBDECIMAL, &dec_value, 0, -1, NULL, 1, SYBEBCIT, 0, NULL},

	/* variable types require length, prefix or terminator */
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, 5, NULL, 0, 0, 0, "hello"},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, 5, NULL, -1, 0, 0, "hello"},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, -1, NULL, 0, SYBEVDPT, 0, NULL},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, -1, NULL, -1, SYBEVDPT, 0, NULL},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, -1, NULL, 1, SYBEVDPT, 0, NULL},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, -1, "", 0, SYBEVDPT, 0, NULL},
	{__LINE__, "bcp_bind_str", SYBCHAR, str_value, 0, -1, NULL, 0, SYBEVDPT, 0, NULL},
	{__LINE__, "bcp_bind_str", SYBBINARY, str_value, 0, -1, NULL, 0, SYBEVDPT, 0, NULL},
	{__LINE__, "bcp_bind_str", SYBVARBINARY, str_value, 0, -1, NULL, 0, SYBEVDPT, 0, NULL},
	{__LINE__, "bcp_bind_str", SYBTEXT, str_value, 0, -1, NULL, 0, SYBEVDPT, 0, NULL},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, 0, NULL, 0, 0, 0, "NULL"},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, 0, "", 1, 0, 0, "NULL"},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, -1, "", 1, 0, 0, "hello world"},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_value, 0, 5, "", 1, 0, 0, "hello"},
	{__LINE__, "bcp_bind_str", SYBCHAR, str_value, 0, -1, "", 1, 0, 0, "hello world"},
	{__LINE__, "bcp_bind_str", SYBTEXT, str_value, 0, -1, "", 1, 0, 0, "hello world"},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_prefix, 1, -1, NULL, 0, 0, 0, "hello"},

	/* for variable types prefix takes precedence over length */
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_prefix, 1, 3, NULL, 0, 0, 0, "hello"},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, str_prefix, 1, 8, NULL, 0, 0, 0, "hello"},

	/* binary data are copied as is to character columns */
	{__LINE__, "bcp_bind_str", SYBVARBINARY, str_value, 0, 11, NULL, 0, 0, 0, "hello world"},
	{__LINE__, "bcp_bind_str", SYBBINARY, str_value, 0, -1, "", 1, 0, 0, "hello world"},
	{__LINE__, "bcp_bind_str", SYBVARBINARY, str_prefix, 1, -1, NULL, 0, 0, 0, "hello"},
	{__LINE__, "bcp_bind_str", SYBIMAGE, str_value, 0, 5, NULL, 0, 0, 0, "hello"},

	/* data are converted to the encoding of the column */
	{__LINE__, "bcp_bind_nstr", SYBVARCHAR, str_value, 0, 5, NULL, 0, 0, 0, "hello"},
	{__LINE__, "bcp_bind_nstr", SYBCHAR, str_value, 0, 4, NULL, 0, 0, 0, "hell"},
	{__LINE__, "bcp_bind_nstr", SYBTEXT, str_value, 0, -1, "", 1, 0, 0, "hello world"},
	{__LINE__, "bcp_bind_nstr", SYBINT4, &int_value, 0, -1, NULL, 0, 0, 0, "123456"},
};

/* data with non ASCII characters, in ISO-8859-1 */
static const test_case non_ascii_tests[] = {
	{__LINE__, "bcp_bind_nstr", SYBVARCHAR, "caf\xe9", 0, -1, "", 1, 0, 0, "caf\xe9"},
	{__LINE__, "bcp_bind_str", SYBVARCHAR, "caf\xe9", 0, -1, "", 1, 0, 0, "caf\xe9"},
};

/* check character data are converted only if requested by the application */
static void
test_conv_option(LOGINREC *login)
{
	/* data to pass to get "hi" in a NVARCHAR column */
	static const test_case converted = { __LINE__, "bcp_bind_nstr", SYBVARCHAR, "hi", 0, 2, NULL, 0, 0, 0, "hi" };
	static const test_case encoded = { __LINE__, "bcp_bind_nstr", SYBVARCHAR, "h\0i\0", 0, 4, NULL, 0, 0, 0, "hi" };

	/* these do not depend on the option */
	static const test_case binary = { __LINE__, "bcp_bind_nstr", SYBVARBINARY, "h\0i\0", 0, 4, NULL, 0, 0, 0, "hi" };
	static const test_case integer = { __LINE__, "bcp_bind_nstr", SYBINT4, &int_value, 0, -1, NULL, 0, 0, 0, "123456" };

	DBPROCESS *saved = dbproc;
	int enabled;

	for (enabled = 1; enabled >= 0; --enabled) {
		printf("Test conversion, enabled %d\n", enabled);
		DBSETLCHARCONV(login, enabled);
		dbproc = dbopen(login, SERVER);
		assert(dbproc);
		if (strlen(DATABASE))
			dbuse(dbproc, DATABASE);
		test(enabled ? &converted : &encoded);
		test(&binary);
		test(&integer);
		dbclose(dbproc);
	}
	dbproc = saved;
}

TEST_MAIN()
{
	LOGINREC *login;
	DBTYPEINFO ti;
	unsigned i;

	int_prefix4[0] = 4;
	memcpy(int_prefix4 + 1, &int_value, 4);
	memcpy(int_prefix8, int_prefix4, 5);
	int_prefix8[0] = 8;

	set_malloc_options();

	read_login_info(argc, argv);

	printf("Starting %s\n", argv[0]);

	dbsetversion(DBVERSION_100);
	dbinit();

	dberrhandle(syb_err_handler);
	dbmsghandle(syb_msg_handler);

	login = dblogin();
	DBSETLPWD(login, PASSWORD);
	DBSETLUSER(login, USER);
	DBSETLAPP(login, "bcp_bind.c unit test");
	/* encoding of the strings in the tests, do not depend on configuration */
	DBSETLCHARSET(login, "ISO-8859-1");
	DBSETLCHARCONV(login, TRUE);
	BCP_SETL(login, TRUE);

	dbproc = dbopen(login, SERVER);
	if (strlen(DATABASE))
		dbuse(dbproc, DATABASE);

	exec_sql("if exists (select 1 from sysobjects where type = 'U' and name = 'bcp_bind_int') drop table bcp_bind_int");
	exec_sql("if exists (select 1 from sysobjects where type = 'U' and name = 'bcp_bind_str') drop table bcp_bind_str");
	exec_sql("if exists (select 1 from sysobjects where type = 'U' and name = 'bcp_bind_nstr') drop table bcp_bind_nstr");
	exec_sql("create table bcp_bind_int (x int null)");
	exec_sql("create table bcp_bind_str (x varchar(20) null)");
	exec_sql("create table bcp_bind_nstr (x nvarchar(20) null)");
	exec_sql("if exists (select 1 from sysobjects where type = 'U' and name = 'bcp_bind_dt') drop table bcp_bind_dt");
	exec_sql("if exists (select 1 from sysobjects where type = 'U' and name = 'bcp_bind_num') drop table bcp_bind_num");
	exec_sql("create table bcp_bind_dt (x datetime null)");
	exec_sql("create table bcp_bind_num (x numeric(10,2) null)");

	/* values with zero bytes inside, to check terminators are ignored */
	ti.precision = 10;
	ti.scale = 2;
	assert(dbconvert_ps(dbproc, SYBVARCHAR, (const BYTE *) "123.45", -1, SYBDECIMAL, (BYTE *) & dec_value,
			    sizeof(dec_value), &ti) > 0);
	assert(dbconvert(dbproc, SYBVARCHAR, (const BYTE *) "2026-11-10 12:00:00", -1, SYBDATETIME, (BYTE *) & dt_value,
			 sizeof(dt_value)) > 0);
	assert(memchr(&dt_value, 0, sizeof(dt_value)) != NULL);
	assert(memchr(&dec_value, 0, sizeof(dec_value)) != NULL);

	for (i = 0; i < TDS_VECTOR_SIZE(tests); ++i)
		test(&tests[i]);

	if (dbtds(dbproc) >= DBTDS_5_0)
		for (i = 0; i < TDS_VECTOR_SIZE(non_ascii_tests); ++i)
			test(&non_ascii_tests[i]);

	if (dbtds(dbproc) >= DBTDS_7_2)
		test_defaults();

	/* only Microsoft stores NVARCHAR as UTF-16 */
	if (dbtds(dbproc) >= DBTDS_7_0)
		test_conv_option(login);
	dbloginfree(login);

	test_file("bcp_bind_str", SYBINT4, &int_value, sizeof(int_value), "123456");
	test_file("bcp_bind_nstr", SYBINT4, &int_value, sizeof(int_value), "123456");
	test_file("bcp_bind_nstr", SYBFLT8, &flt_value, sizeof(flt_value), "1234");

	exec_sql("drop table bcp_bind_int");
	exec_sql("drop table bcp_bind_str");
	exec_sql("drop table bcp_bind_nstr");
	exec_sql("drop table bcp_bind_dt");
	exec_sql("drop table bcp_bind_num");

	dbexit();

	printf("%s OK\n", __FILE__);
	return 0;
}
