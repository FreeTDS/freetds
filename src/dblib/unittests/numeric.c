/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2009-2026  Frediano Ziglio */

#define MSDBLIB 1
#include "common.h"

static void
dump_addr(FILE *out, const char *msg, const void *p, size_t len)
{
	size_t n;
	if (msg)
		fprintf(out, "%s", msg);
	for (n = 0; n < len; ++n)
		fprintf(out, " %02X", ((unsigned char*) p)[n]);
	fprintf(out, "\n");
}

static void
chk(RETCODE ret, const char *msg)
{
	printf("%s: res %d\n", msg, ret);
	if (ret == SUCCEED)
		return;
	fprintf(stderr, "error: %s\n", msg);
	exit(1);
}

static void
zero_end(DBNUMERIC *num)
{
	/* 27213 == math.floor(math.log(10,256)*65536) */
	unsigned len = 4u+num->precision*27213u/65536u;
	if (num->precision < 1 || num->precision > 77)
		return;
	assert(len >= 4 && len <= sizeof(*num));
	memset(((char*) num) + len, 0, sizeof(*num) - len);
}

static int msdblib;

static void
test(int bind_type, const char *bind_name, int override_prec, int override_scale, int out_prec, int out_scale, int line)
{
	LOGINREC *login;
	DBPROCESS *dbproc;
	DBNUMERIC *num = NULL, *num2 = NULL;
	RETCODE ret;
	DBTYPEINFO ti;

	printf("*** Starting test msdblib %d bind %s prec %d scale %d out prec %d out scale %d line %d\n",
		msdblib, bind_name, override_prec, override_scale, out_prec, out_scale, line);
	chk(sql_rewind(), "sql_rewind");
	login = dblogin();

	DBSETLUSER(login, USER);
	DBSETLPWD(login, PASSWORD);
	DBSETLAPP(login, "numeric");
	dbsetmaxprocs(25);
	DBSETLHOST(login, SERVER);

	dbproc = tdsdbopen(login, SERVER, msdblib);
	dbloginfree(login);
	login = NULL;
	if (strlen(DATABASE))
		dbuse(dbproc, DATABASE);

	sql_cmd(dbproc);
	dbsqlexec(dbproc);
	while (dbresults(dbproc) != NO_MORE_RESULTS) {
		/* nop */
	}

	sql_cmd(dbproc);
	dbsqlexec(dbproc);
	while (dbresults(dbproc) != NO_MORE_RESULTS) {
		/* nop */
	}

	if (DBTDS_5_0 < DBTDS(dbproc)) {
		ret = dbcmd(dbproc,
			    "SET ARITHABORT ON;"
			    "SET CONCAT_NULL_YIELDS_NULL ON;"
			    "SET ANSI_NULLS ON;"
			    "SET ANSI_NULL_DFLT_ON ON;"
			    "SET ANSI_PADDING ON;"
			    "SET ANSI_WARNINGS ON;"
			    "SET ANSI_NULL_DFLT_ON ON;"
			    "SET CURSOR_CLOSE_ON_COMMIT ON;"
			    "SET QUOTED_IDENTIFIER ON");
		chk(ret, "dbcmd");
		ret = dbsqlexec(dbproc);
		chk(ret, "dbsqlexec");

		ret = dbcancel(dbproc);
		chk(ret, "dbcancel");
	}

	ret = dbrpcinit(dbproc, "testDecimal", 0);
	chk(ret, "dbrpcinit");

	num = (DBDECIMAL *) calloc(1, sizeof(DBDECIMAL));
	ti.scale = 5;
	ti.precision = 16;
	ret = dbconvert_ps(dbproc, SYBVARCHAR, (const BYTE *) "123.45", -1, SYBDECIMAL, (BYTE *) num, sizeof(*num), &ti);
	chk(ret > 0, "dbconvert_ps");

	ret = dbrpcparam(dbproc, "@idecimal", 0, SYBDECIMAL, -1, sizeof(DBDECIMAL), (BYTE *) num);
	chk(ret, "dbrpcparam");
	ret = dbrpcsend(dbproc);
	chk(ret, "dbrpcsend");
	ret = dbsqlok(dbproc);
	chk(ret, "dbsqlok");

	/* TODO check MS/Sybase format */
	num2 = (DBDECIMAL *) calloc(1, sizeof(DBDECIMAL));
	ti.precision = override_prec;
	ti.scale     = override_scale;
	ret = dbconvert_ps(dbproc, SYBVARCHAR, (const BYTE *) "246.9", -1, SYBDECIMAL, (BYTE *) num2, sizeof(*num2), &ti);
	chk(ret > 0, "dbconvert_ps");

	while ((ret = dbresults(dbproc)) != NO_MORE_RESULTS) {
		RETCODE row_code;

		switch (ret) {
		case SUCCEED:
			if (DBROWS(dbproc) == FAIL)
				continue;
			assert(DBROWS(dbproc) == SUCCEED);
			printf("dbrows() returned SUCCEED, processing rows\n");

			memset(num, 0, sizeof(*num));
			num->precision = out_prec  ? out_prec  : num2->precision;
			num->scale     = out_scale ? out_scale : num2->scale;
			dbbind(dbproc, 1, bind_type, 0, (BYTE *) num);

			while ((row_code = dbnextrow(dbproc)) != NO_MORE_ROWS) {
				if (row_code == REG_ROW) {
					zero_end(num);
					zero_end(num2);
					if (memcmp(num, num2, sizeof(*num)) != 0) {
						fprintf(stderr, "Failed. Output results does not match\n");
						dump_addr(stderr, "got:      ", num, sizeof(*num));
						dump_addr(stderr, "expected: ", num2, sizeof(*num2));
						exit(1);
					}
				} else {
					/* not supporting computed rows in this unit test */
					fprintf(stderr, "Failed.  Expected a row\n");
					exit(1);
				}
			}
			break;
		case FAIL:
			fprintf(stderr, "dbresults returned FAIL\n");
			exit(1);
		default:
			fprintf(stderr, "unexpected return code %d from dbresults\n", ret);
			exit(1);
		}
	}			/* while dbresults */

	sql_cmd(dbproc);
	dbsqlexec(dbproc);
	while (dbresults(dbproc) != NO_MORE_RESULTS)
		continue;

	free(num2);
	free(num);

	dbclose(dbproc);
}

#define test(a,b,c,d,e) test(a, #a, b, c, d, e, __LINE__)

static int num_syntax_errors;
static int num_overflow_errors;

static int
bcp_err_handler(DBPROCESS *dbproc, int severity, int dberr, int oserr, char *dberrstr, char *oserrstr)
{
	if (dberr == SYBECSYN) {
		++num_syntax_errors;
		return INT_CANCEL;
	}
	if (dberr == SYBECOFL) {
		++num_overflow_errors;
		return INT_CANCEL;
	}
	return syb_err_handler(dbproc, severity, dberr, oserr, dberrstr, oserrstr);
}

static void
exec_cmd(DBPROCESS *dbproc, const char *sql)
{
	chk(dbcmd(dbproc, sql), "dbcmd");
	chk(dbsqlexec(dbproc), "dbsqlexec");
	while (dbresults(dbproc) != NO_MORE_RESULTS)
		while (dbnextrow(dbproc) != NO_MORE_ROWS)
			continue;
}

/* A conversion failed for overflow must not affect following rows */
static void
test_bcp_overflow(DBPROCESS *dbproc, int type, const void *valid, const void *overflow, int len)
{
	static const char file_name[] = "numeric.dat";
	const void *const values[] = { valid, overflow, valid };
	const int fixed_len = type == SYBNUMERIC ? len : -1;
	DBINT rows, count, good;
	unsigned i;
	int use_file;

	for (use_file = 0; use_file < 2; ++use_file) {
		printf("Test overflow, type %d file %d\n", type, use_file);

		num_overflow_errors = 0;
		exec_cmd(dbproc, "truncate table bcp_numeric");
		if (use_file) {
			FILE *f = fopen(file_name, "wb");

			assert(f);
			for (i = 0; i < TDS_VECTOR_SIZE(values); ++i)
				fwrite(values[i], 1, len, f);
			fclose(f);
			chk(bcp_init(dbproc, "bcp_numeric", file_name, NULL, DB_IN), "bcp_init");
			chk(bcp_columns(dbproc, 1), "bcp_columns");
			chk(bcp_colfmt(dbproc, 1, type, 0, fixed_len, NULL, 0, 1), "bcp_colfmt");
			bcp_exec(dbproc, &rows);
			unlink(file_name);
		} else {
			chk(bcp_init(dbproc, "bcp_numeric", NULL, NULL, DB_IN), "bcp_init");
			for (i = 0; i < TDS_VECTOR_SIZE(values); ++i) {
				chk(bcp_bind(dbproc, (BYTE *) values[i], 0, -1, NULL, 0, type, 1), "bcp_bind");
				assert(bcp_sendrow(dbproc) == (i == 1 ? FAIL : SUCCEED));
			}
			bcp_done(dbproc);
		}

		count = good = -1;
		chk(dbcmd(dbproc, "select count(*), sum(case when n = 5 then 1 else 0 end) from bcp_numeric"), "dbcmd");
		chk(dbsqlexec(dbproc), "dbsqlexec");
		chk(dbresults(dbproc), "dbresults");
		dbbind(dbproc, 1, INTBIND, 0, (BYTE *) & count);
		dbbind(dbproc, 2, INTBIND, 0, (BYTE *) & good);
		assert(dbnextrow(dbproc) == REG_ROW);
		dbcancel(dbproc);

		if (count != 2 || good != 2 || num_overflow_errors != 1) {
			fprintf(stderr, "Wrong result: rows %d correct %d errors %d\n", (int) count, (int) good,
				num_overflow_errors);
			exit(1);
		}
	}
}

/* Load numerics from a file, the length of data must agree with the precision */
static void
test_bcp_file(void)
{
	static const char file_name[] = "numeric.dat";
	static const char terminator[] = "<end>";

	/* 123.45 as NUMERIC(10,2) followed by some bytes, precision and scale are replaced */
	static const unsigned char value[sizeof(DBNUMERIC)] = { 10, 2, 0, 0, 0, 0, 0x30, 0x39, 1, 2, 3 };
	static const struct
	{
		int len;
		unsigned char precision, scale;
		/* expected value, NULL if data are not valid */
		const char *expected;
	} tests[] = {
		{8, 10, 2, "123.45"},
		{sizeof(DBNUMERIC), 10, 2, "123.45"},
		{1, 10, 2, NULL},
		{5, 10, 2, NULL},
		{7, 10, 2, NULL},
		{9, 10, 2, NULL},
		{19, 10, 2, NULL},
		{sizeof(DBNUMERIC) - 1, 10, 2, NULL},
		{sizeof(DBNUMERIC) + 1, 10, 2, NULL},
		{8, 0, 0, NULL},
		{8, 78, 2, NULL},
		{sizeof(DBNUMERIC), 0, 0, NULL},
		{sizeof(DBNUMERIC), 78, 2, NULL},
		/* scale can be from 0 to precision */
		{8, 10, 0, "12345.00"},
		{8, 10, 10, "0.00"},
		{8, 10, 11, NULL},
		{sizeof(DBNUMERIC), 10, 11, NULL},
		{8, 10, 255, NULL},
	};
	/* how the length is specified */
	enum
	{ PREFIX, FIXED, TERMINATED, NUM_FORMATS };
	LOGINREC *login;
	DBPROCESS *dbproc;
	unsigned i, format;
	DBINT int_valid = 5, int_overflow = 2000000000;
	DBNUMERIC num_valid, num_overflow;
	DBTYPEINFO ti;

	login = dblogin();
	DBSETLUSER(login, USER);
	DBSETLPWD(login, PASSWORD);
	DBSETLAPP(login, "numeric");
	BCP_SETL(login, TRUE);
	dbproc = dbopen(login, SERVER);
	assert(dbproc);
	dbloginfree(login);
	if (strlen(DATABASE))
		dbuse(dbproc, DATABASE);

	/* bulk copy is not supported for older protocols */
	if (dbtds(dbproc) < DBTDS_5_0) {
		dbclose(dbproc);
		return;
	}

	dberrhandle(bcp_err_handler);
	exec_cmd(dbproc, "if exists (select 1 from sysobjects where type = 'U' and name = 'bcp_numeric') drop table bcp_numeric");
	exec_cmd(dbproc, "create table bcp_numeric (n numeric(10,2) null)");

	for (i = 0; i < TDS_VECTOR_SIZE(tests); ++i) {
		for (format = 0; format < NUM_FORMATS; ++format) {
			unsigned char data[sizeof(DBNUMERIC) + 1];
			DBINT rows = 0, count = -1;
			char str[32] = "";
			const bool valid = tests[i].expected != NULL;
			FILE *f;

			printf("Test file, length %d precision %d scale %d format %u\n", tests[i].len, tests[i].precision,
			       tests[i].scale, format);

			memset(data, 0, sizeof(data));
			memcpy(data, value, sizeof(value));
			data[0] = tests[i].precision;
			data[1] = tests[i].scale;

			f = fopen(file_name, "wb");
			assert(f);
			if (format == PREFIX)
				fputc(tests[i].len, f);
			fwrite(data, 1, tests[i].len, f);
			if (format == TERMINATED)
				fputs(terminator, f);
			fclose(f);

			num_syntax_errors = 0;
			exec_cmd(dbproc, "truncate table bcp_numeric");
			chk(bcp_init(dbproc, "bcp_numeric", file_name, NULL, DB_IN), "bcp_init");
			chk(bcp_columns(dbproc, 1), "bcp_columns");
			chk(bcp_colfmt(dbproc, 1, SYBNUMERIC, format == PREFIX ? 1 : 0, format == FIXED ? tests[i].len : -1,
				       format == TERMINATED ? (const BYTE *) terminator : NULL,
				       format == TERMINATED ? (int) strlen(terminator) : 0, 1), "bcp_colfmt");
			bcp_exec(dbproc, &rows);
			unlink(file_name);

			chk(dbcmd(dbproc, "select count(*), max(convert(varchar(30), n)) from bcp_numeric"), "dbcmd");
			chk(dbsqlexec(dbproc), "dbsqlexec");
			chk(dbresults(dbproc), "dbresults");
			dbbind(dbproc, 1, INTBIND, 0, (BYTE *) & count);
			dbbind(dbproc, 2, NTBSTRINGBIND, sizeof(str), (BYTE *) str);
			assert(dbnextrow(dbproc) == REG_ROW);
			dbcancel(dbproc);

			if (count != (valid ? 1 : 0) || num_syntax_errors != (valid ? 0 : 1)
			    || strcmp(str, valid ? tests[i].expected : "") != 0) {
				fprintf(stderr, "Wrong result: rows %d errors %d value '%s'\n", (int) count, num_syntax_errors,
					str);
				exit(1);
			}
		}
	}

	test_bcp_overflow(dbproc, SYBINT4, &int_valid, &int_overflow, sizeof(int_valid));

	memset(&num_valid, 0, sizeof(num_valid));
	memset(&num_overflow, 0, sizeof(num_overflow));
	ti.precision = 10;
	ti.scale = 1;
	chk(dbconvert_ps(dbproc, SYBVARCHAR, (const BYTE *) "5.0", -1, SYBNUMERIC, (BYTE *) & num_valid,
			 sizeof(num_valid), &ti) > 0, "dbconvert_ps");
	ti.precision = 38;
	ti.scale = 0;
	chk(dbconvert_ps(dbproc, SYBVARCHAR, (const BYTE *) "9999999999999", -1, SYBNUMERIC, (BYTE *) & num_overflow,
			 sizeof(num_overflow), &ti) > 0, "dbconvert_ps");
	test_bcp_overflow(dbproc, SYBNUMERIC, &num_valid, &num_overflow, sizeof(num_valid));

	exec_cmd(dbproc, "drop table bcp_numeric");
	dbclose(dbproc);
}

TEST_MAIN()
{
	read_login_info(argc, argv);

	dbsetversion(DBVERSION_100);
	dbinit();

	/* tests with MS behaviour */
	msdblib = 1;
	test(DECIMALBIND,    20, 10, 0, 0);
	test(NUMERICBIND,    20, 10, 0, 0);
	test(SRCDECIMALBIND, 20, 10, 0, 0);
	test(SRCNUMERICBIND, 20, 10, 0, 0);
	/* in these 2 case MS override what server returns */
	test(DECIMALBIND,    10,  4, 10, 4);
	test(NUMERICBIND,    10,  4, 10, 4);
	test(SRCDECIMALBIND, 20, 10, 10, 4);
	test(SRCNUMERICBIND, 20, 10, 10, 4);

	/* tests with Sybase behaviour */
	msdblib = 0;
	test(DECIMALBIND,    20, 10, 0, 0);
	test(NUMERICBIND,    20, 10, 0, 0);
	test(SRCDECIMALBIND, 20, 10, 0, 0);
	test(SRCNUMERICBIND, 20, 10, 0, 0);
	/* no matter what Sybase return always according to source */
	test(DECIMALBIND,    20, 10, 10, 4);
	test(NUMERICBIND,    20, 10, 10, 4);
	test(SRCDECIMALBIND, 20, 10, 10, 4);
	test(SRCNUMERICBIND, 20, 10, 10, 4);

	chk(sql_reopen("numeric_2"), "sql_reopen");

	msdblib = 1;
	/* on MS use always output */
	test(DECIMALBIND,    20,  0, 20, 0);
	test(NUMERICBIND,    19,  0, 19, 0);
	test(SRCDECIMALBIND, 18,  0, 18, 0);
	test(SRCNUMERICBIND, 17,  0, 17, 0);

	msdblib = 0;
	test(DECIMALBIND,    18,  0, 20, 0);
	test(NUMERICBIND,    18,  0, 19, 0);
	/* this is MS only and behave like MS */
	test(SRCDECIMALBIND, 18, 0, 18, 0);
	test(SRCNUMERICBIND, 17, 0, 17, 0);

	test_bcp_file();

	dbexit();

	printf("Succeed\n");
	return 0;
}

