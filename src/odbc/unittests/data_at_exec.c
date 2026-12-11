/*
 * Test Data-At-Execution (DAE) parameters.
 */

#include "common.h"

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
	SQLLEN ind;
	SQLPOINTER token = ((char *) 0) + 0xdeadbeef;

	odbc_command("CREATE TABLE #dae_integer (id INT NOT NULL PRIMARY KEY)");
	odbc_command("INSERT INTO #dae_integer VALUES (1)");

	ind = SQL_LEN_DATA_AT_EXEC(1);
	CHKPrepare(T("SELECT id FROM #dae_integer WHERE id = ?"), SQL_NTS, "S");
	CHKBindParameter(1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_INTEGER, 10, 0, token, 1, &ind, "S");
	CHKExecute("Ne");
	CHKParamData(&token, "Ne");
	CHKPutData("1", 1, "S");
	CHKParamData(&token, "S");
	CHKFetch("S");
	CHKFetch("No");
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

TEST_MAIN()
{
	odbc_connect();

	test_char_to_integer();
	test_char_to_varchar();
	test_cancel();

	odbc_disconnect();
	printf("Done.\n");
	return 0;
}
