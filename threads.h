#pragma once
/* Thread handling
 *
 * Copyright © 2025, Michael J. Walsh
 *
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *     * Redistributions of source code must retain the above copyright
 *       notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above copyright
 *       notice, this list of conditions and the following disclaimer in the
 *       documentation and/or other materials provided with the distribution.
 *     * The name of the author may not be used to endorse or promote products
 *       derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#include <netinet/in.h>

void decrement_thread_count(void);

/* Threads allowed beyond max_connections, for requests other than media
 * transfers (browsing, descriptions, subscriptions). */
#define CONTROL_RESERVE 4

/* Starts a detached thread, unless max_connections + CONTROL_RESERVE are
 * already running: returns 0, or -1 if refused/failed. The thread must call
 * decrement_thread_count() when it ends. */
int create_thread(void *(*start_routine)(void *), void *arg);

/* Media transfers are capped at max_connections, and at
 * max_connections_per_ip for a given client: returns 0 if a slot was taken
 * (give it back with release_transfer_slot(), same address), -1 if refused. */
int acquire_transfer_slot(struct in_addr client);

void release_transfer_slot(struct in_addr client);

void init_threads(void);

/* Waits up to timeout_s seconds for every thread started by create_thread()
 * to finish; returns how many are still running. */
int wait_for_threads(int timeout_s);
