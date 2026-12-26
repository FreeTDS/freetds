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
 * Purpose: test that the buffer allocated for a TDS 5.0 bulk copy row can
 * contain the row, with both normal and datarows locked tables.
 * Data from the server are written in advance so no server is needed.
 */
#include "common.h"
#include <assert.h>
#include <freetds/bytes.h>

#if HAVE_UNISTD_H
#include <unistd.h>
#endif /* HAVE_UNISTD_H */

#include <freetds/replacements.h>

#define FIXED_SIZE 250
#define VAR_SIZE 10
#define MAX_ROW 8192

static TDSSOCKET *tds = NULL;
static TDS_SYS_SOCKET server_socket = INVALID_SOCKET;

static TDSRET
get_col_data(TDSBCPINFO *bulk TDS_UNUSED, TDSCOLUMN *col, int index TDS_UNUSED, int offset TDS_UNUSED)
{
	/* always use all available space */
	memset(col->bcp_column_data->data, 'x', col->column_size);
	col->bcp_column_data->datalen = col->column_size;
	col->bcp_column_data->is_null = false;
	return TDS_SUCCESS;
}

/* write a successful reply for the client */
static void
write_reply(void)
{
	static const uint8_t reply[] = {
		TDS_REPLY, 1, 0, 17, 0, 0, 0, 0,
		TDS_DONE_TOKEN, 0, 0, 0, 0, 0, 0, 0, 0
	};

	assert(WRITESOCKET(server_socket, reply, sizeof(reply)) == sizeof(reply));
}

static void
read_all(uint8_t *buf, size_t len)
{
	while (len > 0) {
		int got = READSOCKET(server_socket, buf, len);

		assert(got > 0);
		buf += got;
		len -= got;
	}
}

/* read a request from the client, return length without headers */
static size_t
read_request(uint8_t type, uint8_t *buf, size_t size)
{
	uint8_t header[8];
	size_t total = 0;

	do {
		size_t len;

		read_all(header, sizeof(header));
		assert(header[0] == type);
		len = TDS_GET_UA2BE(header + 2);
		assert(len >= sizeof(header));
		len -= sizeof(header);
		assert(total + len <= size);
		read_all(buf + total, len);
		total += len;
	} while ((header[1] & 1) == 0);
	return total;
}

static void
init_column(TDSCOLUMN *col, TDS_SERVER_TYPE type, int size, bool nullable)
{
	tds_set_column_type(tds->conn, col, type);
	col->column_size = col->on_server.column_size = size;
	col->column_nullable = nullable;
	col->bcp_column_data = tds_alloc_bcp_column_data(size);
	assert(col->bcp_column_data);
}

static void
test(int num_fixed, int num_var, bool datarows)
{
	static uint8_t buf[MAX_ROW];
	TDSBCPINFO *bcpinfo;
	const uint8_t *row;
	size_t len, row_len;
	int i, start;

	bcpinfo = tds_alloc_bcpinfo();
	assert(bcpinfo);
	bcpinfo->direction = TDS_BCP_IN;
	bcpinfo->datarows_locking = datarows;
	assert(tds_dstr_copy(&bcpinfo->tablename, "tbl"));
	bcpinfo->bindinfo = tds_alloc_results(num_fixed + num_var);
	assert(bcpinfo->bindinfo);
	for (i = 0; i < num_fixed; ++i)
		init_column(bcpinfo->bindinfo->columns[i], SYBCHAR, FIXED_SIZE, false);
	for (; i < num_fixed + num_var; ++i)
		init_column(bcpinfo->bindinfo->columns[i], SYBVARCHAR, VAR_SIZE, true);

	/* replies for "insert bulk" and for the data */
	write_reply();
	write_reply();

	assert(TDS_SUCCEED(tds_bcp_start_copy_in(tds, bcpinfo)));
	assert(TDS_SUCCEED(tds_bcp_send_record(tds, bcpinfo, get_col_data, NULL, 0)));
	assert(TDS_SUCCEED(tds_bcp_done(tds, NULL)));

	read_request(TDS_NORMAL, buf, sizeof(buf));
	len = read_request(TDS_BULK, buf, sizeof(buf));
	assert(len > 2);
	row_len = TDS_GET_UA2LE(buf);
	row = buf + 2;
	assert(row_len + 2 == len);

	if (row_len > (size_t) bcpinfo->bindinfo->row_size) {
		fprintf(stderr, "Row of %u bytes in a buffer of %d bytes, fixed %d variable %d datarows %d\n",
			(unsigned) row_len, bcpinfo->bindinfo->row_size, num_fixed, num_var, datarows);
		exit(1);
	}

	/* check table with the positions of the columns, at the end of the row in reverse order */
	start = (datarows ? 4 : 0) + 2 + num_fixed * FIXED_SIZE + 2;
	if (datarows) {
		assert(row_len == start + num_var * (VAR_SIZE + 2u));
		for (i = 0; i < num_var; ++i)
			assert(TDS_GET_UA2LE(row + row_len - 2 * (i + 1)) == start + i * VAR_SIZE);
	} else {
		for (i = 0; i <= num_var; ++i)
			assert(row[row_len - 1 - i] == ((start + i * VAR_SIZE) & 0xff));
	}

	tds_free_bcpinfo(bcpinfo);
}

TEST_MAIN()
{
	static const int num_vars[] = { 1, 2, 5, 10, 26, 100, 254 };
	TDSCONTEXT *ctx;
	TDS_SYS_SOCKET sockets[2];
	int num_fixed;
	size_t i;

	setbuf(stdout, NULL);
	setbuf(stderr, NULL);

	tdsdump_topen(tds_dir_getenv(TDS_DIR("TDSDUMP")));

	ctx = tds_alloc_context(NULL);
	assert(ctx);
	tds = tds_alloc_socket(ctx, 512);
	assert(tds);
	assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) >= 0);
	tds_set_s(tds, sockets[0]);
	server_socket = sockets[1];
	tds->state = TDS_IDLE;
	tds->conn->tds_version = 0x500;

	for (num_fixed = 0; num_fixed <= 10; ++num_fixed)
		for (i = 0; i < TDS_VECTOR_SIZE(num_vars); ++i) {
			test(num_fixed, num_vars[i], false);
			test(num_fixed, num_vars[i], true);
		}

	tds_free_socket(tds);
	tds_free_context(ctx);
	CLOSESOCKET(server_socket);
	return 0;
}
