# Architecture Document — MicroDLNA

**Version:** 1.2.0  
**Project:** MicroDLNA  
**Date:** 2026

---

## 1. Overview

MicroDLNA is a monolithic **DLNA/UPnP-AV** server written in C (C11), built as a single **microdlnad** binary. The execution model is **an event loop** (select) in the main process for SSDP, HTTP accept and GENA events, with **one POSIX thread per HTTP connection** that reads, processes and answers the request (Browse, descriptions, subscriptions, file transfer). The main loop never waits on a client.

---

## 2. Architectural principles

- **Stateless**: no database; content is derived from the file system on every request.
- **Few dependencies**: only libc, pthreads and the POSIX socket APIs (no libxml, etc.).
- **Single process**: one process, several threads for simultaneous HTTP connections.
- **select loop**: the main thread handles SSDP, the HTTP listening socket and the GENA subscriber descriptors; it never reads from or writes to an HTTP connection.
- **Small footprint**: 256 KiB thread stacks, a single malloc arena (glibc), a single directory traversal at a time.

---

## 3. Source code structure

```
microdlna/
├── microdlna.c        # Entry point, main loop, options, signals
├── microdlna.conf     # Sample configuration file
├── globalvars.h       # Global variables (port, UUID, media_dir, etc.)
├── Makefile           # Build, unit and functional tests (VERSION is defined here)
├── gen_icon.sh        # Icon generation (icons/<set>/icons.h)
├── install.sh / uninstall.sh / microdlna.service
├── version.c / version.h  # Version information (resolved at link time)
│
├── Network and discovery
│   ├── minissdp.c/h   # SSDP: receive socket, NOTIFY, M-SEARCH, goodbyes
│   ├── getifaddr.c/h  # Network interfaces, UUID, validation, SIGHUP reload
│   └── utils.c/h      # inet_ntoa_ts, url_escape, sanitise_path, safe_* 
│
├── HTTP and UPnP
│   ├── upnphttp.c/h   # Thread per connection, HTTP parsing, URL routing, responses
│   ├── httpbuf.c/h    # Buffered request reading (header lines, body)
│   ├── upnpdescgen.c/h# XML generation (rootDesc, ContentDir, ConnectionMgr, etc.)
│   ├── upnpsoap.c/h   # SOAP actions: Browse, Get*Capabilities, GetProtocolInfo
│   ├── upnpevents.c/h # GENA: SUBSCRIBE/UNSUBSCRIBE, file descriptors, timeouts
│   ├── microdlnapath.h# HTTP path constants (ROOTDESC_PATH, etc.)
│   └── xmlregex.c/h   # Name/value extraction from the SOAP body (via httpbuf)
│
├── Content and media
│   ├── mediadir.c/h   # chdir_to_media_dir, realpath(media_dir)
│   ├── dirlist.c/h    # Directory listing, content_entry, sorting, MIME
│   ├── mime.c/h       # Extension → MIME type table (audio/video/image/text)
│   ├── sendfile.c/h   # File sending (sendfile or read/write)
│   └── icons/<set>/icons.h  # Icon data (set chosen by ICON=, "clap" by default)
│
├── I/O and concurrency
│   ├── stream.c/h     # Stream wrapper around an fd (buffer, printf, chunk)
│   ├── threads.c/h    # create_thread (connection cap), transfer slots, wait_for_threads
│   └── log.c/h        # Log levels, file/console output
│
├── Unit tests
│   └── tests/
│       ├── support/       # in-house harness (TEST(), assertions, stubs, helpers)
│       ├── test_*.c       # one file per tested module (docs/tests/UNIT_TESTS.md)
│       └── functional/    # end-to-end tests on the binary (ftest_*.c,
│                          #   docs/tests/FUNCTIONAL_TESTS.md)
│
└── Documentation / deployment
    ├── microdlna.pod  # Man page source
    └── docs/
        ├── CONFIGURATION.md, INSTALLATION.md, TROUBLESHOOTING.md, Icons.md
        ├── architecture/  # ARCHITECTURE.md, SPEC_FONCTIONNELLE.md, ECHANGES_RESEAU.md
        └── tests/         # UNIT_TESTS.md, FUNCTIONAL_TESTS.md
```

---

## 4. Execution flow

### 4.1 Startup (`microdlna.c`)

1. **Parse** the options (command line, then the optional `-f` file).
2. **Initialisation**: default UUID if absent, friendly name (hostname), check that the mandatory `media_dir` is set.
3. **Sockets**:
   - `open_ssdp_receive_socket()` → UDP socket for SSDP (receiving on 239.255.255.250:1900).
   - `open_and_conf_http_socket(port)` → TCP HTTP listening socket (`SO_REUSEADDR`).
4. **Daemon**: open the PID file; unless `--foreground` / `--debug` / `--mode-systemd`, fork + setsid, write the PID.
5. **Threads**: `init_threads()` (mutex, detached pthread attributes, 256 KiB stack, `M_ARENA_MAX`). Done after the fork, because threads do not survive a fork.
6. **Signals**: `set_signal_handlers()` creates the *signal pipe*; SIGTERM/SIGINT → shutdown, SIGHUP → interface reload, SIGPIPE ignored. The handlers only record the signal and write one byte to the pipe.
7. **Privileges**: drop privileges (`setuid`) if a user is configured.
8. **Interfaces**: `reload_ifaces(0, sssdp)` (creates the per-interface SSDP send sockets) and registers `wake_main_loop` with `upnpevents`.
9. **Main loop** (see below).

### 4.2 Main loop (`microdlna.c`)

```
┌─────────────────────────────────────────────────────────────────┐
│  while (!quitting) loop                                          │
├─────────────────────────────────────────────────────────────────┤
│  1. Compute the next timeout (SSDP NOTIFY, 2nd burst at +200 ms).│
│  2. FD_ZERO(readset/writeset).                                   │
│  3. Add to readset: sssdp, shttpl, signal_pipe[0].               │
│  4. upnpevents_selectfds(&readset, &writeset, &max_fd).           │
│  5. select(max_fd+1, readset, writeset, NULL, timeout).         │
│  6. If signal_pipe is active → drain; SIGTERM/SIGINT → leave the │
│     loop, SIGHUP → reload_ifaces(1, sssdp).                      │
│  7. upnpevents_processfds(); upnpevents_removed_timedout_subs(); │
│  8. If sssdp is active → process_ssdp_request(sssdp).            │
│  9. If shttpl is active → accept(), filtering by get_interface(),│
│     TCP_NODELAY, start_http_connection().                        │
└─────────────────────────────────────────────────────────────────┘
```

- **SSDP NOTIFY** messages are sent when the time elapsed since the last send exceeds `notify_interval`. The burst is repeated 200 ms later (UDP is unreliable) on the next loop iteration, without `sleep`: the loop keeps accepting connections in the meantime.
- Each **accepted HTTP connection** is refused if its address belongs to no served interface (except loopback), then set to `TCP_NODELAY` (headers go out without waiting for Nagle) and handed to **start_http_connection(fd, iface_ip)**, which creates a detached thread. If the thread cap is reached, the connection is closed immediately. The interface IP is copied by the main thread at `accept()` time: threads never read the interface table, which is rewritten on SIGHUP.
- The signal pipe (*self-pipe*, non-blocking) guarantees that `select` wakes up even if the signal arrives just before entering it; it is also used to **wake the loop** when a thread adds a GENA subscription (`upnpevents_set_wakeup`), so that the initial event goes out immediately.

### 4.3 Shutdown (`microdlna.c`)

On leaving the loop: `wait_for_threads(1)` waits at most 1 s for the connection threads to finish; SSDP *goodbyes* are sent; subscribers and the GENA notification list are freed; sockets are closed and the PID file is removed. If transfers are still running (stalled client), the signal pipe, the interface table and `media_dir` are **not** freed, because those threads still use them; the process exits anyway.

### 4.4 HTTP request handling (`upnphttp.c`)

Everything below runs in the connection thread (`http_connection_thread` → `process_upnphttp_http_query`).

1. **init_upnphttp_struct**: allocates `struct upnphttp`, `sdopen(s)` for a `stream` on the socket, `SO_RCVTIMEO` and `SO_SNDTIMEO` timeouts of 20 s.
2. **Reading** the first line (method + path) via `httpbuf_readline` (read in 2 KiB blocks; body bytes already received stay in `h->rbuf` for the SOAP parser), HTTP/1.1 check.
3. **Header parsing**: Content-Length, SOAPAction, Callback, SID, NT, Timeout, Range, etc.
4. **Routing by path**:
   - `GET /rootDesc.xml` → `gen_root_desc(st)`.
   - `GET /ContentDir.xml` → `send_content_directory(st)`.
   - `GET /ConnectionMgr.xml` → `send_connection_manager(st)`.
   - `GET /X_MS_MediaReceiverRegistrar.xml` → `send_x_ms_media_receiver_registrar(st)`.
   - `GET /MediaItems/...` → **send_resp_dlnafile**: `chdir_to_media_dir()` (503 on failure), takes a transfer slot (`acquire_transfer_slot`, 500 if `max_connections` transfers are already running or if the client already has `max_connections_per_ip`), then calls `serve_file(h)` directly, which does `send_file()`, releases the slot and frees the structure.
   - `GET /icons/...` → **send_resp_icon** (in-memory data).
   - `POST /ctl/ContentDir` (or another control URL) → reads the SOAP body, dispatches on `req_soap_action` (Browse, GetSearchCapabilities, etc.).
   - SUBSCRIBE / UNSUBSCRIBE → `process_http_subscribe_upnphttp` / `process_http_un_subscribe_upnphttp` (delegated to `upnpevents`).
5. For control responses (descriptions, SOAP, icons, subscriptions), the headers and body are sent, then **delete_upnphttp_struct**.
6. For **file streaming**, **serve_file** checks the path, verifies with `stat` that it is a regular file, opens it, sends the HTTP + DLNA headers, lifts `SO_SNDTIMEO` (a DLNA pause can block sending for a long time), then **send_file(fd, sendfh, start, end)** and cleans up.
7. The thread gives back its connection slot (`decrement_thread_count`) on exit; this is the only place where it does so.

---

## 5. Key modules

### 5.1 SSDP (`minissdp.c`, `getifaddr.c`)

- **Receive**: one UDP socket bound to the multicast group 239.255.255.250:1900, with the option to restrict interfaces.
- **Send**: one send socket per interface (`lan_addr_s.snotify`) for NOTIFY and M-SEARCH responses (destination address derived from the interface).
- **getifaddr**: interface list (`lan_addr_s`), UUID validation, `get_interface(client_addr)` to accept or reject an HTTP connection, `reload_ifaces` for SIGHUP.

### 5.2 HTTP / Stream (`upnphttp.c`, `stream.c`)

- **stream**: wraps an fd in a structure with a buffer (BUFFER_SIZE 1024), `stream_printf`, `stream_write`, `chunk_printf` for HTTP chunked.
- **upnphttp**: holds the `stream`, the fd, the interface, the method, the path, the SOAP fields (ObjectID → remote_dirpath, StartingIndex, RequestedCount), Range, and Callback/SID/NT/Timeout for GENA.

### 5.3 SOAP and directory (`upnpsoap.c`, `dirlist.c`, `mediadir.c`)

- **Browse**: extracts the SOAP parameters (ObjectID, BrowseFlag, Filter, StartingIndex, RequestedCount). ObjectID = path relative to `media_dir`. Calls **get_directory_listing(h, &file_count)**, which does `chdir_to_media_dir()`, `opendir(rel_dir)`, `readdir` + filtering (hidden files ignored, unknown MIME ignored), sorting by type then name, and pagination. Traversal and sorting are serialised by `listing_lock` (memory peak of a single full listing, no concurrent disk access); the lock is never held while the response is written. Builds the DIDL-Lite response (containers + items with res, protocolInfo, size, etc.).
- **mediadir**: `chdir_to_media_dir()` resolves `media_dir` once to a `realpath` (under a mutex) and does `chdir(media_dir)`. All threads change to the same absolute path, which has no side effect.

### 5.4 Description generation (`upnpdescgen.c`)

- XML descriptions are generated **on the fly** into the `stream`: rootDesc (device, services, URLBase depending on the interface), ContentDir.xml, ConnectionMgr.xml, X_MS_MediaReceiverRegistrar.xml. Control and event URLs point to the IP of the client's interface.

### 5.5 File transfer (`sendfile.c`, `upnphttp.c`)

- **send_file(socketfd, sendfd, offset, end_offset)**: uses `sendfile()` on Linux; otherwise a read/write loop. Handles ranges (Range) and large files (FILESIZE).
- **Security**: the requested path (`/MediaItems/...`) goes through **sanitise_path** to prevent any escape from `media_dir`. The absolute path `media_dir/path` is then checked (`stat`, regular files only, 403 otherwise) and opened; a path that is too long gives 404.

### 5.6 GENA events (`upnpevents.c`)

- Subscribers are stored with callback, SID and timeout. The main thread includes their fds in **select** via `upnpevents_selectfds` and handles writes/expirations in `upnpevents_processfds` and `upnpevents_removed_timedout_subs`. There is no thread dedicated to events: sending is driven by the select loop.
- SUBSCRIBE/UNSUBSCRIBE arrive in the connection threads: `subscriberlist` and `notifylist` are protected by `events_lock`, never held during a write to an HTTP client. After an addition, the thread wakes the main loop.

### 5.7 Threads (`threads.c`)

- **create_thread(start_routine, arg)**: if `active_threads >= max_connections + CONTROL_RESERVE` (4), returns -1 (the connection is closed); otherwise `pthread_create` with the DETACHED attribute, a 256 KiB stack, and increments the counter. **decrement_thread_count** is called at the end of the connection thread.
- **wait_for_threads(timeout_s)**: at shutdown, waits (condition `no_active_threads`) for the connection threads to finish, for at most `timeout_s` seconds; returns the number of threads still active.
- Stack size: 256 KiB (actual consumption is about 10 KiB); 2 MiB under AddressSanitizer/ThreadSanitizer, whose frames are much larger.
- **acquire_transfer_slot / release_transfer_slot**: a separate cap of `max_connections` simultaneous transfers, so that browsing stays possible when this cap is reached. A second cap, `max_connections_per_ip`, applies to each client address (table of `max_connections` entries, under the same lock): one client cannot occupy all the slots.
- **init_threads** also sets `M_ARENA_MAX` to 1 (glibc): without it, each thread gets its own malloc arena and the memory of a large listing freed in one thread often stays resident.

---

## 6. Data model (concepts)

- **media_dir**: absolute path of the published directory (resolved on the first `chdir_to_media_dir`).
- **ObjectID**: content identifier = path relative to `media_dir` (empty string = root).
- **content_entry**: a listing element (folder or file) with type (T_DIR / T_FILE), name, size, and `ext_info` MIME.
- **lan_addr_s**: an interface (address, mask, SSDP notify socket, ifindex).
- **upnphttp**: an HTTP request/response in progress (fd, stream, path, SOAP/GENA parameters, action callbacks).

There is **no persistent model**: no SQLite database and no in-memory cache for the catalogue.

---

## 7. Build and runtime dependencies

- **Language**: C11 (`-std=c11`).
- **Definitions**: `_GNU_SOURCE`, `_LARGEFILE_SOURCE`, `_FILE_OFFSET_BITS=64`.
- **Libraries**: pthread (link `-pthread`).
- **System**: BSD sockets, `select()`, `sendfile()` (Linux; otherwise read/write emulation), `realpath`, `getpwnam`, `getpwuid`, `dirent`, `stat`/`fstatat`, etc.
- **Build**: GNU make (list of `.c` files via `$(wildcard)`, header dependencies via `-MMD -MP`).
- **Man page**: `pod2man` to generate `microdlnad.8` from `microdlna.pod`.

---

## 8. Deployment diagram (logical)

```
                    ┌──────────────────────────────────────┐
                    │           microdlnad process          │
                    │  ┌────────────────────────────────┐  │
                    │  │  Main thread                    │  │
                    │  │  - select(ssdp, http_listen,    │  │
                    │  │    event fds)                   │  │
                    │  │  - SSDP recv / NOTIFY          │  │
                    │  │  - HTTP accept()                │  │
                    │  │  - start_http_connection()      │  │
                    │  └────────────────────────────────┘  │
                    │  ┌────────────────────────────────┐  │
                    │  │  Worker threads (detached)       │  │
                    │  │  - one per HTTP connection      │  │
                    │  │  - parse, Browse, XML, GENA,    │  │
                    │  │    serve_file()                 │  │
                    │  │  - max_connections transfers    │  │
                    │  │    + 4 reserved                 │  │
                    │  └────────────────────────────────┘  │
                    └──────────────────────────────────────┘
                      │                    │
                      ▼                    ▼
              UDP 239.255.255.250:1900   TCP port (default 2800)
              (SSDP)                     (HTTP / SOAP / streaming)
                      │                    │
                      ▼                    ▼
              DLNA clients (M-SEARCH)    Clients (GET/POST, GET /MediaItems/...)
```

---

## 9. Evolution and constraints on evolution

- **Scalability**: limited by the number of threads (`max_connections` + 4) and by the absence of a cache (each Browse redoes an `opendir`/`readdir`, one at a time).
- **Security**: strengthening (HTTPS, per-client access control) would require additional layers (a proxy, or TLS integration).
- **Features**: adding search or sorting would imply an index or a cache (in contradiction with the current "stateless" choice).

This document describes the current state of the code; it may be updated when modules are refactored or added.
