/* Tests for threads.c: the connection cap enforced by create_thread()
 * (max_connections + CONTROL_RESERVE), the transfer cap (max_connections)
 * and the slots given back by decrement_thread_count() and
 * release_transfer_slot(). threads.o is excluded
 * from this binary's link. Worker threads block on a semaphore so the
 * number of live threads is known exactly, independent of scheduling. */

#include "../threads.c"

#include <semaphore.h>

#include "test.h"

static sem_t release;
static sem_t started;

static void *worker(void *arg)
{
    (void)arg;
    sem_post(&started);
    sem_wait(&release);
    decrement_thread_count();
    return NULL;
}

/* init_threads() initialises a mutex: call it once per process only */
static void setup(int max)
{
    static int initialised = 0;
    if (!initialised)
    {
        init_threads();
        initialised = 1;
    }
    sem_init(&release, 0, 0);
    sem_init(&started, 0, 0);
    max_connections = max;
}

static void wait_for_thread_count(int expected)
{
    for (int i = 0; i < 200; i++)
    {
        pthread_mutex_lock(&lock);
        int n = active_threads;
        pthread_mutex_unlock(&lock);
        if (n == expected)
            return;
        struct timespec ts = { .tv_sec = 0, .tv_nsec = 5 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
}

static void start_threads(int n)
{
    for (int i = 0; i < n; i++)
        ASSERT_INT_EQ(create_thread(worker, NULL), 0);
    for (int i = 0; i < n; i++)
        sem_wait(&started);
}

static void stop_threads(int n)
{
    for (int i = 0; i < n; i++)
        sem_post(&release);
    wait_for_thread_count(0);
}

TEST(create_thread_refuses_past_the_connection_cap_then_recovers)
{
    setup(2);
    int cap = 2 + CONTROL_RESERVE;

    start_threads(cap);
    ASSERT_INT_EQ(create_thread(worker, NULL), -1);
    ASSERT_INT_EQ(active_threads, cap);

    /* let one worker finish: its slot must become available again */
    sem_post(&release);
    wait_for_thread_count(cap - 1);
    ASSERT_INT_EQ(active_threads, cap - 1);

    start_threads(1);
    ASSERT_INT_EQ(create_thread(worker, NULL), -1);

    stop_threads(cap);
    ASSERT_INT_EQ(active_threads, 0);

    max_connections = 10;
}

TEST(max_connections_of_one_still_leaves_the_control_reserve)
{
    setup(1);

    start_threads(1 + CONTROL_RESERVE);
    ASSERT_INT_EQ(create_thread(worker, NULL), -1);

    stop_threads(1 + CONTROL_RESERVE);
    ASSERT_INT_EQ(active_threads, 0);

    max_connections = 10;
}

TEST(transfer_slots_are_capped_at_max_connections_then_recover)
{
    setup(2);

    ASSERT_INT_EQ(acquire_transfer_slot(), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(), -1);
    ASSERT_INT_EQ(active_transfers, 2);

    release_transfer_slot();
    ASSERT_INT_EQ(acquire_transfer_slot(), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(), -1);

    release_transfer_slot();
    release_transfer_slot();
    ASSERT_INT_EQ(active_transfers, 0);

    max_connections = 10;
}

TEST(busy_transfer_slots_do_not_block_connection_threads)
{
    setup(1);

    ASSERT_INT_EQ(acquire_transfer_slot(), 0);
    start_threads(1);
    ASSERT_INT_EQ(create_thread(worker, NULL), 0);   /* browsing still possible */
    sem_wait(&started);

    stop_threads(2);
    release_transfer_slot();

    max_connections = 10;
}

TEST(wait_for_threads_times_out_while_busy_then_returns_zero)
{
    setup(2);

    ASSERT_INT_EQ(create_thread(worker, NULL), 0);
    sem_wait(&started);

    ASSERT_INT_EQ(wait_for_threads(0), 1);

    sem_post(&release);
    ASSERT_INT_EQ(wait_for_threads(5), 0);

    max_connections = 10;
}
