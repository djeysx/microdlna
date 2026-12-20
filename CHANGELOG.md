# Changelog

Changes made in this fork of
[microdlna](https://github.com/mjfwalsh/microdlna).

Each entry starts with one or more tags naming the areas it concerns:

- Resources: `memory` (leaks, memory safety, footprint), `cpu` (processing and
  system calls), `concurrency` (threads, connection handling).
- Network and protocols: `network` (sockets, connections), `http`, `dlna`
  (UPnP/DLNA protocol), `ssdp` (discovery), `events` (`SUBSCRIBE`/`NOTIFY`
  subscriptions), `transfer` (file serving).
- Operation: `security`, `config` (configuration file and options), `cli`
  (command line), `logging`, `signals`.
- Project: `feature` (new capability), `packaging` (build, install, defaults),
  `docs`, `tests`, `refactor`, `other`.

## 1.2.1 (unreleased)

### Fixed

- **[memory · network · events]** — Event notifications (`SUBSCRIBE`) to a client that
  never answers kept their socket and memory forever; they are now dropped after
  30 seconds.
- **[network · ssdp · signals]** — Each `SIGHUP` leaked one SSDP notification socket per
  interface; they are now closed before being reopened.
- **[memory · config]** — The pidfile path was leaked when made absolute, and the
  pidfile stayed open in the daemon process.
- **[memory · logging · cli]** — A second `--log-file` left the first log file open.
- **[http]** — A chunked response line longer than the 1 KiB chunk buffer announced more
  bytes than it sent.

### Changed

- **[cpu]** — Browsing no longer calls `stat` on regular files whose extension is not a
  known media type.

## 1.2.0

### Added

- **[feature · config · security]** — `max_connections_per_ip`
  (`--max-connections-per-ip`, default 8): limit of simultaneous file transfers
  for one client address, so that a single client cannot take every transfer
  slot.
- **[feature · config · transfer]** — `transfer_timeout` (`--transfer-timeout`, default
  0 = none): closes a file transfer that makes no progress for that many
  seconds.
- **[feature · packaging]** — Device icon chosen at build time (`make ICON=<name>`),
  with `gen_icon.sh` to import your own image, see [Icons](docs/Icons.md).
- **[tests]** — Unit tests, functional tests, a ThreadSanitizer variant and a CI
  workflow.
- **[docs]** — Installation, configuration and troubleshooting pages.

### Changed

- **[config · network]** — `max_connections` now defaults to 16 instead of 10.
- **[security · cli]** — `--user`: when started as root, the primary group and the
  supplementary groups of the target user replace those of root (until now only
  the user ID changed). A uid without a passwd entry gets gid = uid and no other
  group.
- **[security · logging]** — The log file is created with mode 0640 instead of 0666.
- **[security · events · dlna]** — A `SUBSCRIBE` whose `Callback` does not point to the
  address the request comes from is refused with `412`. A client whose source
  address differs from its callback address (Docker with NAT, VPN, several
  addresses) can no longer subscribe; usual control points subscribe with their
  own address.
- **[events · dlna]** — A subscription lasts 300 seconds unless the client asks for 1 to
  1800 seconds; "infinite" or a longer duration gives 300. At most 32
  subscribers are kept.
- **[events · dlna]** — A `SUBSCRIBE` whose `Callback` has a port that is not a number
  from 1 to 65535 is refused with `412`. The port used to be truncated to 16 bits
  (`:99999` reached port 34463) while the `NOTIFY` showed the text received.
- **[http]** — The `NT`, `Timeout` and `Range` headers are matched on their whole name:
  `NTS`, `TimeoutX` or `RangeX` no longer count as one of them.
- **[http]** — In a `Range` header, the end is read only after a dash: `bytes=10x20` is
  no longer read as `10-20`.
- **[security · events]** — Subscription identifiers are random (version 4 UUIDs)
  instead of the server's UUID with a predictable suffix.
- **[security · dlna]** — Hidden files and folders (names starting with `.` or `$`) are
  no longer served nor browsable by their path, not only left out of listings.
- **[security · http]** — A request must arrive in full within 20 seconds, and has at
  most 20 header lines and 2048 bytes of body (also when chunked); a header with
  a lone line feed or another control character is refused with `400`.
- **[packaging]** — The `configure.sh` step is gone: run `make` directly.
- **[packaging]** — Build output goes to `build/`.
- **[packaging · config]** — The sample configuration puts the PID file in `/tmp`.
- **[packaging]** — The version number is defined in the `Makefile` (`VERSION`).
- **[network · http]** — HTTP connections set `TCP_NODELAY` so response headers are sent
  immediately, and the listen backlog is raised from 6 to 16 to avoid dropped
  connections during a burst of seeks.
- **[concurrency · network · http]** — Every HTTP connection is served by a thread of
  its own: a slow client, a client that connects without sending its request, or
  a Browse of a large directory on a slow disk no longer stalls the other
  clients, discovery or events. `max_connections` now caps file transfers only;
  browsing and descriptions keep working when that cap is reached (4 extra
  threads at most). Directory scans still run one at a time, so memory use stays
  that of a single listing.
- **[cpu · http]** — HTTP requests are read in blocks instead of one byte per system
  call (a Browse request went from about 390 `read` calls to 1).
- **[network · ssdp]** — The second SSDP announcement burst no longer blocks the server
  for 200 ms per interface.
- **[memory · concurrency]** — Thread stacks are 256 KiB instead of 8 MiB, and glibc
  uses a single malloc arena, to keep the memory footprint low.

### Fixed

- **[security · events]** — `SUBSCRIBE` made the server connect to the host of the
  `Callback` header, including `0.0.0.0` (the machine itself) for a name or an
  unusual notation such as hexadecimal, and a newline in the callback path was
  copied into the `NOTIFY` request.
- **[security · concurrency · http]** — Connections sending a request very slowly (or a
  body made of endless chunks) could keep every connection thread busy.
- **[memory · dlna]** — A Browse body repeating `ObjectID` leaked memory.
- **[memory · security · http]** — Out-of-bounds read on a request line shorter than 9
  bytes.
- **[security · ssdp]** — A reply to `M-SEARCH` longer than its buffer could send stack
  bytes.
- **[http · dlna]** — Icons were sent with their last byte missing.
- **[events · dlna]** — Event subscriptions (GENA) were unusable: the response to
  `SUBSCRIBE` lacked the `SID` and `Timeout` headers, so a client could not renew
  or unsubscribe. Subscribing to an unknown event URL returned `200` instead of
  an error.
- **[memory · events]** — Out-of-bounds reads on event subscriber identifiers and on a
  `Callback` header without a path.
- **[ssdp]** — Discovery (`M-SEARCH`) requests over about 199 bytes, common with a long
  `USER-AGENT`, were dropped instead of answered.
- **[dlna]** — The port was truncated to 4 digits in Browse results, making every file
  unreachable with a port of 10000 or higher.
- **[dlna · transfer]** — The `transferMode.dlna.org: Interactive` check was inverted,
  rejecting images and accepting videos.
- **[signals]** — `SIGTERM` and `SIGINT` could be ignored for up to `notify_interval`,
  and the `SIGHUP` handler ran code that is unsafe in a signal handler.
- **[memory · concurrency · transfer]** — Use-after-free at shutdown while a file
  transfer was still running.
- **[memory]** — Out-of-bounds read for short file names without an extension.
- **[memory · cli]** — Out-of-bounds read when validating a short `--uuid`.
- **[cpu · transfer]** — Videos over 2 GiB (or seeks leaving more than 2 GiB to send)
  never used `sendfile` and fell back to 64 KiB read/write.
- **[cpu · transfer]** — A single `sendfile` error disabled zero-copy for the whole
  process until restart.
- **[network · transfer]** — A client closing the connection (typically on a seek)
  triggered a fallback to read/write on a dead socket.
- **[cpu · transfer]** — A file truncated while being served made the transfer thread
  spin at 100 % CPU forever.
- **[dlna · http]** — A valid but empty Browse result got no HTTP response.
- **[http · transfer]** — A request with an invalid or out-of-bounds `Range` closed the
  file twice, which could close a descriptor just reused by another connection.
- **[cli]** — `--version` named the program `minidlna`.
- **[docs · cli]** — Wrong program name, log levels and `--verbose` description in the
  manual page.
- **[cpu · network · events]** — When no file descriptor was left, an event notification
  stayed in the connecting state: the server looped at 100 % CPU, the
  notification was never dropped and a descriptor could leak.
- **[ssdp]** — A truncated or failed SSDP `NOTIFY` was sent anyway instead of being
  skipped.
- **[transfer]** — The size of a served file is read from the open file instead of from
  two unchecked `lseek` calls.

## 1.1

### Changed

- **[dlna]** — The device description names this fork as manufacturer.
- **[docs]** — The README describes the changes made in the fork.

## 1.0

First version of this fork.

### Added

- **[packaging]** — Development and release build modes.
- **[packaging]** — `install.sh` and `uninstall.sh` scripts, systemd unit and manual
  page installation.
- **[docs · config]** — Commented configuration file, with media paths suited to a
  Raspberry Pi.

### Fixed

- **[transfer · http]** — Files larger than 2 GB are sent correctly, with a fallback
  when `sendfile()` fails or makes no progress.
- **[security · http]** — The `Host` header check (against DNS rebinding) could accept a
  prefix instead of the exact value.
- **[security · transfer]** — The path of a served file is built with bounds checking,
  and is no longer URL-decoded twice.
- **[network]** — More robust parsing of the network interface list.

### Included from upstream

Changes by Michael J. Walsh:

- **[network]** — Retry with increasing delays while no network interface is available,
  instead of failing at startup.
- **[cpu]** — Removal of a problematic `setpriority()` call.
