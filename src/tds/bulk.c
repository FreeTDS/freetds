/* FreeTDS - Library of routines accessing Sybase and Microsoft databases
 * Copyright (C) 2008-2010  Frediano Ziglio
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
 * \file
 * \brief Handle bulk copy
 */

#include <config.h>

#if HAVE_STRING_H
#include <string.h>
#endif /* HAVE_STRING_H */

#if HAVE_ERRNO_H
#include <errno.h>
#endif /* HAVE_ERRNO_H */

#if HAVE_STDLIB_H
#include <stdlib.h>
#endif /* HAVE_STDLIB_H */

#if HAVE_FCNTL_H
#include <fcntl.h>
#endif /* HAVE_FCNTL_H */

#ifdef _WIN32
#include <io.h>
#endif

#include <assert.h>

#include <freetds/tds.h>
#include <freetds/tds/checks.h>
#include <freetds/bytes.h>
#include <freetds/tds/iconv.h>
#include <freetds/tds/stream.h>
#include <freetds/tds/convert.h>
#include <freetds/utils/string.h>
#include <freetds/utils/ascii.h>
#include <freetds/replacements.h>
#include <freetds/enum_cap.h>

/**
 * Holds clause buffer
 */
typedef struct tds_pbcb
{
	/** buffer */
	char *pb;
	/** buffer length */
	unsigned int cb;
	/** true is buffer came from malloc */
	bool from_malloc;
} TDSPBCB;

static TDSRET tds7_bcp_send_colmetadata(TDSSOCKET *tds, TDSBCPINFO *bcpinfo);
static TDSRET tds_bcp_start_insert_stmt(TDSSOCKET *tds, TDSBCPINFO *bcpinfo);
static int tds5_bcp_add_fixed_columns(TDSBCPINFO *bcpinfo, tds_bcp_get_col_data get_col_data, tds_bcp_null_error null_error,
				      int offset, unsigned char * rowbuffer, int start);
static int tds5_bcp_add_variable_columns(TDSBCPINFO *bcpinfo, tds_bcp_get_col_data get_col_data, tds_bcp_null_error null_error,
					 int offset, TDS_UCHAR *rowbuffer, int start, int *pncols);
static void tds_bcp_row_free(TDSRESULTINFO* result, unsigned char *row);
static TDSRET tds5_process_insert_bulk_reply(TDSSOCKET * tds, TDSBCPINFO *bcpinfo);
static TDSRET probe_sap_locking(TDSSOCKET *tds, TDSBCPINFO *bcpinfo);
static TDSRET tds7_bcp_probe_defaults(TDSSOCKET *tds, TDSBCPINFO *bcpinfo, TDSRESULTINFO *bindinfo);
static TDSRET tds5_get_col_data_or_dflt(tds_bcp_get_col_data get_col_data,
					TDSBCPINFO * bulk, TDSCOLUMN * bcpcol, int offset, int colnum);

/**
 * Initialize BCP information.
 * Query structure of the table to server.
 * \tds
 * \param bcpinfo BCP information to initialize. Structure should be allocate
 *        and table name and direction should be already set.
 */
TDSRET
tds_bcp_init(TDSSOCKET *tds, TDSBCPINFO *bcpinfo)
{
	TDSRESULTINFO *resinfo;
	TDSRESULTINFO *bindinfo = NULL;
	TDSCOLUMN *curcol;
	TDS_INT result_type;
	int i;
	TDSRET rc;
	const char *fmt;

	/* FIXME don't leave state in processing state */

	/* Check table locking type. Do this first, because the code in bcp_init() which
	 * calls us seems to depend on the information from the columns query still being
	 * active in the context.
	 */
	probe_sap_locking(tds, bcpinfo);

	/* TODO quote tablename if needed */
	if (bcpinfo->direction != TDS_BCP_QUERYOUT)
		fmt = "SET FMTONLY ON select * from %s SET FMTONLY OFF";
	else
		fmt = "SET FMTONLY ON %s SET FMTONLY OFF";

	if (TDS_FAILED(rc=tds_submit_queryf(tds, fmt, tds_dstr_cstr(&bcpinfo->tablename))))
		/* TODO return an error ?? */
		/* Attempt to use Bulk Copy with a non-existent Server table (might be why ...) */
		return rc;

	/* TODO possibly stop at ROWFMT and copy before going to idle */
	/* TODO check what happen if table is not present, cleanup on error */
	while ((rc = tds_process_tokens(tds, &result_type, NULL, TDS_TOKEN_RESULTS))
	       == TDS_SUCCESS) {
		/* The column-format query must not return data rows; a malicious server
		 * that sends one would otherwise loop here forever, because
		 * tds_process_tokens stops at a row without consuming it.
		 */
		if (result_type == TDS_ROW_RESULT || result_type == TDS_COMPUTE_RESULT) {
			rc = TDS_FAIL;
			break;
		}
	}
	TDS_PROPAGATE(rc);

	/* copy the results info from the TDS socket */
	if (!tds->res_info)
		return TDS_FAIL;

	resinfo = tds->res_info;
	if ((bindinfo = tds_alloc_results(resinfo->num_cols)) == NULL) {
		rc = TDS_FAIL;
		goto cleanup;
	}

	/* Copy the column metadata */
	rc = TDS_FAIL;
	for (i = 0; i < bindinfo->num_cols; i++) {

		curcol = bindinfo->columns[i];
		
		/*
		 * TODO use memcpy ??
		 * curcol and resinfo->columns[i] are both TDSCOLUMN.  
		 * Why not "curcol = resinfo->columns[i];"?  Because the rest of TDSCOLUMN (below column_timestamp)
		 * isn't being used.  Perhaps this "upper" part of TDSCOLUMN should be a substructure.
		 * Or, see if the "lower" part is unused (and zeroed out) at this point, and just do one assignment.
		 */
		curcol->funcs = resinfo->columns[i]->funcs;
		curcol->column_type = resinfo->columns[i]->column_type;
		curcol->column_usertype = resinfo->columns[i]->column_usertype;
		curcol->column_flags = resinfo->columns[i]->column_flags;
		if (curcol->column_varint_size == 0)
			curcol->column_cur_size = resinfo->columns[i]->column_cur_size;
		else
			curcol->column_cur_size = -1;
		curcol->column_size = resinfo->columns[i]->column_size;
		curcol->column_varint_size = resinfo->columns[i]->column_varint_size;
		curcol->column_prec = resinfo->columns[i]->column_prec;
		curcol->column_scale = resinfo->columns[i]->column_scale;
		curcol->on_server = resinfo->columns[i]->on_server;
		curcol->char_conv = resinfo->columns[i]->char_conv;
		if (!tds_dstr_dup(&curcol->column_name, &resinfo->columns[i]->column_name))
			goto cleanup;
		if (!tds_dstr_dup(&curcol->table_column_name, &resinfo->columns[i]->table_column_name))
			goto cleanup;
		curcol->column_nullable = resinfo->columns[i]->column_nullable;
		curcol->column_identity = resinfo->columns[i]->column_identity;
		curcol->column_timestamp = resinfo->columns[i]->column_timestamp;
		curcol->column_computed = resinfo->columns[i]->column_computed;
		
		memcpy(curcol->column_collation, resinfo->columns[i]->column_collation, 5);
		curcol->use_iconv_out = 0;

		/* From MS documentation:
		 * Note that for INSERT BULK operations, XMLTYPE is to be sent as NVARCHAR(N) or NVARCHAR(MAX)
		 * data type. An error is produced if XMLTYPE is specified.
		 */
		if (curcol->on_server.column_type == SYBMSXML) {
			curcol->on_server.column_type = XSYBNVARCHAR;
			curcol->column_type = SYBVARCHAR;
			memcpy(curcol->column_collation, tds->conn->collation, 5);
		}

		if (is_numeric_type(curcol->column_type)) {
			curcol->bcp_column_data = tds_alloc_bcp_column_data(sizeof(TDS_NUMERIC));
			((TDS_NUMERIC *) curcol->bcp_column_data->data)->precision = curcol->column_prec;
			((TDS_NUMERIC *) curcol->bcp_column_data->data)->scale = curcol->column_scale;
		} else {
			curcol->bcp_column_data = 
				tds_alloc_bcp_column_data(TDS_MAX(curcol->column_size,curcol->on_server.column_size));
		}
		if (!curcol->bcp_column_data)
			goto cleanup;
	}

	if (TDS_FAILED(rc = tds7_bcp_probe_defaults(tds, bcpinfo, bindinfo)))
		goto cleanup;

	if (bcpinfo->identity_insert_on) {

		rc = tds_submit_queryf(tds, "set identity_insert %s on", tds_dstr_cstr(&bcpinfo->tablename));
		if (TDS_FAILED(rc))
			goto cleanup;

		/* TODO use tds_process_simple_query */
		while ((rc = tds_process_tokens(tds, &result_type, NULL, TDS_TOKEN_RESULTS))
		       == TDS_SUCCESS) {
			if (result_type == TDS_ROW_RESULT || result_type == TDS_COMPUTE_RESULT) {
				rc = TDS_FAIL;
				break;
			}
		}
		if (rc != TDS_NO_MORE_RESULTS)
			goto cleanup;
	}

	bcpinfo->bindinfo = bindinfo;
	bcpinfo->bind_count = 0;

	return TDS_SUCCESS;

cleanup:
	tds_free_results(bindinfo);
	return rc;
}

/**
 * Detect if table we're writing to uses 'datarows' lockmode.
 * \tds
 * \param bcpinfo BCP information already prepared
 * \return TDS_SUCCESS or TDS_FAIL.
 */
static TDSRET
probe_sap_locking(TDSSOCKET *tds, TDSBCPINFO *bcpinfo)
{
	TDSRET rc;
	unsigned int value;
	bool value_found;
	TDS_INT resulttype;
	const char *full_tablename, *rdot, *tablename;

	/* Only needed for inward data */
	if (bcpinfo->direction != TDS_BCP_IN)
		return TDS_SUCCESS;

	/* Only needed for SAP ASE versions which support datarows-locking. */
	if (!TDS_IS_SYBASE(tds) || !tds_capability_has_req(tds->conn, TDS_REQ_DOL_BULK))
		return TDS_SUCCESS;

	/* A request to probe database.owner.tablename needs to check database.owner.sysobjects for tablename
	 * (it doesn't work to check sysobjects for database.owner.tablename) */
	full_tablename = tds_dstr_cstr(&bcpinfo->tablename);
	rdot = strrchr(full_tablename, '.');

	if (rdot != NULL)
		tablename = rdot + 1;
	else
		tablename = full_tablename;

	/* Temporary tables attributes are stored differently */
	if (rdot == NULL && tablename[0] == '#') {
		rc = tds_submit_queryf(tds, "select sysstat2 from tempdb..sysobjects where id = object_id('tempdb..%s')",
				       tablename);
	} else {
		rc = tds_submit_queryf(tds, "select sysstat2 from %.*ssysobjects where type='U' and name='%s'",
				       (int) (rdot ? (rdot - full_tablename + 1) : 0), full_tablename, tablename);
	}
	TDS_PROPAGATE(rc);

	value = 0;
	value_found = false;

	/* do not stop at compute rows, they are ignored and would not be consumed */
	while ((rc = tds_process_tokens(tds, &resulttype, NULL, TDS_TOKEN_RESULTS & ~TDS_STOPAT_COMPUTE)) == TDS_SUCCESS) {
		const unsigned int stop_mask = TDS_RETURN_DONE | TDS_RETURN_ROW;

		if (resulttype != TDS_ROW_RESULT)
			continue;

		/* We must keep processing result tokens (even if we've found what we're looking for) so that the
		 * stream is ready for subsequent queries. */
		while ((rc = tds_process_tokens(tds, &resulttype, NULL, stop_mask)) == TDS_SUCCESS) {
			TDS_INT res;

			if (resulttype != TDS_ROW_RESULT)
				break;

			/* Get INT4 from column 0 */
			if (!tds->current_results || tds->current_results->num_cols < 1)
				continue;

			if (!tds_try_get_int_col(tds, tds->current_results->columns[0], &res))
				continue;

			value = res;
			value_found = true;
		}
	}
	TDS_PROPAGATE(rc);

	/* No valid result - Treat this as meaning the feature is lacking; it could be an old Sybase version for example */
	if (!value_found) {
		tdsdump_log(TDS_DBG_INFO1, "[DOL BULK] No valid result returned by probe.\n");
		return TDS_SUCCESS;
	}

	/* Log and analyze result.
	 * Sysstat2 flag values:
	 *    https://infocenter.sybase.com/help/index.jsp?topic=/com.sybase.infocenter.help.ase.16.0/doc/html/title.html
	 * 0x08000 - datarows locked
	 * 0x20000 - clustered index present. (Not recommended for performance reasons to datarows-lock with clustered index) */
	tdsdump_log(TDS_DBG_INFO1, "%x = sysstat2 for '%s'", value, full_tablename);

	if (0x8000 & value) {
		bcpinfo->datarows_locking = true;
		tdsdump_log(TDS_DBG_INFO1, "Table has datarows-locking; enabling DOL BULK format.\n");

		if (0x20000 & value)
			tdsdump_log(TDS_DBG_WARN, "Table also has clustered index: bulk insert performance may be degraded.\n");
	}
	return TDS_SUCCESS;
}

/**
 * Detect which columns of the table we're writing to have a default.
 * \tds
 * \param bcpinfo BCP information already prepared
 * \param bindinfo columns of the table, marked with column_has_default
 * \return TDS_SUCCESS or TDS_FAIL.
 */
static TDSRET
tds7_bcp_probe_defaults(TDSSOCKET *tds, TDSBCPINFO *bcpinfo, TDSRESULTINFO *bindinfo)
{
	TDSRET rc;
	TDS_INT resulttype;
	const char *tablename;
	char *quoted;

	/* Only needed for inward data */
	if (bcpinfo->direction != TDS_BCP_IN)
		return TDS_SUCCESS;

	/* sys.columns requires SQL Server 2005 */
	if (!TDS_IS_MSSQL(tds) || tds->conn->product_version < TDS_MS_VER(9, 0, 0))
		return TDS_SUCCESS;

	tablename = tds_dstr_cstr(&bcpinfo->tablename);
	quoted = tds_new(char, tds_quote_string(tds, NULL, tablename, -1) + 1);
	if (!quoted)
		return TDS_FAIL;
	tds_quote_string(tds, quoted, tablename, -1);

	/* The table can be in another database, temporary tables are in tempdb */
	rc = tds_submit_queryf(tds,
			       "DECLARE @t NVARCHAR(1000), @db SYSNAME, @sql NVARCHAR(1000)\n"
			       "SET @t = N%s\n"
			       "SET @db = PARSENAME(@t, 3)\n"
			       "IF @db IS NULL AND LEFT(PARSENAME(@t, 1), 1) = N'#'\n"
			       "SELECT @db = N'tempdb', @t = N'tempdb..' + QUOTENAME(PARSENAME(@t, 1))\n"
			       "SET @sql = N'SELECT name FROM ' + ISNULL(QUOTENAME(@db) + N'.', N'')"
			       " + N'sys.columns WHERE object_id = OBJECT_ID(@t) AND default_object_id <> 0'\n"
			       "EXEC sp_executesql @sql, N'@t NVARCHAR(1000)', @t",
			       quoted);
	free(quoted);
	TDS_PROPAGATE(rc);

	while ((rc = tds_process_tokens(tds, &resulttype, NULL, TDS_TOKEN_RESULTS)) == TDS_SUCCESS) {
		const unsigned int stop_mask = TDS_RETURN_DONE | TDS_RETURN_ROW;

		if (resulttype != TDS_ROW_RESULT)
			continue;

		/* We must keep processing result tokens so that the stream is ready for subsequent queries. */
		while ((rc = tds_process_tokens(tds, &resulttype, NULL, stop_mask)) == TDS_SUCCESS) {
			TDSCOLUMN *namecol;
			int i;

			if (resulttype != TDS_ROW_RESULT)
				break;

			if (!tds->current_results || tds->current_results->num_cols < 1)
				continue;

			namecol = tds->current_results->columns[0];
			if (namecol->column_cur_size < 0 || is_blob_col(namecol))
				continue;

			for (i = 0; i < bindinfo->num_cols; i++) {
				TDSCOLUMN *curcol = bindinfo->columns[i];

				if (tds_dstr_len(&curcol->column_name) == (size_t) namecol->column_cur_size
				    && memcmp(tds_dstr_cstr(&curcol->column_name), namecol->column_data,
					      namecol->column_cur_size) == 0)
					curcol->column_has_default = 1;
			}
		}
	}
	TDS_PROPAGATE(rc);

	return TDS_SUCCESS;
}

/**
 * Help to build query to be sent to server.
 * Append column declaration to the query.
 * Only for TDS 7.0+.
 * \tds
 * \param[out] clause output string
 * \param bcpcol column to append
 * \param first  true if column is the first
 * \return TDS_SUCCESS or TDS_FAIL.
 */
static TDSRET
tds7_build_bulk_insert_stmt(TDSSOCKET * tds, TDSPBCB * clause, TDSCOLUMN * bcpcol, int first)
{
	char column_type[128];

	tdsdump_log(TDS_DBG_FUNC, "tds7_build_bulk_insert_stmt(%p, %p, %p, %d)\n", tds, clause, bcpcol, first);

	if (TDS_FAILED(tds_get_column_declaration(tds, bcpcol, column_type))) {
		tdserror(tds_get_ctx(tds), tds, TDSEBPROBADTYP, errno);
		tdsdump_log(TDS_DBG_FUNC, "error: cannot build bulk insert statement. unrecognized server datatype %d\n",
			    bcpcol->on_server.column_type);
		return TDS_FAIL;
	}

	if (IS_TDS71_PLUS(tds->conn) && bcpcol->char_conv) {
		strcat(column_type, " COLLATE ");
		strcat(column_type, tds_canonical_collate_name(bcpcol->char_conv->to.charset.canonic));
	}

	if (clause->cb < strlen(clause->pb)
	    + tds_quote_id(tds, NULL, tds_dstr_cstr(&bcpcol->column_name), tds_dstr_len(&bcpcol->column_name))
	    + strlen(column_type)
	    + ((first) ? 2u : 4u)) {
		char *temp = tds_new(char, 2 * clause->cb);

		if (!temp) {
			tdserror(tds_get_ctx(tds), tds, TDSEMEM, errno);
			return TDS_FAIL;
		}
		strcpy(temp, clause->pb);
		if (clause->from_malloc)
			free(clause->pb);
		clause->from_malloc = true;
		clause->pb = temp;
		clause->cb *= 2;
	}

	if (!first)
		strcat(clause->pb, ", ");

	tds_quote_id(tds, strchr(clause->pb, 0), tds_dstr_cstr(&bcpcol->column_name), tds_dstr_len(&bcpcol->column_name));
	strcat(clause->pb, " ");
	strcat(clause->pb, column_type);

	return TDS_SUCCESS;
}

static const char *
uc_str(const char *s)
{
	size_t n = strcspn(s, "abcdefghijklmnopqrstuvwxyz");

	if (s[n] == '\0')
		return s;	/* already all uppercase */

	return tds_ascii_strupr(strdup(s));
}

/**
 * Prepare the query to be sent to server to request BCP information
 * \tds
 * \param bcpinfo BCP information
 */
static TDSRET
tds_bcp_start_insert_stmt(TDSSOCKET * tds, TDSBCPINFO * bcpinfo)
{
	char *query;

	if (IS_TDS7_PLUS(tds->conn)) {
		int i, firstcol, erc;
		char *hint;
		TDSCOLUMN *bcpcol;
		TDSPBCB colclause;
		char clause_buffer[4096] = { 0 };
		bool triggers_checked = tds_dstr_isempty(&bcpinfo->hint);	/* Done on demand */

		colclause.pb = clause_buffer;
		colclause.cb = sizeof(clause_buffer);
		colclause.from_malloc = false;

		/* TODO avoid asprintf, use always malloc-ed buffer */
		firstcol = 1;

		for (i = 0; i < bcpinfo->bindinfo->num_cols; i++) {
			bcpcol = bcpinfo->bindinfo->columns[i];

			if (bcpcol->column_timestamp)
				continue;
			if (!bcpinfo->identity_insert_on && bcpcol->column_identity)
				continue;
			if (bcpcol->column_computed) {
				if (!triggers_checked) {
					const char *uc_hint = uc_str(tds_dstr_cstr(&bcpinfo->hint));

					if (strstr(uc_hint, "FIRE_TRIGGERS"))
						bcpinfo->with_triggers = true;

					if (uc_hint != tds_dstr_cstr(&bcpinfo->hint))
						free((char *) uc_hint);

					triggers_checked = true;
				}
				if (!bcpinfo->with_triggers)
					continue;
			}
			tds7_build_bulk_insert_stmt(tds, &colclause, bcpcol, firstcol);
			firstcol = 0;
		}

		if (!tds_dstr_isempty(&bcpinfo->hint)) {
			if (asprintf(&hint, " with (%s)", tds_dstr_cstr(&bcpinfo->hint)) < 0)
				hint = NULL;
		} else {
			hint = strdup("");
		}
		if (!hint) {
			if (colclause.from_malloc)
				TDS_ZERO_FREE(colclause.pb);
			return TDS_FAIL;
		}

		erc = asprintf(&query, "insert bulk %s (%s)%s", tds_dstr_cstr(&bcpinfo->tablename), colclause.pb, hint);

		free(hint);
		if (colclause.from_malloc)
			TDS_ZERO_FREE(colclause.pb);	/* just for good measure; not used beyond this point */

		if (erc < 0)
			return TDS_FAIL;
	} else {
		/* NOTE: if we use "with nodescribe" for following inserts server do not send describe */
		/* NOTE: "insert bulk" is an undocumented feature for MSSQL and ASE. */
		if (asprintf(&query, "insert bulk %s", tds_dstr_cstr(&bcpinfo->tablename)) < 0)
			return TDS_FAIL;
	}

	/* save the statement for later... */
	bcpinfo->insert_stmt = query;

	return TDS_SUCCESS;
}

/**
 * Check if a column is not sent to server.
 * Timestamp columns and identity columns (unless identity_insert is enabled)
 * are not sent.
 */
static bool
tds7_bcp_column_skipped(TDSBCPINFO *bcpinfo, TDSCOLUMN *bcpcol)
{
	return (!bcpinfo->identity_insert_on && bcpcol->column_identity) || bcpcol->column_timestamp
		|| (bcpcol->column_computed && !bcpinfo->with_triggers);
}

/**
 * Check if a column can be sent using tds_bcp_send_blob_data (TDS 7+).
 * Data are sent as they are so Unicode columns are not supported.
 */
static bool
tds7_bcp_column_deferrable(TDSCOLUMN *bcpcol)
{
	return is_blob_col(bcpcol) && !is_unicode_type(bcpcol->on_server.column_type);
}

/**
 * Send header of a column whose data will be sent using tds_bcp_send_blob_data.
 */
static void
tds7_put_deferred_header(TDSSOCKET *tds, TDSCOLUMN *bindcol)
{
	if (bindcol->column_varint_size == 8) {
		/* PLP, length unknown, data sent in chunks */
		tds_put_int8(tds, -2);
		return;
	}
	if (type_has_textptr(bindcol->on_server.column_type)) {
		static const unsigned char textptr[] = {
			0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
			0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff
		};
		tds_put_byte(tds, 16);
		tds_put_n(tds, textptr, 16);
		tds_put_n(tds, textptr, 8);
	}
	tds_put_int(tds, bindcol->bcp_column_data->datalen);
}

/**
 * Send columns of a row, starting from a given column.
 * Data must be already retrieved.
 * Stops at the first deferred column.
 */
static TDSRET
tds7_send_columns(TDSSOCKET *tds, TDSBCPINFO *bcpinfo, int start_col)
{
	int i;

	for (i = start_col; i < bcpinfo->bindinfo->num_cols; i++) {

		TDS_INT save_size, save_col_size;
		unsigned char *save_data;
		TDSBLOB blob;
		TDSCOLUMN *bindcol;
		TDSRET rc;

		bindcol = bcpinfo->bindinfo->columns[i];

		if (tds7_bcp_column_skipped(bcpinfo, bindcol))
			continue;

		if (bindcol->bcp_column_data->deferred) {
			tds7_put_deferred_header(tds, bindcol);
			bcpinfo->blob_pending = true;
			bcpinfo->blob_col = i;
			bcpinfo->blob_left = bindcol->bcp_column_data->datalen;
			return TDS_SUCCESS;
		}

		save_col_size = bindcol->column_size;
		save_size = bindcol->column_cur_size;
		save_data = bindcol->column_data;
		assert(bindcol->column_data == NULL);
		if (bindcol->bcp_column_data->is_null) {
			bindcol->column_cur_size = -1;
		} else if (is_blob_col(bindcol)) {
			bindcol->column_cur_size = bindcol->bcp_column_data->datalen;
			memset(&blob, 0, sizeof(blob));
			blob.textvalue = (TDS_CHAR *) bindcol->bcp_column_data->data;
			bindcol->column_data = (unsigned char *) &blob;
		} else {
			/* data are already in server format */
			bindcol->column_cur_size = TDS_MIN(bindcol->bcp_column_data->datalen, bindcol->on_server.column_size);
			bindcol->column_data = bindcol->bcp_column_data->data;
			bindcol->column_size = TDS_MAX(bindcol->column_size, bindcol->on_server.column_size);
		}
		rc = bindcol->funcs->put_data(tds, bindcol, true);
		bindcol->column_size = save_col_size;
		bindcol->column_cur_size = save_size;
		bindcol->column_data = save_data;

		TDS_PROPAGATE(rc);
	}
	return TDS_SUCCESS;
}

static TDSRET
tds7_send_record(TDSSOCKET *tds, TDSBCPINFO *bcpinfo, tds_bcp_get_col_data get_col_data, tds_bcp_null_error null_error, int offset)
{
	int i;

	/*
	 * Retrieve all data before sending, a deferred column can stop
	 * sending in the middle of the row.
	 */
	for (i = 0; i < bcpinfo->bindinfo->num_cols; i++) {
		TDSCOLUMN *bindcol = bcpinfo->bindinfo->columns[i];
		TDSRET rc;

		if (tds7_bcp_column_skipped(bcpinfo, bindcol))
			continue;

		bindcol->bcp_column_data->deferred = false;
		rc = get_col_data(bcpinfo, bindcol, i, offset);
		if (TDS_FAILED(rc)) {
			tdsdump_log(TDS_DBG_INFO1, "get_col_data (column %d) failed\n", i + 1);
			return rc;
		}
		tdsdump_log(TDS_DBG_INFO1, "gotten column %d length %d null %d deferred %d\n",
			    i + 1, bindcol->bcp_column_data->datalen, bindcol->bcp_column_data->is_null,
			    bindcol->bcp_column_data->deferred);

		if (bindcol->bcp_column_data->is_null) {
			if (!bindcol->column_nullable && !is_nullable_type(bindcol->on_server.column_type)) {
				if (null_error)
					null_error(bcpinfo, i, offset);
				return TDS_FAIL;
			}
		} else if (bindcol->bcp_column_data->deferred && !tds7_bcp_column_deferrable(bindcol)) {
			tdsdump_log(TDS_DBG_ERROR, "column %d cannot be deferred\n", i + 1);
			return TDS_FAIL;
		}
	}

	tds_put_byte(tds, TDS_ROW_TOKEN);	/* 0xd1 */
	return tds7_send_columns(tds, bcpinfo, 0);
}

/**
 * Send text/image columns of a row (TDS 5.0), starting from a given column.
 * Stops at the first deferred column.
 * \param get_col_data function to retrieve data, NULL if data are already retrieved
 */
static TDSRET
tds5_send_blobs(TDSSOCKET *tds, TDSBCPINFO *bcpinfo, tds_bcp_get_col_data get_col_data, int offset, int start_col)
{
	int i;

	for (i = start_col; i < bcpinfo->bindinfo->num_cols; i++) {
		TDSCOLUMN *bindcol = bcpinfo->bindinfo->columns[i];

		if (!type_has_textptr(bindcol->on_server.column_type))
			continue;

		/* Elide trailing NULLs */
		if (bindcol->bcp_column_data->is_null) {
			int j;

			for (j = i + 1; j < bcpinfo->bindinfo->num_cols; ++j) {
				TDSCOLUMN *bindcol2 = bcpinfo->bindinfo->columns[j];

				if (type_has_textptr(bindcol2->column_type) && !bindcol2->bcp_column_data->is_null)
					break;
			}
			if (j == bcpinfo->bindinfo->num_cols)
				break;
		}

		if (get_col_data)
			TDS_PROPAGATE(tds5_get_col_data_or_dflt(get_col_data, bcpinfo, bindcol, offset, i));

		/* unknown but zero */
		tds_put_smallint(tds, 0);
		TDS_PUT_BYTE(tds, bindcol->on_server.column_type);
		tds_put_byte(tds, 0xff - bcpinfo->blob_count);
		/*
		 * offset of txptr we stashed during variable
		 * column processing
		 */
		tds_put_smallint(tds, bindcol->column_textpos);
		tds_put_int(tds, bindcol->bcp_column_data->datalen);
		if (bindcol->bcp_column_data->deferred) {
			bcpinfo->blob_pending = true;
			bcpinfo->blob_col = i;
			bcpinfo->blob_left = bindcol->bcp_column_data->datalen;
			return TDS_SUCCESS;
		}
		tds_put_n(tds, bindcol->bcp_column_data->data, bindcol->bcp_column_data->datalen);
		bcpinfo->blob_count++;
	}
	return TDS_SUCCESS;
}

static TDSRET
tds5_send_record(TDSSOCKET *tds, TDSBCPINFO *bcpinfo, tds_bcp_get_col_data get_col_data, tds_bcp_null_error null_error, int offset)
{
	int row_pos = 0;
	int row_sz_pos;
	int var_cols_pos;
	int var_cols_written = 0;
	TDS_INT old_record_size = bcpinfo->bindinfo->row_size;
	unsigned char *record = bcpinfo->bindinfo->current_row;

	memset(record, '\0', old_record_size);	/* zero the rowbuffer */

	/* SAP ASE Datarows-locked tables expect additional 4 blank bytes before everything else */
	if (bcpinfo->datarows_locking)
		row_pos += 4;

	/*
	 * offset 0 = number of var columns
	 * offset 1 = row number.  zeroed (datasever assigns)
	 */
	var_cols_pos = row_pos;
	row_pos += 2;

	if ((row_pos = tds5_bcp_add_fixed_columns(bcpinfo, get_col_data, null_error, offset, record, row_pos)) < 0)
		return TDS_FAIL;

	row_sz_pos = row_pos;

	/* potential variable columns to write */

	row_pos = tds5_bcp_add_variable_columns(bcpinfo, get_col_data, null_error, offset, record, row_pos, &var_cols_written);
	if (row_pos < 0)
		return TDS_FAIL;


	if (var_cols_written) {
		TDS_PUT_UA2LE(&record[row_sz_pos], row_pos);
		record[var_cols_pos] = var_cols_written;
	}

	tdsdump_log(TDS_DBG_INFO1, "old_record_size = %d new size = %d \n", old_record_size, row_pos);

	tds_put_smallint(tds, row_pos);
	tds_put_n(tds, record, row_pos);

	/* row is done, now handle any text/image data */
	bcpinfo->blob_count = 0;
	return tds5_send_blobs(tds, bcpinfo, get_col_data, offset, 0);
}

/**
 * Send one row of data to server
 * \tds
 * \param bcpinfo BCP information
 * \param get_col_data function to call to retrieve data to be sent
 * \param ignored function to call if we try to send NULL if not allowed (not used)
 * \param offset passed to get_col_data and null_error to specify the row to get
 * \return TDS_SUCCESS or TDS_FAIL.
 */
TDSRET
tds_bcp_send_record(TDSSOCKET *tds, TDSBCPINFO *bcpinfo,
		    tds_bcp_get_col_data get_col_data, tds_bcp_null_error null_error, int offset)
{
	TDSRET rc;
	TDSFREEZE row;

	tdsdump_log(TDS_DBG_FUNC, "tds_bcp_send_bcp_record(%p, %p, %p, %p, %d)\n", tds, bcpinfo, get_col_data, null_error, offset);

	/* previous row not completed */
	if (bcpinfo->blob_pending)
		return TDS_FAIL;

	if (tds->out_flag != TDS_BULK || tds_set_state(tds, TDS_WRITING) != TDS_WRITING)
		return TDS_FAIL;

	tds_freeze(tds, &row, 0);
	if (IS_TDS7_PLUS(tds->conn))
		rc = tds7_send_record(tds, bcpinfo, get_col_data, null_error, offset);
	else
		rc = tds5_send_record(tds, bcpinfo, get_col_data, null_error, offset);

	if (TDS_SUCCEED(rc)) {
		/* row will be completed by tds_bcp_send_blob_data */
		if (!bcpinfo->blob_pending)
			bcpinfo->rows_sent++;
		tds_freeze_close(&row);
	} else {
		bcpinfo->blob_pending = false;
		tds_freeze_abort(&row);
	}

	tds_set_state(tds, TDS_SENDING);
	return rc;
}

/**
 * Send data for a deferred blob column.
 * tds_bcp_send_record stops sending a row at the first deferred column
 * (see BCPCOLDATA::deferred), data for that column are then sent with
 * this function, possibly in multiple chunks. When all data for the
 * column are sent the rest of the row is sent, stopping at the next
 * deferred column, if any.
 * Data are sent as they are, they must be already in server format.
 * \tds
 * \param bcpinfo BCP information
 * \param data    data to send
 * \param len     length of data, cannot exceed data still to be sent
 *                for the column (bcpinfo->blob_left)
 * \return TDS_SUCCESS or TDS_FAIL.
 */
TDSRET
tds_bcp_send_blob_data(TDSSOCKET *tds, TDSBCPINFO *bcpinfo, const void *data, TDS_INT len)
{
	TDSCOLUMN *bindcol;
	TDSRET rc = TDS_SUCCESS;

	tdsdump_log(TDS_DBG_FUNC, "tds_bcp_send_blob_data(%p, %p, %p, %d)\n", tds, bcpinfo, data, len);

	if (!bcpinfo->blob_pending || len < 0 || len > bcpinfo->blob_left || (len > 0 && !data))
		return TDS_FAIL;

	if (tds->out_flag != TDS_BULK || tds_set_state(tds, TDS_WRITING) != TDS_WRITING)
		return TDS_FAIL;

	bindcol = bcpinfo->bindinfo->columns[bcpinfo->blob_col];
	if (len > 0) {
		/* PLP chunk */
		if (IS_TDS7_PLUS(tds->conn) && bindcol->column_varint_size == 8)
			tds_put_int(tds, len);
		tds_put_n(tds, data, len);
		bcpinfo->blob_left -= len;
	}

	if (bcpinfo->blob_left == 0) {
		/* column completed, send the rest of the row */
		bcpinfo->blob_pending = false;
		if (IS_TDS7_PLUS(tds->conn)) {
			/* PLP terminator */
			if (bindcol->column_varint_size == 8)
				tds_put_int(tds, 0);
			rc = tds7_send_columns(tds, bcpinfo, bcpinfo->blob_col + 1);
		} else {
			bcpinfo->blob_count++;
			rc = tds5_send_blobs(tds, bcpinfo, NULL, 0, bcpinfo->blob_col + 1);
		}
		if (TDS_SUCCEED(rc) && !bcpinfo->blob_pending)
			bcpinfo->rows_sent++;
	}

	tds_set_state(tds, TDS_SENDING);
	return rc;
}

static inline void
tds5_swap_data(const TDSCOLUMN *col TDS_UNUSED, void *p TDS_UNUSED)
{
#ifdef WORDS_BIGENDIAN
	tds_swap_datatype(tds_get_conversion_type(col->on_server.column_type, col->column_size), p);
#endif
}

/**
 * Check if a column is stored in the variable part of the row.
 * \param bcpinfo BCP information
 * \param i index of the column
 */
static bool
tds5_bcp_is_variable_column(const TDSBCPINFO *bcpinfo, int i)
{
	const TDSCOLUMN *bcpcol = bcpinfo->bindinfo->columns[i];

	/* if possible check information from server */
	if (bcpinfo->sybase_count > i)
		return bcpinfo->sybase_colinfo[i].offset < 0;

	return is_nullable_type(bcpcol->on_server.column_type) || bcpcol->column_nullable;
}

/**
 * Add fixed size columns to the row
 * \param bcpinfo BCP information
 * \param get_col_data function to call to retrieve data to be sent
 * \param ignored function to call if we try to send NULL if not allowed (not used)
 * \param offset passed to get_col_data and null_error to specify the row to get
 * \param rowbuffer row buffer to write to
 * \param start row buffer last end position
 * \returns new row length or -1 on error.
 */
static int
tds5_bcp_add_fixed_columns(TDSBCPINFO *bcpinfo, tds_bcp_get_col_data get_col_data, tds_bcp_null_error null_error,
			   int offset, unsigned char * rowbuffer, int start)
{
	TDS_NUMERIC *num;
	int row_pos = start;
	int cpbytes;
	int i;
	int bitleft = 0, bitpos = 0;

	assert(bcpinfo);
	assert(rowbuffer);

	tdsdump_log(TDS_DBG_FUNC, "tds5_bcp_add_fixed_columns(%p, %p, %p, %d, %p, %d)\n",
		    bcpinfo, get_col_data, null_error, offset, rowbuffer, start);

	for (i = 0; i < bcpinfo->bindinfo->num_cols; i++) {

		TDSCOLUMN *const bcpcol = bcpinfo->bindinfo->columns[i];
		const TDS_INT column_size = bcpcol->on_server.column_size;

		if (tds5_bcp_is_variable_column(bcpinfo, i))
			continue;

		tdsdump_log(TDS_DBG_FUNC, "tds5_bcp_add_fixed_columns column %d (%s) is a fixed column\n", i + 1,
			    tds_dstr_cstr(&bcpcol->column_name));

		if (TDS_FAILED(tds5_get_col_data_or_dflt(get_col_data, bcpinfo, bcpcol, offset, i))) {
			tdsdump_log(TDS_DBG_INFO1, "get_col_data (column %d) failed\n", i + 1);
			return -1;
		}

		/* We have no way to send a NULL at this point, return error to client */
		if (bcpcol->bcp_column_data->is_null) {
			tdsdump_log(TDS_DBG_ERROR, "tds5_bcp_add_fixed_columns column %d is a null column\n", i + 1);
			/* No value or default value available and NULL not allowed. */
			if (null_error)
				null_error(bcpinfo, i, offset);
			return -1;
		}

		if (is_numeric_type(bcpcol->on_server.column_type)) {
			num = (TDS_NUMERIC *) bcpcol->bcp_column_data->data;
			cpbytes = tds_numeric_bytes_per_prec[num->precision];
			memcpy(&rowbuffer[row_pos], num->array, cpbytes);
		} else if (bcpcol->column_type == SYBBIT) {
			/* all bit are collapsed together */
			if (!bitleft) {
				bitpos = row_pos++;
				bitleft = 8;
				rowbuffer[bitpos] = 0;
			}
			if (bcpcol->bcp_column_data->data[0])
				rowbuffer[bitpos] |= 256 >> bitleft;
			--bitleft;
			continue;
		} else {
			cpbytes = bcpcol->bcp_column_data->datalen > column_size ?
				  column_size : bcpcol->bcp_column_data->datalen;
			memcpy(&rowbuffer[row_pos], bcpcol->bcp_column_data->data, cpbytes);
			tds5_swap_data(bcpcol, &rowbuffer[row_pos]);

			/* CHAR data may need padding out to the database length with blanks */
			/* TODO check binary !!! */
			if (bcpcol->column_type == SYBCHAR && cpbytes < column_size)
				memset(rowbuffer + row_pos + cpbytes, ' ', column_size - cpbytes);
		}

		row_pos += column_size;
	}
	return row_pos;
}

/**
 * Add variable size columns to the row
 *
 * \param bcpinfo BCP information already prepared
 * \param get_col_data function to call to retrieve data to be sent
 * \param null_error function to call if we try to send NULL if not allowed
 * \param offset passed to get_col_data and null_error to specify the row to get
 * \param rowbuffer The row image that will be sent to the server. 
 * \param start Where to begin copying data into the rowbuffer. 
 * \param pncols Address of output variable holding the count of columns added to the rowbuffer.  
 * 
 * \return length of (potentially modified) rowbuffer, or -1.
 */
static int
tds5_bcp_add_variable_columns(TDSBCPINFO *bcpinfo, tds_bcp_get_col_data get_col_data, tds_bcp_null_error null_error,
			      int offset, TDS_UCHAR* rowbuffer, int start, int *pncols)
{
	TDS_USMALLINT offsets[256];
	unsigned int i, row_pos;
	unsigned int ncols = 0;

	assert(bcpinfo);
	assert(rowbuffer);
	assert(pncols);

	tdsdump_log(TDS_DBG_FUNC, "%4s %8s %18s %18s %8s\n", 	"col", 
								"type", 
								"is_nullable_type", 
								"column_nullable", 
								"is null" );
	for (i = 0; i < bcpinfo->bindinfo->num_cols; i++) {
		TDSCOLUMN *bcpcol = bcpinfo->bindinfo->columns[i];
		tdsdump_log(TDS_DBG_FUNC, "%4d %8d %18s %18s %8s\n", 	i,
									bcpcol->on_server.column_type,
									is_nullable_type(bcpcol->on_server.column_type)? "yes" : "no",
									bcpcol->column_nullable? "yes" : "no",
									bcpcol->bcp_column_data->is_null? "yes" : "no" );
	}

	/* the first two bytes of the rowbuffer are reserved to hold the entire record length */
	row_pos = start + 2;
	offsets[0] = row_pos;

	tdsdump_log(TDS_DBG_FUNC, "%4s %8s %8s %8s\n", "col", "ncols", "row_pos", "cpbytes");

	for (i = 0; i < bcpinfo->bindinfo->num_cols; i++) {
		unsigned int cpbytes = 0;
		TDSCOLUMN *bcpcol = bcpinfo->bindinfo->columns[i];

		/*
		 * Is this column of "variable" type, i.e. NULLable
		 * or naturally variable length e.g. VARCHAR
		 */
		if (!tds5_bcp_is_variable_column(bcpinfo, i))
			continue;

		tdsdump_log(TDS_DBG_FUNC, "%4d %8d %8d %8d\n", i, ncols, row_pos, cpbytes);

		if (TDS_FAILED(tds5_get_col_data_or_dflt(get_col_data, bcpinfo, bcpcol, offset, i)))
			return -1;

		/* If it's a NOT NULL column, and we have no data, throw an error.
		 * This is the behavior for Sybase, this function is only used for Sybase */
		if (!bcpcol->column_nullable && bcpcol->bcp_column_data->is_null) {
			/* No value or default value available and NULL not allowed. */
			if (null_error)
				null_error(bcpinfo, i, offset);
			return -1;
		}

		/* move the column buffer into the rowbuffer */
		if (!bcpcol->bcp_column_data->is_null) {
			if (type_has_textptr(bcpcol->on_server.column_type)) {
				cpbytes = 16;
				bcpcol->column_textpos = row_pos;               /* save for data write */
			} else if (is_numeric_type(bcpcol->on_server.column_type)) {
				TDS_NUMERIC *num = (TDS_NUMERIC *) bcpcol->bcp_column_data->data;
				cpbytes = tds_numeric_bytes_per_prec[num->precision];
				memcpy(&rowbuffer[row_pos], num->array, cpbytes);
			} else if ((bcpcol->column_type == SYBVARCHAR || bcpcol->column_type == SYBCHAR)
				   && bcpcol->bcp_column_data->datalen == 0) {
				cpbytes = 1;
				rowbuffer[row_pos] = ' ';
			} else {
				cpbytes = bcpcol->bcp_column_data->datalen > bcpcol->column_size ?
					bcpcol->column_size : bcpcol->bcp_column_data->datalen;
				/*
				 * Sybase stores variable binary data without trailing
				 * zeroes (keeping at least a byte), do the same as
				 * a normal insert.
				 * UNI(VAR)CHAR are sent as binary but contain UTF-16
				 * so zeroes are part of the characters.
				 */
				if (is_binary_type(bcpcol->on_server.column_type)
				    && bcpcol->column_usertype != USER_UNICHAR_TYPE
				    && bcpcol->column_usertype != USER_UNIVARCHAR_TYPE)
					while (cpbytes > 1 && bcpcol->bcp_column_data->data[cpbytes - 1] == 0)
						--cpbytes;
				memcpy(&rowbuffer[row_pos], bcpcol->bcp_column_data->data, cpbytes);
				tds5_swap_data(bcpcol, &rowbuffer[row_pos]);
			}
		} else if (type_has_textptr(bcpcol->column_type)) {
			bcpcol->column_textpos = row_pos;
		}

		/* The offset table is fixed size; refuse a row with too many variable columns
		 * rather than overflowing it.
		 * Sybase 16 supports maximum 254 variable columns without "lock datarows".
		 */
		if (ncols + 1 >= TDS_VECTOR_SIZE(offsets))
			return -1;
		row_pos += cpbytes;
		offsets[++ncols] = row_pos;
		tdsdump_dump_buf(TDS_DBG_NETWORK, "BCP row buffer so far", rowbuffer, row_pos);
	}

	tdsdump_log(TDS_DBG_FUNC, "%4d %8d %8d\n", i, ncols, row_pos);

	/*
	 * The rowbuffer ends with an offset table and, optionally, an adjustment table.  
	 * The offset table has 1-byte elements that describe the locations of the start of each column in
	 * the rowbuffer.  If the largest offset is greater than 255, another table -- the adjustment table --
	 * is inserted just before the offset table.  It holds the high bytes. 
	 * 
	 * Both tables are laid out in reverse:
	 * 	#elements, offset N+1, offset N, offset N-1, ... offset 0
	 * E.g. for 2 columns you have 4 data points:
	 *	1.  How many elements (4)
	 *	2.  Start of column 3 (non-existent, "one off the end")
	 *	3.  Start of column 2
	 *	4.  Start of column 1
	 *  The length of each column is computed by subtracting its start from the its successor's start. 
	 *
	 * The algorithm below computes both tables. If the adjustment table isn't needed, the 
	 * effect is to overwrite it with the offset table.  
	 */
	while (ncols && offsets[ncols] == offsets[ncols-1])
		ncols--;	/* trailing NULL columns are not sent and are not included in the offset table */

	if (ncols && !bcpinfo->datarows_locking) {
		TDS_UCHAR *poff = rowbuffer + row_pos;
		unsigned int pfx_top = offsets[ncols] / 256u;

		tdsdump_log(TDS_DBG_FUNC, "ncols=%u poff=%p [%u]\n", ncols, poff, offsets[ncols]);

		if (offsets[ncols] / 256u == offsets[ncols - 1] / 256u)
			*poff++ = ncols + 1;
		/* this is some kind of run-length-prefix encoding */
		while (pfx_top) {
			unsigned int n_pfx = 1;

			for (i = 0; i <= ncols; ++i)
				if (offsets[i] / 256u < pfx_top)
					++n_pfx;
			*poff++ = n_pfx;
			--pfx_top;
		}
   
		tdsdump_log(TDS_DBG_FUNC, "poff=%p\n", poff);

		for (i=0; i <= ncols; i++)
			*poff++ = offsets[ncols-i] & 0xFF;
		row_pos = (unsigned int)(poff - rowbuffer);
	} else {		/* Datarows-locking */
		unsigned int col;

		for (col = ncols; col-- > 0;) {
			/* The DOL BULK format has a much simpler row table -- it's just a 2-byte length for every
			 * non-fixed column (does not have the extra "offset after the end" that the basic format has) */
			rowbuffer[row_pos++] = offsets[col] % 256u;
			rowbuffer[row_pos++] = offsets[col] / 256u;

			tdsdump_log(TDS_DBG_FUNC, "[DOL BULK offset table] col=%u offset=%u\n", col, offsets[col]);
		}
	}

	tdsdump_log(TDS_DBG_FUNC, "%4d %8d %8d\n", i, ncols, row_pos);
	tdsdump_dump_buf(TDS_DBG_NETWORK, "BCP row buffer", rowbuffer,  row_pos);

	*pncols = ncols;

	return ncols == 0? start : row_pos;
}

/**
 * Send BCP metadata to server.
 * Only for TDS 7.0+.
 * \tds
 * \param bcpinfo BCP information
 * \return TDS_SUCCESS or TDS_FAIL.
 */
static TDSRET
tds7_bcp_send_colmetadata(TDSSOCKET *tds, TDSBCPINFO *bcpinfo)
{
	TDSCOLUMN *bcpcol;
	int i, num_cols;

	tdsdump_log(TDS_DBG_FUNC, "tds7_bcp_send_colmetadata(%p, %p)\n", tds, bcpinfo);
	assert(tds && bcpinfo);

	if (tds->out_flag != TDS_BULK || tds_set_state(tds, TDS_WRITING) != TDS_WRITING)
		return TDS_FAIL;

	/* 
	 * Deep joy! For TDS 7 we have to send a colmetadata message followed by row data
	 */
	tds_put_byte(tds, TDS7_RESULT_TOKEN);	/* 0x81 */

	num_cols = 0;
	for (i = 0; i < bcpinfo->bindinfo->num_cols; i++) {
		bcpcol = bcpinfo->bindinfo->columns[i];
		if (tds7_bcp_column_skipped(bcpinfo, bcpcol))
			continue;
		num_cols++;
	}

	tds_put_smallint(tds, num_cols);

	for (i = 0; i < bcpinfo->bindinfo->num_cols; i++) {
		size_t converted_len;
		const char *converted_name;

		bcpcol = bcpinfo->bindinfo->columns[i];

		if (tds7_bcp_column_skipped(bcpinfo, bcpcol))
			continue;

		/*
		 * Fixed-size types cannot represent NULL, which a NOT NULL
		 * column with a default needs so SQL Server applies the default.
		 * Columns without a default keep the more compact type.
		 */
		if (bcpcol->column_has_default && bcpcol->column_varint_size == 0)
			tds_set_column_type(tds->conn, bcpcol, tds_get_null_type(bcpcol->on_server.column_type));

		if (IS_TDS72_PLUS(tds->conn))
			tds_put_int(tds, bcpcol->column_usertype);
		else
			tds_put_smallint(tds, bcpcol->column_usertype);
		tds_put_smallint(tds, bcpcol->column_flags);
		TDS_PUT_BYTE(tds, bcpcol->on_server.column_type);

		assert(bcpcol->funcs);
		bcpcol->funcs->put_info(tds, bcpcol);

		/* TODO put this in put_info. It seems that parameter format is
		 * different from BCP format
		 */
		if (type_has_textptr(bcpcol->on_server.column_type)) {
			converted_name = tds_convert_string(tds, tds->conn->char_convs[client2ucs2],
							    tds_dstr_cstr(&bcpinfo->tablename),
							    (int) tds_dstr_len(&bcpinfo->tablename), &converted_len);
			if (!converted_name) {
				tds_connection_close(tds->conn);
				return TDS_FAIL;
			}

			/* UTF-16 length is always size / 2 even for 4 byte letters (yes, 1 letter of length 2) */
			TDS_PUT_SMALLINT(tds, converted_len / 2);
			tds_put_n(tds, converted_name, converted_len);

			tds_convert_string_free(tds_dstr_cstr(&bcpinfo->tablename), converted_name);
		}

		converted_name = tds_convert_string(tds, tds->conn->char_convs[client2ucs2],
						    tds_dstr_cstr(&bcpcol->column_name),
						    (int) tds_dstr_len(&bcpcol->column_name), &converted_len);
		if (!converted_name) {
			tds_connection_close(tds->conn);
			return TDS_FAIL;
		}

		/* UTF-16 length is always size / 2 even for 4 byte letters (yes, 1 letter of length 2) */
		TDS_PUT_BYTE(tds, converted_len / 2);
		tds_put_n(tds, converted_name, converted_len);

		tds_convert_string_free(tds_dstr_cstr(&bcpcol->column_name), converted_name);
	}

	tds_set_state(tds, TDS_SENDING);
	return TDS_SUCCESS;
}

/**
 * Tell we finished sending BCP data to server
 * \tds
 * \param[out] rows_copied number of rows copied to server
 */
TDSRET
tds_bcp_done(TDSSOCKET *tds, int *rows_copied)
{
	tdsdump_log(TDS_DBG_FUNC, "tds_bcp_done(%p, %p)\n", tds, rows_copied);

	if (tds->out_flag != TDS_BULK || tds_set_state(tds, TDS_WRITING) != TDS_WRITING)
		return TDS_FAIL;

	tds_flush_packet(tds);

	tds_set_state(tds, TDS_PENDING);

	TDS_PROPAGATE(tds_process_simple_query(tds));

	if (rows_copied)
		*rows_copied = tds->rows_affected;

	return TDS_SUCCESS;
}

/**
 * Cancel sending BCP data to server.
 * Data not already sent are discarded, data already sent in the
 * current batch are not inserted.
 * \tds
 */
TDSRET
tds_bcp_cancel(TDSSOCKET *tds)
{
	TDSRET rc;

	tdsdump_log(TDS_DBG_FUNC, "tds_bcp_cancel(%p)\n", tds);

	if (tds->out_flag != TDS_BULK || tds_set_state(tds, TDS_WRITING) != TDS_WRITING)
		return TDS_FAIL;

	/* discard data not sent yet */
	tds_init_write_buf(tds);

	/*
	 * Packets could be already sent, for MSSQL terminate the
	 * message with the ignore flag so the server discards it.
	 * Sybase accepts the cancel request in the middle of a message.
	 */
	rc = TDS_SUCCESS;
	if (IS_TDS7_PLUS(tds->conn))
		rc = tds_write_packet(tds, TDS_STATUS_EOM | TDS_STATUS_IGNORE);
	tds_set_state(tds, TDS_PENDING);
	TDS_PROPAGATE(rc);

	TDS_PROPAGATE(tds_send_cancel(tds));
	return tds_process_cancel(tds);
}

/**
 * Start sending BCP data to server.
 * Initialize stream to accept data.
 * \tds
 * \param bcpinfo BCP information already prepared
 */
TDSRET
tds_bcp_start(TDSSOCKET *tds, TDSBCPINFO *bcpinfo)
{
	TDSRET rc;

	tdsdump_log(TDS_DBG_FUNC, "tds_bcp_start(%p, %p)\n", tds, bcpinfo);

	if (!IS_TDS50_PLUS(tds->conn))
		return TDS_FAIL;

	bcpinfo->blob_pending = false;

	TDS_PROPAGATE(tds_submit_query(tds, bcpinfo->insert_stmt));

	/* set we want to switch to bulk state */
	tds->bulk_query = true;

	/*
	 * In TDS 5 we get the column information as a result set from the "insert bulk" command.
	 */
	if (IS_TDS50(tds->conn))
		rc = tds5_process_insert_bulk_reply(tds, bcpinfo);
	else
		rc = tds_process_simple_query(tds);
	TDS_PROPAGATE(rc);

	tds->out_flag = TDS_BULK;
	if (tds_set_state(tds, TDS_SENDING) != TDS_SENDING)
		return TDS_FAIL;

	if (IS_TDS7_PLUS(tds->conn))
		tds7_bcp_send_colmetadata(tds, bcpinfo);
	
	return TDS_SUCCESS;
}

enum {
	/* list of columns we need, 0-nnn */
	BULKCOL_colcnt,
	BULKCOL_colid,
	BULKCOL_type,
	BULKCOL_length,
	BULKCOL_status,
	BULKCOL_offset,
	BULKCOL_dflt,

	/* number of columns needed */
	BULKCOL_COUNT,

	/* bitmask to have them all */
	BULKCOL_ALL = (1 << BULKCOL_COUNT) -1,
};

static int
tds5_bulk_insert_column(const char *name)
{
#define BULKCOL(n) do {\
	if (strcmp(name, #n) == 0) \
		return BULKCOL_ ## n; \
} while(0)

	switch (name[0]) {
	case 'c':
		BULKCOL(colcnt);
		BULKCOL(colid);
		break;
	case 'd':
		BULKCOL(dflt);
		break;
	case 't':
		BULKCOL(type);
		break;
	case 'l':
		BULKCOL(length);
		break;
	case 's':
		BULKCOL(status);
		break;
	case 'o':
		BULKCOL(offset);
		break;
	}
#undef BULKCOL
	return -1;
}

static void
tds5_read_bulk_defaults(TDSSOCKET *tds TDS_UNUSED, TDSRESULTINFO *res_info, TDSBCPINFO *bcpinfo)
{
	int i;
	TDS5COLINFO *syb_info = bcpinfo->sybase_colinfo;
	TDS5COLINFO *const syb_info_end = syb_info + bcpinfo->sybase_count;

	/* testing of behaviour of --ignoredefaults in ASE BCP client appears
	 * to show it behaves exactly as if defaults did not exist. For example
	 * a null value or omitted value for a default non-null column will
	 * give an error, instead of using the default. */
	if (!tds_dstr_isempty(&bcpinfo->hint) && strstr(tds_dstr_cstr(&bcpinfo->hint), "KEEP_NULLS"))
		return;

	tdsdump_log(TDS_DBG_INFO1, "Reading default value row.\n");

	for (i = 0; i < res_info->num_cols; ++i, ++syb_info) {
		TDSCOLUMN *col = res_info->columns[i];
		TDS_UCHAR *src = col->column_data;
		TDS_INT len = col->column_cur_size;

		if (type_has_textptr(col->column_type))
			src = (unsigned char *) ((TDSBLOB *) src)->textvalue;

		/* find next column having a default */
		for (;;) {
			/* avoid overflows */
			if (syb_info >= syb_info_end)
				return;

			if (syb_info->dflt)
				break;
			++syb_info;
		}

#if defined(TDS_DEBUG_DATA)
		if (TDS_UNLIKELY(tds_write_dump))
			tdsdump_col(tds_get_ctx(tds), col);
#endif

		syb_info->dflt_size = len;
		if (TDS_RESIZE(syb_info->dflt_value, len))
			memcpy(syb_info->dflt_value, src, len);
	}
}

static TDSRET
tds5_process_insert_bulk_reply(TDSSOCKET * tds, TDSBCPINFO *bcpinfo)
{
	TDS_INT res_type;
	TDS_INT done_flags;
	TDSRET  rc;
	TDSRET  ret = TDS_SUCCESS;
	bool row_match = false;
	TDSRESULTINFO *res_info;
	int icol;
	unsigned col_flags;
	/* position of the columns in the row */
	int cols_pos[BULKCOL_COUNT];
	int cols_values[BULKCOL_COUNT];
	TDS5COLINFO *colinfo;

#if ENABLE_EXTRA_CHECKS
	int num_defs = 0;
#endif

	CHECK_TDS_EXTRA(tds);

	while ((rc = tds_process_tokens(tds, &res_type, &done_flags, TDS_RETURN_DONE|TDS_RETURN_ROWFMT|TDS_RETURN_ROW)) == TDS_SUCCESS) {
		switch (res_type) {
		case TDS_ROWFMT_RESULT:
			/* check if it's the resultset with column information and save column positions */
			row_match = false;
			col_flags = 0;
			res_info = tds->current_results;
			if (!res_info)
				continue;
			for (icol = 0; icol < res_info->num_cols; ++icol) {
				const TDSCOLUMN *col = res_info->columns[icol];
				int scol = tds5_bulk_insert_column(tds_dstr_cstr(&col->column_name));
				if (scol < 0)
					continue;
				cols_pos[scol] = icol;
				col_flags |= 1 << scol;
			}
			if (col_flags == BULKCOL_ALL)
				row_match = true;
			break;
		case TDS_ROW_RESULT:
			/* get the results */
			col_flags = 0;
			res_info = tds->current_results;
			if (!res_info)
				continue;
			if (!row_match) {
				tds_extra_assert(res_info->num_cols == num_defs);
				tds5_read_bulk_defaults(tds, res_info, bcpinfo);
				continue;
			}
			for (icol = 0; icol < BULKCOL_COUNT; ++icol) {
				const TDSCOLUMN *col = res_info->columns[cols_pos[icol]];
				TDS_INT value = 0;

				/* NULL is read as 0 */
				if (col->column_cur_size >= 0 && !tds_try_get_int_col(tds, col, &value))
					break;
				col_flags |= 1 << icol;
				cols_values[icol] = value;
			}
			/* save information */
			if (col_flags != BULKCOL_ALL ||
				cols_values[BULKCOL_colcnt] < 1 ||
				cols_values[BULKCOL_colcnt] > 4096 || /* limit of columns accepted */
				cols_values[BULKCOL_colid] < 1 ||
				cols_values[BULKCOL_colid] > cols_values[BULKCOL_colcnt]) {
				rc = TDS_FAIL;
				break;
			}
			if (bcpinfo->sybase_colinfo == NULL) {
				bcpinfo->sybase_colinfo = calloc(cols_values[BULKCOL_colcnt], sizeof(*bcpinfo->sybase_colinfo));
				if (bcpinfo->sybase_colinfo == NULL) {
					rc = TDS_FAIL;
					break;
				}
				bcpinfo->sybase_count = cols_values[BULKCOL_colcnt];
			}
			/* bound check, colcnt could have changed from row to row */
			if (cols_values[BULKCOL_colid] > bcpinfo->sybase_count) {
				rc = TDS_FAIL;
				break;
			}
			colinfo = &bcpinfo->sybase_colinfo[cols_values[BULKCOL_colid] - 1];
			colinfo->type = cols_values[BULKCOL_type];
			colinfo->status = cols_values[BULKCOL_status];
			colinfo->offset = cols_values[BULKCOL_offset];
			colinfo->length = cols_values[BULKCOL_length];
			colinfo->dflt = !!cols_values[BULKCOL_dflt];
#if ENABLE_EXTRA_CHECKS
			if (colinfo->dflt)
				++num_defs;
#endif
			tdsdump_log(TDS_DBG_INFO1, "gotten row information %d type %d length %d status %d offset %d\n",
				    cols_values[BULKCOL_colid], colinfo->type, colinfo->length, colinfo->status, colinfo->offset);
			break;
		case TDS_DONE_RESULT:
		case TDS_DONEPROC_RESULT:
		case TDS_DONEINPROC_RESULT:
			if ((done_flags & TDS_DONE_ERROR) != 0)
				ret = TDS_FAIL;
		default:
			break;
		}
	}
	if (TDS_FAILED(rc))
		ret = rc;

	return ret;
}

static TDSRET
tds5_get_col_data_or_dflt(tds_bcp_get_col_data get_col_data, TDSBCPINFO *bulk, TDSCOLUMN *bcpcol, int offset, int colnum)
{
	TDSRET ret;
	BCPCOLDATA *coldata;

	bcpcol->bcp_column_data->deferred = false;
	ret = get_col_data(bulk, bcpcol, colnum, offset);
	/* errors must be reported, defaults are used only for NULL values */
	TDS_PROPAGATE(ret);
	coldata = bcpcol->bcp_column_data;
	if (coldata->deferred && !coldata->is_null
	    && (!type_has_textptr(bcpcol->on_server.column_type) || is_unicode_type(bcpcol->on_server.column_type))) {
		tdsdump_log(TDS_DBG_ERROR, "column %d cannot be deferred\n", colnum + 1);
		return TDS_FAIL;
	}
	if (coldata->is_null && bulk->sybase_colinfo != NULL && !type_has_textptr(bcpcol->column_type)) {
		const TDS5COLINFO *syb_info = &bulk->sybase_colinfo[colnum];

		if (!syb_info->dflt) {
			/* leave to NULL */
			if (!bcpcol->column_nullable)
				return TDS_FAIL;
		} else {
			if (!tds_reserve_bcp_column_data(coldata, syb_info->dflt_size))
				return TDS_FAIL;

			memcpy(coldata->data, syb_info->dflt_value, syb_info->dflt_size);
			coldata->datalen = syb_info->dflt_size;
			coldata->is_null = false;
		}
		return TDS_SUCCESS;
	}
	return ret;
}

/**
 * Free row data allocated in the result set.
 */
static void 
tds_bcp_row_free(TDSRESULTINFO* result, unsigned char *row TDS_UNUSED)
{
	result->row_size = 0;
	TDS_ZERO_FREE(result->current_row);
}

/**
 * Start bulk copy to server
 * \tds
 * \param bcpinfo BCP information already prepared
 */
TDSRET
tds_bcp_start_copy_in(TDSSOCKET *tds, TDSBCPINFO *bcpinfo)
{
	TDSCOLUMN *bcpcol;
	int i;
	TDS_INT8 fixed_col_len_tot = 0;
	TDS_INT8 variable_col_len_tot = 0;
	int column_bcp_data_size = 0;
	TDS_INT8 bcp_record_size = 0;
	TDSRET rc;
	TDS_INT var_cols;

	tdsdump_log(TDS_DBG_FUNC, "tds_bcp_start_copy_in(%p, %p)\n", tds, bcpinfo);

	TDS_PROPAGATE(tds_bcp_start_insert_stmt(tds, bcpinfo));

	rc = tds_bcp_start(tds, bcpinfo);
	if (TDS_FAILED(rc)) {
		/* TODO, in CTLib was _ctclient_msg(blkdesc->con, "blk_rowxfer", 2, 5, 1, 140, ""); */
		return rc;
	}

	/* 
	 * TDS5 BCP is coded to pack all columns into an internal buffer and then
	 * send the buffer (as opposed to TDS7 BCP which just calls wire put functions
	 * for each column). So we have to work out how big a buffer to allocate.
	 */
	var_cols = 0;

	if (IS_TDS50(tds->conn)) {
		for (i = 0; i < bcpinfo->bindinfo->num_cols; i++) {
	
			bcpcol = bcpinfo->bindinfo->columns[i];

			/*
			 * work out storage required for this datatype
			 * blobs always require 16, numerics vary, the
			 * rest can be taken from the server
			 */

			if (type_has_textptr(bcpcol->on_server.column_type))
				column_bcp_data_size  = 16;
			else if (is_numeric_type(bcpcol->on_server.column_type))
				column_bcp_data_size = tds_numeric_bytes_per_prec[bcpcol->column_prec];
			else
				column_bcp_data_size = bcpcol->column_size;
			/* an empty string is sent as a space */
			column_bcp_data_size = TDS_MAX(column_bcp_data_size, 1);

			/*
			 * now add that size into either fixed or variable
			 * column totals...
			 */

			if (tds5_bcp_is_variable_column(bcpinfo, i)) {
				var_cols++;
				variable_col_len_tot += column_bcp_data_size;
			} else {
				/* the row always advances by the size on the server */
				fixed_col_len_tot += TDS_MAX(column_bcp_data_size, bcpcol->on_server.column_size);
			}
		}

		/* number of variable columns, row number, data and row length */
		bcp_record_size = 2 + fixed_col_len_tot + 2 + variable_col_len_tot;

		if (bcpinfo->datarows_locking) {
			/* 4 blank bytes at the beginning and a 2 byte offset for each variable column */
			bcp_record_size += 4 + 2 * var_cols;
		} else {
			/*
			 * Adjustment table, with an entry every 256 bytes of the entire row (not only
			 * of the variable part) and a possible count, followed by the offset table
			 */
			bcp_record_size += bcp_record_size / 256 + 1 + (var_cols + 1);
		}

		tdsdump_log(TDS_DBG_FUNC, "current_record_size = %d\n", bcpinfo->bindinfo->row_size);
		tdsdump_log(TDS_DBG_FUNC, "bcp_record_size     = %" PRId64 "\n", bcp_record_size);

		/* sizes come from the server, avoid overflows */
		if (bcp_record_size > 0x7fffffff)
			return TDS_FAIL;

		if (bcp_record_size > bcpinfo->bindinfo->row_size) {
			if (!TDS_RESIZE(bcpinfo->bindinfo->current_row, (size_t) bcp_record_size)) {
				tdsdump_log(TDS_DBG_FUNC, "could not realloc current_row\n");
				return TDS_FAIL;
			}
			bcpinfo->bindinfo->row_free = tds_bcp_row_free;
			bcpinfo->bindinfo->row_size = (TDS_INT) bcp_record_size;
		}
	}

	return TDS_SUCCESS;
}

/** \cond HIDDEN_SYMBOLS */
#if defined(_WIN32) && defined(HAVE__LOCK_FILE) && defined(HAVE__UNLOCK_FILE)
#define TDS_HAVE_STDIO_LOCKED 1
#define flockfile(s) _lock_file(s)
#define funlockfile(s) _unlock_file(s)
#define getc_unlocked(s) _getc_nolock(s)
#define feof_unlocked(s) _feof_nolock(s)
#endif

#ifndef TDS_HAVE_STDIO_LOCKED
#undef getc_unlocked
#undef feof_unlocked
#undef flockfile
#undef funlockfile
#define getc_unlocked(s) getc(s)
#define feof_unlocked(s) feof(s)
#define flockfile(s) do { } while(0)
#define funlockfile(s) do { } while(0)
#endif
/** \endcond */

/** Check if a circular buffer matches a string of same length. Requires length > 0.  */
static bool
cbuf_match(const char *cbuf, size_t cbuf_size, size_t cpos, const char *match)
{
	if (cbuf_size == 1)
		return cbuf[0] == match[0];
	if (cbuf_size == 2)
		return cbuf[cpos] == match[0] && cbuf[!cpos] == match[1];

	return !memcmp(cbuf + cpos, match, cbuf_size - cpos)
		&& !memcmp(cbuf, match + cbuf_size - cpos, cpos);
}

/**
 * Reads a chunk of data from file stream checking for terminator
 * \param stream file stream
 * \param ptr buffer where to read data
 * \param len length of buffer
 */
static int
tds_file_stream_read(TDSINSTREAM *stream, void *ptr, size_t len)
{
	TDSFILESTREAM *s = (TDSFILESTREAM *) stream;
	char ch;
	char *p = (char *) ptr;

	while (len) {
		if (cbuf_match(s->cbuf, s->term_len, s->cpos, s->terminator))
			return p - (char *) ptr;

		/* It didn't; output from the circular buffer and input a new character */
		if (s->inpos < s->inlen)
			ch = s->inbuf[s->inpos++];
		else if (tds_file_stream_read_raw(s, &ch, 1) != 1)
			return -1;

		*p++ = s->cbuf[s->cpos];
		--len;

		s->cbuf[s->cpos++] = ch;
		if (s->cpos == s->term_len)
			s->cpos = 0;
	}
	return p - (char *) ptr;
}

/* Read raw data from stream (no terminator or iconv) */
size_t
tds_file_stream_read_raw(TDSFILESTREAM *stream, void *ptr, size_t n)
{
	char *cptr = ptr;

	while (n) {
		size_t chunk;

		/* Buffer some more data if we consumed it all */
		if (stream->inlen == stream->inpos) {
			stream->inpos = 0;
			stream->inlen = fread(stream->inbuf, 1, sizeof(stream->inbuf), stream->f);
			if (stream->inlen == 0)
				break;
			stream->offset += stream->inlen;
		}

		/* Output data from buffer */
		chunk = TDS_MIN(stream->inlen - stream->inpos, n);

		if (chunk > 0) {
			memcpy(cptr, stream->inbuf + stream->inpos, chunk);
			cptr += chunk;
			stream->inpos += chunk;
			n -= chunk;
		}
	}

	return cptr - (char *) ptr;
}

#if ENABLE_EXTRA_CHECKS && (defined(__MINGW32__) || defined(_MSC_VER))
static void
check_binary_mode(FILE *f)
{
	const int mode = _setmode(fileno(f), _O_BINARY);

#ifndef _O_WTEXT
#define _O_WTEXT 0
#endif
#ifndef _O_U16TEXT
#define _O_U16TEXT 0
#endif
#ifndef _O_U8TEXT
#define _O_U8TEXT 0
#endif
	const int text_modes = _O_TEXT | _O_WTEXT | _O_U16TEXT | _O_U8TEXT;

	assert((mode & _O_BINARY) != 0);
	assert((mode & text_modes) == 0);
	_setmode(fileno(f), mode);
}
#else
#define check_binary_mode(f) do {} while(0)
#endif

TDSRET
tds_file_stream_init(TDSFILESTREAM *stream, FILE *f)
{
	offset_type offset;

	memset(stream, 0, sizeof(*stream));
	if (!f)
		return TDS_FAIL;

	check_binary_mode(f);

	offset = ftello(f);
	if (offset == -1) {
		fclose(f);
		return TDS_FAIL;
	}

	stream->f = f;
	stream->stream.read = tds_file_stream_read;
	stream->offset = offset;
	return TDS_SUCCESS;
}

TDSRET
tds_file_stream_close(TDSFILESTREAM *stream)
{
	int ret = stream->f ? fclose(stream->f) : 0;

	memset(stream, 0, sizeof(*stream));
	return ret;
}

/** Sets the terminator and also performs an initial population of the circular buffer */
static TDSRET
tds_file_stream_use_terminator(TDSFILESTREAM *stream, const char *term, size_t term_len)
{
	size_t readed;

	if (term_len > sizeof(stream->cbuf))
		return TDS_FAIL;

	stream->terminator = term;
	stream->term_len = term_len;
	stream->cpos = 0;

	if (term_len == 0)
		return TDS_SUCCESS;

	/* Have to have initial data to populate the circular buffer (if the file contains
	 * less data than the length of 1 expected terminator, it means file is corrupt)
	 */
	readed = tds_file_stream_read_raw(stream, stream->cbuf, term_len);
	if (readed != term_len) {
		if (readed == 0 && feof(stream->f))
			return TDS_NO_MORE_RESULTS;
		return TDS_FAIL;
	}

	return TDS_SUCCESS;
}

TDSRET
tds_file_stream_seek_set(TDSFILESTREAM *stream, offset_type seek_to)
{
	if (fseeko(stream->f, seek_to, SEEK_SET) != 0)
		return TDS_FAIL;

	stream->offset = seek_to;
	stream->inpos = 0;
	stream->inlen = 0;
	return TDS_SUCCESS;
}

offset_type
tds_file_stream_tell(TDSFILESTREAM *stream)
{
	return stream->offset - (stream->inlen - stream->inpos);
}

/**
 * Read a data file, passing the data through iconv().
 * \retval TDS_SUCCESS  success
 * \retval TDS_FAIL     error reading the column
 * \retval TDS_NO_MORE_RESULTS end of file detected
 */
TDSRET
tds_bcp_fread(TDSSOCKET *tds, TDSICONV *char_conv, TDSFILESTREAM *stream,
	      const char *terminator, size_t term_len, char **outbuf, size_t *outbytes)
{
	TDSRET res;
	TDSDYNAMICSTREAM w;

	/* Prepare input stream, returning TDS_NO_MORE_RESULTS if there
	 * is not enough data in the stream for even one terminator -- this
	 * indicates a clean end-of-file being reached, as opposed to
	 * ending the file while looking for a terminator, which will generate
	 * a TDS_FAIL from tds_copy_stream().
	 */
	res = tds_file_stream_use_terminator(stream, terminator, term_len);
	if (res != TDS_SUCCESS)
		return res;

	/* prepare output streams */
	TDS_PROPAGATE(tds_dynamic_stream_init(&w, (void **) outbuf, 0));

	/* convert/copy from input stream to output one */
	flockfile(stream->f);
	if (char_conv == NULL)
		res = tds_copy_stream(&stream->stream, &w.stream);
	else
		res = tds_convert_stream(tds, char_conv, to_server, &stream->stream, &w.stream);
	funlockfile(stream->f);

	/* Avoid any dangling pointers */
	tds_file_stream_use_terminator(stream, NULL, 0);

	TDS_PROPAGATE(res);

	*outbytes = w.size;

	/* terminate buffer */
	if (!w.stream.buf_len)
		return TDS_FAIL;

	((char *) w.stream.buffer)[0] = 0;
	w.stream.write(&w.stream, 1);

	return res;
}

/**
 * Start writing writetext request.
 * This request start a bulk session.
 * \tds
 * \param objname table name
 * \param textptr TEXTPTR (see sql documentation)
 * \param timestamp data timestamp
 * \param with_log is log is enabled during insert
 * \param size bytes to be inserted
 */
TDSRET
tds_writetext_start(TDSSOCKET *tds, const char *objname, const char *textptr, const char *timestamp, int with_log, TDS_UINT size)
{
	TDSRET rc;

	/* TODO mssql does not like timestamp */
	rc = tds_submit_queryf(tds,
			      "writetext bulk %s 0x%s timestamp = 0x%s%s",
			      objname, textptr, timestamp, with_log ? " with log" : "");
	TDS_PROPAGATE(rc);

	/* set we want to switch to bulk state */
	tds->bulk_query = true;

	/* read the end token */
	TDS_PROPAGATE(tds_process_simple_query(tds));

	tds->out_flag = TDS_BULK;
	if (tds_set_state(tds, TDS_WRITING) != TDS_WRITING)
		return TDS_FAIL;

	tds_put_int(tds, size);

	tds_set_state(tds, TDS_SENDING);
	return TDS_SUCCESS;
}

/**
 * Send some data in the writetext request started by tds_writetext_start.
 * You should write in total (with multiple calls to this function) all
 * bytes declared calling tds_writetext_start.
 * \tds
 * \param text data to write
 * \param size data size in bytes
 */
TDSRET
tds_writetext_continue(TDSSOCKET *tds, const TDS_UCHAR *text, TDS_UINT size)
{
	if (tds->out_flag != TDS_BULK || tds_set_state(tds, TDS_WRITING) != TDS_WRITING)
		return TDS_FAIL;

	/* TODO check size left */
	tds_put_n(tds, text, size);

	tds_set_state(tds, TDS_SENDING);
	return TDS_SUCCESS;
}

/**
 * Finish sending writetext data.
 * \tds
 */
TDSRET
tds_writetext_end(TDSSOCKET *tds)
{
	if (tds->out_flag != TDS_BULK || tds_set_state(tds, TDS_WRITING) != TDS_WRITING)
		return TDS_FAIL;

	tds_flush_packet(tds);
	tds_set_state(tds, TDS_PENDING);
	return TDS_SUCCESS;
}
