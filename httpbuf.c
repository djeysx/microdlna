/* MicroDLNA project
 *
 * Buffered reading of an HTTP request from a socket.
 *
 * This file is part of MicroDLNA.
 *
 * MicroDLNA is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>

#include "httpbuf.h"

/* Waits until fd is readable or the request deadline passes: the receive
 * timeout of the socket only applies to each read(), so a client sending one
 * byte at a time would never hit it. Returns 0 to go on, -1 if too late. */
static int wait_readable(const struct httpbuf *b, int fd)
{
    for (;;)
    {
        struct timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
            return -1;

        long long ms = ((long long)b->deadline.tv_sec - now.tv_sec) * 1000
            + (b->deadline.tv_nsec - now.tv_nsec) / 1000000;
        if (ms <= 0)
            return -1;

        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        int r = poll(&pfd, 1, ms > 60000 ? 60000 : (int)ms);
        if (r > 0)
            return 0;           /* data, or EOF/error: read() reports it */
        if (r < 0 && errno != EINTR)
            return -1;
    }
}

int httpbuf_getc(struct httpbuf *b, int fd)
{
    if (b->pos >= b->len)
    {
        ssize_t n;

        if ((b->deadline.tv_sec || b->deadline.tv_nsec) && wait_readable(b, fd) != 0)
            return -1;

        do
            n = read(fd, b->data, sizeof(b->data));
        while (n < 0 && errno == EINTR);

        if (n <= 0)
            return -1;

        b->pos = 0;
        b->len = (int)n;
    }

    return (unsigned char)b->data[b->pos++];
}

int httpbuf_readline(struct httpbuf *b, int fd, char *buf, int limit)
{
    int len = 0;
    int c;

    while (len < limit && (c = httpbuf_getc(b, fd)) >= 0)
    {
        if (c == '\r')
        {
            *buf = '\0';
            return httpbuf_getc(b, fd) == '\n' ? len : -1;
        }

        /* a lone '\n', a NUL or any other control byte is never legitimate in
         * a request line or header, and would let a client smuggle lines into
         * values that are copied into other messages */
        if ((c < 0x20 && c != '\t') || c == 0x7f)
            return -1;

        *buf++ = (char)c;
        len++;
    }
    return -1;
}
