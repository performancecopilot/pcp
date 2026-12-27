/*
 * exercise pmDestroyContext from within pmTraversePMNS for derived
 * metrics - for PR #2863
 *
 * Copyright (c) 1995-2001 Silicon Graphics, Inc.  All Rights Reserved.
 * Copyright (c) 2017,2026 Ken McDonell.  All Rights Reserved.
 */

#include <pcp/pmapi.h>
#include "libpcp.h"
#include <pcp/archive.h>

static pmLongOptions longopts[] = {
    PMOPT_ARCHIVE,	/* -a */
    PMOPT_DEBUG,	/* -D */
    PMOPT_HOST,		/* -h */
    PMOPT_SPECLOCAL,	/* -K */
    PMOPT_LOCALPMDA,	/* -L */
    PMOPT_NAMESPACE,	/* -n */
    PMOPT_UNIQNAMES,	/* -N */
    PMOPT_HELP,		/* -? */
    PMAPI_OPTIONS_END
};

static pmOptions opts = {
    .short_options = "a:D:h:K:Ln:N:?",
    .long_options = longopts,
    .short_usage = "[options]",
};

static int	nmetric;

void
dometric(const char *name, void *closure)
{
    nmetric++;
    if (closure == NULL)
	printf("dometric: %s\n", name);
    else {
	int	ctx = *((int *)closure);
	int	sts;
	printf("dometric(%d): %s\n", ctx, name);
	if (nmetric == 1) {
	    printf("dometric: destroying context %d\n", ctx);
	    if ((sts = pmDestroyContext(ctx)) < 0) {
		fprintf(stderr, "pmDestroyContext failed: %s\n", pmErrStr(sts));
	    }
	}
    }
}

int
main(int argc, char **argv)
{
    int		ctx;
    int		dupctx;
    int		sts;
    char	*p;

    pmSetProgname(argv[0]);

    while (pmGetOptions(argc, argv, &opts) != EOF) {
	;
    }

    if (opts.flags & PM_OPTFLAG_EXIT) {
	pmUsageMessage(&opts);
	return 0;
    }

    if (opts.context == PM_CONTEXT_ARCHIVE) {
	if ((ctx = pmNewContext(PM_CONTEXT_ARCHIVE, opts.archives[0])) < 0) {
	    fprintf(stderr, "Cannot open archive \"%s\": %s\n", opts.archives[0],  pmErrStr(ctx));
	    return 1;
	}
    }

    if (opts.context == PM_CONTEXT_HOST) {
	if ((ctx = pmNewContext(PM_CONTEXT_HOST, opts.hosts[0])) < 0) {
	    fprintf(stderr, "Cannot connect to pmcd on host \"%s\": %s\n", opts.hosts[0],  pmErrStr(ctx));
	    return 1;
	}
    }

    if (opts.context == PM_CONTEXT_LOCAL) {
	if ((ctx = pmNewContext(PM_CONTEXT_LOCAL, NULL)) < 0) {
	    fprintf(stderr, "Cannot create local context: %s\n", pmErrStr(ctx));
	    return 1;
	}
    }

    if (opts.errors || opts.optind < argc) {
	pmUsageMessage(&opts);
	return 1;
    }

    if ((dupctx = pmDupContext()) < 0) {
	fprintf(stderr, "pmDupContext failed: %s\n", pmErrStr(dupctx));
	return 1;
    }

    printf("=== no matching metrics\n");
    nmetric = 0;
    if ((sts = pmTraversePMNS_r("qa.pr.2863", dometric, NULL)) < 0) {
	fprintf(stderr, "pmTraversePMNS_r failed: %s\n", pmErrStr(sts));
    }

    printf("=== per-context derived metrics\n");
    if ((sts = pmAddDerivedMetric("qa.pr.2863.context.foo", "1", &p)) < 0) {
	fprintf(stderr, "Cannot create derived metric foo: %s\n", p);
	return 1;
    }
    if ((sts = pmAddDerivedMetric("qa.pr.2863.context.bar", "2", &p)) < 0) {
	fprintf(stderr, "Cannot create derived metric bar: %s\n", p);
	return 1;
    }
    nmetric = 0;
    if ((sts = pmTraversePMNS_r("qa.pr.2863", dometric, NULL)) < 0) {
	fprintf(stderr, "pmTraversePMNS_r failed: %s\n", pmErrStr(sts));
    }

    printf("=== per-context derived metrics and destroy\n");
    nmetric = 0;
    if ((sts = pmTraversePMNS_r("qa.pr.2863", dometric, (void *)&dupctx)) < 0) {
	fprintf(stderr, "pmTraversePMNS_r failed: %s\n", pmErrStr(sts));
    }

    if ((sts = pmUseContext(ctx)) < 0) {
	fprintf(stderr, "pmDupContext failed: %s\n", pmErrStr(sts));
	return 1;
    }
    if ((dupctx = pmDupContext()) < 0) {
	fprintf(stderr, "pmDupContext failed: %s\n", pmErrStr(dupctx));
	return 1;
    }

    printf("=== global derived metrics\n");
    if ((sts = pmRegisterDerivedMetric("qa.pr.2863.global.foo", "1", &p)) < 0) {
	fprintf(stderr, "Cannot create derived metric foo: %s\n", p);
	return 1;
    }
    if ((sts = pmRegisterDerivedMetric("qa.pr.2863.global.bar", "2", &p)) < 0) {
	fprintf(stderr, "Cannot create derived metric bar: %s\n", p);
	return 1;
    }
    nmetric = 0;
    if ((sts = pmTraversePMNS_r("qa.pr.2863", dometric, NULL)) < 0) {
	fprintf(stderr, "pmTraversePMNS_r failed: %s\n", pmErrStr(sts));
    }

    printf("=== global derived metrics and destroy\n");
    nmetric = 0;
    if ((sts = pmTraversePMNS_r("qa.pr.2863", dometric, (void *)&dupctx)) < 0) {
	fprintf(stderr, "pmTraversePMNS_r failed: %s\n", pmErrStr(sts));
    }

    if ((sts = pmUseContext(ctx)) < 0) {
	fprintf(stderr, "pmDupContext failed: %s\n", pmErrStr(sts));
	return 1;
    }
    if ((dupctx = pmDupContext()) < 0) {
	fprintf(stderr, "pmDupContext failed: %s\n", pmErrStr(dupctx));
	return 1;
    }

    /* global derived metrics inherited from earlier test */
    printf("=== per-context and global derived metrics\n");
    if ((sts = pmAddDerivedMetric("qa.pr.2863.context.foo", "1", &p)) < 0) {
	fprintf(stderr, "Cannot create derived metric foo: %s\n", p);
	return 1;
    }
    nmetric = 0;
    if ((sts = pmTraversePMNS_r("qa.pr.2863", dometric, NULL)) < 0) {
	fprintf(stderr, "pmTraversePMNS_r failed: %s\n", pmErrStr(sts));
    }

    printf("=== per-context and global derived metrics and destroy\n");
    nmetric = 0;
    if ((sts = pmTraversePMNS_r("qa.pr.2863", dometric, (void *)&dupctx)) < 0) {
	fprintf(stderr, "pmTraversePMNS_r failed: %s\n", pmErrStr(sts));
    }

    return 0;
}
