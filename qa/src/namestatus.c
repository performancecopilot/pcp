/*
 * Copyright (c) 2017,2026 Ken McDonell.  All Rights Reserved.
 */

#include <pcp/pmapi.h>
#include "libpcp.h"

static pmLongOptions longopts[] = {
    PMAPI_OPTIONS_HEADER("General options"),
    PMOPT_ARCHIVE,	/* -a */
    PMOPT_DEBUG,	/* -D */
    PMOPT_HOST,		/* -h */
    PMOPT_NAMESPACE,	/* -n */
    PMOPT_HELP,		/* -? */
    PMOPT_SPECLOCAL,		/* -K */
    PMOPT_LOCALPMDA,		/* -L */
    PMOPT_UNIQNAMES,		/* -N */
    PMAPI_OPTIONS_END
};

static pmOptions opts = {
    .short_options = "a:D:h:n:?" "K:LN:",
    .long_options = longopts,
    .short_usage = "[options] metric ...",
};

int
main(int argc, char **argv)
{
    int		c;
    int		ctx;
    int		sts;
    pmID	pmid;
    pmResult	*rsp;

    pmSetProgname(argv[0]);

    while ((c = pmGetOptions(argc, argv, &opts)) != EOF) {
	;
    }

    if (opts.flags & PM_OPTFLAG_EXIT) {
	pmUsageMessage(&opts);
	exit(0);
    }

    if (opts.narchives == 1) {
	if ((ctx = pmNewContext(PM_CONTEXT_ARCHIVE, opts.archives[0])) < 0) {
	    fprintf(stderr, "%s: Cannot open archive \"%s\": %s\n",
		    pmGetProgname(), opts.archives[0],  pmErrStr(ctx));
	    exit(EXIT_FAILURE);
	}
	if ((sts = pmGetContextOptions(ctx, &opts)) < 0) {
	    pmflush();
	    fprintf(stderr, "%s: pmGetContextOptions(%d, ...) failed: %s\n",
			pmGetProgname(), pmWhichContext(), pmErrStr(sts));
		exit(EXIT_FAILURE);
	}
    }
    else if (opts.narchives > 0) {
	fprintf(stderr, "%s: at most one archive allowed\n", pmGetProgname());
	exit(EXIT_FAILURE);
    }

    if (opts.nhosts == 1) {
	if ((ctx = pmNewContext(PM_CONTEXT_HOST, opts.hosts[0])) < 0) {
	    fprintf(stderr, "%s: Cannot connect to pmcd on host \"%s\": %s\n",
		    pmGetProgname(), opts.hosts[0],  pmErrStr(ctx));
	    exit(EXIT_FAILURE);
	}
    }
    else if (opts.nhosts > 0) {
	fprintf(stderr, "%s: at most one host allowed\n", pmGetProgname());
	exit(EXIT_FAILURE);
    }

    if (opts.Lflag) {
	if ((ctx = pmNewContext(PM_CONTEXT_LOCAL, NULL)) < 0) {
	    fprintf(stderr, "%s: Cannot create local context: %s\n",
		    pmGetProgname(), pmErrStr(ctx));
	    exit(EXIT_FAILURE);
	}
    }

    if (opts.errors) {
	pmUsageMessage(&opts);
	exit(EXIT_FAILURE);
    }

    if (opts.nhosts == 0 && opts.narchives == 0 && opts.Lflag == 0 && opts.nsflag == 0) {
	/* no -h or -a or -L or -n => load default PMNS */
	if ((sts = pmLoadNameSpace(PM_NS_DEFAULT)) < 0) {
	    fprintf(stderr, "%s: pmLoadNameSpace failed: %s\n",
		    pmGetProgname(), pmErrStr(sts));
	    exit(EXIT_FAILURE);
	}
    }

    /*
     * need a pmFetch to force derived metric binding ...
     */
    pmid = pmID_build(511,0,0);
    sts = pmFetch(1, &pmid, &rsp);
    /*
     * failure is expected here if no -h or -a option ...
     * don't check
     */

    /* loop over metric names from command line */
    while (opts.optind < argc) {
	sts = pmLookupName(1, (const char **)&argv[opts.optind], &pmid);
	if (sts == 1 && pmid != PM_ID_NULL) {
	    /*
	     * we have a PMID, so fetching the pmDesc forces binding
	     * if this is a derived metric, don't care about
	     * pmLookupDesc return value here
	     */
	    pmDesc	desc;
	    (void)pmLookupDesc(pmid, &desc);
	}
	sts = __pmGetNameStatus((const char *)argv[opts.optind], &pmid);

	if (sts < 0)
	    printf("__pmGetNameStatus(%s, ...) -> %d %s\n",
		argv[opts.optind], sts, pmErrStr(sts));
	else
	    printf("__pmGetNameStatus(%s, ...) -> %d %s pmid: %s\n",
		argv[opts.optind], sts, __pmNameStatusStr(sts), pmIDStr(pmid));
	opts.optind++;
    }

    return 0;
}
