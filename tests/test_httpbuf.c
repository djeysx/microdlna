/* Tests for httpbuf.c: buffered line reading of HTTP requests. The readline
 * cases keep the contract of the former upnphttp.c readline() (no
 * distinction between a clean EOF and other failures); the others check what
 * buffering adds: lines served from memory, lines straddling two reads.
 * httpbuf.o is excluded from this binary's link. */

#include "../httpbuf.c"

#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "helpers.h"

/* ---- httpbuf_readline: same contract as the former readline() ---------- */

TEST(readline_reads_up_to_crlf)
{
    struct httpbuf b = { 0 };
    char out[16];
    int fd = fd_from_bytes("abc\r\nrest", 9);

    int len = httpbuf_readline(&b, fd, out, sizeof(out));

    ASSERT_INT_EQ(len, 3);
    ASSERT_STR_EQ(out, "abc");
    close(fd);
}

TEST(readline_cr_without_lf_is_an_error)
{
    struct httpbuf b = { 0 };
    char out[16];
    int fd = fd_from_bytes("abc\rX", 5);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), -1);
    close(fd);
}

TEST(readline_eof_before_crlf_is_an_error)
{
    struct httpbuf b = { 0 };
    char out[16];
    int fd = fd_from_bytes("abc", 3);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), -1);
    close(fd);
}

TEST(readline_limit_reached_is_an_error)
{
    struct httpbuf b = { 0 };
    char out[16];
    int fd = fd_from_bytes("abcdef\r\n", 8);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, 3), -1);
    close(fd);
}

TEST(readline_empty_line_is_zero)
{
    struct httpbuf b = { 0 };
    char out[16];
    int fd = fd_from_bytes("\r\n", 2);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), 0);
    close(fd);
}

/* ---- buffering ---------------------------------------------------------- */

TEST(following_lines_are_served_from_the_buffer)
{
    const char req[] = "GET / HTTP/1.1\r\nHost: x\r\n\r\n";
    struct httpbuf b = { 0 };
    char out[64];
    int fd = fd_from_bytes(req, sizeof(req) - 1);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), 14);
    ASSERT_STR_EQ(out, "GET / HTTP/1.1");

    /* the whole request came in with the first read: no more reads needed */
    close(fd);
    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), 7);
    ASSERT_STR_EQ(out, "Host: x");
    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), 0);

    /* buffer exhausted, fd closed: end of stream */
    ASSERT_INT_EQ(httpbuf_getc(&b, fd), -1);
}

TEST(line_straddling_two_reads_is_reassembled)
{
    /* first line fills all but 6 bytes of the buffer, so "hello\r\n" is
     * split between the first and the second read */
    size_t first = HTTPBUF_SIZE - 6;
    size_t total = first + 7;
    char *data = malloc(total);
    memset(data, 'a', first - 2);
    memcpy(data + first - 2, "\r\n", 2);
    memcpy(data + first, "hello\r\n", 7);

    struct httpbuf b = { 0 };
    char out[HTTPBUF_SIZE];
    int fd = fd_from_bytes(data, total);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), (int)first - 2);
    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), 5);
    ASSERT_STR_EQ(out, "hello");

    close(fd);
    free(data);
}

TEST(getc_returns_bytes_above_127_as_positive)
{
    struct httpbuf b = { 0 };
    int fd = fd_from_bytes("\xe9", 1);

    ASSERT_INT_EQ(httpbuf_getc(&b, fd), 0xe9);
    ASSERT_INT_EQ(httpbuf_getc(&b, fd), -1);
    close(fd);
}

/* ---- control bytes ------------------------------------------------------ */

TEST(readline_lone_lf_is_an_error)
{
    struct httpbuf b = { 0 };
    char out[32];
    int fd = fd_from_bytes("Callback: <http://x/a\nX-Inject: 1>\r\n", 37);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), -1);
    close(fd);
}

TEST(readline_nul_and_other_control_bytes_are_errors)
{
    const char nul[] = "ab\0cd\r\n";
    const char esc[] = "ab\x1b" "cd\r\n";
    const char del[] = "ab\x7f" "cd\r\n";
    struct httpbuf b;
    char out[16];

    memset(&b, 0, sizeof(b));
    int fd = fd_from_bytes(nul, sizeof(nul) - 1);
    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), -1);
    close(fd);

    memset(&b, 0, sizeof(b));
    fd = fd_from_bytes(esc, sizeof(esc) - 1);
    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), -1);
    close(fd);

    memset(&b, 0, sizeof(b));
    fd = fd_from_bytes(del, sizeof(del) - 1);
    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), -1);
    close(fd);
}

TEST(readline_keeps_tabs_and_high_bytes)
{
    struct httpbuf b = { 0 };
    char out[16];
    int fd = fd_from_bytes("a\tb\xc3\xa9\r\n", 7);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), 5);
    close(fd);
}

/* ---- deadline ----------------------------------------------------------- */

static void set_deadline_in_ms(struct httpbuf *b, long ms)
{
    clock_gettime(CLOCK_MONOTONIC, &b->deadline);
    b->deadline.tv_nsec += ms * 1000000L;
    b->deadline.tv_sec += b->deadline.tv_nsec / 1000000000L;
    b->deadline.tv_nsec %= 1000000000L;
}

TEST(deadline_ends_a_read_that_would_wait_for_ever)
{
    int p[2];
    ASSERT_INT_EQ(pipe(p), 0);     /* nothing is ever written */
    struct httpbuf b = { 0 };
    set_deadline_in_ms(&b, 150);

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    ASSERT_INT_EQ(httpbuf_getc(&b, p[0]), -1);
    clock_gettime(CLOCK_MONOTONIC, &t1);

    long ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
    ASSERT_TRUE(ms >= 100 && ms < 2000);
    close(p[0]);
    close(p[1]);
}

TEST(no_deadline_means_no_waiting_limit_from_the_buffer)
{
    struct httpbuf b = { 0 };
    char out[16];
    int fd = fd_from_bytes("abc\r\n", 5);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), 3);
    close(fd);
}

TEST(data_before_the_deadline_is_read_normally)
{
    struct httpbuf b = { 0 };
    char out[16];
    int fd = fd_from_bytes("abc\r\n", 5);
    set_deadline_in_ms(&b, 5000);

    ASSERT_INT_EQ(httpbuf_readline(&b, fd, out, sizeof(out)), 3);
    close(fd);
}
