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
 * Purpose: test that rows sent by the server when they are not expected do
 * not cause an infinite loop.
 * Data from the server are written in advance so no server is needed.
 */
#include "common.h"
#include <assert.h>

#if HAVE_UNISTD_H
#include <unistd.h>
#endif /* HAVE_UNISTD_H */

#include <freetds/enum_cap.h>
#include <freetds/replacements.h>

#if defined(_WIN32) || !HAVE_ALARM
#define alarm(n) do { } while(0)
#endif

/* a result with an integer column, without name */
#define META 0x81, 1, 0, 0, 0, 0, 0, 0, 0, 0x38, 0
#define ROW(n) 0xd1, n, 0, 0, 0
/* a compute with id 1 and an integer column, without name */
#define COMPUTE_META 0x88, 1, 0, 1, 0, 0, 0x4d, 1, 0, 0, 0, 0, 0, 0, 0, 0x38, 0
#define COMPUTE_ROW(n) 0xd3, 1, 0, n, 0, 0, 0
#define DONE 0xfd, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0

static TDSCONTEXT *ctx;
static TDSSOCKET *tds;
static TDS_SYS_SOCKET server_socket;

static void
start(const char *name, int version)
{
	TDS_SYS_SOCKET sockets[2];

	printf("Testing %s\n", name);
	alarm(20);

	tds = tds_alloc_socket(ctx, 512);
	assert(tds);
	assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) >= 0);
	tds_set_s(tds, sockets[0]);
	server_socket = sockets[1];
	tds->state = TDS_IDLE;
	tds->conn->tds_version = version;
	assert(TDS_SUCCEED(tds_iconv_open(tds->conn, "ISO-8859-1", 0)));
}

static void
end(void)
{
	tds_free_socket(tds);
	CLOSESOCKET(server_socket);
	alarm(0);
}

/* write a reply for the client */
static void
write_reply(const uint8_t *data, size_t len)
{
	uint8_t buf[256] = { TDS_REPLY, 1, 0, 0, 0, 0, 0, 0 };

	assert(len + 8 < sizeof(buf));
	buf[3] = (uint8_t) (len + 8);
	memcpy(buf + 8, data, len);
	len += 8;
	assert(WRITESOCKET(server_socket, buf, len) == len);
}

#define REPLY(...) do { \
	static const uint8_t reply[] = { __VA_ARGS__ }; \
	write_reply(reply, sizeof(reply)); \
} while(0)

static TDSRET
bcp_init(int direction, bool identity_insert)
{
	TDSRET rc;
	TDSBCPINFO *bcpinfo = tds_alloc_bcpinfo();

	assert(bcpinfo);
	bcpinfo->direction = direction;
	bcpinfo->identity_insert_on = identity_insert;
	assert(tds_dstr_copy(&bcpinfo->tablename, "tbl"));
	rc = tds_bcp_init(tds, bcpinfo);
	tds_free_bcpinfo(bcpinfo);
	return rc;
}

static void
test_bcp_init(void)
{
	start("bulk copy, no rows", 0x704);
	REPLY(META, DONE);
	REPLY(DONE);
	assert(TDS_SUCCEED(bcp_init(TDS_BCP_IN, true)));
	end();

	start("bulk copy, row getting columns", 0x704);
	REPLY(META, ROW(1), DONE);
	assert(TDS_FAILED(bcp_init(TDS_BCP_IN, false)));
	end();

	start("bulk copy, row setting identity insert", 0x704);
	REPLY(META, DONE);
	REPLY(META, ROW(1), DONE);
	assert(TDS_FAILED(bcp_init(TDS_BCP_IN, true)));
	end();
}

static void
test_bcp_probe(void)
{
	start("bulk copy, compute row getting table locking", 0x500);
	tds_capability_set(&tds->conn->capabilities.types[0], TDS_REQ_DOL_BULK);
	assert(tds_capability_has_req(tds->conn, TDS_REQ_DOL_BULK));
	REPLY(COMPUTE_ROW(1));
	assert(TDS_FAILED(bcp_init(TDS_BCP_IN, false)));
	end();
}

static void
test_option(void)
{
	TDS_OPTION_ARG arg;

	memset(&arg, 0, sizeof(arg));

	/* the compute row must be ignored and the row used */
	start("option, compute row", 0x704);
	REPLY(META, COMPUTE_META, COMPUTE_ROW(0), ROW(2), DONE);
	tds->option_value = 0;
	assert(TDS_SUCCEED(tds_submit_optioncmd(tds, TDS_OPT_LIST, TDS_OPT_CHAINXACTS, &arg, 0)));
	assert(tds->option_value == 1);
	assert(tds->state == TDS_IDLE);
	end();
}

TEST_MAIN()
{
	setbuf(stdout, NULL);
	setbuf(stderr, NULL);

	tdsdump_topen(tds_dir_getenv(TDS_DIR("TDSDUMP")));

	ctx = tds_alloc_context(NULL);
	assert(ctx);

	test_bcp_init();
	test_bcp_probe();
	test_option();

	tds_free_context(ctx);
	return 0;
}
