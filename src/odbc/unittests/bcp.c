/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Copyright (C) 2015-2016  Richard Hughes
 * Copyright (C) 2015-2026  Frediano Ziglio
 */

#include "common.h"
#define TDSODBC_BCP
#include <odbcss.h>
#include <assert.h>

#ifdef UNICODE
typedef SQLWCHAR bcp_init_char_t;
#else
typedef char bcp_init_char_t;
#endif

struct prefixed_int {
	ODBCINT64 prefix;
	int value;
};
struct prefixed_str {
	ODBCINT64 prefix;
	char value[64];
};

/*
 * Static data for insertion
 */
static struct prefixed_int not_null_bit           = {4, 1};
static struct prefixed_str not_null_char          = {64, "a char"};
static struct prefixed_str not_null_varchar       = {64, "a varchar"};
static struct prefixed_str not_null_datetime      = {64, "2003-12-17 15:44:00.000"};
static struct prefixed_str not_null_smalldatetime = {64, "2003-12-17 15:44:00"};
static struct prefixed_str not_null_money         = {64, "12.341"};
static struct prefixed_str not_null_smallmoney    = {64, "12.34"};
static struct prefixed_str not_null_float         = {64, "12.34"};
static struct prefixed_str not_null_real          = {64, "12.34"};
static struct prefixed_str not_null_decimal       = {64, "12.34"};
static struct prefixed_str not_null_numeric       = {64, "12.34"};
static struct prefixed_int not_null_int           = {4, 1234};
static struct prefixed_int not_null_smallint      = {4, 1234};
static struct prefixed_int not_null_tinyint       = {4, 123};
static struct prefixed_str not_null_nvarchar      = {64, "a wide var"};
static ODBCINT64 null_prefix = -1;

static const char *expected[] = {
	"1",
	"a char    ","a varchar","2003-12-17 15:44:00.000","2003-12-17 15:44:00",
	"12.3410","12.3400","12.34","12.3400002","12.34","12.34",
	"1234","1234","123",
	"a wide var",
};
static const int total_cols = 29;

static const char *expected_special[] = {
	"2015-03-14 15:26:53.000",
	"2015-03-14 15:26:53.589793",
	"3.141593000",
	"3.141593",		/* MS driver has "3141593" here. Bug? Should we be bug-compatible? */
	"hello",
	"",
	"\xd3\xd4"
};

static int tds_version;

static void
cleanup(void)
{
	odbc_command("if object_id('all_types_bcp_unittest') is not null drop table all_types_bcp_unittest\n"
		     "if object_id('special_types_bcp_unittest') is not null drop table special_types_bcp_unittest\n"
		     "if object_id('large_types_bcp_unittest') is not null drop table large_types_bcp_unittest");
}

static void
init(void)
{
	cleanup();

	odbc_command("CREATE TABLE all_types_bcp_unittest ("
		"  not_null_bit                  bit NOT NULL"
		""
		", not_null_char                 char(10) NOT NULL"
		", not_null_varchar              varchar(10) NOT NULL"
		""
		", not_null_datetime             datetime NOT NULL"
		", not_null_smalldatetime        smalldatetime NOT NULL"
		""
		", not_null_money                money NOT NULL"
		", not_null_smallmoney           smallmoney NOT NULL"
		""
		", not_null_float                float NOT NULL"
		", not_null_real                 real NOT NULL"
		""
		", not_null_decimal              decimal(5,2) NOT NULL"
		", not_null_numeric              numeric(5,2) NOT NULL"
		""
		", not_null_int                  int NOT NULL"
		", not_null_smallint             smallint NOT NULL"
		", not_null_tinyint              tinyint NOT NULL"
		", not_null_nvarchar             nvarchar(10) NOT NULL"
		""
		", nullable_char                 char(10)  NULL"
		", nullable_varchar              varchar(10)  NULL"
		""
		", nullable_datetime             datetime  NULL"
		", nullable_smalldatetime        smalldatetime  NULL"
		""
		", nullable_money                money  NULL"
		", nullable_smallmoney           smallmoney  NULL"
		""
		", nullable_float                float  NULL"
		", nullable_real                 real  NULL"
		""
		", nullable_decimal              decimal(5,2)  NULL"
		", nullable_numeric              numeric(5,2)  NULL"
		""
		", nullable_int                  int  NULL"
		", nullable_smallint             smallint  NULL"
		", nullable_tinyint              tinyint  NULL"
		", nullable_nvarchar             nvarchar(10)  NULL"
		")");

	if (tds_version < 0x703)
		return;

		/* Excludes:
		 * binary
		 * image
		 * uniqueidentifier
		 * varbinary
		 * text
		 * timestamp
		 * nchar
		 * ntext
		 * nvarchar
		 */
	odbc_command("CREATE TABLE special_types_bcp_unittest ("
		"dt datetime not null,"
		"dt2 datetime2(6) not null,"
		"num decimal(19,9) not null,"
		"numstr varchar(64) not null,"
		"str nvarchar(6) not null,"
		"empty varchar(64) not null,"
		"cp varchar(64) collate SQL_Latin1_General_CP850_CI_AS not null,"
		"bitnull bit null"
		")");
}

#define VARCHAR_BIND(x) \
	bcp_bind( odbc_conn, \
		  (prefixlen == 0 ? (void*)&x.value : (void*)&x.prefix), \
		  prefixlen, (SQLINTEGER) strlen(x.value), NULL, termlen, \
		  BCP_TYPE_SQLVARCHAR, col++ )

#define INT_BIND(x) \
	bcp_bind( odbc_conn, (prefixlen == 0 ? (void*)&x.value : (void*)&x.prefix), prefixlen, \
		SQL_VARLEN_DATA, NULL, termlen, BCP_TYPE_SQLINT4,    col++ )

#define NULL_BIND(x, type) \
	bcp_bind( odbc_conn, (prefixlen == 0 ? (void*)&x.value : (void*)&null_prefix), prefixlen, \
		prefixlen == 0 ? SQL_NULL_DATA : SQL_VARLEN_DATA, NULL, termlen, type,    col++ )

static void
test_bind(int prefixlen)
{
	enum { termlen = 0 };

	RETCODE fOK;
	int col=1;

	/* non nulls */
	fOK = INT_BIND(not_null_bit);
	assert(fOK == SUCCEED);

	fOK = VARCHAR_BIND(not_null_char);
	assert(fOK == SUCCEED);
	fOK = VARCHAR_BIND(not_null_varchar);
	assert(fOK == SUCCEED);

	fOK = VARCHAR_BIND(not_null_datetime);
	assert(fOK == SUCCEED);
	fOK = VARCHAR_BIND(not_null_smalldatetime);
	assert(fOK == SUCCEED);

	fOK = VARCHAR_BIND(not_null_money);
	assert(fOK == SUCCEED);
	fOK = VARCHAR_BIND(not_null_smallmoney);
	assert(fOK == SUCCEED);

	fOK = VARCHAR_BIND(not_null_float);
	assert(fOK == SUCCEED);
	fOK = VARCHAR_BIND(not_null_real);
	assert(fOK == SUCCEED);

	fOK = VARCHAR_BIND(not_null_decimal);
	assert(fOK == SUCCEED);
	fOK = VARCHAR_BIND(not_null_numeric);
	assert(fOK == SUCCEED);

	fOK = INT_BIND(not_null_int);
	assert(fOK == SUCCEED);
	fOK = INT_BIND(not_null_smallint);
	assert(fOK == SUCCEED);
	fOK = INT_BIND(not_null_tinyint);
	assert(fOK == SUCCEED);
	fOK = VARCHAR_BIND(not_null_nvarchar);
	assert(fOK == SUCCEED);

	/* nulls */
	assert(fOK == SUCCEED);
	fOK = NULL_BIND(not_null_char, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);
	fOK = NULL_BIND(not_null_varchar, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);

	fOK = NULL_BIND(not_null_datetime, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);
	fOK = NULL_BIND(not_null_smalldatetime, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);

	fOK = NULL_BIND(not_null_money, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);
	fOK = NULL_BIND(not_null_smallmoney, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);

	fOK = NULL_BIND(not_null_float, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);
	fOK = NULL_BIND(not_null_real, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);

	fOK = NULL_BIND(not_null_decimal, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);
	fOK = NULL_BIND(not_null_numeric, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);

	fOK = NULL_BIND(not_null_int, BCP_TYPE_SQLINT4);
	assert(fOK == SUCCEED);
	fOK = NULL_BIND(not_null_smallint, BCP_TYPE_SQLINT4);
	assert(fOK == SUCCEED);
	fOK = NULL_BIND(not_null_tinyint, BCP_TYPE_SQLINT4);
	assert(fOK == SUCCEED);
	fOK = NULL_BIND(not_null_nvarchar, BCP_TYPE_SQLVARCHAR);
	assert(fOK == SUCCEED);

}

static void
set_attr(void)
{
	CHKSetConnectAttr(SQL_COPT_SS_BCP, (SQLPOINTER)SQL_BCP_ON, 0, "S");
}

static void
report_bcp_error(const char *errmsg, int line, const char *file)
{
	odbc_stmt = NULL;
	odbc_report_error(errmsg, line, file);
}

static void normal_inserts(int prefixlen);
static void normal_select(void);
static void special_inserts(void);
static void special_select(void);
static void large_inserts(void);

static const char table_name[] = "all_types_bcp_unittest";

static void
check_bind(int line, const void *varaddr, int varlen, const void *terminator, int termlen, int vartype, int table_column,
	   const char *sqlstate)
{
	RETCODE rc;
	SQLHSTMT stmt = odbc_stmt;

	rc = bcp_bind(odbc_conn, (const unsigned char *) varaddr, 0, varlen, (const unsigned char *) terminator, termlen,
		      vartype, table_column);
	if (!sqlstate) {
		if (rc != SUCCEED)
			report_bcp_error("bcp_bind", line, __FILE__);
		return;
	}
	if (rc != FAIL) {
		fprintf(stderr, "line %d: bcp_bind succeeded unexpectedly\n", line);
		exit(1);
	}
	odbc_stmt = NULL;
	odbc_read_error();
	odbc_stmt = stmt;
	if (strcmp(odbc_sqlstate, sqlstate) != 0) {
		fprintf(stderr, "line %d: wrong SQLSTATE %s, expected %s\n", line, odbc_sqlstate, sqlstate);
		exit(1);
	}
}

/* bindings rejected as data size cannot be computed (used to crash) */
static void
bind_errors(void)
{
	static const char str[] = "hello";
	static const int num = 1234;

	if (bcp_init(odbc_conn, (bcp_init_char_t *) T(table_name), NULL, NULL, BCP_DIRECTION_IN) == FAIL)
		report_bcp_error("bcp_init", __LINE__, __FILE__);

	/* NULL terminator */
	check_bind(__LINE__, &num, SQL_VARLEN_DATA, NULL, 1, BCP_TYPE_SQLINT4, 12, "HY009");
	check_bind(__LINE__, str, SQL_VARLEN_DATA, NULL, 1, BCP_TYPE_SQLVARCHAR, 3, "HY009");

	/* no length, prefix or terminator */
	check_bind(__LINE__, str, SQL_VARLEN_DATA, NULL, 0, BCP_TYPE_SQLVARCHAR, 3, "HY009");
	check_bind(__LINE__, str, SQL_VARLEN_DATA, "", 0, BCP_TYPE_SQLVARCHAR, 3, "HY009");
	check_bind(__LINE__, str, SQL_VARLEN_DATA, NULL, -1, BCP_TYPE_SQLVARCHAR, 3, "HY009");
	check_bind(__LINE__, str, SQL_VARLEN_DATA, NULL, 0, BCP_TYPE_SQLDECIMAL, 10, "HY009");

	/* fixed types do not need it */
	check_bind(__LINE__, &num, SQL_VARLEN_DATA, NULL, 0, BCP_TYPE_SQLINT4, 12, NULL);
	check_bind(__LINE__, &num, SQL_VARLEN_DATA, NULL, 0, 0, 12, NULL);

	bcp_done(odbc_conn);
}

TEST_MAIN()
{
	const char *s;

	odbc_set_conn_attr = set_attr;
	odbc_conn_additional_params = "ClientCharset=ISO-8859-1;";
	odbc_connect();

	tds_version = odbc_tds_version();

	init();

	bind_errors();

	normal_inserts(0);
	if (tds_version >= 0x703)
		special_inserts();
	normal_select();
	if (tds_version >= 0x703)
		special_select();

	odbc_command("delete from all_types_bcp_unittest");
	normal_inserts(8);
	normal_select();

	/* table syntax and data sizes are specific to Microsoft SQL Server */
	if (odbc_db_is_microsoft() && odbc_db_version_int() >= 0x09000000u)
		large_inserts();

	if ((s = getenv("BCP")) != NULL && 0 == strcmp(s, "nodrop")) {
		printf("BCP=nodrop: tables kept\n");
	} else {
		printf("Dropping tables\n");
		cleanup();
	}

	odbc_disconnect();

	printf("Done.\n");
	return 0;
}

static void
normal_inserts(int prefixlen)
{
	int i;
	int rows_sent;

	/* set up and send the bcp */
	printf("preparing to insert into %s ... ", table_name);
	if (bcp_init(odbc_conn, (bcp_init_char_t *) T(table_name), NULL, NULL, BCP_DIRECTION_IN) == FAIL)
		report_bcp_error("bcp_init", __LINE__, __FILE__);
	printf("OK\n");

	test_bind(prefixlen);

	printf("Sending same row 10 times... \n");
	for (i=0; i<10; i++)
		if (bcp_sendrow(odbc_conn) == FAIL)
			report_bcp_error("bcp_sendrow", __LINE__, __FILE__);

#if 1
	rows_sent = bcp_batch(odbc_conn);
	if (rows_sent == -1)
		report_bcp_error("bcp_batch", __LINE__, __FILE__);
#endif

	printf("OK\n");

	/* end bcp.  */
	rows_sent = bcp_done(odbc_conn);
	if (rows_sent != 0)
		report_bcp_error("bcp_done", __LINE__, __FILE__);
	else
		printf("%d rows copied.\n", rows_sent);

	printf("done\n");
}

static void
special_inserts(void)
{
	int rows_sent;
	SQL_TIMESTAMP_STRUCT timestamp;
	DBDATETIME datetime;
	SQL_NUMERIC_STRUCT numeric;
	SQLWCHAR hello[6], oo[3];

	printf("sending special types\n");
	rows_sent = 0;

	if (bcp_init(odbc_conn, (bcp_init_char_t *) T("special_types_bcp_unittest"), NULL, NULL, BCP_DIRECTION_IN) == FAIL)
		report_bcp_error("bcp_init", __LINE__, __FILE__);
	printf("OK\n");

	if (bcp_control(odbc_conn, BCPHINTSA, (void *) "TABLOCK") != SUCCEED)
		report_bcp_error("bcp_init", __LINE__, __FILE__);

	datetime.dtdays = 42075;
	datetime.dttime = 16683900;
	timestamp.year = 2015;
	timestamp.month = 3;
	timestamp.day = 14;
	timestamp.hour = 15;
	timestamp.minute = 26;
	timestamp.second = 53;
	timestamp.fraction = 589793000;
	memset(&numeric, 0, sizeof(numeric));
	numeric.precision = 19;
	numeric.scale = 6;
	numeric.sign = 1;
	numeric.val[0] = 0xd9;
	numeric.val[1] = 0xef;
	numeric.val[2] = 0x2f;
	odbc_to_sqlwchar(hello, "hello", 6);
	odbc_to_sqlwchar(oo, "\xd3\xd4", 3);
	bcp_bind(odbc_conn, (unsigned char *) &datetime, 0, sizeof(datetime), NULL, 0, BCP_TYPE_SQLDATETIME, 1);
	bcp_bind(odbc_conn, (unsigned char *) &timestamp, 0, sizeof(timestamp), NULL, 0, BCP_TYPE_SQLDATETIME2, 2);
	bcp_bind(odbc_conn, (unsigned char *) &numeric, 0, sizeof(numeric), NULL, 0, BCP_TYPE_SQLDECIMAL, 3);
	bcp_bind(odbc_conn, (unsigned char *) &numeric, 0, sizeof(numeric), NULL, 0, BCP_TYPE_SQLDECIMAL, 4);
	bcp_bind(odbc_conn, (unsigned char *) hello, 0, 10, NULL, 0, BCP_TYPE_SQLNVARCHAR, 5);
	bcp_bind(odbc_conn, (unsigned char *) "", 0, 0, NULL, 0, BCP_TYPE_SQLVARCHAR, 6);
	bcp_bind(odbc_conn, (unsigned char *) oo, 0, 4, NULL, 0, BCP_TYPE_SQLNVARCHAR, 7);
	bcp_bind(odbc_conn, (unsigned char *) &not_null_bit, 0, SQL_NULL_DATA, NULL, 0, BCP_TYPE_SQLINT4, 8);

	if (bcp_sendrow(odbc_conn) == FAIL)
		report_bcp_error("bcp_sendrow", __LINE__, __FILE__);

	rows_sent = bcp_batch(odbc_conn);
	if (rows_sent != 1)
		report_bcp_error("bcp_batch", __LINE__, __FILE__);

	printf("OK\n");

	/* end bcp.  */

	rows_sent = bcp_done(odbc_conn);
	if (rows_sent != 0)
		report_bcp_error("bcp_done", __LINE__, __FILE__);
	else
		printf("%d rows copied.\n", rows_sent);

	printf("done\n");
}

static void
normal_select(void)
{
	int ok = 1, i;

	odbc_command("select * from all_types_bcp_unittest");
	CHKFetch("SI");

	/* first columns have values */
	for (i = 0; i < TDS_VECTOR_SIZE(expected); ++i) {
		char output[128];
		SQLLEN dataSize;
		CHKGetData(i + 1, SQL_C_CHAR, output, sizeof(output), &dataSize, "S");
		if (strcmp(output, expected[i]) || dataSize <= 0) {
			fprintf(stderr, "Invalid returned col %d: '%s'!='%s'\n", i, expected[i], output);
			ok = 0;
		}
	}
	/* others are NULL */
	for (; i < total_cols; ++i) {
		char output[128];
		SQLLEN dataSize;
		CHKGetData(i + 1, SQL_C_CHAR, output, sizeof(output), &dataSize, "S");
		if (dataSize != SQL_NULL_DATA) {
			fprintf(stderr, "Invalid returned col %d: should be NULL'\n", i);
			ok = 0;
		}
	}
	if (!ok)
		exit(1);
	CHKCloseCursor("SI");
}

static void
special_select(void)
{
	int ok = 1, i;

	odbc_command("select top 1 * from special_types_bcp_unittest");
	CHKFetch("SI");
	for (i = 0; i < TDS_VECTOR_SIZE(expected_special); ++i) {
		char output[128];
		SQLLEN dataSize;
		CHKGetData(i + 1, SQL_C_CHAR, output, sizeof(output), &dataSize, "S");
		if (strcmp(output, expected_special[i]) || (dataSize <= 0 && expected_special[i][0] != '\0')) {
			fprintf(stderr, "Invalid returned col %d: '%s'!='%s'\n", i, expected_special[i], output);
			ok = 0;
		}
	}
	if (!ok)
		exit(1);
	CHKCloseCursor("SI");
}

/* fill buffer repeating a pattern */
static void
fill_pattern(char *buf, size_t len, const char *pattern)
{
	size_t i, pattern_len = strlen(pattern);

	for (i = 0; i < len; ++i)
		buf[i] = pattern[i % pattern_len];
}

static void
check_large_select(const char *cond)
{
	char sql[512];
	SQLINTEGER count = 0;

	sprintf(sql, "SELECT COUNT(*) FROM large_types_bcp_unittest WHERE %s", cond);
	odbc_command(sql);
	CHKFetch("S");
	CHKGetData(1, SQL_C_SLONG, &count, sizeof(count), NULL, "S");
	CHKCloseCursor("SI");
	if (count != 2) {
		fprintf(stderr, "Wrong data inserted, condition %s\n", cond);
		exit(1);
	}
}

/*
 * Insert data larger than the column buffer initially allocated by libTDS
 * (4 KiB). This used to write past the buffer.
 */
static void
large_inserts(void)
{
	enum
	{ CHAR_LEN = 5000, NCHAR_LEN = 3000, BIN_LEN = 6000, HEX_LEN = 7000 * 2, MAX_LEN = 100000 };
	char *vc, *nvc, *vb, *hex, *vcmax, *vbmax;
	bool has_max = tds_version >= 0x702;
	int col = 1;

	printf("sending large data\n");

	odbc_command(has_max ? "CREATE TABLE large_types_bcp_unittest ("
		     "vc varchar(8000) COLLATE Latin1_General_CI_AS not null, nvc nvarchar(4000) not null,"
		     "vb varbinary(8000) not null, hex varbinary(8000) not null,"
		     "vcmax varchar(max) not null, vbmax varbinary(max) not null)"
		     : "CREATE TABLE large_types_bcp_unittest ("
		     "vc varchar(8000) COLLATE Latin1_General_CI_AS not null, nvc nvarchar(4000) not null,"
		     "vb varbinary(8000) not null, hex varbinary(8000) not null)");

	vc = (char *) ODBC_GET(CHAR_LEN);
	nvc = (char *) ODBC_GET(NCHAR_LEN);
	vb = (char *) ODBC_GET(BIN_LEN);
	hex = (char *) ODBC_GET(HEX_LEN);
	vcmax = (char *) ODBC_GET(MAX_LEN);
	vbmax = (char *) ODBC_GET(MAX_LEN);
	fill_pattern(vc, CHAR_LEN, "0123456789");
	/* client charset is ISO-8859-1, nvarchar is converted to UCS-2 */
	fill_pattern(nvc, NCHAR_LEN, "abcdefghi\xe9");
	fill_pattern(vb, BIN_LEN, "ABCDEFGHIJ");
	/* character data converted to binary */
	fill_pattern(hex, HEX_LEN, "4142434445464748494A");
	fill_pattern(vcmax, MAX_LEN, "klmnopqrst");
	fill_pattern(vbmax, MAX_LEN, "KLMNOPQRST");

	if (bcp_init(odbc_conn, (bcp_init_char_t *) T("large_types_bcp_unittest"), NULL, NULL, BCP_DIRECTION_IN) == FAIL)
		report_bcp_error("bcp_init", __LINE__, __FILE__);

	if (bcp_bind(odbc_conn, (unsigned char *) vc, 0, CHAR_LEN, NULL, 0, BCP_TYPE_SQLVARCHAR, col++) == FAIL
	    || bcp_bind(odbc_conn, (unsigned char *) nvc, 0, NCHAR_LEN, NULL, 0, BCP_TYPE_SQLVARCHAR, col++) == FAIL
	    || bcp_bind(odbc_conn, (unsigned char *) vb, 0, BIN_LEN, NULL, 0, BCP_TYPE_SQLVARBINARY, col++) == FAIL
	    || bcp_bind(odbc_conn, (unsigned char *) hex, 0, HEX_LEN, NULL, 0, BCP_TYPE_SQLVARCHAR, col++) == FAIL)
		report_bcp_error("bcp_bind", __LINE__, __FILE__);
	if (has_max) {
		if (bcp_bind(odbc_conn, (unsigned char *) vcmax, 0, MAX_LEN, NULL, 0, BCP_TYPE_SQLVARCHAR, col++) == FAIL
		    || bcp_bind(odbc_conn, (unsigned char *) vbmax, 0, MAX_LEN, NULL, 0, BCP_TYPE_SQLVARBINARY, col++) == FAIL)
			report_bcp_error("bcp_bind", __LINE__, __FILE__);
	}

	/* send twice to check buffers are reused correctly */
	if (bcp_sendrow(odbc_conn) == FAIL || bcp_sendrow(odbc_conn) == FAIL)
		report_bcp_error("bcp_sendrow", __LINE__, __FILE__);

	if (bcp_done(odbc_conn) != 2)
		report_bcp_error("bcp_done", __LINE__, __FILE__);

	check_large_select("vc = REPLICATE(CAST('0123456789' AS VARCHAR(MAX)), 500)");
	check_large_select("nvc = REPLICATE(CAST(N'abcdefghi' + NCHAR(233) AS NVARCHAR(MAX)), 300)");
	check_large_select("vb = CAST(REPLICATE(CAST('ABCDEFGHIJ' AS VARCHAR(MAX)), 600) AS VARBINARY(MAX))");
	check_large_select("hex = CAST(REPLICATE(CAST('ABCDEFGHIJ' AS VARCHAR(MAX)), 700) AS VARBINARY(MAX))");
	if (has_max) {
		check_large_select("vcmax = REPLICATE(CAST('klmnopqrst' AS VARCHAR(MAX)), 10000)");
		check_large_select("vbmax = CAST(REPLICATE(CAST('KLMNOPQRST' AS VARCHAR(MAX)), 10000) AS VARBINARY(MAX))");
	}

	ODBC_FREE();
}
