/*
 * Linux cpu topology cluster
 *
 * Copyright (c) 2026 Ken McDonell.  All Rights Reserved.
 * 
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.
 * 
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
 * for more details.
 */

#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include "linux.h"
#include "cpu_topology.h"

static smt_map_t *smt_map;
static int nmap = -1;

char	smt_instance[32];	/* pXXXX:cXXXX ... lots of room */

void
refresh_cpu_topology(void)
{
    int		ncpu;
    int		i;
    int		sts;
    int		inst;

    ncpu = pmdaCacheOp(INDOM(CPU_INDOM), PMDA_CACHE_SIZE_ACTIVE);
    if (ncpu != nmap) {
	/*
	 * first time or number of CPUs has changed ...
	 * this is a weak test, as there might have been offline
	 * and online events that change the active CPUs, but leave
	 * ncpu unchanged ... TODO, fix this if we need a stronger
	 * test
	 */
	FILE	*f;
	char	path[MAXPATHLEN+1];
	char	numb[11];		/* enough for 1,000,000,000 CPUs ! */
	char	*p;
	long	n;
	int	len;

	pmdaCacheOp(INDOM(SMT_INDOM), PMDA_CACHE_INACTIVE);

	if (smt_map != NULL) {
	    free(smt_map);
	    smt_map = NULL;
	}
	nmap = -1;

	if ((smt_map = (smt_map_t *)malloc(ncpu * sizeof(smt_map_t))) == NULL) {
	    if (pmDebugOptions.appl7)
		fprintf(stderr, "refresh_cpu_topology: smt_map[%d] malloc failed\n", ncpu);
	    return;
	}

	if ((sts = pmdaCacheOp(INDOM(CPU_INDOM), PMDA_CACHE_WALK_REWIND)) < 0) {
	    if (pmDebugOptions.appl7)
		fprintf(stderr, "refresh_cpu_topology: Botch: "
		    "pmdaCacheOp(%s, PMDA_CACHE_WALK_REWIND) failed: %s\n",
		    pmInDomStr(INDOM(CPU_INDOM)), pmErrStr(sts));
	    return;
	}

	while ((i = pmdaCacheOp(INDOM(CPU_INDOM), PMDA_CACHE_WALK_NEXT)) >= 0) {
	    if (i > ncpu - 1) {
		if (pmDebugOptions.appl7)
		    fprintf(stderr, "refresh_cpu_topology: Botch: "
		        "pmdaCache(%s,...) returns instance %d > ncpu-1 (%d)\n",
			pmInDomStr(INDOM(CPU_INDOM)), i, ncpu-1);
		free(smt_map);
		smt_map = NULL;
	    }
	    smt_map[i].cpu_id = i;
	    len = snprintf(path, sizeof(path),
		    "%s/sys/devices/system/cpu/cpu%d/topology/physical_package_id",
		    linux_statspath, i);
	    smt_map[i].package_id = smt_map[i].core_id = -1;
	    if (len < sizeof(path)) {
		if ((f = fopen(path, "r")) != NULL) {
		    if (fgets(numb, sizeof(numb), f) != NULL) {
			n = strtol(numb, &p, 10);
			if (*p != '\n' || (int)n != n) {
			    if (pmDebugOptions.appl7) {
				fprintf(stderr, "refresh_cpu_topology: cpu[%d] package id bad:", i);
				for (p = numb; *p && *p != '\n'; p++)
				    fputc(*p, stderr);
				fputc('\n', stderr);
			    }
			}
			else
			    smt_map[i].package_id = (int)n;
		    }
		    fclose(f);
		}
	    }
	    else {
		if (pmDebugOptions.appl7)
		    fprintf(stderr, "refresh_cpu_topology: Botch: "
		        "%s/sys/devices/system/cpu/cpu%d/topology/physical_package_id "
			"(%d) longer than buffer (%d)\n",
			linux_statspath, i, len+1, (int)sizeof(path));
	    }
	    len = snprintf(path, sizeof(path),
		    "%s/sys/devices/system/cpu/cpu%d/topology/core_id",
		    linux_statspath, i);
	    if (len < sizeof(path)) {
		if ((f = fopen(path, "r")) != NULL) {
		    if (fgets(numb, sizeof(numb), f) != NULL) {
			n = strtol(numb, &p, 10);
			if (*p != '\n' || (int)n != n) {
			    if (pmDebugOptions.appl7) {
				fprintf(stderr, "refresh_cpu_topology: cpu[%d] core id bad:", i);
				for (p = numb; *p && *p != '\n'; p++)
				    fputc(*p, stderr);
				fputc('\n', stderr);
			    }
			}
			else
			    smt_map[i].core_id = (int)n;
		    }
		    fclose(f);
		}
	    }
	    else {
		if (pmDebugOptions.appl7)
		    fprintf(stderr, "refresh_cpu_topology: Botch: "
		        "%s/sys/devices/system/cpu/cpu%d/topology/core_id "
			"(%d) longer than buffer (%d)\n",
			linux_statspath, i, len+1, (int)sizeof(path));
		smt_map[i].package_id = -1;
	    }

	    if (smt_map[i].package_id == -1 || smt_map[i].core_id == -1) {
		if (pmDebugOptions.appl7)
		    fprintf(stderr, "refresh_cpu_topology: smt_map[%d]: cpu[%d]: "
		        "location unknown: package_id=%d core_id=%d\n",
			i, smt_map[i].cpu_id, smt_map[i].package_id, smt_map[i].core_id);
		continue;
	    }

	    len = snprintf(smt_instance, sizeof(smt_instance), "p%d:c%d", smt_map[i].package_id, smt_map[i].core_id);
	    if (len < sizeof(smt_instance)) {
		sts = pmdaCacheLookupName(INDOM(SMT_INDOM), smt_instance, &inst, NULL);
		if (sts == PMDA_CACHE_ACTIVE) {
		    /* more than one CPU on the same package and core, this is expected */
		    ;
		}
		else {
		    if ((inst = pmdaCacheStore(INDOM(SMT_INDOM), PMDA_CACHE_ADD, smt_instance, NULL)) < 0) {
			if (pmDebugOptions.appl7)
			    fprintf(stderr, "refresh_cpu_topology: Botch: "
			        "pmdaCacheStore(%s, ..., %s, ...) failed: %s\n",
				pmInDomStr(INDOM(CPU_INDOM)), smt_instance, pmErrStr(sts));
		    }
		}
	    }
	    else {
		if (pmDebugOptions.appl7)
		    fprintf(stderr, "refresh_cpu_topology: Botch: "
		        "smt_instance p%d:c%d (%d) longer than buffer (%d)\n",
			smt_map[i].package_id, smt_map[i].core_id,
			len+1, (int)sizeof(smt_instance));
		smt_map[i].package_id = -1;
	    }
	}

	nmap = ncpu;
	pmdaCacheOp(INDOM(SMT_INDOM), PMDA_CACHE_SAVE);
    }

    return;
}

int
cpu_topology_fetch(int item, int inst, pmAtomValue *avp)
{
    int	i;
    int	len;

    if (item == 0) {
	/* hinv.cpu.topology.core_map */
	if (inst >= 0 && inst < nmap && smt_map[inst].cpu_id == inst) {
	    /*
	     * direct map - smt_map[i] is for instance i of the
	     * cpu indom
	     */
	    i = inst;
	}
	else {
	    /* direct map won't work ... fallback to linear search */
	    for (i = 0; i < nmap; i++) {
		if (smt_map[i].cpu_id == inst)
		    break;
	    }
	    if (i == nmap) {
		/* not found */
		if (pmDebugOptions.appl7)
		    fprintf(stderr, "cpu_topology_fetch: cpu id %d: not in smt_map[]\n", inst);
		return PM_ERR_INST;
	    }
	}
	if (smt_map[i].package_id == -1 || smt_map[i].core_id == -1) {
	    /* topology unknown */
	    return 0;
	}
	len = snprintf(smt_instance, sizeof(smt_instance), "p%d:c%d", smt_map[i].package_id, smt_map[i].core_id);
	if (len < sizeof(smt_instance)) {
	    if ((avp->cp = strdup(smt_instance)) == NULL)
		return -oserror();
	    else
		return PMDA_FETCH_DYNAMIC;
	}
	else {
	    if (pmDebugOptions.appl7)
		fprintf(stderr, "cpu_topology_fetch: Botch: "
		    "p%d:c%d (%d) longer than buffer (%d)\n",
		    smt_map[i].package_id, smt_map[i].core_id,
		    len+1, (int)sizeof(smt_instance));
	    return 0;
	}

    }
    else if (item == 1) {
	/* hinv.cpu.topology.smt_map */
	char	*value = NULL;
	char	*tmp_value;
	char	*instance;
	int	sts;
	int	package_id;
	int	core_id;
	char	cpu_name[16];	/* cpuXXXX ... lots of room */

	sts = pmdaCacheLookup(INDOM(SMT_INDOM), inst, &instance, NULL);
	if (sts != PMDA_CACHE_ACTIVE) {
	    if (pmDebugOptions.appl7)
		fprintf(stderr, "cpu_topology_fetch: Botch: "
		    "%s indom: instance %d: not in cache\n",
		    pmInDomStr(INDOM(SMT_INDOM)), inst);
	    return PM_ERR_INST;
	}
	if (sscanf(instance, "p%d:c%d", &package_id, &core_id) != 2) {
	    if (pmDebugOptions.appl7)
		fprintf(stderr, "cpu_topology_fetch: Botch: "
		    "%s indom instance %d: cannot parse \"%s\"\n",
		    pmInDomStr(INDOM(SMT_INDOM)), inst, instance);
	    return 0;
	}
	/* now build list of sibling cpus on the same package and core */
	for (i = 0; i < nmap; i++) {
	    if (smt_map[i].core_id == core_id && smt_map[i].package_id == package_id) {
		len = snprintf(cpu_name, sizeof(cpu_name), "cpu%d", smt_map[i].cpu_id);
		if (len < sizeof(cpu_name)) {
		    if (value == NULL) {
			value = strdup(cpu_name);
		    }
		    else {
			tmp_value = realloc(value, strlen(value) + 1 + strlen(cpu_name) + 1);
			if (tmp_value == NULL) {
			    free(value);
			    value = NULL;
			}
			else {
			    value = tmp_value;
			    strcat(value, " ");
			    strcat(value, cpu_name);
			}
			if (value == NULL) {
			    return -oserror();
			}
		    }
		}
		else {
		    if (pmDebugOptions.appl7)
			fprintf(stderr, "cpu_topology_fetch: Botch: "
			"cpu%d (%d) longer than buffer (%d)\n",
			smt_map[i].cpu_id, len+1, (int)sizeof(cpu_name));
		    if (value != NULL) {
			free(value);
			value = NULL;
		    }
		    break;
		}
	    }
	}
	if (value == NULL)
	    return 0;
	else {
	    avp->cp = value;
	    return PMDA_FETCH_DYNAMIC;
	}
    }
    else
	return PM_ERR_PMID;
}

