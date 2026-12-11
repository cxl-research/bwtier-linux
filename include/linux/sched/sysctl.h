/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_SCHED_SYSCTL_H
#define _LINUX_SCHED_SYSCTL_H

#include <linux/types.h>

#ifdef CONFIG_DETECT_HUNG_TASK
/* used for hung_task and block/ */
extern unsigned long sysctl_hung_task_timeout_secs;
#else
/* Avoid need for ifdefs elsewhere in the code */
enum { sysctl_hung_task_timeout_secs = 0 };
#endif

enum sched_tunable_scaling {
	SCHED_TUNABLESCALING_NONE,
	SCHED_TUNABLESCALING_LOG,
	SCHED_TUNABLESCALING_LINEAR,
	SCHED_TUNABLESCALING_END,
};

#define NUMA_BALANCING_DISABLED		0x0
#define NUMA_BALANCING_NORMAL		0x1
#define NUMA_BALANCING_MEMORY_TIERING	0x2

#ifdef CONFIG_NUMA_BALANCING
extern int sysctl_numa_balancing_mode;

/*
 * Target interleaving hint: pages on DRAM node 1 and on CXL nodes 2 and 3 in
 * each period.  Packed in one word so that the fault path reads a consistent
 * triplet without a lock.
 */
#define NUMA_HINT_WI_FIRST_NID	1
#define NUMA_HINT_WI_NR		3
#define NUMA_HINT_WI_BITS	16
#define NUMA_HINT_WI_MASK	((1UL << NUMA_HINT_WI_BITS) - 1)
#define NUMA_HINT_WI_DEFAULT	64UL
extern unsigned long sysctl_numa_balancing_hint_wi;
#else
#define sysctl_numa_balancing_mode	0
#endif

#endif /* _LINUX_SCHED_SYSCTL_H */
