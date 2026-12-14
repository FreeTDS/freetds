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
 * This tests execute some command using tsql and freebcp to check behaviour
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
	unlink("error");
	unlink("native.bcp");
	unlink("format.fmt");
}

static void
freebcp(const char *object_name, const char *direction, const char *file_name, const char *added_options)
{
	char cmd[2048];
	char *const end = cmd + sizeof(cmd) - 1;
	char *p;

	strcpy(cmd, VMS_APP_EXE_INVOKE "freebcp" EXE_SUFFIX);
	p = strchr(cmd, 0);
	p = add_string(p, end, " ");
	p = quote_arg(p, end, object_name);
	p = add_string(p, end, " ");
	p = add_string(p, end, direction);
	p = add_string(p, end, " ");
	p = add_string(p, end, file_name);
	p = add_string(p, end, " ");
	p = add_string(p, end, added_options);
	p = add_server(p, end);
	*p = 0;
	printf("Executing: %s\n", cmd);
	if (system(cmd) != 0) {
		fprintf(stderr, "Failed command\n");
		exit(EXIT_FAILURE);
	}
}

static void
freebcp_in(const char *object_name, const char *input_data, const char *added_options)
{
	FILE *f;

	/* text mode, on Windows freebcp -c uses \r\n as default row terminator */
	f = fopen(input_fn(), "w");
	assert(f);
	fputs(input_data, f);
	fclose(f);

	freebcp(object_name, "in", input_fn(), added_options);
	unlink(input_fn());
}

static void
compare_error(const char *content)
{
	char line[1024];
	FILE *const f = fopen("error", "r");
	char *const lines = strdup(content);
	char *tokens = lines;
	int num_line = 0;

	assert(f);
	assert(lines);
	for (num_line = 1; fgets(line, sizeof(line), f); ++num_line) {
		size_t len = strlen(line);
		char *expected;

		/* Skip comments */
		if (strncmp(line, "#@ ", 3) == 0)
			continue;
		if (len > 4 && strcmp(line + len - 3, " @#") == 0)
			continue;

		/* chomp */
		if (len > 0 && line[len - 1] == '\n')
			line[--len] = 0;

		/* compare with expected line */
		expected = strsep(&tokens, "\n");
		if (!expected) {
			fprintf(stderr, "%d: Unexpected lines: '%s'\n", num_line, line);
			exit(EXIT_FAILURE);
		}
		if (strcmp(line, expected) != 0) {
			fprintf(stderr, "%d: Wrong line\n exp: '%s'\n got: '%s'\n", num_line, expected, line);
			exit(EXIT_FAILURE);
		}
	}
	free(lines);
	fclose(f);
}

static void
test_error(void)
{
	static const char clean[] = "IF OBJECT_ID('bcp_in') IS NOT NULL DROP TABLE bcp_in\n";

	tsql(clean);
	tsql("CREATE TABLE bcp_in(num INT NOT NULL)\n");
	freebcp_in("bcp_in", "123\nerror\nother error\n", "-c -e error ");
	compare_error("error\n\nother error\n\n");
	tsql(clean);
}

/* same characters loaded using different character sets must be stored in the same way */
static void
test_charset(void)
{
	static const char clean[] = "IF OBJECT_ID('bcp_charset') IS NOT NULL DROP TABLE bcp_charset\n";
	char *output;

	tsql(clean);
	tsql("CREATE TABLE bcp_charset(s VARCHAR(20) NOT NULL)\n");
	freebcp_in("bcp_charset", "caf\xe9\n", "-c -C ISO-8859-1 ");
	freebcp_in("bcp_charset", "caf\xc3\xa9\n", "-c -C UTF-8 ");
	output = tsql_out("SELECT 'rows', COUNT(*), COUNT(DISTINCT s) FROM bcp_charset\n");
	normalize_spaces(output);
	if (!strstr(output, "rows 2 1")) {
		fprintf(stderr, "Wrong data\n exp: 'rows 2 1'\n got: '%s'\n", output);
		exit(EXIT_FAILURE);
	}
	free(output);
	tsql(clean);
}

/* check terminators in format files, first as written in the format file, then as expected in the data file */
static void
test_format_terminators(void)
{
	static const char clean[] = "IF OBJECT_ID('bcp_format') IS NOT NULL DROP TABLE bcp_format\n";
	static const struct
	{
		const char *format, *data;
	} terminators[] = {
		{"\\t", "\t"},
		{" ", " "},
		{"\t", "\t"},
		{"; ;", "; ;"},
		{" \\t ", " \t "},
		{"\\\"", "\""},
		{"\\\" \\\"", "\" \""},
		{"\\'", "'"},
		{"\\a", "\a"},
		{"\\\\", "\\"},
	};
	char expected[64], data[64];
	char *output;
	size_t i, len;
	FILE *f;

	for (i = 0; i < TDS_VECTOR_SIZE(terminators); ++i) {
		printf("Testing terminator \"%s\"\n", terminators[i].format);

		f = fopen("format.fmt", "w");
		assert(f);
		fprintf(f, "10.0\n2\n");
		fprintf(f, "1\tSYBCHAR\t0\t20\t\"%s\"\t1\ta\n", terminators[i].format);
		fprintf(f, "2 SYBCHAR 0 20 \"\\n\" 2 b\n");
		fclose(f);

		tsql(clean);
		tsql("CREATE TABLE bcp_format(a VARCHAR(20) NULL, b VARCHAR(20) NULL)\n");

		/* binary mode, terminators in format files are not changed on Windows */
		sprintf(expected, "one%stwo\n", terminators[i].data);
		f = fopen(input_fn(), "wb");
		assert(f);
		fputs(expected, f);
		fclose(f);
		freebcp("bcp_format", "in", input_fn(), "-f format.fmt ");
		unlink(input_fn());

		output = tsql_out("SELECT 'rows', COUNT(*) FROM bcp_format WHERE a = 'one' AND b = 'two'\n");
		normalize_spaces(output);
		if (!strstr(output, "rows 1")) {
			fprintf(stderr, "Wrong data\n exp: 'rows 1'\n got: '%s'\n", output);
			exit(EXIT_FAILURE);
		}
		free(output);

		freebcp("bcp_format", "out", "native.bcp", "-f format.fmt ");
		f = fopen("native.bcp", "rb");
		assert(f);
		len = fread(data, 1, sizeof(data) - 1, f);
		fclose(f);
		data[len] = 0;
		if (strcmp(data, expected) != 0) {
			fprintf(stderr, "Wrong file\n exp: '%s'\n got: '%s'\n", expected, data);
			exit(EXIT_FAILURE);
		}
	}
	tsql(clean);
}

TEST_MAIN()
{
	cleanup();
	update_path();

	if (!read_login_info())
		return 1;

	test_error();
	test_charset();
	test_format_terminators();

	cleanup();
	return 0;
}
