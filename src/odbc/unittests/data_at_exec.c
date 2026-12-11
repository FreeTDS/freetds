/*
 * Test Data-At-Execution (DAE) parameters.
 */

#include "common.h"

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

TEST_MAIN()
{
	odbc_connect();

	test_char_to_integer();
	test_char_to_varchar();
	test_cancel();
	test_conversion_errors();
	test_hex_binary();
	test_numeric_pieces();
	test_varbinary();
	test_wvarchar();
	test_long_to_integer();
	test_multiple_params();

	odbc_disconnect();
	printf("Done.\n");
	return 0;
}
