/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Copyright (C) 2022  Szilard Parrag
 * Copyright (C) 2023-2026  Frediano Ziglio
 * Copyright (C) 2026  Matt McNabb
 */

#include "common.h"
#include <assert.h>
#include "freetds/odbc.h"


static void
assert_equal_dstr(DSTR a, const char *b)
{
	assert(b && strcmp(tds_dstr_cstr(&a), b)==0);
}

static void
assert_equal_str(TDS_PARSED_PARAM param, const char *b)
{
	/* printf("param %.*s b %s\n", (int) param.len, param.p, b); */
	if (b && strlen(b) == param.len && strncmp(param.p, b, param.len) == 0)
		return;

	if (!b)
		b = "(null)";

	fprintf(stderr, "(%d) \"%s\"\n", (int) strlen(b), b);
	fprintf(stderr, "(%d) \"%.*s\"\n", (int) param.len, (int) param.len, param.p);
	assert(!"Strings differ.");
}

typedef void check_func_t(TDSLOGIN * login, TDS_PARSED_PARAM * parsed_params);

static void
test_common(const char *name, const char *connect_string, check_func_t *check_func)
{
	TDSLOGIN *login;
	TDS_ERRS errs = {0};
	TDSLOCALE *locale;
	TDS_PARSED_PARAM parsed_params[ODBC_PARAM_SIZE];

	const char *connect_string_end = connect_string + strlen(connect_string);
	login = tds_alloc_login(false);
	if (!tds_set_language(login, "us_english")) {
		fprintf(stderr, "Error setting language in test '%s'\n", name);
		exit(1);
	}
	locale = tds_alloc_locale();
	login = tds_init_login(login, locale);

	odbc_errs_reset(&errs);

	if (!odbc_parse_connect_string(&errs, connect_string, connect_string_end, login, NULL, parsed_params)) {
		assert(errs.num_errors > 0);
		if (check_func) {
			fprintf(stderr, "Error parsing string in test '%s'\n", name);
			exit(1);
		}
	} else {
		assert(errs.num_errors == 0);
		assert(check_func != NULL);
		check_func(login, parsed_params);
	}

	odbc_errs_reset(&errs);
	tds_free_login(login);
	tds_free_locale(locale);
}

#define CHECK(name, s) \
	static void name ## _check(TDSLOGIN *login, TDS_PARSED_PARAM *parsed_params); \
	static void name(void) { \
		static const char connect_string[] = s; \
		test_common(#name, connect_string, name ## _check); \
	} \
	static void name ## _check(TDSLOGIN *login TDS_UNUSED, TDS_PARSED_PARAM *parsed_params)

#define CHECK_ERROR(name, s) \
	static void name(void) { \
		static const char connect_string[] = s; \
		test_common(#name, connect_string, NULL); \
	}

CHECK(simple_string,
	"DRIVER=libtdsodbc.so;SERVER=127.0.0.1;PORT=1337;UID=test_username;PWD=test_password;DATABASE=test_db;"
	"ClientCharset=UTF-8;")
{
	assert_equal_str(parsed_params[ODBC_PARAM_UID], "test_username");
	assert_equal_dstr(login->server_name, "127.0.0.1");
	assert_equal_dstr(login->password, "test_password");
	assert_equal_str(parsed_params[ODBC_PARAM_PWD], "test_password");
	assert(login->port == 1337);
}

CHECK(simple_escaped_string,
	"DRIVER={libtdsodbc.so};SERVER={127.0.0.1};PORT={1337};UID={test_username};PWD={test_password};DATABASE={test_db};"
	"ClientCharset={UTF-8};")
{
	assert_equal_str(parsed_params[ODBC_PARAM_UID], "{test_username}");
	assert_equal_dstr(login->server_name, "127.0.0.1");
	assert_equal_dstr(login->password, "test_password");
	assert_equal_str(parsed_params[ODBC_PARAM_PWD], "{test_password}");
	assert(login->port == 1337);
}

CHECK(test_special_symbols,
	"DRIVER={libtdsodbc.so};SERVER={127.0.0.1};PORT={1337};UID={test_username};PWD={[]{}}(),;?*=!@};DATABASE={test_db};"
	"ClientCharset={UTF-8};")
{
	assert_equal_str(parsed_params[ODBC_PARAM_UID], "{test_username}");
	assert_equal_dstr(login->server_name, "127.0.0.1");
	assert_equal_dstr(login->password, "[]{}(),;?*=!@");
	assert_equal_str(parsed_params[ODBC_PARAM_PWD], "{[]{}}(),;?*=!@}");
	assert(login->port == 1337);
}

CHECK(password_contains_curly_braces,
	"DRIVER={libtdsodbc.so};SERVER={127.0.0.1};PORT={1337};UID={test_username};PWD={test{}}_password};DATABASE={test_db};"
	"ClientCharset={UTF-8};")
{
	assert_equal_str(parsed_params[ODBC_PARAM_UID], "{test_username}");
	assert_equal_dstr(login->server_name, "127.0.0.1");
	assert_equal_dstr(login->password, "test{}_password");
	assert_equal_str(parsed_params[ODBC_PARAM_PWD], "{test{}}_password}");
	assert(login->port == 1337);
}

CHECK(password_contains_curly_braces_and_separator,
	"DRIVER={libtdsodbc.so};SERVER={127.0.0.1};PORT={1337};UID={test_username};PWD={test{}};_password};DATABASE={test_db};"
	"ClientCharset={UTF-8};")
{
	assert_equal_str(parsed_params[ODBC_PARAM_UID], "{test_username}");
	assert_equal_dstr(login->server_name, "127.0.0.1");
	assert_equal_dstr(login->password, "test{};_password");
	assert_equal_str(parsed_params[ODBC_PARAM_PWD], "{test{}};_password}");
	assert(login->port == 1337);
}

CHECK(password_bug_report,
	"Driver=FreeTDS;Server=1.2.3.4;Port=1433;Database=test;uid=test_user;pwd={p@ssw0rd}")
{
	assert_equal_str(parsed_params[ODBC_PARAM_UID], "test_user");
	assert_equal_dstr(login->server_name, "1.2.3.4");
	assert_equal_dstr(login->password, "p@ssw0rd");
	assert_equal_str(parsed_params[ODBC_PARAM_PWD], "{p@ssw0rd}");
	assert(login->port == 1433);
}

/* unfinished "pwd", the "Port" before "pwd" is to reveal a leak */
CHECK_ERROR(unfinished,
	"Driver=FreeTDS;Server=1.2.3.4;Port=1433;pwd={p@ssw0rd")

CHECK(datetime_formats,
	"Driver=FreeTDS;Server=1.2.3.4;Port=1433;Database=test;uid=test_user;pwd=xxxx;TIMEFMT=%H:%M:%S;DATEFMT=%Y-%m-%d;DATETIMEFMT={==%Y%m%d;%H%M%S==}")
{
	assert_equal_str(parsed_params[ODBC_PARAM_DateFmt], "%Y-%m-%d");
	assert_equal_str(parsed_params[ODBC_PARAM_TimeFmt], "%H:%M:%S");
	assert_equal_str(parsed_params[ODBC_PARAM_DateTimeFmt], "{==%Y%m%d;%H%M%S==}");
}

TEST_MAIN()
{
	simple_string();

	simple_escaped_string();

	password_contains_curly_braces();

	test_special_symbols();

	password_contains_curly_braces_and_separator();

	password_bug_report();

	unfinished();

	datetime_formats();

	return 0;
}
