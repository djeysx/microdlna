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
#include <unistd.h>

#include "httpbuf.h"

int httpbuf_getc(struct httpbuf *b, int fd)
{
    if (b->pos >= b->len)
    {
        ssize_t n;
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

        *buf++ = (char)c;
        len++;
    }
    return -1;
}
