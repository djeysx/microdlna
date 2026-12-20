# Functional tests — MicroDLNA

Complements the [unit tests](TESTS.md): those never launch the real
binary (`microdlna.o` is never linked, `main()` does not exist in the test
binaries). The functional tests launch the real `microdlnad` as a separate
process and talk to it over real sockets (HTTP/SOAP over TCP, SSDP over
UDP), to check end-to-end behaviour — including under
AddressSanitizer/UBSan and ThreadSanitizer with real traffic.

## Running the tests

```sh
make check-functional                            # server under ASan/UBSan
make check-functional-tsan                       # server under ThreadSanitizer
```

`check-functional` first builds a copy of `microdlnad` compiled with
`-fsanitize=address,undefined` (in
`build/tests/functional/sanitized/`, never `build/microdlnad`), then runs
each `build/tests/functional/bin/ftest_*` binary against it.
`check-functional-tsan` does the same with `-fsanitize=thread` (in
`build/tests/functional/tsan/` — ASan and TSan cannot be combined) and
`TSAN_OPTIONS="halt_on_error=1 exitcode=66"`: on the first data race, the
server stops with an error and the current test fails. Both are slower than
`make check` (real processes, real sockets): they are deliberately separate,
not prerequisites of `check`/`test`. On x64, the CI runs the three suites in
three separate jobs. On arm64 (Debian Trixie container), a single job chains
the builds, `check` and `check-functional`, without ThreadSanitizer.

To debug a single binary, or to filter by test name:

```sh
MICRODLNAD_BIN=build/tests/functional/sanitized/microdlnad \
  build/tests/functional/bin/ftest_events renew
```

## Organisation

```
tests/functional/
├── support/
│   ├── process.h/.c      # spawn/wait-until-ready/stop of microdlnad
│   ├── httpclient.h/.c   # minimal HTTP/1.1 client; http_read_message()
│   │                       also reads an incoming *request*
│   ├── eventsink.h/.c    # GENA callback server (receives the NOTIFYs)
│   ├── netutil.h/.c      # allocation of a free TCP port
│   ├── fixtures.h/.c     # temporary media directory per test
│   └── ssdpclient.h/.c   # M-SEARCH client routed via lo, collects all
│                           the responses
├── ftest_rootdesc.c      # UPnP descriptions
├── ftest_browse.c        # Browse: sorting, filtering, subfolders,
│                           pagination, names to escape, <res> URLs
├── ftest_fileserve.c     # MediaItems + Range
├── ftest_http.c          # HEAD, icons, Host, 501, POST, SOAP actions,
│                           DLNA headers, subtitles, MediaItems errors
├── ftest_events.c        # GENA SUBSCRIBE/renew/UNSUBSCRIBE/NOTIFY
├── ftest_config.c        # -f file and visible/invalid CLI options
├── ftest_boundaries.c    # out-of-range parameters
├── ftest_concurrency.c   # max_connections, concurrent requests,
│                           silent client, Browse during saturation
├── ftest_lifecycle.c     # SIGTERM, SIGINT, SIGHUP, shutdown during transfer
└── ftest_ssdp.c          # multicast M-SEARCH via lo
```

Unlike the unit tests, these binaries link **no** microdlna `.o`: they only
talk to the real process, launched by `mdlna_start()`.
`tests/support/test_main.c` is reused as is (same object, see Makefile);
`tests/support/stubs.c`/`helpers.c` are not (they stub `main()`/the globals,
which are never linked here — their reason for existing does not apply).

## Conventions

- **`mdlna_start()` always launches with `-i lo`** (before the test's own
  arguments, which may override it): the server only serves and accepts on
  the loopback interface, whatever the machine's real interfaces are.
- **Every test that does not deliberately kill the server ends with
  `ASSERT_TRUE(mdlna_stop(&proc))`**: exit with status 0 after SIGTERM,
  within the grace period. An ASan/LSan/UBSan/TSan report emitted by the
  server (including at shutdown) therefore fails the test concerned.
- `ASSERT_*` does not unwind the stack: a test must call `mdlna_stop()` on
  all its exit paths (an `atexit()` safety net in `process.c` kills the
  remaining processes if a test forgets or crashes).

## Multicast SSDP without a real network card

`getifaddr.c` excludes `IFF_LOOPBACK` only if **no** interface is
explicitly requested: with `-i lo`, the SSDP receive socket joins the
multicast group `239.255.255.250` directly on `lo`, which has no hardware
filtering. The test client (`ssdpclient.c`) forces its multicast output onto
`lo` via `IP_MULTICAST_IF`, exactly as microdlnad does for its own
interface. M-SEARCH responses go out as unicast (`send_ssdp_response()`,
`minissdp.c`), so the server's `notify` socket `IP_MULTICAST_LOOP=0` (which
only concerns its own periodic `NOTIFY` messages) does not interfere. This
works without root and without a real network card — including in CI. The
format of the NOTIFY messages themselves is checked at the unit level
(`tests/test_minissdp.c`).

## Behaviours characterised, not modified

These tests pin down the current behaviour so that a refactoring does not
change it by accident; these are not bugs but choices to be revisited:

- **`BrowseFlag=BrowseMetadata` is ignored**: the flag is never parsed
  (`xmlregex.c` only knows ObjectID/ContainerID/StartingIndex/
  RequestedCount), so a metadata request returns the list of children.
  Missing feature.
- **A symbolic link placed in `media_dir` exposes its target**, even
  outside `media_dir`: `serve_file()` follows links (`stat()`/`open()`).
  Convenient for aggregating media, but to be decided explicitly.
- **Configuration file**: the value runs up to the `#` or the end of the
  line without being right-trimmed (`friendly_name=Salon TV # x` gives
  `"Salon TV "`), and spaces around the `=` make the option unknown
  (stop at startup) — consistent with the documented `option=value` format.

## Production defects found and fixed while writing these tests

Each is proven by a test that failed on the previous code (verified by
temporarily putting the old production code back in place).

- **Loopback detection broken on little-endian machines**
  (`microdlna.c`): `clientname.sin_addr.s_addr != INADDR_LOOPBACK`
  compared an address in network byte order with a constant in host byte
  order. As soon as a real interface was configured, every HTTP connection
  from `127.0.0.1` was rejected (`Rejected HTTP connection from
  127.0.0.1:...`). Fixed with `htonl(INADDR_LOOPBACK)`.

- **Truncated port in the Browse listing URLs** (`upnpsoap.c`):
  `snprintf(listening_port_str, 6, ":%d", ...)` cut off the last digit of
  any port ≥ 10000 (`:15124` → `:1512`). With such a port, no announced
  `<res>` URL was readable by a client. Tested by
  `browse_into_a_subfolder_by_object_id` and
  `odd_file_names_are_escaped_and_their_urls_download`.

- **`transferMode.dlna.org: Interactive` inverted** (`serve_file()`,
  `upnphttp.c`): Interactive mode (the one for images) was refused (406)
  for images and accepted for videos, the opposite of the intent shown by
  the log message and by the original minidlna code. Tested by
  `dlna_request_headers_are_validated`.

- **GENA unusable**: the response to SUBSCRIBE never contained the
  `SID`, and an unknown event URL answered 200 — details in
  [TESTS.md](TESTS.md). Tested end to end by `ftest_events.c`.

- **SIGTERM/SIGINT could be ignored until `notify_interval`
  (895 s by default)** (`microdlna.c`): the handler only set
  `quitting`, and the loop relied on the signal interrupting `select()`.
  A signal received just before entering `select()` left the process
  blocked until the next timeout. ThreadSanitizer makes this window
  systematic, which revealed it. The SIGHUP handler, for its part,
  called `reload_ifaces()` (logs, `malloc`, sockets) from the signal
  context — not async-signal-safe, flagged by TSan. Fixed with a
  "self-pipe": the handlers set a `sig_atomic_t` flag and write one byte
  to a pipe watched by `select()`; shutdown and reload happen in the main
  loop. Tested by `ftest_lifecycle.c` under `check-functional-tsan`.

- **Possible use-after-free at shutdown** (`microdlna.c`): `main()`
  freed `media_dir` and the interface table while detached `serve_file()`
  threads could still read them (data race reported by TSan). Shutdown now
  waits at most 1 s for the transfers to finish (`wait_for_threads()`,
  `threads.c`) and frees these globals only if no thread is running any
  more.
