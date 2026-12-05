/* Tests for threads.c: the connection cap enforced by create_thread()
 * (max_connections + CONTROL_RESERVE), the transfer cap (max_connections)
 * and the slots given back by decrement_thread_count() and
 * release_transfer_slot(). threads.o is excluded
 * from this binary's link. Worker threads block on a semaphore so the
 * number of live threads is known exactly, independent of scheduling. */

#include "../threads.c"

#include <arpa/inet.h>
#include <semaphore.h>

#include "test.h"

static sem_t release;
static sem_t started;

static struct in_addr ip(const char *text)
{
    struct in_addr a;
    inet_pton(AF_INET, text, &a);
    return a;
}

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
    max_connections_per_ip = 100;   /* only the global cap, unless a test says so */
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
    max_connections_per_ip = 8;
}

TEST(max_connections_of_one_still_leaves_the_control_reserve)
{
    setup(1);

    start_threads(1 + CONTROL_RESERVE);
    ASSERT_INT_EQ(create_thread(worker, NULL), -1);

    stop_threads(1 + CONTROL_RESERVE);
    ASSERT_INT_EQ(active_threads, 0);

    max_connections = 10;
    max_connections_per_ip = 8;
}

TEST(transfer_slots_are_capped_at_max_connections_then_recover)
{
    setup(2);

    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), -1);
    ASSERT_INT_EQ(active_transfers, 2);

    release_transfer_slot(ip("10.0.0.1"));
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), -1);

    release_transfer_slot(ip("10.0.0.1"));
    release_transfer_slot(ip("10.0.0.1"));
    ASSERT_INT_EQ(active_transfers, 0);

    max_connections = 10;
    max_connections_per_ip = 8;
}

TEST(busy_transfer_slots_do_not_block_connection_threads)
{
    setup(1);

    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), 0);
    start_threads(1);
    ASSERT_INT_EQ(create_thread(worker, NULL), 0);   /* browsing still possible */
    sem_wait(&started);

    stop_threads(2);
    release_transfer_slot(ip("10.0.0.1"));

    max_connections = 10;
    max_connections_per_ip = 8;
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
    max_connections_per_ip = 8;
}

TEST(per_ip_limit_refuses_a_third_slot_for_the_same_client_only)
{
    setup(5);
    max_connections_per_ip = 2;

    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), -1);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.2")), 0);
    ASSERT_INT_EQ(active_transfers, 3);

    /* the refused client is served again once one of its slots is back */
    release_transfer_slot(ip("10.0.0.1"));
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), -1);

    release_transfer_slot(ip("10.0.0.1"));
    release_transfer_slot(ip("10.0.0.1"));
    release_transfer_slot(ip("10.0.0.2"));
    ASSERT_INT_EQ(active_transfers, 0);

    max_connections = 10;
    max_connections_per_ip = 8;
}

TEST(per_ip_limit_does_not_lift_the_global_cap)
{
    setup(3);
    max_connections_per_ip = 2;

    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.1")), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.2")), 0);
    ASSERT_INT_EQ(acquire_transfer_slot(ip("10.0.0.3")), -1);

    release_transfer_slot(ip("10.0.0.1"));
    release_transfer_slot(ip("10.0.0.1"));
    release_transfer_slot(ip("10.0.0.2"));

    max_connections = 10;
    max_connections_per_ip = 8;
}

TEST(a_full_address_table_refuses_instead_of_overflowing)
{
    setup(10);

    /* the table was sized for 10 clients: a test raising max_connections
     * afterwards must get a refusal, not a write past the table */
    max_connections = 20;
    char text[16];
    int granted = 0;
    for (int i = 1; i <= 12; i++)
    {
        snprintf(text, sizeof(text), "10.0.1.%d", i);
        if (acquire_transfer_slot(ip(text)) == 0)
            granted++;
    }
    ASSERT_INT_EQ(granted, ip_table_size);

    for (int i = 1; i <= granted; i++)
    {
        snprintf(text, sizeof(text), "10.0.1.%d", i);
        release_transfer_slot(ip(text));
    }
    ASSERT_INT_EQ(active_transfers, 0);

    max_connections = 10;
    max_connections_per_ip = 8;
}
