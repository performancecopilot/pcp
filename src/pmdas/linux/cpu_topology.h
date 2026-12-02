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
#ifndef CPU_TOPOLOGY_H
#define CPU_TOPOLOGY_H

/*
 * Notes:
 *	- expect 1:1 correspondence between cpu_id's here in smt_map[] and
 *	  the internal instance identifiers for the CPU_INDOM instance domain
 *	- package_id and core_id will be -1 if there is no topology info
 *	  for the corresponding cpu
 */
typedef struct {
    int	cpu_id;		/* from /sys/devices/system/cpu/cpu<cpu_id> */
    int	package_id;	/* from /sys/devices/system/cpu/cpu<cpu_id>/topology/physical_package_id */
    int	core_id;	/* from /sys/devices/system/cpu/cpu<cpu_id>/topology/core_id */
} smt_map_t;

extern void refresh_cpu_topology(void);
extern int cpu_topology_fetch(int, int, pmAtomValue *);

#endif /* CPU_TOPOLOGY_H */

