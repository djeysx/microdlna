# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

MicroDLNA is a stateless DLNA/UPnP-AV media server in C11 (fork of minidlna), built as a single `microdlnad` binary. It targets small devices (Raspberry Pi): no database, no scan, no external dependency (libc + pthreads only), low memory footprint. A project goal is to keep the footprint small, so avoid adding dependencies or large buffers.

## Build and test

All sources are in the repository root; build output goes to `build/`.

```sh
make                      # dev build (-O2 -g)
make BUILD=release        # -O3, LTO, gc-sections
make ICON=<name>          # device icon set from icons/<name>/ (default: clap)
make VERSION=<x>          # the version is defined only in the Makefile
make check                # unit tests (alias: make test), always under ASan/UBSan/LSan
make check-functional     # spawns the real daemon, ASan/UBSan build
make check-functional-tsan  # same suite against a ThreadSanitizer build
```

Run one unit test binary, or only the tests whose name contains a substring:

```sh
make build/tests/bin/test_upnphttp
build/tests/bin/test_upnphttp            # all tests of the module
build/tests/bin/test_upnphttp range      # only test names containing "range"
```

Functional tests are `tests/functional/ftest_*.c`; they use the daemon pointed to by `MICRODLNAD_BIN` (set by the make targets). There is no lint target. CI (`.github/workflows/`) runs build, `make check`, `make check-functional` and the TSan suite on x64, plus arm64 and arm32v6 builds.

## Architecture

- **Execution model**: the main thread runs a `select` loop for SSDP, the HTTP listening socket and outgoing GENA event sockets, and never reads from or writes to an HTTP client. Every accepted HTTP connection is handled by its own thread (256 KiB stacks, single glibc malloc arena). `max_connections` caps file transfers only, so Browse and descriptions keep working at the cap; directory scans run one at a time.
- **Modules** (one `.c`/`.h` pair each): `minissdp` (SSDP discovery), `getifaddr` (interfaces, UUID, SIGHUP reload), `upnphttp` (HTTP parsing and routing, also serves icons and media), `upnpsoap` + `xmlregex` (SOAP ContentDirectory/ConnectionManager, regex-based XML extraction rather than an XML library), `upnpevents` (GENA subscriptions), `upnpdescgen` (device/service XML), `dirlist` + `mediadir` (content is derived from the file system on every request), `sendfile`/`stream` (file transfer), `threads`, `httpbuf`, `mime`, `utils`, `log`. `microdlna.c` holds `main()`, options and signal handling; `globalvars.h` the process-wide settings.
- `version.c` has no object file: it is compiled at link time with `build/version_info.h` (from `gen_version.sh`) so version info is refreshed at every relink. The icon set and `VERSION` are tracked through `build/.icon` and `build/.version` so changing them rebuilds the dependent objects.
- Deeper documentation: `docs/architecture/` (architecture, functional spec, network exchanges), `docs/tests/` (unit and functional tests), `docs/CONFIGURATION.md`, `docs/INSTALLATION.md`.

## Test infrastructure

- Unit tests `tests/test_<module>.c` `#include "../<module>.c"` to reach static functions; the Makefile therefore leaves `<module>.o` out of that test's link. `microdlna.o` (with `main()` and the production globals) is never linked into a test; its globals are stubbed in `tests/support/stubs.c`. Shared helpers are in `tests/support/` (`test.h`, `helpers.*`).
- Functional tests link none of the project's objects: they start `microdlnad` as a child process (`tests/functional/support/process.c`) and talk to it over real sockets on loopback.
- A new `tests/test_*.c` or `tests/functional/ftest_*.c` is picked up by the wildcards; no Makefile edit is needed.

## CHANGELOG.md

- Chaque entrée commence par ses tags en gras et entre crochets, séparés par
  ` · `, puis un tiret long : `**[memory · network]** — Texte de l'entrée.`
- Les tags autorisés sont ceux de la légende en tête de CHANGELOG.md.
- Une entrée peut avoir plusieurs tags, du plus important au moins important.
- Pour un nouveau tag, l'ajouter d'abord à la légende.
