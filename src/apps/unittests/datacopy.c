/* FreeTDS - Library of routines accessing Sybase and Microsoft databases
 * Copyright (C) 2026  Frediano Ziglio
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 59 Temple Place - Suite 330,
 * Boston, MA 02111-1307, USA.
 */


/**
 * This tests execute some command using tsql and datacopy to check behaviour
 */

#include "common.h"

#if HAVE_STRING_H
#include <string.h>
#endif /* HAVE_STRING_H */

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include <freetds/sysdep_private.h>
#include <freetds/replacements.h>

static bool
read_login_info(void)
{
	return read_login_info_base(&common_pwd, DEFAULT_PWD_PATH) != NULL;
}

static void
cleanup(void)
{
	unlink(output_fn());
	unlink(input_fn());
}

/* add an option specifying a table, in the form server/username/password/database/table */
static char *
add_table(char *dest, char *const dest_end, const char *option, const char *table)
{
	char arg[1024];
	int len = snprintf(arg, sizeof(arg), "%s/%s/%s/%s/%s", common_pwd.server, common_pwd.user,
			   common_pwd.password, common_pwd.database, table);

	assert(len > 0 && (size_t) len < sizeof(arg));
	dest = add_string(dest, dest_end, option);
	return quote_arg(dest, dest_end, arg);
}

static void
datacopy(const char *options)
{
	char cmd[2048];
	char *const end = cmd + sizeof(cmd) - 1;
	char *p;

	strcpy(cmd, VMS_APP_EXE_INVOKE "datacopy" EXE_SUFFIX " ");
	p = strchr(cmd, 0);
	p = add_string(p, end, options);
	p = add_table(p, end, " -S ", "datacopy_src");
	p = add_table(p, end, " -D ", "datacopy_dst");
	*p = 0;
	printf("Executing: %s\n", cmd);
	if (system(cmd) != 0) {
		fprintf(stderr, "Failed command\n");
		exit(EXIT_FAILURE);
	}
}

/* check rows in destination table */
static void
check_rows(const char *expected)
{
	char *output = tsql_out("SELECT id, name, nname FROM datacopy_dst ORDER BY id\n");

	normalize_spaces(output);
	if (strstr(output, expected) == NULL) {
		fprintf(stderr, "Wrong rows\n exp: '%s'\n got: '%s'\n", expected, output);
		exit(EXIT_FAILURE);
	}
	free(output);
}

TEST_MAIN()
{
	static const char clean[] = NOINDENT("IF OBJECT_ID('datacopy_src') IS NOT NULL DROP TABLE datacopy_src\n")
		NOINDENT("IF OBJECT_ID('datacopy_dst') IS NOT NULL DROP TABLE datacopy_dst\n");

	cleanup();
	update_path();

	if (!read_login_info())
		return 1;

	tsql(clean);
	tsql(NOINDENT("CREATE TABLE datacopy_src(id INT NOT NULL, name VARCHAR(20) NULL, nname NVARCHAR(20) NULL)\n")
	     NOINDENT("INSERT INTO datacopy_src VALUES(1, 'one', 'uno')\n")
	     NOINDENT("INSERT INTO datacopy_src VALUES(2, NULL, NULL)\n"));

	/* create destination table */
	datacopy("-c dbo");
	check_rows("id name nname 1 one uno 2 NULL NULL");

	/* append to existing rows */
	datacopy("-a");
	check_rows("id name nname 1 one uno 1 one uno 2 NULL NULL 2 NULL NULL");

	/* replace existing rows */
	datacopy("-t");
	check_rows("id name nname 1 one uno 2 NULL NULL");

	tsql(clean);

	cleanup();
	return 0;
}
