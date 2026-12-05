/* MicroDLNA project
 *
 * https://github.com/mjfwalsh/microdlna
 *
 * Copyright (C) 2025  Michael J. Walsh
 *
 * This file is part of MicroDLNA.
 *
 * MicroDLNA is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * MicroDLNA is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with MicroDLNA. If not, see <http://www.gnu.org/licenses/>.
 */

#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>

#include "threads.h"
#include "globalvars.h"
#include "log.h"
#include "utils.h"

/* Connection threads: one per accepted HTTP connection, capped at
 * max_connections + CONTROL_RESERVE so that browsing and descriptions keep
 * working while max_connections media transfers are running. */
static int active_threads = 0;

/* Media transfers (serve_file), capped at max_connections, and at
 * max_connections_per_ip for any one client. */
static int active_transfers = 0;

/* Transfers in progress per client address. Never more than max_connections
 * clients at once, hence a table of max_connections entries (allocated by
 * init_threads()); an entry is free when its count is 0. */
struct ip_transfers
{
    struct in_addr addr;
    int count;
};
static struct ip_transfers *ip_table = NULL;
static int ip_table_size = 0;

static pthread_mutex_t lock;
static pthread_cond_t no_active_threads = PTHREAD_COND_INITIALIZER;
static pthread_attr_t thread_attrs;

void decrement_thread_count(void)
{
    pthread_mutex_lock(&lock);
    active_threads--;
    if (active_threads == 0)
        pthread_cond_broadcast(&no_active_threads);
    PRINT_LOG(E_DEBUG, "ending thread: total threads: %d\n", active_threads);
    pthread_mutex_unlock(&lock);
}

int create_thread(void *(*start_routine)(void *), void *arg)
{
    pthread_mutex_lock(&lock);

    if (active_threads >= max_connections + CONTROL_RESERVE)
    {
        PRINT_LOG(E_ERROR, "Exceeded max threads [%d], not threading\n",
                  max_connections + CONTROL_RESERVE);
        pthread_mutex_unlock(&lock);
        return -1;
    }

    pthread_t thr;
    int r = pthread_create(&thr, &thread_attrs, start_routine, arg);
    if (r == 0)
    {
        active_threads++;
        PRINT_LOG(E_DEBUG, "creating thread: total threads: %d\n", active_threads);
    }
    else
    {
        PRINT_LOG(E_ERROR, "pthread_create failed: %d\n", r);
        r = -1;
    }

    pthread_mutex_unlock(&lock);

    return r;
}

int acquire_transfer_slot(struct in_addr client)
{
    int r = -1;

    pthread_mutex_lock(&lock);
    if (active_transfers >= max_connections)
    {
        PRINT_LOG(E_ERROR, "Exceeded max connections [%d], refusing transfer\n",
                  max_connections);
    }
    else
    {
        struct ip_transfers *mine = NULL;
        struct ip_transfers *unused = NULL;

        for (int i = 0; i < ip_table_size; i++)
        {
            if (ip_table[i].count > 0 && ip_table[i].addr.s_addr == client.s_addr)
                mine = &ip_table[i];
            else if (ip_table[i].count == 0 && !unused)
                unused = &ip_table[i];
        }
        if (!mine)
            mine = unused;

        if (!mine)
        {
            PRINT_LOG(E_ERROR, "No free transfer entry, refusing transfer\n");
        }
        else if (mine->count >= max_connections_per_ip)
        {
            PRINT_LOG(E_ERROR, "Exceeded per-IP limit [%d] for %s, refusing transfer\n",
                      max_connections_per_ip, inet_ntoa_ts(client));
        }
        else
        {
            mine->addr = client;
            mine->count++;
            active_transfers++;
            r = 0;
        }
    }
    pthread_mutex_unlock(&lock);

    return r;
}

void release_transfer_slot(struct in_addr client)
{
    pthread_mutex_lock(&lock);
    active_transfers--;
    for (int i = 0; i < ip_table_size; i++)
    {
        if (ip_table[i].count > 0 && ip_table[i].addr.s_addr == client.s_addr)
        {
            ip_table[i].count--;
            break;
        }
    }
    pthread_mutex_unlock(&lock);
}

/* Real stack use of a connection thread is around 10 KiB (deepest frame:
 * a PATH_MAX buffer plus vfprintf); sanitizers inflate frames a lot. */
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define THREAD_STACK_SIZE (2 * 1024 * 1024)
#else
#define THREAD_STACK_SIZE (256 * 1024)
#endif

void init_threads(void)
{
#ifdef M_ARENA_MAX
    /* glibc gives each thread its own malloc arena by default; memory a
     * thread frees there (a large directory listing) often stays resident.
     * Threads allocate little here: one shared arena keeps the footprint
     * of the single-threaded design. */
    mallopt(M_ARENA_MAX, 1);
#endif

    ip_table_size = max_connections;
    ip_table = calloc((size_t)ip_table_size, sizeof(*ip_table));
    if (!ip_table)
        EXIT_ERROR("init_threads: allocation failed\n");

    pthread_mutex_init(&lock, NULL);
    pthread_attr_init(&thread_attrs);
    pthread_attr_setdetachstate(&thread_attrs, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&thread_attrs, THREAD_STACK_SIZE);
}

int wait_for_threads(int timeout_s)
{
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += timeout_s;

    pthread_mutex_lock(&lock);
    while (active_threads > 0)
    {
        if (pthread_cond_timedwait(&no_active_threads, &lock, &deadline) == ETIMEDOUT)
            break;
    }
    int remaining = active_threads;
    pthread_mutex_unlock(&lock);

    return remaining;
}
