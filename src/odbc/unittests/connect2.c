#include "common.h"

#include <freetds/utils.h>

/*
 * Test setting current "catalog" before and after connection using
 * either SQLConnect and SQLDriverConnect.
 * Also test the precedence between the different sources of the database:
 * connection string DATABASE, current catalog set before connection,
 * DSN Database and database from freetds.conf.
 */

static int failed = 0;

static void init_connect(void);

static void
init_connect(void)
{
	CHKAllocEnv(&odbc_env, "S");
	CHKAllocConnect(&odbc_conn, "S");
}

static void
normal_connect(void)
{
	CHKConnect(T(common_pwd.server), SQL_NTS, T(common_pwd.user), SQL_NTS, T(common_pwd.password), SQL_NTS, "SI");
}

static void
driver_connect(const char *conn_str)
{
	SQLTCHAR tmp[1024];
	SQLSMALLINT len;

	CHKDriverConnect(NULL, T(conn_str), SQL_NTS, tmp, TDS_VECTOR_SIZE(tmp), &len, SQL_DRIVER_NOPROMPT, "SI");
}

static void
check_dbname(const char *dbname)
{
	SQLINTEGER len;
	SQLTCHAR out[512];
	char sql[1024];

	len = sizeof(out);
	CHKGetConnectAttr(SQL_ATTR_CURRENT_CATALOG, (SQLPOINTER) out, sizeof(out), &len, "SI");

	if (strcmp(C(out), dbname) != 0) {
		fprintf(stderr, "Current database (%s) is not %s\n", C(out), dbname);
		failed = 1;
	}

	sprintf(sql, "IF DB_NAME() <> '%s' SELECT 1", dbname);
	CHKAllocStmt(&odbc_stmt, "S");
	odbc_check_no_row(sql);
	SQLFreeStmt(odbc_stmt, SQL_DROP);
	odbc_stmt = SQL_NULL_HSTMT;
}

static void
set_dbname(const char *dbname)
{
	CHKSetConnectAttr(SQL_ATTR_CURRENT_CATALOG, (SQLPOINTER) T(dbname), (SQLINTEGER) strlen(dbname) * sizeof(SQLTCHAR), "SI");
}

/* get first column of first row of a query, empty string if no rows */
static void
get_string(const char *sql, char *out, size_t out_len)
{
	SQLLEN ind;

	out[0] = 0;
	odbc_command(sql);
	if (CHKFetch("SNo") != SQL_NO_DATA) {
		CHKGetData(1, SQL_C_CHAR, out, out_len, &ind, "S");
		if (ind < 0)
			out[0] = 0;
	}
	odbc_reset_statement();
}

/* database we get from DSN and login default database, empty if unknown */
static char dsn_db[256], default_db[256];
static bool is_freetds;

/* databases the login could be able to use, depending on the server */
static const char *const candidate_dbs[] = {
	"master", "tempdb", "msdb", "sybsystemprocs", "sybsystemdb", "model", NULL
};

static bool usable_dbs[TDS_VECTOR_SIZE(candidate_dbs)];

/* detect DSN and default database and usable databases */
static void
detect_dbs(void)
{
	int i;

	init_connect();
	normal_connect();
	CHKAllocStmt(&odbc_stmt, "S");
	is_freetds = odbc_driver_is_freetds();
	get_string("SELECT DB_NAME()", dsn_db, sizeof(dsn_db));

	/* on Microsoft use SID, login name could differ (like Windows logins) */
	if (odbc_db_is_microsoft())
		get_string("SELECT dbname FROM master..syslogins WHERE sid = SUSER_SID()", default_db, sizeof(default_db));
	else
		get_string("SELECT dbname FROM master..syslogins WHERE name = SUSER_NAME()", default_db, sizeof(default_db));

	for (i = 0; candidate_dbs[i]; ++i) {
		const char *db = candidate_dbs[i];
		SQLRETURN rc = SQLSetConnectAttr(odbc_conn, SQL_ATTR_CURRENT_CATALOG, (SQLPOINTER) T(db),
						 (SQLINTEGER) strlen(db) * sizeof(SQLTCHAR));

		usable_dbs[i] = SQL_SUCCEEDED(rc);
	}
	odbc_disconnect();

	printf("DSN database is %s, default database is %s\n", dsn_db, default_db[0] ? default_db : "(unknown)");
}

/* select a usable database different from the NULL terminated list passed */
static const char *
pick_db(const char *exclude, ...)
{
	int i;

	for (i = 0; candidate_dbs[i]; ++i) {
		va_list ap;
		const char *p;
		bool excluded = false;

		if (!usable_dbs[i])
			continue;
		va_start(ap, exclude);
		for (p = exclude; p; p = va_arg(ap, const char *))
			if (strcmp(p, candidate_dbs[i]) == 0)
				excluded = true;

		va_end(ap);
		if (!excluded)
			return candidate_dbs[i];
	}
	return NULL;
}

/*
 * Connect with SQLDriverConnect, optionally setting the catalog before,
 * and check the resulting database.
 * Credentials are added to the connection string.
 */
static void
check_driver_connect(const char *catalog, const char *conn_str, const char *expected)
{
	char *tmp;

	printf("SQLDriverConnect catalog %s, connection string \"%s\", expected %s\n",
	       catalog ? catalog : "(none)", conn_str, expected);
	tmp = odbc_buf_asprintf(&odbc_buf, "%sUID=%s;PWD=%s;", conn_str, common_pwd.user, common_pwd.password);
	init_connect();
	if (catalog)
		set_dbname(catalog);
	driver_connect(tmp);
	check_dbname(expected);
	odbc_disconnect();
}

#define NOT_DISTINCT(desc) printf("Skipping %s, databases are not distinct\n", desc)

/* test precedence of current catalog, DSN and connection string */
static void
test_dsn(void)
{
	char dsn_str[1024], tmp[1024 + 64];
	const char *cat_db, *str_db;

	sprintf(dsn_str, "DSN=%s;", common_pwd.server);

	/* catalog overrides DSN */
	cat_db = pick_db(dsn_db, default_db, NULL);
	if (!cat_db) {
		NOT_DISTINCT("DSN tests");
		return;
	}
	check_driver_connect(cat_db, dsn_str, cat_db);

	/* connection string overrides catalog and DSN */
	str_db = pick_db(dsn_db, cat_db, NULL);
	if (str_db) {
		sprintf(tmp, "%sDATABASE=%s;", dsn_str, str_db);
		check_driver_connect(cat_db, tmp, str_db);
	}

	/* empty DATABASE in connection string selects login default */
	if (!default_db[0])
		return;
	sprintf(tmp, "%sDATABASE=;", dsn_str);
	if (strcmp(dsn_db, default_db) != 0)
		check_driver_connect(NULL, tmp, default_db);
	check_driver_connect(cat_db, tmp, default_db);
}

/* freetds.conf file used by the test */
#define CONF_FILE "connect2.conf"

static char *orig_freetdsconf;

/*
 * Set database in freetds.conf.
 * If FREETDSCONF is set copy that file adding a new section for our
 * server (libTDS parses all sections with the same name, last value wins).
 * Otherwise write a file with only a [global] section; libTDS keeps these
 * values while looking for our server in the other configuration files.
 */
static void
set_conf_database(const char *dbname)
{
	char buf[1024];
	size_t len;
	FILE *in, *out;

	out = fopen(CONF_FILE, "w");
	if (!out) {
		fprintf(stderr, "Error writing %s\n", CONF_FILE);
		exit(1);
	}
	if (orig_freetdsconf) {
		in = fopen(orig_freetdsconf, "r");
		if (!in) {
			fprintf(stderr, "Error reading %s\n", orig_freetdsconf);
			exit(1);
		}
		while ((len = fread(buf, 1, sizeof(buf), in)) > 0)
			fwrite(buf, 1, len, out);
		fclose(in);
		fprintf(out, "\n[%s]\n\tdatabase = %s\n", common_pwd.server, dbname);
	} else {
		fprintf(out, "[global]\n\tdatabase = %s\n", dbname);
	}
	fclose(out);

	setenv("FREETDSCONF", CONF_FILE, 1);
}

static void
restore_conf(void)
{
	if (orig_freetdsconf)
		setenv("FREETDSCONF", orig_freetdsconf, 1);
	else
		unsetenv("FREETDSCONF");
	unlink(CONF_FILE);
}

/* check if odbc.ini (or registry) was written by odbc_read_login_info */
static bool
odbc_ini_written(void)
{
	const char *s = getenv("TDSINIOVERRIDE");

	return common_pwd.driver[0] && !(s && atoi(s) == 0);
}

/* test precedence of database in freetds.conf */
static void
test_conf(void)
{
	char tmp[1024 * 2 + 64];
	const char *conf_db, *cat_db;

	conf_db = pick_db(dsn_db, default_db, NULL);
	cat_db = conf_db ? pick_db(conf_db, dsn_db, NULL) : NULL;
	if (!cat_db) {
		NOT_DISTINCT("freetds.conf tests");
		return;
	}

	if (getenv("FREETDSCONF"))
		orig_freetdsconf = xstrdup(getenv("FREETDSCONF"));
	set_conf_database(conf_db);

	/* DSN reads freetds.conf using Servername; DSN database overrides it */
	sprintf(tmp, "DSN=%s;", common_pwd.server);
	check_driver_connect(cat_db, tmp, cat_db);
	if (odbc_ini_written())
		check_driver_connect(NULL, tmp, dsn_db);

	/* without DSN Driver Manager needs the driver path */
#if !defined(_WIN32) || defined(TDS_NO_DM)
	if (common_pwd.driver[0]) {
		char srv_str[1024 * 2];
		const char *str_db;

		sprintf(srv_str, "DRIVER=%s;SERVERNAME=%s;", common_pwd.driver, common_pwd.server);

		/* freetds.conf database is used, catalog overrides it */
		check_driver_connect(NULL, srv_str, conf_db);
		check_driver_connect(cat_db, srv_str, cat_db);

		/* connection string overrides catalog and freetds.conf */
		str_db = pick_db(conf_db, cat_db, NULL);
		if (str_db) {
			sprintf(tmp, "%sDATABASE=%s;", srv_str, str_db);
			check_driver_connect(cat_db, tmp, str_db);
		}

		/* empty DATABASE in connection string selects login default */
		if (default_db[0]) {
			sprintf(tmp, "%sDATABASE=;", srv_str);
			check_driver_connect(cat_db, tmp, default_db);
		}
	}
#endif

	restore_conf();
	free(orig_freetdsconf);
	orig_freetdsconf = NULL;
}

TEST_MAIN()
{
	char tmp[1024 * 3];

	odbc_use_version3 = false;

	if (odbc_read_login_info())
		exit(1);

	/* try setting db name before connect */
	printf("SQLConnect before (master)..\n");
	init_connect();
	set_dbname("master");
	normal_connect();
	check_dbname("master");

	/* check changing db name after connection */
	printf("SQLConnect after..\n");
	set_dbname("tempdb");
	check_dbname("tempdb");

	printf("SQLConnect after not existing..\n");
	strcpy(tmp, "IDontExist");
	CHKSetConnectAttr(SQL_ATTR_CURRENT_CATALOG, (SQLPOINTER) tmp, (SQLINTEGER) strlen(tmp), "E");
	check_dbname("tempdb");

	odbc_disconnect();

	/* try setting db name before connect */
	printf("SQLConnect before (tempdb)..\n");
	init_connect();
	set_dbname("tempdb");
	normal_connect();
	check_dbname("tempdb");
	odbc_disconnect();

	/* try with connect string using DSN */
	printf("SQLDriverConnect before 1..\n");
	sprintf(tmp, "DSN=%s;UID=%s;PWD=%s;DATABASE=%s;", common_pwd.server,
		common_pwd.user, common_pwd.password, common_pwd.database);
	init_connect();
	set_dbname("master");
	driver_connect(tmp);
	check_dbname(common_pwd.database);
	odbc_disconnect();

	/* try with connect string using DSN */
	printf("SQLDriverConnect before 2..\n");
	sprintf(tmp, "DSN=%s;UID=%s;PWD=%s;", common_pwd.server, common_pwd.user, common_pwd.password);
	init_connect();
	set_dbname("tempdb");
	driver_connect(tmp);
	check_dbname("tempdb");
	odbc_disconnect();

	detect_dbs();
	test_dsn();

	/* freetds.conf is specific to FreeTDS */
	if (is_freetds)
		test_conf();

	if (failed) {
		printf("Some tests failed\n");
		return 1;
	}

	printf("Done.\n");
	return 0;
}
