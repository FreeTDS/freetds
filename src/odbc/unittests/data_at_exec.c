/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Copyright (C) 2026  Frediano Ziglio
 * Copyright (C) 2026  Joe Nahmias
 */

/*
 * Test Data-At-Execution (DAE) parameters.
 */

#include "common.h"

#include <ctype.h>
#include <freetds/utils/ascii.h>

/*
 * Execute the prepared statement passing a SQL_C_CHAR value for a
 * SQL_INTEGER parameter using DAE, the query must return a row.
 * Data for a SQL_INTEGER parameter cannot be sent in pieces so
 * the value is sent with a single SQLPutData().
 */
static void
execute_char_integer(const char *value)
{
	SQLLEN len = (SQLLEN) strlen(value);
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(len);
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_INTEGER, 10, 0, token, len, &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData((SQLPOINTER) value, len, "S");

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	CHKFreeStmt(SQL_CLOSE, "S");
}

/*
 * PDO_ODBC binds integer parameters using:
 *
 *   ValueType      = SQL_C_CHAR
 *   ParameterType  = SQL_INTEGER
 *   ColumnSize     = 10
 *   DecimalDigits  = 0
 *   StrLen_or_Ind  = SQL_LEN_DATA_AT_EXEC(1)
 *
 * SQLExecute() should return SQL_NEED_DATA, after which the
 * application supplies the parameter via SQLParamData()/SQLPutData().
 */
static void
test_char_to_integer(void)
{
	odbc_command("CREATE TABLE #dae_integer (id INT NOT NULL PRIMARY KEY)");
	odbc_command("INSERT INTO #dae_integer VALUES (1)");
	odbc_command("INSERT INTO #dae_integer VALUES (1234)");
	odbc_command("INSERT INTO #dae_integer VALUES (-2147483648)");

	CHKPrepare(T("SELECT id FROM #dae_integer WHERE id = ?"), SQL_NTS, "S");
	execute_char_integer("1");

	/* Executing again must not retain data from the previous execution. */
	execute_char_integer("1234");

	/*
	 * SQL_LEN_DATA_AT_EXEC describes the source data, not the converted
	 * value, 11 characters are converted to a four-byte integer.
	 */
	execute_char_integer("-2147483648");

	/* Rebind after SQL_RESET_PARAMS. */
	CHKFreeStmt(SQL_RESET_PARAMS, "S");
	execute_char_integer("1234");
	odbc_reset_statement();

	odbc_command("DROP TABLE #dae_integer");
}

/*
 * Verify that SQL_C_CHAR input can be supplied to an SQL_VARCHAR
 * parameter through the Data-At-Execution protocol.
 */
static void
test_char_to_varchar(void)
{
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(4);
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	odbc_command("CREATE TABLE #dae_varchar (vc VARCHAR(20) NOT NULL)");
	odbc_command("INSERT INTO #dae_varchar VALUES ('test')");

	CHKPrepare(T("SELECT vc FROM #dae_varchar WHERE vc = ?"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0, token, 4, &ind, "S");
	CHKExecute("Ne");

	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}
	CHKPutData("test", 4, "S");

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();

	odbc_command("DROP TABLE #dae_varchar");
}

/*
 * SQLCancel must terminate the incomplete DAE operation. The
 * statement must then be reusable without retaining partial data
 * from the canceled execution.
 */
static void
test_cancel(void)
{
	SQLLEN ind;
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	odbc_command("CREATE TABLE #dae_cancel (id INT NOT NULL PRIMARY KEY)");
	odbc_command("INSERT INTO #dae_cancel VALUES (1234)");

	CHKPrepare(T("SELECT id FROM #dae_cancel WHERE id = ?"), SQL_NTS, "S");

	ind = SQL_LEN_DATA_AT_EXEC(4);
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_INTEGER, 10, 0, token, 4, &ind, "S");

	/* Send some data and leave the execution incomplete. */
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData("12", 2, "S");

	/*
	 * SQLCancel must abandon the incomplete execution. The ODBC
	 * contract permits SQLExecute to be called again afterward.
	 */
	CHKCancel("S");

	/*
	 * Execute the same prepared statement again with a complete value.
	 * Data for a SQL_INTEGER parameter cannot be sent in pieces, so
	 * if the previous data were retained this would fail.
	 */
	CHKExecute("Ne");
	returned_token = NULL;
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData("1234", 4, "S");

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();

	odbc_command("DROP TABLE #dae_cancel");
}

/*
 * Check that converting a SQL_C_CHAR DAE value to SQL_INTEGER fails
 * with the given SQLSTATE. Data for a SQL_INTEGER parameter cannot be
 * sent in pieces so the value is sent with a single SQLPutData().
 * MS ODBC Driver 17 reports the error at SQLParamData, FreeTDS and
 * the legacy MS driver at SQLPutData.
 */
static void
check_char_integer_error(const char *value, const char *expected_state)
{
	SQLLEN len = (SQLLEN) strlen(value);
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(len);
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;
	SQLRETURN rc;

	CHKPrepare(T("SELECT 1 WHERE ? = 0"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_INTEGER, 10, 0, token, len, &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	rc = CHKPutData((SQLPOINTER) value, len, "SE");
	if (rc == SQL_SUCCESS)
		CHKParamData(&returned_token, "E");
	odbc_read_error();
	if (strcmp(odbc_sqlstate, expected_state) != 0) {
		fprintf(stderr, "Expected %s converting '%s' to integer, got %s: %s\n", expected_state, value, odbc_sqlstate,
			odbc_err);
		exit(1);
	}
	odbc_reset_statement();
}

/* Errors converting character data to integer. */
static void
test_conversion_errors(void)
{
	/* An empty string, explicitly not SQL_NULL_DATA, is not a valid integer. */
	check_char_integer_error("", "22018");

	/* invalid character data */
	check_char_integer_error("12x", "22018");

	/* out of SQL_INTEGER range */
	check_char_integer_error("2147483648", "22003");
	check_char_integer_error("-2147483649", "22003");
}

/*
 * Hexadecimal text sent to a binary parameter in pieces.
 * FreeTDS also accepts pieces split in the middle of a byte while
 * MS drivers ignore the odd digit.
 */
static void
test_hex_binary(void)
{
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(4);
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	CHKPrepare(T("SELECT 1 WHERE ? = 0xABCD"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARBINARY, 2, 0, token, 4, &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	if (odbc_driver_is_freetds()) {
		CHKPutData("A", 1, "S");
		CHKPutData("BC", 2, "S");
		CHKPutData("D", 1, "S");
	} else {
		CHKPutData("AB", 2, "S");
		CHKPutData("CD", 2, "S");
	}

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();
}

/*
 * Verify that SQLCancel clears an incomplete hexadecimal byte
 * before the next execution of the same prepared statement.
 */
static void
test_hex_cancel_nibble(void)
{
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(2);
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	/* Odd-nibble retention is specific to FreeTDS. */
	if (!odbc_driver_is_freetds())
		return;

	CHKPrepare(T("SELECT 1 WHERE ? = 0x12"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARBINARY, 1, 0, token, 2, &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected initial hex token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}
	CHKPutData("A", 1, "S");
	CHKCancel("S");

	/* The pending A must not affect the next execution's 0x12. */
	CHKExecute("Ne");
	returned_token = NULL;
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected repeated hex token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}
	CHKPutData("12", 2, "S");
	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();
}

/* Verify that normal parameter completion discards an unmatched hex nibble. */
static void
test_hex_complete_nibble(void)
{
	SQLLEN ind1 = SQL_LEN_DATA_AT_EXEC(3);
	SQLLEN ind2 = SQL_LEN_DATA_AT_EXEC(4);
	char token_value1, token_value2;
	SQLPOINTER token1 = &token_value1;
	SQLPOINTER token2 = &token_value2;
	SQLPOINTER returned_token = NULL;

	/* Microsoft drivers handle incomplete hexadecimal pairs differently. */
	if (!odbc_driver_is_freetds())
		return;

	CHKPrepare(T("SELECT 1 WHERE ? = 0xAB AND ? = 0x1234"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARBINARY, 2, 0, token1, 3, &ind1, "S");
	CHKBindParameter(2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARBINARY, 2, 0, token2, 4, &ind2, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token1) {
		fprintf(stderr, "Unexpected first hex token: expected %p, got %p\n", token1, returned_token);
		exit(1);
	}
	CHKPutData("AB", 2, "S");
	CHKPutData("C", 1, "S");

	/* Completing the first parameter must clear its pending C nibble. */
	returned_token = NULL;
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token2) {
		fprintf(stderr, "Unexpected second hex token: expected %p, got %p\n", token2, returned_token);
		exit(1);
	}
	CHKPutData("12", 2, "S");
	CHKPutData("34", 2, "S");
	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();
}

/* SQL_NUMERIC_STRUCT cannot be sent in pieces. */
static void
test_numeric_pieces(void)
{
	SQL_NUMERIC_STRUCT value;
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(sizeof(value));
	const SQLLEN first_length = sizeof(value) / 2;
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	memset(&value, 0, sizeof(value));
	value.precision = 18;
	value.scale = 0;
	value.sign = 1;
	value.val[0] = 1;

	CHKPrepare(T("SELECT 1 WHERE ? = 1"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_NUMERIC, SQL_NUMERIC, 18, 0, token, sizeof(value), &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData(&value, first_length, "S");
	CHKPutData((char *) &value + first_length, sizeof(value) - first_length, "E");
	odbc_read_error();
	if (strcmp(odbc_sqlstate, "HY019") != 0) {
		fprintf(stderr, "Expected HY019 for numeric sent in pieces, got %s: %s\n", odbc_sqlstate, odbc_err);
		exit(1);
	}
	odbc_reset_statement();
}

/* Binary data sent in pieces to a binary parameter. */
static void
test_varbinary(void)
{
	const unsigned char value[] = { 0x01, 0x23, 0x45, 0x67 };
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(sizeof(value));
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	CHKPrepare(T("SELECT 1 WHERE ? = 0x01234567"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_VARBINARY, sizeof(value), 0, token, sizeof(value), &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData((SQLPOINTER) value, 2, "S");
	CHKPutData((SQLPOINTER) (value + 2), 2, "S");

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();
}

/* Wide character data sent in pieces to a wide character parameter. */
static void
test_wvarchar(void)
{
	SQLWCHAR value[] = {
		(SQLWCHAR) 'A',
		(SQLWCHAR) 'B',
		(SQLWCHAR) 'C',
		(SQLWCHAR) 'D'
	};
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(sizeof(value));
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	CHKPrepare(T("SELECT 1 WHERE ? = N'ABCD'"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR, 4, 0, token, sizeof(value), &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData(value, 2 * sizeof(SQLWCHAR), "S");
	CHKPutData(value + 2, 2 * sizeof(SQLWCHAR), "S");

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();
}

/*
 * A native SQLINTEGER bound as SQL_C_LONG can be supplied to an
 * SQL_INTEGER parameter using Data-At-Execution.
 */
static void
test_long_to_integer(void)
{
	SQLINTEGER value = 1;
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(sizeof(value));
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	odbc_command("CREATE TABLE #dae_integer_long (id INT NOT NULL PRIMARY KEY)");
	odbc_command("INSERT INTO #dae_integer_long VALUES (1)");

	CHKPrepare(T("SELECT id FROM #dae_integer_long WHERE id = ?"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_LONG, SQL_INTEGER, 10, 0, token, sizeof(value), &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData(&value, sizeof(value), "S");

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();

	odbc_command("DROP TABLE #dae_integer_long");
}

/* Multiple DAE parameters requiring conversion are supplied in sequence. */
static void
test_multiple_params(void)
{
	SQLLEN ind1 = SQL_LEN_DATA_AT_EXEC(4), ind2 = SQL_LEN_DATA_AT_EXEC(4);
	char token_value1, token_value2;
	SQLPOINTER token1 = &token_value1;
	SQLPOINTER token2 = &token_value2;
	SQLPOINTER returned_token = NULL;

	CHKPrepare(T("SELECT 1 WHERE ? = 1234 AND ? = 5678"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_INTEGER, 10, 0, token1, 4, &ind1, "S");
	CHKBindParameter(2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_INTEGER, 10, 0, token2, 4, &ind2, "S");
	CHKExecute("Ne");

	CHKParamData(&returned_token, "Ne");
	if (returned_token != token1) {
		fprintf(stderr, "Unexpected first parameter token: expected %p, got %p\n", token1, returned_token);
		exit(1);
	}
	CHKPutData("1234", 4, "S");

	returned_token = NULL;
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token2) {
		fprintf(stderr, "Unexpected second parameter token: expected %p, got %p\n", token2, returned_token);
		exit(1);
	}
	CHKPutData("5678", 4, "S");

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();
}

/* Verify errors for mixing NULL and data in either order. */
static void
check_null_data_mix(bool null_first)
{
	SQLLEN ind = SQL_DATA_AT_EXEC;
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;
	const char *ordering = null_first ? "NULL then data" : "data then NULL";
	const char *expected_state = "HY020";

	CHKPrepare(T("SELECT 1 WHERE ? = 'test'"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 10, 0, token, 4, &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected token for %s: expected %p, got %p\n", ordering, token, returned_token);
		exit(1);
	}

	if (null_first) {
		CHKPutData(NULL, SQL_NULL_DATA, "S");
		CHKPutData("test", 4, "E");
	} else {
		CHKPutData("test", 4, "S");
		CHKPutData(NULL, SQL_NULL_DATA, "E");
	}
	odbc_read_error();

	/*
	 * unixODBC refuses NULL after data by itself, without calling the
	 * driver. In all other cases (no driver manager, Windows, iODBC)
	 * the error comes from the driver.
	 */
	if (!null_first && odbc_dm_is_unixodbc())
		expected_state = "HY011";
	if (strcmp(odbc_sqlstate, expected_state) != 0) {
		fprintf(stderr, "Expected %s for %s, got %s: %s\n", expected_state, ordering, odbc_sqlstate, odbc_err);
		exit(1);
	}
	CHKCancel("S");
	odbc_reset_statement();
}

static void
test_null_data_mix(void)
{
	check_null_data_mix(true);
	check_null_data_mix(false);
}

/*
 * SQL_NULL_DATA supplied through SQLPutData() is sent as NULL, not
 * converted or sent as an empty value.
 */
static void
test_null(void)
{
	SQLLEN ind1 = SQL_LEN_DATA_AT_EXEC(0), ind2 = SQL_LEN_DATA_AT_EXEC(0);
	char token_value1, token_value2;
	SQLPOINTER token1 = &token_value1;
	SQLPOINTER token2 = &token_value2;
	SQLPOINTER returned_token = NULL;

	odbc_command("CREATE TABLE #dae_null (i INT NULL, v VARCHAR(10) NULL)");

	CHKPrepare(T("INSERT INTO #dae_null VALUES (?, ?)"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_INTEGER, 10, 0, token1, 0, &ind1, "S");
	CHKBindParameter(2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 10, 0, token2, 0, &ind2, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token1) {
		fprintf(stderr, "Unexpected first parameter token: expected %p, got %p\n", token1, returned_token);
		exit(1);
	}
	CHKPutData(NULL, SQL_NULL_DATA, "S");

	returned_token = NULL;
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token2) {
		fprintf(stderr, "Unexpected second parameter token: expected %p, got %p\n", token2, returned_token);
		exit(1);
	}
	CHKPutData(NULL, SQL_NULL_DATA, "S");

	CHKParamData(&returned_token, "S");
	odbc_reset_statement();

	CHKExecDirect(T("SELECT 1 FROM #dae_null WHERE i IS NULL AND v IS NULL"), SQL_NTS, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();

	odbc_command("DROP TABLE #dae_null");
}

/* SQL_C_WCHAR data converted to SQL_INTEGER. */
static void
test_wchar_to_integer(void)
{
	SQLWCHAR value[] = {
		(SQLWCHAR) '1',
		(SQLWCHAR) '2',
		(SQLWCHAR) '3',
		(SQLWCHAR) '4'
	};
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(sizeof(value));
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	CHKPrepare(T("SELECT 1 WHERE ? = 1234"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_INTEGER, 10, 0, token, sizeof(value), &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData(value, sizeof(value), "S");

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();
}

/*
 * Execute query passing a C structure with DAE, the query must
 * return a row. Structures cannot be sent in pieces so the value
 * is sent with a single SQLPutData().
 */
static void
check_struct_parameter(SQLSMALLINT c_type, SQLSMALLINT sql_type, SQLULEN column_size, SQLSMALLINT scale,
		       const void *value, SQLLEN value_size, const char *query)
{
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(value_size);
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;

	CHKPrepare(T(query), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, c_type, sql_type, column_size, scale, token, value_size, &ind, "S");

	/*
	 * MS drivers take precision and scale of SQL_C_NUMERIC from
	 * the application descriptor, not from the structure.
	 */
	if (c_type == SQL_C_NUMERIC) {
		SQLHDESC apd;

		CHKGetStmtAttr(SQL_ATTR_APP_PARAM_DESC, &apd, sizeof(apd), NULL, "S");
		CHKSetDescField(apd, 1, SQL_DESC_TYPE, TDS_INT2PTR(SQL_C_NUMERIC), 0, "S");
		CHKSetDescField(apd, 1, SQL_DESC_PRECISION, TDS_INT2PTR(column_size), 0, "S");
		CHKSetDescField(apd, 1, SQL_DESC_SCALE, TDS_INT2PTR(scale), 0, "S");
		CHKSetDescField(apd, 1, SQL_DESC_DATA_PTR, token, 0, "S");
	}

	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData((SQLPOINTER) value, value_size, "S");

	CHKParamData(&returned_token, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();
}

/* Check for the legacy MS "SQL Server" driver, it does not support DATE and TIME. */
static bool
driver_is_ms_legacy(void)
{
	char buf[64];
	SQLSMALLINT len;

	buf[0] = 0;
	CHKGetInfoMB(SQL_DRIVER_NAME, buf, sizeof(buf), &len, "S");
	return strcmp(tds_ascii_strupr(buf), "SQLSRV32.DLL") == 0;
}

/* ODBC C structures converted before being sent. */
static void
test_struct_conversions(void)
{
	SQL_NUMERIC_STRUCT numeric_value;
	DATE_STRUCT date_value;
	TIME_STRUCT time_value;
	TIMESTAMP_STRUCT timestamp_value;

	/*
	 * SQL_NUMERIC_STRUCT stores the unscaled integer in little-endian
	 * order. 123.45 is represented as the integer 12345 with scale 2.
	 */
	memset(&numeric_value, 0, sizeof(numeric_value));
	numeric_value.precision = 5;
	numeric_value.scale = 2;
	numeric_value.sign = 1;
	numeric_value.val[0] = 0x39;
	numeric_value.val[1] = 0x30;
	check_struct_parameter(SQL_C_NUMERIC, SQL_NUMERIC, 5, 2, &numeric_value, sizeof(numeric_value),
			       "SELECT 1 WHERE ? = CAST('123.45' AS NUMERIC(5,2))");

	/* DATE, TIME and DATETIME2 are available since SQL Server 2008 and TDS 7.3 */
	if (!odbc_db_is_microsoft() || odbc_db_version_int() < 0x0a000000u || odbc_tds_version() < 0x703 || driver_is_ms_legacy())
		return;

	date_value.year = 2026;
	date_value.month = 11;
	date_value.day = 19;
	check_struct_parameter(SQL_C_TYPE_DATE, SQL_TYPE_DATE, 10, 0, &date_value, sizeof(date_value),
			       "SELECT 1 WHERE ? = CAST('2026-11-19' AS DATE)");

	time_value.hour = 17;
	time_value.minute = 30;
	time_value.second = 45;
	check_struct_parameter(SQL_C_TYPE_TIME, SQL_TYPE_TIME, 8, 0, &time_value, sizeof(time_value),
			       "SELECT 1 WHERE ? = CAST('17:30:45' AS TIME(0))");

	memset(&timestamp_value, 0, sizeof(timestamp_value));
	timestamp_value.year = 2026;
	timestamp_value.month = 11;
	timestamp_value.day = 19;
	timestamp_value.hour = 17;
	timestamp_value.minute = 30;
	timestamp_value.second = 45;
	check_struct_parameter(SQL_C_TYPE_TIMESTAMP, SQL_TYPE_TIMESTAMP, 19, 0, &timestamp_value, sizeof(timestamp_value),
			       "SELECT 1 WHERE ? = CAST('2026-11-19 17:30:45' AS DATETIME2(0))");
}

/*
 * SQL_C_BINARY data sent in pieces to a SQL_LONGVARCHAR parameter
 * keeps the original bytes, it is not expanded to hexadecimal text.
 */
static void
test_binary_to_text(void)
{
	const unsigned char value[] = {
		(unsigned char) 'A',
		(unsigned char) 'B',
		(unsigned char) 'C',
		(unsigned char) 'D'
	};
	SQLLEN ind = SQL_LEN_DATA_AT_EXEC(sizeof(value));
	char token_value;
	SQLPOINTER token = &token_value;
	SQLPOINTER returned_token = NULL;
	ODBC_BUF *odbc_buf = NULL;

	odbc_command(odbc_buf_asprintf(&odbc_buf,
				       "CREATE TABLE #dae_binary_text (t TEXT%s NULL)",
				       test_text_collate(odbc_db_is_microsoft(), "TEXT")
		     ));

	CHKPrepare(T("INSERT INTO #dae_binary_text VALUES (?)"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_LONGVARCHAR, sizeof(value), 0, token, sizeof(value), &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&returned_token, "Ne");
	if (returned_token != token) {
		fprintf(stderr, "Unexpected parameter token: expected %p, got %p\n", token, returned_token);
		exit(1);
	}

	CHKPutData((SQLPOINTER) value, 2, "S");
	CHKPutData((SQLPOINTER) (value + 2), 2, "S");

	CHKParamData(&returned_token, "S");
	odbc_reset_statement();

	/* text cannot be compared directly */
	CHKExecDirect(T("SELECT 1 FROM #dae_binary_text WHERE CONVERT(VARCHAR(10), t) = 'ABCD'"), SQL_NTS, "S");
	CHKFetch("S");
	CHKFetch("No");
	odbc_reset_statement();

	odbc_command("DROP TABLE #dae_binary_text");
	ODBC_FREE();
}

TEST_MAIN()
{
	odbc_connect();

	printf("Testing char_to_integer...\n");
	test_char_to_integer();
	printf("Testing char_to_varchar...\n");
	test_char_to_varchar();
	printf("Testing cancel...\n");
	test_cancel();
	printf("Testing conversion_errors...\n");
	test_conversion_errors();
	printf("Testing hex_binary...\n");
	test_hex_binary();
	printf("Testing hex_cancel_nibble...\n");
	test_hex_cancel_nibble();
	printf("Testing hex_complete_nibble...\n");
	test_hex_complete_nibble();
	printf("Testing numeric_pieces...\n");
	test_numeric_pieces();
	printf("Testing varbinary...\n");
	test_varbinary();
	printf("Testing wvarchar...\n");
	test_wvarchar();
	printf("Testing long_to_integer...\n");
	test_long_to_integer();
	printf("Testing multiple_params...\n");
	test_multiple_params();
	printf("Testing null...\n");
	test_null();
	printf("Testing null_data_mix...\n");
	test_null_data_mix();
	printf("Testing wchar_to_integer...\n");
	test_wchar_to_integer();
	printf("Testing struct_conversions...\n");
	test_struct_conversions();
	printf("Testing binary_to_text...\n");
	test_binary_to_text();

	odbc_disconnect();
	printf("Done.\n");
	return 0;
}
