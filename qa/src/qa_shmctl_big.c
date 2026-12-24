/*
 * shmctl(2) interposer for QA: SysV shared memory totals and limits
 * that do not fit in 32 bits.
 */
#include <sys/ipc.h>
#include <sys/shm.h>
#include <string.h>

int shmctl(int shmid, int cmd, struct shmid_ds *buf)
{
    if (cmd == IPC_INFO) {
	struct shminfo *l = (struct shminfo *)buf;

	memset(l, 0, sizeof(*l));
	/* Linux defaults since 3.16 are ULONG_MAX - (1UL << 24) */
	l->shmmax = ~0UL - (1UL << 24);
	l->shmall = ~0UL - (1UL << 24);
	l->shmmin = 1;
	l->shmmni = 4096;
	l->shmseg = 4096;
	return 0;
    }
    if (cmd == SHM_INFO) {
	struct shm_info *i = (struct shm_info *)buf;

	memset(i, 0, sizeof(*i));
	i->used_ids = 3;
	i->shm_tot = 5242880;	/* pages, 20GiB with 4KiB pages */
	i->shm_rss = 1310721;	/* pages, 5GiB + 4KiB */
	i->shm_swp = 1048577;	/* pages, 4GiB + 4KiB */
	return 0;
    }
    memset(buf, 0, sizeof(*buf));
    return 0;
}
