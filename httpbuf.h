/* MicroDLNA project
 *
 * Buffered reading of an HTTP request from a socket: the request line and
 * headers are read in blocks instead of one read(2) per byte, and the bytes
 * of the body already received stay available to the SOAP parser.
 *
 * This file is part of MicroDLNA.
 *
 * MicroDLNA is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */
#ifndef HTTPBUF_H
#define HTTPBUF_H

#define HTTPBUF_SIZE 2048

struct httpbuf
{
    int pos;                    /* next byte to hand out */
    int len;                    /* bytes currently held in data */
    char data[HTTPBUF_SIZE];
};

/* Returns the next byte (0..255), or -1 on end of stream, error or
 * receive timeout. A zeroed struct httpbuf is a valid empty buffer. */
int httpbuf_getc(struct httpbuf *b, int fd);

/* Reads a line ended by "\r\n" into buf ('\0'-terminated, CRLF removed).
 * Returns its length, or -1 if the stream ends, a '\r' is not followed by
 * '\n', or limit bytes are read without finding the end of the line. */
int httpbuf_readline(struct httpbuf *b, int fd, char *buf, int limit);

#endif
