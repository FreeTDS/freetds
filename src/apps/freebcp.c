/* FreeTDS - Library of routines accessing Sybase and Microsoft databases
 * Copyright (C) 1998, 1999, 2000, 2001, 2002, 2003, 2004, 2005  Brian Bruns
 * Copyright (C) 2011  Frediano Ziglio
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

#include <config.h>

#include <stdio.h>
#include <ctype.h>

#if HAVE_ERRNO_H
#include <errno.h>
#endif /* HAVE_ERRNO_H */

#if HAVE_STDLIB_H
#include <stdlib.h>
#endif /* HAVE_STDLIB_H */

/* These should be in stdlib */
#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#if HAVE_STRING_H
#include <string.h>
#endif /* HAVE_STRING_H */

#if HAVE_STRINGS_H
#include <strings.h>
#endif /* HAVE_STRINGS_H */

#if HAVE_UNISTD_H
#include <unistd.h>
#endif

#if HAVE_LOCALE_H
#include <locale.h>
#endif

#include <sybfront.h>
#include <sybdb.h>

#include <freetds/macros.h>
#include <freetds/bool.h>
#include <freetds/version.h>
#include <freetds/utils.h>
#include <freetds/utils/path.h>
#include <freetds/replacements.h>

#include "freebcp.h"

enum
{
	BCPFORMAT_NONE, BCPFORMAT_CHARACTER, BCPFORMAT_NATIVE, BCPFORMAT_FORMATTED
};
typedef int BCPFORMAT;

int tdsdump_open(const char *filename);

static void pusage(void);
static int process_parameters(int, char **, BCPPARAMDATA *);
static int unescape(char arg[]);
static int login_to_database(BCPPARAMDATA * pdata, DBPROCESS ** pdbproc);

static int setoptions(DBPROCESS * dbproc, BCPPARAMDATA * params);
static BCPFORMAT get_format(BCPPARAMDATA * params);
static int file_process(BCPPARAMDATA * pdata, DBPROCESS * dbproc, DBINT dir);
static int err_handler(DBPROCESS * dbproc, int severity, int dberr, int oserr, char *dberrstr, char *oserrstr);
static int msg_handler(DBPROCESS * dbproc TDS_UNUSED, DBINT msgno, int msgstate, int severity, char *msgtext, char *srvname,
		       char *procname, int line);
static int set_bcp_hints(BCPPARAMDATA * pdata, DBPROCESS * pdbproc);
static void bcpparamdata_free(BCPPARAMDATA * params);

int
main(int argc, char **argv)
{
	BCPPARAMDATA params;
	DBPROCESS *dbproc;
	int ok = FALSE;

	setlocale(LC_ALL, "");

#ifdef __VMS
	/* Convert VMS-style arguments to Unix-style */
	parse_vms_args(&argc, &argv);
#endif

	memset(&params, '\0', sizeof(params));

	params.textsize = 4096;	/* our default text size is 4K */

	if (process_parameters(argc, argv, &params) == FALSE) {
		exit(EXIT_FAILURE);
	}
	if (getenv("FREEBCP")) {
		fprintf(stderr, "User name: \"%s\"\n", params.user);
	}


	if (login_to_database(&params, &dbproc) == FALSE) {
		exit(EXIT_FAILURE);
	}

	if (!setoptions(dbproc, &params))
		return FALSE;

	ok = file_process(&params, dbproc, params.direction);

	dbclose(dbproc);
	dbexit();
	bcpparamdata_free(&params);

	return (ok == TRUE) ? EXIT_SUCCESS : EXIT_FAILURE;
}

static BCPFORMAT
get_format(BCPPARAMDATA *params)
{
	if (params->cflag)
		return BCPFORMAT_CHARACTER;

	if (params->nflag)
		return BCPFORMAT_NATIVE;

	if (params->fflag)
		return BCPFORMAT_FORMATTED;

	return BCPFORMAT_NONE;
}

static int
unescape_hex(char *arg)
{
	char *buf;
	size_t len;
	DBINT out_len;

	if (strncasecmp(arg, "0x", 2) != 0)
		return -1;

	len = strlen(arg);
	buf = xstrdup(arg);
	out_len = dbconvert(NULL, SYBVARCHAR, (void *) arg, len, SYBVARBINARY, (void *) buf, (DBINT) len);
	if (out_len < 0) {
		free(buf);
		return -1;
	}

	/* As documented we stop at the first NUL character */
	buf[out_len] = 0;
	out_len = (int) strlen(buf);

	memcpy(arg, buf, out_len);
	free(buf);
	return out_len;
}

static int
unescape(char arg[])
{
	char *p = arg, *next;
	char escaped;
	int hex_res;

	hex_res = unescape_hex(arg);
	if (hex_res >= 0)
		return hex_res;

	while ((next = strchr(p, '\\')) != NULL) {

		p = next;

		switch (p[1]) {
		case '0':
			escaped = '\0';
			break;
		case 't':
			escaped = '\t';
			break;
		case 'r':
			escaped = '\r';
			break;
		case 'n':
#ifdef _WIN32
			memcpy(p, "\r\n", 2);
			continue;
#else
			escaped = '\n';
#endif
			break;
		case '\\':
			escaped = '\\';
			break;
		default:
			++p;
			continue;
		}

		/* Overwrite the backslash with the intended character, and shift everything down one */
		*p++ = escaped;
		memmove(p, p+1, 1 + strlen(p+1));
	}
	return strchr(p, 0) - arg;
}

static int
process_parameters(int argc, char **argv, BCPPARAMDATA *pdata)
{
	extern char *optarg;
	extern int optind;
	extern int optopt;

	int ch;

	if (argc < 6) {
		pusage();
		return (FALSE);
	}

	/*
	 * Set some defaults and read the table, file, and direction arguments.
	 */
	pdata->firstrow = 0;
	pdata->lastrow = 0;
	pdata->batchsize = 1000;
	pdata->maxerrors = 10;

	/* argument 1 - the database object */
	pdata->dbobject = xstrdup(argv[1]);

	/* argument 2 - the direction */
	strlcpy(pdata->dbdirection, argv[2], sizeof(pdata->dbdirection));

	if (strcasecmp(pdata->dbdirection, "in") == 0) {
		pdata->direction = DB_IN;
	} else if (strcasecmp(pdata->dbdirection, "out") == 0) {
		pdata->direction = DB_OUT;
	} else if (strcasecmp(pdata->dbdirection, "queryout") == 0) {
		pdata->direction = DB_QUERYOUT;
	} else {
		fprintf(stderr, "Copy direction must be either 'in', 'out' or 'queryout'.\n");
		return (FALSE);
	}

	/* argument 3 - the datafile name */
	free(pdata->hostfilename);
	pdata->hostfilename = xstrdup(argv[3]);

	/*
	 * Get the rest of the arguments
	 */
	optind = 4;		/* start processing options after table, direction, & filename */
	while ((ch = getopt(argc, argv, "m:f:e:F:L:b:t:r:U:P:i:I:S:h:T:A:o:O:0:C:ncEdvVD:kj")) != -1) {
		switch (ch) {
		case 'v':
		case 'V':
			printf("freebcp version %s\n", TDS_VERSION_NO);
			return FALSE;
			break;
		case 'm':
			pdata->maxerrors = atoi(optarg);
			break;
		case 'f':
			pdata->fflag = true;
			free(pdata->formatfile);
			pdata->formatfile = xstrdup(optarg);
			break;
		case 'e':
			pdata->errorfile = xstrdup(optarg);
			break;
		case 'F':
			pdata->firstrow = atoi(optarg);
			break;
		case 'L':
			pdata->lastrow = atoi(optarg);
			break;
		case 'b':
			pdata->batchsize = atoi(optarg);
			break;
		case 'n':
			pdata->nflag = true;
			break;
		case 'c':
			pdata->cflag = true;
			break;
		case 'E':
			pdata->Eflag = true;
			break;
		case 'd':
			tdsdump_open("stderr");
			break;
		case 't':
			pdata->tflag = true;
			pdata->fieldterm = xstrdup(optarg);
			pdata->fieldtermlen = unescape(pdata->fieldterm);
			break;
		case 'r':
			pdata->rflag = true;
			pdata->rowterm = xstrdup(optarg);
			pdata->rowtermlen = unescape(pdata->rowterm);
			break;
		case 'U':
			pdata->user = xstrdup(optarg);
			break;
		case 'P':
			pdata->pass = tds_getpassarg(optarg);
			break;
		case 'i':
			free(pdata->inputfile);
			pdata->inputfile = xstrdup(optarg);
			break;
		case 'I':
			free(pdata->interfacesfile);
			pdata->interfacesfile = xstrdup(optarg);
			break;
		case 'S':
			pdata->Sflag = true;
			pdata->server = xstrdup(optarg);
			break;
		case 'D':
			pdata->dbname = xstrdup(optarg);
			break;
		case 'h':
			pdata->hint = xstrdup(optarg);
			break;
		case 'o':
			free(pdata->outputfile);
			pdata->outputfile = xstrdup(optarg);
			break;
		case 'O':
		case '0':
			pdata->options = xstrdup(optarg);
			break;
		case 'T':
			pdata->textsize = atoi(optarg);
			break;
		case 'A':
			pdata->Aflag = true;
			pdata->packetsize = atoi(optarg);
			break;
		case 'C':
			pdata->charset = xstrdup(optarg);
			break;
		case 'k':
			pdata->ignoreDefaults = true;
			break;
		case 'j':
			pdata->dry_run = true;
			break;
		case '?':
		default:
			pusage();
			return (FALSE);
		}
	}

	/*
	 * Check for required/disallowed option combinations
	 * If no username is provided, rely on domain login.
	 */

	/* Server */
	if (!pdata->Sflag) {
		if ((pdata->server = getenv("DSQUERY")) != NULL) {
			pdata->server = xstrdup(pdata->server);	/* can be freed */
			pdata->Sflag = true;
		} else {
			fprintf(stderr, "-S must be supplied.\n");
			return (FALSE);
		}
	}

	/* Only one of these can be specified */
	if (!!pdata->cflag + !!pdata->nflag + !!pdata->fflag != 1) {
		fprintf(stderr, "Exactly one of options -c, -n, -f must be supplied.\n");
		return (FALSE);
	}

	/* Character mode file: fill in default values */
	if (pdata->cflag) {

		if (!pdata->tflag || !pdata->fieldterm) {	/* field terminator not specified */
			pdata->fieldterm = xstrdup("\t");
			pdata->fieldtermlen = 1;
		}
		if (!pdata->rflag || !pdata->rowterm) {	/* row terminator not specified */
#ifdef _WIN32
			pdata->rowterm = xstrdup("\r\n");
			pdata->rowtermlen = 2;
#else
			pdata->rowterm = xstrdup("\n");
			pdata->rowtermlen = 1;
#endif
		}
	}

	/* -k will be implemented on MSSQL by -hKEEP_NULLS */
	if (pdata->ignoreDefaults) {
		if (!pdata->hint)
			pdata->hint = xstrdup("KEEP_NULLS");
		else if (strstr(pdata->hint, "KEEP_NULLS") == NULL) {
			/* Append to existing hints if not already present */
			char *hints;
			int ret = asprintf(&hints, "%s,KEEP_NULLS", pdata->hint);

			if (ret < 0) {
				fprintf(stderr, "Failed to apply -k flag to hints");
				return FALSE;
			}
			free(pdata->hint);
			pdata->hint = hints;
		}
	}

	/*
	 * Override stdin and/or stdout if requested.
	 */

	/* FIXME -- Since we don't implement prompting for field data types when neither -c nor -n
	 * is specified, redirecting stdin doesn't do much yet.
	 */
	if (pdata->inputfile) {
		if (freopen(pdata->inputfile, "r" TDS_FOPEN_BINARY, stdin) == NULL) {
			fprintf(stderr, "%s: unable to open %s: %s\n", "freebcp", pdata->inputfile, strerror(errno));
			exit(EXIT_FAILURE);
		}
	}

	if (pdata->outputfile) {
		if (freopen(pdata->outputfile, "w" TDS_FOPEN_BINARY, stdout) == NULL) {
			fprintf(stderr, "%s: unable to open %s: %s\n", "freebcp", pdata->outputfile, strerror(errno));
			exit(EXIT_FAILURE);
		}
	}

	return (TRUE);

}

static int
process_Eflag(BCPPARAMDATA *pdata, DBPROCESS *dbproc)
{
	if (pdata->Eflag) {

		bcp_control(dbproc, BCPKEEPIDENTITY, 1);

		if (dbfcmd(dbproc, "set identity_insert %s on", pdata->dbobject) == FAIL) {
			fprintf(stderr, "dbfcmd failed\n");
			return FALSE;
		}

		if (dbsqlexec(dbproc) == FAIL) {
			fprintf(stderr, "dbsqlexec failed\n");
			return FALSE;
		}

		while (NO_MORE_RESULTS != dbresults(dbproc))
			continue;
	}
	return TRUE;
}

static int
login_to_database(BCPPARAMDATA *pdata, DBPROCESS **pdbproc)
{
	LOGINREC *login;

	/* Initialize DB-Library. */

	if (dbinit() == FAIL)
		return (FALSE);

	/*
	 * Install the user-supplied error-handling and message-handling
	 * routines. They are defined at the bottom of this source file.
	 */

	dberrhandle(err_handler);
	dbmsghandle(msg_handler);

	/* If the interfaces file was specified explicitly, set it. */
	if (pdata->interfacesfile != NULL)
		dbsetifile(pdata->interfacesfile);

	/*
	 * Allocate and initialize the LOGINREC structure to be used
	 * to open a connection to SQL Server.
	 */

	login = dblogin();
	if (!login)
		return FALSE;

	if (pdata->user)
		DBSETLUSER(login, pdata->user);
	if (pdata->pass) {
		DBSETLPWD(login, pdata->pass);
		memset(pdata->pass, 0, strlen(pdata->pass));
	}

	DBSETLAPP(login, "FreeBCP");
	if (pdata->charset)
		DBSETLCHARSET(login, pdata->charset);

	/*
	 * Convert data to server character set only for character files.
	 * Data in native files are not converted reading the file so they must
	 * not be converted writing it.
	 */
	if (pdata->cflag)
		DBSETLCHARCONV(login, TRUE);

	if (pdata->Aflag && pdata->packetsize > 0) {
		DBSETLPACKET(login, pdata->packetsize);
	}

	if (pdata->dbname)
		DBSETLDBNAME(login, pdata->dbname);

	/* Enable bulk copy for this connection. */

	BCP_SETL(login, TRUE);

	/*
	 * Get a connection to the database.
	 */

	if ((*pdbproc = dbopen(login, pdata->server)) == NULL) {
		fprintf(stderr, "Can't connect to server \"%s\".\n", pdata->server);
		dbloginfree(login);
		return (FALSE);
	}
	dbloginfree(login);
	login = NULL;

	return (TRUE);

}

static RETCODE
format_column(BCPPARAMDATA *pdata, DBPROCESS *dbproc, BCPFORMAT file_format, int i, int is_last_column)
{
	int li_coltype = SYBCHAR;
	int host_prefixlen = 0;
	char *host_term = NULL;
	int host_termlen = -1;

	if (file_format == BCPFORMAT_NATIVE) {
		li_coltype = dbcoltype(dbproc, i);
		host_prefixlen = -1;
	} else if (is_last_column) {
		host_term = pdata->rowterm;
		host_termlen = pdata->rowtermlen;
	} else {
		host_term = pdata->fieldterm;
		host_termlen = pdata->fieldtermlen;
	}

	return bcp_colfmt(dbproc, i, li_coltype, host_prefixlen, -1, (const BYTE *) host_term, host_termlen, i);
}

static int
file_process(BCPPARAMDATA *pdata, DBPROCESS *dbproc, DBINT dir)
{
	DBINT li_rowsread = 0;
	DBINT li_rowscopied = 0;
	int i;
	int li_numcols;

	BCPFORMAT file_format = get_format(pdata);

	if (file_format == BCPFORMAT_NONE)
		return FALSE;

	if (FAIL == bcp_init(dbproc, pdata->dbobject, pdata->hostfilename, pdata->errorfile, dir))
		return FALSE;

	if (!set_bcp_hints(pdata, dbproc))
		return FALSE;

	bcp_control(dbproc, BCPFIRST, pdata->firstrow);
	bcp_control(dbproc, BCPLAST, pdata->lastrow);
	bcp_control(dbproc, BCPMAXERRS, pdata->maxerrors);
	bcp_control(dbproc, BCPDRYRUN, pdata->dry_run);

	switch (file_format) {
	case BCPFORMAT_FORMATTED:
		if (FAIL == bcp_readfmt(dbproc, pdata->formatfile))
			return FALSE;
		break;

		/* The data file does not use TDS nullable types. It uses non-nullable
		 * representations, and a Length prefix if the target column was nullable.
		 * The length prefix typically takes value 0 or -1 to indicate a null.
		 * So, we need to check format of all columns.
		 */
	case BCPFORMAT_NATIVE:
	case BCPFORMAT_CHARACTER:
		li_numcols = bcp_gethostcolcount(dbproc);
		for (i = 1; i <= li_numcols; ++i) {
			if (format_column(pdata, dbproc, file_format, i, i == li_numcols) == FAIL) {
				fprintf(stderr, "Error in bcp_colfmt col %d\n", i);
				return FALSE;
			}
		}
		break;
	}

	if (file_format == BCPFORMAT_CHARACTER)
		bcp_control(dbproc, BCPBATCH, pdata->batchsize);

	/* note: process_Eflag frees data needed by format_column() for NATIVE type,
	 * so call this after the column loop. */
	if (!process_Eflag(pdata, dbproc))
		return FALSE;

	printf("\nStarting copy%s...\n\n", pdata->dry_run ? " (dry run)" : "");

	if (FAIL == bcp_exec(dbproc, &li_rowscopied)) {
		fprintf(stderr, "bcp copy %s failed\n", (dir == DB_IN) ? "in" : "out");
		return FALSE;
	}

	if (li_rowsread > li_rowscopied)
		printf("%d rows unable to be copied.\n", li_rowsread - li_rowscopied);

	printf("%d rows %scopied.\n", li_rowscopied, pdata->dry_run ? "would have been " : "");

	return TRUE;
}

static int
setoptions(DBPROCESS *dbproc, BCPPARAMDATA *params)
{
	RETCODE fOK;

	if (dbfcmd(dbproc, "set textsize %d ", params->textsize) == FAIL) {
		fprintf(stderr, "setoptions() could not set textsize at %s:%d\n", __FILE__, __LINE__);
		return FALSE;
	}

	/*
	 * If the option is a filename, read the SQL text from the file.
	 * Else pass the option verbatim to the server.
	 */
	if (params->options) {
		FILE *optFile;
		char optBuf[256];

		if ((optFile = fopen(params->options, "r")) == NULL) {
			if (dbcmd(dbproc, params->options) == FAIL) {
				fprintf(stderr, "setoptions() failed preparing options at %s:%d\n", __FILE__, __LINE__);
				return FALSE;
			}
		} else {
			while (fgets (optBuf, sizeof(optBuf), optFile) != NULL) {
				if (dbcmd(dbproc, optBuf) == FAIL) {
					fprintf(stderr, "setoptions() failed preparing options at %s:%d\n", __FILE__, __LINE__);
					fclose(optFile);
					return FALSE;
				}
			}
			if (!feof (optFile)) {
				perror("freebcp");
				fprintf(stderr, "error reading options file \"%s\" at %s:%d\n", params->options, __FILE__, __LINE__);
				fclose(optFile);
				return FALSE;
			}
			fclose(optFile);
		}
	}

	if (dbsqlexec(dbproc) == FAIL) {
		fprintf(stderr, "setoptions() failed sending options at %s:%d\n", __FILE__, __LINE__);
		return FALSE;
	}

	while ((fOK = dbresults(dbproc)) == SUCCEED) {
		while ((fOK = dbnextrow(dbproc)) == REG_ROW)
			continue;
		if (fOK == FAIL) {
			fprintf(stderr, "setoptions() failed sending options at %s:%d\n", __FILE__, __LINE__);
			return FALSE;
		}
	}
	if (fOK == FAIL) {
		fprintf(stderr, "setoptions() failed sending options at %s:%d\n", __FILE__, __LINE__);
		return FALSE;
	}

	return TRUE;
}

static int
set_bcp_hints(BCPPARAMDATA *pdata, DBPROCESS *pdbproc)
{
	/* set hint if any */
	if (pdata->hint) {
		if (bcp_options(pdbproc, BCPHINTS, (BYTE *) pdata->hint, strlen(pdata->hint)) != SUCCEED) {
			fprintf(stderr, "db-lib: Unable to set hint \"%s\"\n", pdata->hint);
			return FALSE;
		}
	}
	return TRUE;
}

static void
pusage(void)
{
	fprintf(stderr, "usage:  freebcp [[database_name.]owner.]table_name|query {in | out | queryout } datafile\n");
	fprintf(stderr, "        [-m maxerrors] [-f formatfile] [-e errfile]\n");
	fprintf(stderr, "        [-F firstrow] [-L lastrow] [-b batchsize]\n");
	fprintf(stderr, "        [-n] [-c] [-t field_terminator] [-r row_terminator]\n");
	fprintf(stderr, "        [-U username] [-P password] [-I interfaces_file] [-S server] [-D database]\n");
	fprintf(stderr, "        [-v] [-d] [-h \"hint [,...]\" [-O \"set connection_option on|off, ...]\"\n");
	fprintf(stderr, "        [-A packet size] [-T text or image size] [-E]\n");
	fprintf(stderr, "        [-i input_file] [-o output_file] [-k] [-j]\n");
	fprintf(stderr, "        \n");
	fprintf(stderr, "example: freebcp testdb.dbo.inserttest in inserttest.txt -S mssql -U guest -P password -c\n");
}

static int
err_handler(DBPROCESS *dbproc, int severity, int dberr, int oserr TDS_UNUSED, char *dberrstr, char *oserrstr TDS_UNUSED)
{
	static int sent = 0;

	if (dberr == SYBEBBCI) { /* Batch successfully bulk copied to the server */
		int batch = bcp_getbatchsize(dbproc);
		printf("%d rows sent to SQL Server.\n", sent += batch);
		return INT_CANCEL;
	}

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
msg_handler(DBPROCESS *dbproc TDS_UNUSED, DBINT msgno, int msgstate, int severity,
 	    char *msgtext, char *srvname, char *procname, int line)
{
	/*
	 * If it's a database change message, we'll ignore it.
	 * Also ignore language change message.
	 */
	if (msgno == 5701 || msgno == 5703)
		return (0);

	fprintf(stderr, "Msg %ld, Level %d, State %d\n", (long) msgno, severity, msgstate);

	if (strlen(srvname) > 0)
		fprintf(stderr, "Server '%s', ", srvname);
	if (strlen(procname) > 0)
		fprintf(stderr, "Procedure '%s', ", procname);
	if (line > 0)
		fprintf(stderr, "Line %d", line);

	fprintf(stderr, "\n\t%s\n", msgtext);

	return (0);
}

static void
bcpparamdata_free(BCPPARAMDATA *params)
{
	free(params->dbobject);
	free(params->hostfilename);
	free(params->formatfile);
	free(params->errorfile);
	free(params->interfacesfile);
	free(params->fieldterm);
	free(params->rowterm);
	free(params->user);
	free(params->pass);
	free(params->server);
	free(params->dbname);
	free(params->hint);
	free(params->options);
	free(params->charset);
	free(params->inputfile);
	free(params->outputfile);
}
