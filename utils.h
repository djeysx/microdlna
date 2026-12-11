#pragma once
/* Utility functions
 *
 * Copyright (C) 2025, Michael J. Walsh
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

#include <stdlib.h>
#include <string.h>
#include <netinet/in.h>

const char *inet_ntoa_ts(struct in_addr in);

static inline void strxcpy(char *dst, const char *src, size_t size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = '\0';
}

const char *url_escape(const char *input);

void url_unescape(char *input);

/* Frees the string returned by url_escape()/xml_escape_double() when it is a
 * new allocation (escaped differs from the original pointer). */
static inline void free_if_escaped(const char *escaped, const char *original)
{
    if (escaped != original)
        free((void *)escaped);
}

/* Size of the buffer needed by format_http_date() */
#define HTTP_DATE_SIZE 30

/* Writes the current time as an HTTP date (RFC 1123, GMT) into buf */
void format_http_date(char buf[HTTP_DATE_SIZE]);

int sanitise_path(char *path);

/* 1 for a name that starts with '.' or '$' */
int is_hidden_name(const char *name);

/* 1 if a component of path (relative, already cleaned by sanitise_path)
 * is hidden */
int path_has_hidden_component(const char *path);

/* Fills buf with n bytes from the system's random source; 0, or -1 on failure */
int random_bytes(void *buf, size_t n);

/* safe memory functions */
void *safe_malloc(size_t size);

void safe_realloc(void **ptr, size_t size);

char *safe_strdup(const char *s);
