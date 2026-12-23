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

/*
 * Check snprintf (either system one or our replacement) always terminates
 * the string and returns the full length, even if the buffer is too small.
 */

#include <freetds/utils/test_base.h>

#include <stdio.h>

#if HAVE_STRING_H
#include <string.h>
#endif /* HAVE_STRING_H */

#include <assert.h>

#include <freetds/replacements.h>

TEST_MAIN()
{
	static const char expected[] = "test 12345 abc";
	const size_t full_len = sizeof(expected) - 1;
	char buf[32];
	size_t size, i;

	/* try all sizes: empty, truncated, missing only terminator, exact and larger */
	for (size = 0; size <= full_len + 4; ++size) {
		int len;
		size_t written = 0;

		memset(buf, '#', sizeof(buf));
		len = snprintf(buf, size, "test %d %s", 12345, "abc");
		printf("size %u returned %d\n", (unsigned) size, len);

		/* always full length, not -1 or the truncated one */
		assert(len == (int) full_len);

		if (size > 0) {
			written = size <= full_len ? size - 1 : full_len;
			assert(memcmp(buf, expected, written) == 0);
			assert(buf[written] == '\0');
		}

		/* nothing should be written beyond the specified size */
		for (i = size; i < sizeof(buf); ++i)
			assert(buf[i] == '#');
	}

	return 0;
}
