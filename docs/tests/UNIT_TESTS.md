# Unit tests — MicroDLNA

## Running the tests

```sh
make                        # production build, unchanged
make check                  # builds and runs all the unit tests
```

`make check` (or its alias `make test`) is the only command you need to
know: incremental build, execution of each test binary, summary, non-zero
exit code if a test fails. AddressSanitizer, UndefinedBehaviorSanitizer
and LeakSanitizer are active by default on the tests — there is no
variable to pass to enable or disable them, and they never affect the
shipped `build/microdlnad` binary.

To debug a specific case without rerunning the whole suite:

```sh
build/tests/bin/test_upnphttp            # a single test file
build/tests/bin/test_upnphttp host       # filter: runs only the tests
                                          # whose name contains "host"
```

## Organisation

```
tests/
├── support/
│   ├── test.h          # ASSERT_* macros, TEST()
│   ├── test_main.c     # registry, runner, main(), filter by name
│   ├── stubs.c         # the 7 globals of microdlna.c + get_microdlna_version
│   ├── helpers.h/.c    # struct stream capture, in-memory fd, dechunk,
│   │                     temporary directory tree
└── test_<module>.c     # one file per production module tested
```

One binary is produced per `tests/test_*.c` file, in
`build/tests/bin/`. The list of tested modules is discovered by
`$(wildcard tests/test_*.c)`: **adding a test file does not require
modifying the `Makefile`**, only rerunning `make check`.

## Convention: accessing `static` functions

Many of the functions worth testing are `static` (`parse_http_header`,
`get_srt_path`, `xml_escape_double`, `validate_uuid`...). Rather than
exposing them in a `.h` or adding a `#ifdef TESTING` macro (which would
change the production code for the needs of the tests), each
`tests/test_<module>.c` file does:

```c
#include "../<module>.c"
```

The test file then becomes the same translation unit as the module, and
has access to everything. In exchange, the production `<module>.o` is
**excluded from the link** of that test binary (otherwise: duplicate
symbols) — this is done automatically by the link rule in the `Makefile`,
based on the name of the test file. **Zero lines modified in the production
code.**

Concrete example (`tests/test_mime.c`):

```c
#include "../mime.c"     /* access to get_mime_type_from_ext(), static */
#include "test.h"

TEST(get_mime_type_known_extension)
{
    const struct ext_info *m = get_mime_type("movie.mp4");
    ASSERT_NOT_NULL(m);
    ASSERT_INT_EQ(m->type, M_VIDEO);
}
```

## Why an in-house harness rather than cmocka/Unity

The project has **no dependency beyond libc, pthreads and POSIX**
(see `docs/ARCHITECTURE.md` §2 and §7). An external test framework
would break this principle for everyone (it would have to be installed to
build the project, even without running the tests). The harness here is
about 150 lines: `TEST(name) { ... }` registers itself through a GCC
constructor (`__attribute__((constructor))`), already a common practice
in the existing code (`stream.h`, `log.h`). No installation required.

## Constraints to know before adding a test

1. **`chdir_to_media_dir()` (`mediadir.c`) resolves `media_dir` only
   once per process** (`static int is_real`). All the tests in
   `test_dirlist.c` therefore share a single temporary root
   (`test_media_root()`, `tests/support/helpers.c`), with a dedicated
   subdirectory per test case. It is deleted when the process exits
   (`atexit`).

2. **`media_dir` is freed by `chdir_to_media_dir()` on its first
   resolution** (`free(media_dir)` in `mediadir.c`). It must therefore
   always point to a string allocated by `malloc`/`strdup`, never to a
   `static` buffer or a literal.

3. **`get_interface_ip_str(-1)` returns `"127.0.0.1"`**
   (`getifaddr.c`): setting `h.iface = -1` in a test `struct upnphttp`
   avoids having to build a fake network interface.

4. **`capture_text()` returns the raw bytes of the HTTP chunked format**
   (`<hex>\r\n<data>\r\n...0\r\n\r\n`), not the "logical" content — because
   that is exactly what `chunk_print`/`chunk_print_end` write, and because
   some tests (`test_stream.c`) check this format precisely. As soon as an
   output may exceed 1024 bytes (`BUFFER_SIZE`, `stream.h`) and its
   content needs to be inspected as a whole (substring search across
   several chunks, checking XML tag balance...), go through `dechunk()`
   (`tests/support/helpers.h`) before analysing it — see
   `tests/test_upnpdescgen.c`.

5. **Check out-of-bounds reads first with a standalone program.**
   A function that scans a fixed window of characters starting from the
   end of a string (or that advances a pointer over an expected length
   without checking for `'\0'`) can read beyond the start or the end of a
   string that is too short. Under AddressSanitizer, this crashes the
   *whole test binary*, not just one assertion — so before adding a test
   case on this kind of function with a short/empty input, validate its
   behaviour with a small standalone program compiled with
   `-fsanitize=address` rather than discovering it through `make check`.
   Several real cases of this kind were found and fixed while writing this
   suite (see the next section); this is the kind of defect to watch for
   when adding more.

6. **`static` global state of the modules.** `upnpevents.c` keeps its
   subscriber and notification lists in file-scope globals: each test in
   `test_upnpevents.c` ends with `reset_lists()`
   (`clear_upnpevent_subscribers()` + `upnpevents_clear_notify_list()`).
   `threads.c` initialises a mutex: `test_threads.c` calls
   `init_threads()` only once per process (`setup()`).
   `mediadir.c` resolves `media_dir` only once per process: its whole
   life cycle fits in a single sequential `TEST()`.

7. **`test_minissdp.c` uses real UDP sockets on 127.0.0.1.**
   `process_ssdp_request()` reads a datagram on the socket it is given:
   the test sends from a "client" socket to a "server" socket bound on
   `127.0.0.1:0` (with `IP_PKTINFO`), calls the function, then reads the
   unicast response. The NOTIFY alive/byebye format tests join the
   `239.255.255.250` group on `lo` (port 1900, `SO_REUSEADDR`) and ignore
   the other SSDP announcements on the machine; they print "skipped" if
   this bind is impossible.

## Production defects fixed while writing these tests

Real defects, each proven by a test that failed on the previous code
(the out-of-bounds reads were first confirmed with AddressSanitizer
on a standalone program):

- **`get_mime_type()` (`mime.c`) read up to 6 bytes before the start of
  the string** for any file name shorter than 6 characters without a dot
  (the loop always checked exactly the last 6 bytes, whether they existed
  or not). Reachable via a very short file without an extension in the
  media directory (e.g. a file named `a`). Fixed by bounding the window to
  `max(0, len - 6)`. Tested by
  `get_mime_type_short_filename_without_dot_returns_null` in
  `test_mime.c`.

- **`validate_uuid()` (`getifaddr.c`) systematically read 36 bytes**,
  whatever the actual length of the string passed, for any input shorter
  than a full UUID. Reachable via a user's `--uuid` option. Fixed by
  returning `0` as soon as a `'\0'` is met earlier than expected, instead
  of continuing to advance the pointer. Tested by
  `validate_uuid_rejects_too_short_input`/`_rejects_empty_string` in
  `test_getifaddr.c`.

- **`get_directory_listing()` (`dirlist.c`) could return `NULL` for a
  valid but empty result** (`RequestedCount` of 0, or `StartingIndex`
  beyond the total number of elements), because `realloc(ptr, 0)` returns
  `NULL` under glibc. Its only caller, `browse_content_directory()`
  (`upnpsoap.c`), treats any `NULL` return as an error already reported to
  the client and does `return;` without sending an HTTP response — a UPnP
  client requesting a page past the end therefore got no response. Fixed
  by always keeping at least one slot allocated, as the "empty directory"
  case just above in the same function already does. Tested by
  `starting_index_past_the_end_returns_nothing` and
  `requested_count_zero_returns_an_empty_but_valid_result` in
  `test_dirlist.c`.

- **GENA renewal/unsubscription: `memcmp(sid, sub->uuid, 41)`
  (`upnpevents.c`)** always read 41 bytes of the SID sent by the client,
  whatever its length — an out-of-bounds read on the heap for any shorter
  SID (`SID:` header of a SUBSCRIBE/UNSUBSCRIBE request). Fixed with a
  `strcmp()` (the stored SID is NUL-terminated). Tested by
  `short_sid_is_rejected_without_reading_past_its_end`.

- **The response to a SUBSCRIBE never contained the `SID` header**
  (nor `Timeout`): `send_http_response_helper()` (`upnphttp.c`) overwrote
  `h->respflags` with `FLAG_HTML`, erasing the `FLAG_SID | FLAG_TIMEOUT`
  set by the handler. A control point could therefore neither renew nor
  unsubscribe. Fixed (`|=`). Tested by
  `subscribe_response_carries_sid_and_timeout_headers` and
  `renew_response_enforces_dlna_five_minute_timeout`.

- **SUBSCRIBE on an unknown event URL answered 200** (without a SID,
  without subscribing anything). It now answers 412. Tested by
  `subscribe_to_unknown_event_url_is_rejected`.

- **GENA callback without a path (`http://127.0.0.1`)**:
  `upnp_event_notify_connect()` (`upnpevents.c`) copied the host without
  stopping at `'\0'`, reading beyond the string and leaving the NOTIFY
  path pointing out of bounds. Tested by
  `notify_callback_without_port_or_path`.

- **M-SEARCH messages longer than 199 bytes ignored** (`minissdp.c`): the
  datagram was read into a 200-byte buffer and silently truncated (the
  "exceeded buffer" check could never trigger), so an `ST:` placed after a
  long `USER-AGENT` — a common case with real clients — was lost and the
  search went unanswered. Buffer raised to 1500 bytes, and a datagram that
  fills it is now rejected as possibly truncated. Tested by
  `msearch_longer_than_200_bytes_is_still_answered` and
  `msearch_filling_the_whole_buffer_is_rejected_as_possibly_truncated`.

Other defects, visible only on the real binary, were found by the
functional tests: see [FUNCTIONAL_TESTS.md](FUNCTIONAL_TESTS.md).
