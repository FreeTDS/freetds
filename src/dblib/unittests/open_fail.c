/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Purpose: Test dbopen does not leak memory if socket structure cannot be allocated
 * Functions: dbopen
 */

#include "common.h"

#if HAVE_SYS_RESOURCE_H
#include <sys/resource.h>
#endif /* HAVE_SYS_RESOURCE_H */

#if HAVE_MALLOC_H
#include <malloc.h>
#endif /* HAVE_MALLOC_H */

#include <freetds/bool.h>

#if defined(HAVE_SETRLIMIT) && defined(RLIMIT_NOFILE) && (defined(HAVE_MALLINFO2) || defined(HAVE_MALLINFO))

#define NUM_WARMUP 10
#define NUM_OPEN 1000

static int num_memory_errors = 0;

static int
err_handler(DBPROCESS *dbproc TDS_UNUSED, int severity, int dberr, int oserr, char *dberrstr, char *oserrstr)
{
	if (dberr == SYBEMEM) {
		++num_memory_errors;
		return INT_CANCEL;
	}

	fprintf(stderr,
		"DB-LIBRARY error (severity %d, dberr %d, oserr %d, dberrstr %s, oserrstr %s):\n",
		severity, dberr, oserr, dberrstr ? dberrstr : "(null)", oserrstr ? oserrstr : "(null)");

	return INT_CANCEL;
}

static size_t
memory_usage(void)
{
#if defined(HAVE_MALLINFO2)
	return mallinfo2().uordblks;
#else
	return (size_t) (mallinfo().uordblks);
#endif
}

/* call dbopen without being able to open any file descriptor */
static bool
open_no_descriptors(LOGINREC *login, int count)
{
	struct rlimit old_limit, limit;
	bool opened = false;
	int i;

	assert(getrlimit(RLIMIT_NOFILE, &old_limit) == 0);
	limit = old_limit;
	limit.rlim_cur = 0;
	assert(setrlimit(RLIMIT_NOFILE, &limit) == 0);

	for (i = 0; i < count; ++i) {
		DBPROCESS *dbproc = dbopen(login, "no_server");

		if (dbproc) {
			dbclose(dbproc);
			opened = true;
		}
	}

	assert(setrlimit(RLIMIT_NOFILE, &old_limit) == 0);
	return opened;
}

TEST_MAIN()
{
	LOGINREC *login;
	size_t initial_usage, final_usage;
	bool failed = false;

	set_malloc_options();

	dbinit();
	dberrhandle(err_handler);

	login = dblogin();
	assert(login);

	/* allow for one time allocations */
	if (open_no_descriptors(login, NUM_WARMUP))
		failed = true;

	initial_usage = memory_usage();
	if (open_no_descriptors(login, NUM_OPEN))
		failed = true;
	final_usage = memory_usage();

	if (failed)
		fprintf(stderr, "dbopen should have failed\n");

	/* check we got the failure we want to test */
	if (num_memory_errors != NUM_WARMUP + NUM_OPEN) {
		fprintf(stderr, "got %d memory errors, expected %d\n", num_memory_errors, NUM_WARMUP + NUM_OPEN);
		failed = true;
	}

	/* a leak would take at least some bytes for every call */
	if (final_usage > initial_usage + NUM_OPEN * 8) {
		fprintf(stderr, "memory leak, usage from %lu to %lu bytes after %d dbopen\n",
			(unsigned long) initial_usage, (unsigned long) final_usage, NUM_OPEN);
		failed = true;
	}

	dbloginfree(login);
	dbexit();

	printf("%s %s\n", __FILE__, (failed ? "failed!" : "OK"));
	return failed ? 1 : 0;
}
#else
TEST_MAIN()
{
	printf("Not possible for this platform.\n");
	return 0;
}
#endif
