# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Stateless DLNA/UPnP-AV server in C11, single binary `microdlnad`, for small devices. No database, no dependency beyond libc and pthreads; keep the memory footprint small.

## Build and test

Sources are in the repository root, output in `build/`.

```sh
make                       # dev build; BUILD=release for -O3/LTO; ICON=<name>; VERSION is set in the Makefile
make check                 # unit tests (ASan/UBSan/LSan)
make check-functional      # real daemon over sockets (ASan/UBSan); check-functional-tsan for TSan
make build/tests/bin/test_upnphttp && build/tests/bin/test_upnphttp range   # one module, tests whose name contains "range"
```

No lint target. CI runs build, `make check` and both functional suites.

## Architecture

- The main thread runs a `select` loop (SSDP, HTTP listener, GENA sockets) and never touches an HTTP client. Each HTTP connection gets its own thread; `max_connections` caps file transfers only.
- `microdlna.c`: `main()`, options, signals; `globalvars.h`: settings.
- `minissdp`: SSDP discovery. `getifaddr`: interfaces, UUID, SIGHUP reload.
- `upnphttp`: HTTP parsing, routing, icons, media. `upnpsoap` + `xmlregex`: SOAP (regex extraction, no XML library). `upnpevents`: GENA subscriptions. `upnpdescgen`: device/service XML.
- `dirlist` + `mediadir`: content derived from the file system on every request. `sendfile` + `stream`: file transfer. `threads`, `httpbuf`, `mime`, `utils`, `log`: support.
- `version.c` is compiled at link time with `build/version_info.h` (`gen_version.sh`).
- `docs/architecture/ARCHITECTURE.md` (18 KB): read only for a change spanning several modules.

## Tests

- `tests/test_<module>.c` includes `../<module>.c` to reach static functions, so that module's `.o` is left out of its link. `microdlna.o` is never linked; its globals are stubbed in `tests/support/stubs.c`.
- `tests/functional/ftest_*.c` link no project object: they spawn `microdlnad` (`MICRODLNAD_BIN`) and use real sockets.
- New test files are found by wildcard; no Makefile edit.

## CHANGELOG.md

- Chaque entrée commence par ses tags en gras entre crochets, séparés par ` · `, puis ` — ` : `**[memory · network]** — Texte.`
- Tags autorisés : ceux de la légende en tête du fichier ; plusieurs possibles, le principal d'abord.
- Nouveau tag : l'ajouter d'abord à la légende.
