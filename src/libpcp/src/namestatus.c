/*
 * Copyright (c) 2026 Ken McDonell.  All Rights Reserved.
 * 
 * This library is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published
 * by the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 * 
 * This library is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * Thread-safe notes
 *
 * locerr - no serious side-effects, most unlikely to be used, and
 * repeated calls are likely to produce the same result, so don't bother
 * to make thread-safe
 */

#include "pmapi.h"
#include "libpcp.h"
#include "internal.h"
#include "fault.h"
#ifdef HAVE_STRINGS_H
#include <strings.h>
#endif

#define PM_MAXSTATUSLEN 40

static const struct {
    int		status;
    const char	*string;
} statustab[] = {
  { PM_NAME_DERIVED_BOUND,	"bound derived metric name" },
  { PM_NAME_DERIVED_UNBOUND,	"unbound derived metric name" },
  { PM_NAME_DYNAMIC,		"dynamic node in the PMNS" },
  { PM_NAME_LEAF,		"metric name, leaf node in the PMNS"  },
  { PM_NAME_NONLEAF,		"non-leaf node in PMNS" },
  { PM_NAME_DERIVED_NONLEAF,	"prefix of derived metric name(s)" },
  { PM_NAME_UNKNOWN,		"name unknown in the PMNS" },
};


int
__pmGetNameStatus(const char *name, pmID *result_pmid)
{
    int		loc;
    int		sts;
    int		status;
    pmID	pmid;
    char	**offspring;

    if ((loc = pmGetPMNSLocation()) < 0)
	return loc;

    sts = pmLookupName(1, (const char **)&name, &pmid);
    if (sts == 1 && pmid != PM_ID_NULL) {
	/* known in PMNS */
	if (IS_DERIVED(pmid)) {
	    sts = is_derived(name, NULL);
	    if (sts == 1)
		status = PM_NAME_DERIVED_BOUND;
	    else	/* assume it is 0 */
		status = PM_NAME_DERIVED_UNBOUND;
	}
	else if (IS_DYNAMIC_ROOT(pmid))
	    status = PM_NAME_DYNAMIC;
	else
	    status = PM_NAME_LEAF;
	*result_pmid = pmid;
	return status;
    }
    if (sts == PM_ERR_NAME && pmid == PM_ID_NULL && loc == PMNS_REMOTE) {
	/*
	 * this is the ambiguous case with the extant pmcd-client protocols
	 * ... could be either unknown or a dynamic node ... use the secret
	 * out of band protocol
	 * - send 2 names: the first is the target name, the second
	 *   is "?status?"
	 * - receive the real pmid in pmidlist[0] and the __pmNameStatus
	 *   result in pmidlist[1] ... down-rev pmcd's that don't understand
	 *   the protocol will return < 2 names translated because ?status?
	 *   is not a valid PMNS name
	 */
	const char	*namelist[2];
	pmID		pmidlist[2];
	namelist[0] = name;
	namelist[1] = "?status?";
	sts = pmLookupName(2, namelist, pmidlist);
	if (sts == 2 && (int)pmID_item(pmidlist[1]) != PM_NAME_UNKNOWN) {
	    *result_pmid = pmidlist[0];
	    return (int)pmID_item(pmidlist[1]);
	}
	/*
	 * still unknown, check if defined as derived on the client
	 * side
	 */
	sts = is_derived(name, &pmid);
	if (sts == 1) {
	    *result_pmid = pmid;
	    return PM_NAME_DERIVED_BOUND;
	}
	else if (sts == 0) {
	    *result_pmid = pmid;
	    return PM_NAME_DERIVED_UNBOUND;
	}
    }
    /*
     * name is not known in PMNS ... probe for non-leaf status
     * - need to do derived non-leaf first because pmGetChildren
     *   will return names that include the derived metric part
     *   of the PMNS
     */
    if (is_derived_non_leaf(name)) {
	*result_pmid = PM_ID_NULL;
	return PM_NAME_DERIVED_NONLEAF;
    }
    sts = pmGetChildren(name, &offspring);
    if (sts > 0) {
	free(offspring);
	*result_pmid = PM_ID_NULL;
	return PM_NAME_NONLEAF;
    }
    else {
	*result_pmid = PM_ID_NULL;
	return PM_NAME_UNKNOWN;
    }
}

char *
__pmNameStatusStr_r(int status, char *buf, int buflen)
{
    int		i;

    for (i = 0; i < sizeof(statustab) / sizeof(statustab[0]); i++) {
	if (statustab[i].status == status) {
	    pmstrncpy(buf, buflen, statustab[i].string);
	    return buf;
	}
    }

    pmsprintf(buf, buflen, "botch %d?",  status);
    return buf;
}

const char *
__pmNameStatusStr(int status)
{
    static char	statusstr[PM_MAXSTATUSLEN];
    __pmNameStatusStr_r(status, statusstr, sizeof(statusstr));
    return statusstr;
}

