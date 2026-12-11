/* datacopy - Program to move database table between servers
 * Copyright (C) 2004-2005  Bill Thompson
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 59 Temple Place - Suite 330,
 * Boston, MA 02111-1307, USA.
 */

#include <config.h>

#include <stdio.h>

#if HAVE_STDLIB_H
#include <stdlib.h>
#endif /* HAVE_STDLIB_H */

#if HAVE_STRING_H
#include <string.h>
#endif /* HAVE_STRING_H */

#if HAVE_STRINGS_H
#include <strings.h>
#endif /* HAVE_STRINGS_H */

#if HAVE_UNISTD_H
#include <unistd.h>
#endif

#include <freetds/bool.h>
#include <freetds/time.h>
#include <freetds/sysdep_private.h>
#include <freetds/utils.h>
#include <freetds/utils/path.h>

#if HAVE_LOCALE_H
#include <locale.h>
#endif

#include <sybfront.h>
#include <sybdb.h>

#include <freetds/replacements.h>
#include <freetds/macros.h>

typedef struct
{
	char *user;
	char *pass;
	char *server;
	char *db;
	char *dbobject;
} OBJECTINFO;

typedef struct pd
{
	int batchsize;
	int packetsize;
	OBJECTINFO src, dest;
	char *owner;
	int textsize;
	int tflag;
	int aflag;
	int cflag;
	int Sflag;
	int Dflag;
	int bflag;
	int pflag;
	int Eflag;
	int vflag;
} BCPPARAMDATA;

static void pusage(void);
static bool process_parameters(int, char **, struct pd *);
static bool login_to_databases(const BCPPARAMDATA * pdata, DBPROCESS ** dbsrc, DBPROCESS ** dbdest);
static bool create_target_table(char *sobjname, char *owner, char *dobjname, DBPROCESS * dbsrc, DBPROCESS * dbdest);
static bool check_table_structures(char *sobjname, char *dobjname, DBPROCESS * dbsrc, DBPROCESS * dbdest);
static bool transfer_data(const BCPPARAMDATA * params, DBPROCESS * dbsrc, DBPROCESS * dbdest);
static RETCODE set_textsize(DBPROCESS * dbproc, int textsize);
static void free_params(BCPPARAMDATA * params);

static int err_handler(DBPROCESS *, int, int, int, char *, char *);
static int msg_handler(DBPROCESS *, DBINT, int, int, char *, char *, char *, int);

int tdsdump_open(const char *filename);

int
main(int argc, char **argv)
{
	int result = 1;
	BCPPARAMDATA params;

	DBPROCESS *dbsrc = NULL;
	DBPROCESS *dbtarget = NULL;

	setlocale(LC_ALL, "");

	memset(&params, '\0', sizeof(params));

	if (!process_parameters(argc, argv, &params)) {
		pusage();
		goto cleanup;
	}

	if (!login_to_databases(&params, &dbsrc, &dbtarget))
		goto cleanup;

	if (set_textsize(dbtarget, params.textsize) != SUCCEED || set_textsize(dbsrc, params.textsize) != SUCCEED)
		goto cleanup;

	if (params.cflag) {
		if (!create_target_table(params.src.dbobject, params.owner, params.dest.dbobject, dbsrc, dbtarget)) {
			fprintf(stderr, "datacopy: could not create target table %s.%s . terminating\n",
				params.owner, params.dest.dbobject);
			goto cleanup;
		}
	}

	if (!check_table_structures(params.src.dbobject, params.dest.dbobject, dbsrc, dbtarget)) {
		fprintf(stderr, "datacopy: table structures do not match. terminating\n");
		goto cleanup;
	}

	if (!transfer_data(&params, dbsrc, dbtarget)) {
		fprintf(stderr, "datacopy: table copy failed.\n");
		fprintf(stderr, "           the data may have been partially copied into the target database \n");
		goto cleanup;
	}

	result = 0;

cleanup:
	if (dbsrc)
		dbclose(dbsrc);
	if (dbtarget)
		dbclose(dbtarget);
	free_params(&params);

	return result;
}

static void
gets_alloc(char **dest)
{
	char reply[256];

	free(*dest);
	if (fgets(reply, sizeof(reply), stdin) != NULL) {
		char *p = strchr(reply, '\n');

		if (p)
			*p = 0;
		*dest = xstrdup(reply);
		memset(reply, 0, sizeof(reply));
		return;
	}
	fprintf(stderr, "datacopy: failed to read setting.\n");
	exit(1);
}

static void
dup_str(char **dest, char *src)
{
	free(*dest);
	*dest = xstrdup(src);
}

static bool
process_objectinfo(OBJECTINFO *oi, char *arg, const char *prompt)
{
	char *tok;

	tok = strsep(&arg, "/");
	if (!tok)
		return false;
	dup_str(&oi->server, tok);

	tok = strsep(&arg, "/");
	if (!tok)
		return false;
	dup_str(&oi->user, tok);

	tok = strsep(&arg, "/");
	if (!tok)
		return false;
	if (strcmp(tok, "-") == 0) {
		printf("%s", prompt);
		gets_alloc(&oi->pass);
	} else {
		dup_str(&oi->pass, tok);
		memset(tok, '*', strlen(tok));
	}

	tok = strsep(&arg, "/");
	if (!tok)
		return false;
	dup_str(&oi->db, tok);

	tok = strsep(&arg, "/");
	if (!tok)
		return false;
	dup_str(&oi->dbobject, tok);

	return true;
}

static bool
process_parameters(int argc, char **argv, BCPPARAMDATA *pdata)
{
	int opt;

	/* set some defaults */

	pdata->textsize = -1;
	pdata->batchsize = 1000;

	/* get the rest of the arguments */

	while ((opt = getopt(argc, argv, "b:p:tac:dS:D:T:Ev")) != -1) {
		switch (opt) {
		case 'b':
			pdata->bflag++;
			pdata->batchsize = atoi(optarg);
			break;
		case 'p':
			pdata->pflag++;
			pdata->packetsize = atoi(optarg);
			break;
		case 't':
			pdata->tflag++;
			break;
		case 'a':
			pdata->aflag++;
			break;
		case 'c':
			pdata->cflag++;
			if (optarg[0] == '-') {
				fprintf(stderr, "Invalid owner specified.\n");
				return false;
			}
			dup_str(&pdata->owner, optarg);
			break;
		case 'd':
			tdsdump_open("stderr");
			break;
		case 'S':
			pdata->Sflag++;
			if (!process_objectinfo(&pdata->src, optarg, "Enter Source Password: "))
				return false;
			break;
		case 'D':
			pdata->Dflag++;
			if (!process_objectinfo(&pdata->dest, optarg, "Enter Destination Password: "))
				return false;
			break;
		case 'T':
			pdata->textsize = opt = atoi(optarg);
			if (opt < 0 || opt > 0x7fffffff) {
				fprintf(stderr, "Invalid textsize specified.\n");
				return false;
			}
			break;
		case 'E':
			pdata->Eflag++;
			break;
		case 'v':
			pdata->vflag++;
			break;
		default:
			return false;
		}
	}
	/* one of these must be specified */

	if ((pdata->tflag + pdata->aflag + pdata->cflag) != 1) {
		fprintf(stderr, "one (and only one) of -t, -a or -c must be specified\n");
		return false;
	}

	if (!pdata->Sflag) {

		printf("\nNo [-S]ource information supplied.\n\n");
		printf("Enter Server   : ");
		gets_alloc(&pdata->src.server);

		printf("Enter Login    : ");
		gets_alloc(&pdata->src.user);

		printf("Enter Password : ");
		gets_alloc(&pdata->src.pass);

		printf("Enter Database : ");
		gets_alloc(&pdata->src.db);

		printf("Enter Table    : ");
		gets_alloc(&pdata->src.dbobject);
	}

	if (!pdata->Dflag) {

		printf("\nNo [-D]estination information supplied.\n\n");
		printf("Enter Server   : ");
		gets_alloc(&pdata->dest.server);

		printf("Enter Login    : ");
		gets_alloc(&pdata->dest.user);

		printf("Enter Password : ");
		gets_alloc(&pdata->dest.pass);

		printf("Enter Database : ");
		gets_alloc(&pdata->dest.db);

		printf("Enter Table    : ");
		gets_alloc(&pdata->dest.dbobject);
	}

	return true;
}

static bool
login_to_databases(const BCPPARAMDATA *pdata, DBPROCESS **dbsrc, DBPROCESS **dbdest)
{
	bool result = false;
	LOGINREC *slogin = NULL;
	LOGINREC *dlogin = NULL;

	/* Initialize DB-Library. */

	if (dbinit() == FAIL)
		return false;

	/*
	 * Install the user-supplied error-handling and message-handling
	 * routines. They are defined at the bottom of this source file.
	 */

	dberrhandle(err_handler);
	dbmsghandle(msg_handler);

	/*
	 * Allocate and initialize the LOGINREC structure to be used
	 * to open a connection to SQL Server.
	 */

	slogin = dblogin();

	if (pdata->src.user)
		DBSETLUSER(slogin, pdata->src.user);
	if (pdata->src.pass)
		DBSETLPWD(slogin, pdata->src.pass);
	if (pdata->src.db)
		DBSETLDBNAME(slogin, pdata->src.db);
	DBSETLAPP(slogin, "Migrate Data");

	/* use UTF-8 for both connections to not lose characters, whatever the locale is */
	DBSETLCHARSET(slogin, "UTF-8");
	DBSETLCHARCONV(slogin, TRUE);

	/* if packet size specified, set in login record */

	if (pdata->pflag && pdata->packetsize > 0) {
		DBSETLPACKET(slogin, pdata->packetsize);
	}

	/*
	 * Get a connection to the database.
	 */

	if ((*dbsrc = dbopen(slogin, pdata->src.server)) == (DBPROCESS *) NULL) {
		fprintf(stderr, "Can't connect to source server.\n");
		goto cleanup;
	}

	dlogin = dblogin();

	if (pdata->dest.user)
		DBSETLUSER(dlogin, pdata->dest.user);
	if (pdata->dest.pass)
		DBSETLPWD(dlogin, pdata->dest.pass);
	if (pdata->dest.db)
		DBSETLDBNAME(dlogin, pdata->dest.db);
	DBSETLAPP(dlogin, "Migrate Data");
	DBSETLCHARSET(dlogin, "UTF-8");
	DBSETLCHARCONV(dlogin, TRUE);

	/* Enable bulk copy for this connection. */

	BCP_SETL(dlogin, TRUE);

	/* if packet size specified, set in login record */

	if (pdata->pflag && pdata->packetsize > 0) {
		DBSETLPACKET(dlogin, pdata->packetsize);
	}

	/*
	 * Get a connection to the database.
	 */

	if ((*dbdest = dbopen(dlogin, pdata->dest.server)) == (DBPROCESS *) NULL) {
		fprintf(stderr, "Can't connect to destination server.\n");
		goto cleanup;
	}

	result = true;

cleanup:
	dbloginfree(slogin);
	dbloginfree(dlogin);
	return result;
}

static bool
create_target_table(char *sobjname, char *owner, char *dobjname, DBPROCESS *dbsrc, DBPROCESS *dbdest)
{
	char ls_command[8192];
	int i;
	const char *sep;

	DBINT num_cols;
	DBCOL2 colinfo;

	sprintf(ls_command, "select * from %s where 0=1", sobjname);

	if (dbcmd(dbsrc, ls_command) == FAIL) {
		fprintf(stderr, "dbcmd failed\n");
		return false;
	}

	if (dbsqlexec(dbsrc) == FAIL) {
		fprintf(stderr, "table %s not found on SOURCE\n", sobjname);
		return false;
	}

	while (dbresults(dbsrc) != NO_MORE_RESULTS)
		continue;

	sprintf(ls_command, "CREATE TABLE %s%s%s ", owner, owner[0] ? "." : "", dobjname);

	num_cols = dbnumcols(dbsrc);

	sep = "( ";
	for (i = 1; i <= num_cols; i++) {

		colinfo.SizeOfStruct = sizeof(colinfo);
		if (dbtablecolinfo(dbsrc, i, (DBCOL *) & colinfo) != SUCCEED)
			return false;

		strlcat(ls_command, sep, sizeof(ls_command));
		sep = ", ";

		strlcat(ls_command, colinfo.Name, sizeof(ls_command));
		strlcat(ls_command, " ", sizeof(ls_command));

		strlcat(ls_command, colinfo.ServerTypeDeclaration, sizeof(ls_command));

		strlcat(ls_command, colinfo.Identity ? " IDENTITY" : "", sizeof(ls_command));
		strlcat(ls_command, colinfo.Null ? " NULL" : " NOT NULL", sizeof(ls_command));
	}
	if (strlcat(ls_command, " )", sizeof(ls_command)) >= sizeof(ls_command)) {
		fprintf(stderr, "Buffer overflow building command to create table\n");
		return false;
	}

	if (dbcmd(dbdest, ls_command) == FAIL) {
		fprintf(stderr, "dbcmd failed\n");
		return false;
	}

	if (dbsqlexec(dbdest) == FAIL) {
		fprintf(stderr, "create table on DESTINATION failed\n");
		return false;
	}

	while (NO_MORE_RESULTS != dbresults(dbdest))
		continue;

	return true;
}

static RETCODE
set_textsize(DBPROCESS *dbproc, int textsize)
{
	char buf[32];

	if (textsize < 0)
		return SUCCEED;

	sprintf(buf, "%d", textsize);
	if (dbsetopt(dbproc, DBTEXTSIZE, buf, -1) == FAIL) {
		fprintf(stderr, "dbsetopt failed\n");
		return FAIL;
	}

	return SUCCEED;
}

static bool
check_table_structures(char *sobjname, char *dobjname, DBPROCESS *dbsrc, DBPROCESS *dbdest)
{
	char ls_command[256];
	int i, ret;

	DBINT src_numcols = 0;
	DBINT dest_numcols = 0;

	DBINT src_coltype, dest_coltype;
	DBINT src_collen, dest_collen;


	sprintf(ls_command, "select * from %s where 0=1", sobjname);

	if (dbcmd(dbsrc, ls_command) == FAIL) {
		fprintf(stderr, "dbcmd failed\n");
		return false;
	}

	if (dbsqlexec(dbsrc) == FAIL) {
		fprintf(stderr, "table %s not found on SOURCE\n", sobjname);
		return false;
	}

	while ((ret = dbresults(dbsrc)) == SUCCEED)
		src_numcols = dbnumcols(dbsrc);
	if (ret != NO_MORE_RESULTS) {
		fprintf(stderr, "Error in dbresults\n");
		return false;
	}
	if (0 == src_numcols) {
		fprintf(stderr, "Error in dbnumcols 1\n");
		return false;
	}

	sprintf(ls_command, "select * from %s where 0=1", dobjname);

	if (dbcmd(dbdest, ls_command) == FAIL) {
		fprintf(stderr, "dbcmd failed\n");
		return false;
	}

	if (dbsqlexec(dbdest) == FAIL) {
		fprintf(stderr, "table %s not found on DEST\n", sobjname);
		return false;
	}

	while ((ret = dbresults(dbdest)) == SUCCEED)
		dest_numcols = dbnumcols(dbdest);
	if (ret != NO_MORE_RESULTS) {
		fprintf(stderr, "Error in dbresults\n");
		return false;
	}
	if (0 == dest_numcols) {
		fprintf(stderr, "Error in dbnumcols 2\n");
		return false;
	}

	if (src_numcols != dest_numcols) {
		fprintf(stderr, "number of columns do not match. source : %d , dest: %d\n", src_numcols, dest_numcols);
		return false;
	}

	for (i = 1; i <= src_numcols; i++) {

		src_coltype = dbcoltype(dbsrc, i);
		src_collen = dbcollen(dbsrc, i);
		dest_coltype = dbcoltype(dbdest, i);
		dest_collen = dbcollen(dbdest, i);

		if ((src_coltype == SYBNUMERIC && dest_coltype == SYBNUMERIC) ||
		    (src_coltype == SYBDECIMAL && dest_coltype == SYBDECIMAL)
			) {
			continue;
		}

		if (src_coltype != dest_coltype || src_collen > dest_collen) {
			fprintf(stderr, "COLUMN TYPE MISMATCH: column %d\n", i);
			fprintf(stderr, "source: type %d, length %d\n", src_coltype, src_collen);
			fprintf(stderr, "dest  : type %d, length %d\n", dest_coltype, dest_collen);
			return false;
		}
	}
	return true;
}

static bool
transfer_data(const BCPPARAMDATA *params, DBPROCESS *dbsrc, DBPROCESS *dbdest)
{
	char ls_command[256];
	int col;

	DBINT src_numcols = 0;

	typedef struct migcoldata
	{
		DBINT coltype;
	} MIGCOLDATA;

	MIGCOLDATA *srcdata;

	DBINT rows_read = 0;
	DBINT rows_sent = 0;
	DBINT rows_done = 0;
	DBINT ret;

	struct timeval start_time;
	struct timeval end_time;
	double elapsed_time;

	DBCOL2 colinfo;
	bool identity_column_exists = false;

	if (params->vflag) {
		printf("\nStarting copy...\n");
	}

	if (params->tflag) {

		sprintf(ls_command, "truncate table %s", params->dest.dbobject);

		if (dbcmd(dbdest, ls_command) == FAIL) {
			fprintf(stderr, "dbcmd failed\n");
			return false;
		}

		if (dbsqlexec(dbdest) == FAIL) {
			fprintf(stderr, "dbsqlexec failed\n");
			return false;
		}

		if (dbresults(dbdest) == FAIL) {
			fprintf(stderr, "Error in dbresults\n");
			return false;
		}
	}


	sprintf(ls_command, "select * from %s", params->src.dbobject);

	if (dbcmd(dbsrc, ls_command) == FAIL) {
		fprintf(stderr, "dbcmd failed\n");
		return false;
	}

	if (dbsqlexec(dbsrc) == FAIL) {
		fprintf(stderr, "dbsqlexec failed\n");
		return false;
	}

	if (NO_MORE_RESULTS != dbresults(dbsrc)) {
		if (0 == (src_numcols = dbnumcols(dbsrc))) {
			fprintf(stderr, "Error in dbnumcols\n");
			return false;
		}
	}



	if (bcp_init(dbdest, params->dest.dbobject, (char *) NULL, (char *) NULL, DB_IN) == FAIL) {
		fprintf(stderr, "Error in bcp_init\n");
		return false;
	}

	srcdata = (MIGCOLDATA *) calloc(sizeof(MIGCOLDATA), src_numcols);
	if (!srcdata) {
		fprintf(stderr, "Could not allocate memory for srcdata\n");
		return false;
	}
	for (col = 0; col < src_numcols; col++) {

		/* Find out if there is an identity column. */
		colinfo.SizeOfStruct = sizeof(colinfo);

		if (dbtablecolinfo(dbsrc, col + 1, (DBCOL *) & colinfo) != SUCCEED) {
			free(srcdata);
			return false;
		}
		if (colinfo.Identity)
			identity_column_exists = true;

		srcdata[col].coltype = dbcoltype(dbsrc, col + 1);

		switch (srcdata[col].coltype) {
		case SYBBIT:
		case SYBINT1:
		case SYBINT2:
		case SYBINT4:
		case SYBINT8:
		case SYBFLT8:
		case SYBREAL:
		case SYBMONEY:
		case SYBMONEY4:
		case SYBDATETIME:
		case SYBDATETIME4:
		case SYBTIME:
		case SYBDATE:
		case SYBBIGTIME:
		case SYBBIGDATETIME:
		case SYBCHAR:
		case SYBTEXT:
		case SYBBINARY:
		case SYBIMAGE:
		case SYBNUMERIC:
		case SYBDECIMAL:
			break;
		default:
			fprintf(stderr, "Type %d not handled by datacopy\n", srcdata[col].coltype);
			exit(1);
		}
	}

	/* Take appropriate action if there's an identity column and we've been asked to preserve identity values. */
	if (params->Eflag && identity_column_exists)
		bcp_control(dbdest, BCPKEEPIDENTITY, 1);

	gettimeofday(&start_time, 0);

	while (dbnextrow(dbsrc) != NO_MORE_ROWS) {
		rows_read++;
		for (col = 0; col < src_numcols; col++) {
			BYTE *data = dbdata(dbsrc, col + 1);

			switch (srcdata[col].coltype) {
			case SYBBIT:
			case SYBINT1:
			case SYBINT2:
			case SYBINT4:
			case SYBINT8:
			case SYBFLT8:
			case SYBREAL:
			case SYBDATETIME:
			case SYBDATETIME4:
			case SYBTIME:
			case SYBDATE:
			case SYBBIGTIME:
			case SYBBIGDATETIME:
			case SYBMONEY:
			case SYBMONEY4:
			case SYBCHAR:
			case SYBTEXT:
			case SYBBINARY:
			case SYBIMAGE:
			case SYBNUMERIC:
			case SYBDECIMAL:
				bcp_colptr(dbdest, data, col + 1);
				if (data == NULL) {	/* NULL data retrieved from source */
					bcp_collen(dbdest, 0, col + 1);
				} else {
					bcp_collen(dbdest, dbdatlen(dbsrc, col + 1), col + 1);
				}
				break;
			default:
				fprintf(stderr, "Type %d not handled by datacopy\n", srcdata[col].coltype);
				exit(1);
			}
		}
		if (bcp_sendrow(dbdest) == FAIL) {
			fprintf(stderr, "bcp_sendrow failed.  \n");
			free(srcdata);
			return false;
		} else {
			rows_sent++;
			if (rows_sent == params->batchsize) {
				ret = bcp_batch(dbdest);
				if (ret == -1) {
					fprintf(stderr, "bcp_batch error\n");
					free(srcdata);
					return false;
				} else {
					rows_done += ret;
					printf("%d rows successfully copied (total %d)\n", ret, rows_done);
					rows_sent = 0;
				}
			}
		}
	}

	if (rows_read) {
		ret = bcp_done(dbdest);
		if (ret == -1) {
			fprintf(stderr, "bcp_done failed.  \n");
			free(srcdata);
			return false;
		} else {
			rows_done += ret;
		}
	}

	gettimeofday(&end_time, 0);


	elapsed_time = (double) (end_time.tv_sec - start_time.tv_sec) +
		((double) (end_time.tv_usec - start_time.tv_usec) / 1000000.00);

	if (params->vflag) {
		printf("\n");
		printf("rows read            : %d\n", rows_read);
		printf("rows written         : %d\n", rows_done);
		printf("elapsed time (secs)  : %f\n", elapsed_time);
		printf("rows per second      : %f\n", rows_done / elapsed_time);
	}

	free(srcdata);
	return true;
}

static void
pusage(void)
{
	fprintf(stderr, "usage: datacopy [-t | -a | -c owner] [-b batchsize] [-p packetsize] [-T textsize] [-v] [-d] [-E]\n");
	fprintf(stderr, "       [-S server/username/password/database/table]\n");
	fprintf(stderr, "       [-D server/username/password/database/table]\n");
	fprintf(stderr, "       -t : truncate target table before loading data\n");
	fprintf(stderr, "       -a : append data to target table\n");
	fprintf(stderr, "       -c : create table owner.table before loading data\n");
	fprintf(stderr, "       -b : alter the number of records in each bcp batch\n");
	fprintf(stderr, "       (larger batch size = faster)\n");
	fprintf(stderr, "       -p : alter the default TDS packet size from the default\n");
	fprintf(stderr, "       (larger packet size = faster)\n");
	fprintf(stderr, "       -T : Text and image size\n");
	fprintf(stderr, "       -E : keep identity values\n");
	fprintf(stderr, "       -v : produce verbose output (timings etc.)\n");
	fprintf(stderr, "       -d : produce TDS DUMP log (serious debug only!)\n");
}

static int
err_handler(DBPROCESS * dbproc TDS_UNUSED, int severity, int dberr, int oserr TDS_UNUSED,
	    char *dberrstr, char *oserrstr TDS_UNUSED)
{
	if (dberr) {
		fprintf(stderr, "Msg %d, Level %d\n", dberr, severity);
		fprintf(stderr, "%s\n\n", dberrstr);
	} else {
		fprintf(stderr, "DB-LIBRARY error:\n\t");
		fprintf(stderr, "%s\n", dberrstr);
	}

	return INT_CANCEL;
}

static int
msg_handler(DBPROCESS * dbproc TDS_UNUSED, DBINT msgno, int msgstate, int severity,
	    char *msgtext, char *srvname, char *procname, int line)
{
	/*
	 * If it's a database change message, we'll ignore it.
	 * Also ignore language change message.
	 */
	if (msgno == 5701 || msgno == 5703)
		return 0;

	printf("Msg %ld, Level %d, State %d\n", (long int) msgno, severity, msgstate);

	if (strlen(srvname) > 0)
		printf("Server '%s', ", srvname);
	if (strlen(procname) > 0)
		printf("Procedure '%s', ", procname);
	if (line > 0)
		printf("Line %d", line);

	printf("\n\t%s\n", msgtext);

	return 0;
}

static void
free_objectinfo(OBJECTINFO *oi)
{
	free(oi->user);
	free(oi->pass);
	free(oi->server);
	free(oi->db);
	free(oi->dbobject);
}

static void
free_params(BCPPARAMDATA *params)
{
	free_objectinfo(&params->src);
	free_objectinfo(&params->dest);
	free(params->owner);
	memset(params, 0, sizeof(*params));
}
