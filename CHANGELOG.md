# Changelog

Changes made in this fork of
[microdlna](https://github.com/mjfwalsh/microdlna).

## 1.2.0-SNAPSHOT

### Added

- Device icon chosen at build time (`make ICON=<name>`), with `gen_icon.sh` to
  import your own image, see [Icons](docs/Icons.md).
- Unit tests, functional tests, a ThreadSanitizer variant and a CI workflow.
- Installation, configuration and troubleshooting pages.

### Changed

- The `configure.sh` step is gone: run `make` directly.
- Build output goes to `build/`.
- The sample configuration puts the PID file in `/tmp`.
- The version number is defined in the `Makefile` (`VERSION`).
- HTTP connections set `TCP_NODELAY` so response headers are sent immediately,
  and the listen backlog is raised from 6 to 16 to avoid dropped connections
  during a burst of seeks.

### Fixed

- Icons were sent with their last byte missing.
- Event subscriptions (GENA) were unusable: the response to `SUBSCRIBE` lacked the
  `SID` and `Timeout` headers, so a client could not renew or unsubscribe.
  Subscribing to an unknown event URL returned `200` instead of an error.
- Out-of-bounds reads on event subscriber identifiers and on a `Callback` header
  without a path.
- Discovery (`M-SEARCH`) requests over about 199 bytes, common with a long
  `USER-AGENT`, were dropped instead of answered.
- The port was truncated to 4 digits in Browse results, making every file
  unreachable with a port of 10000 or higher.
- The `transferMode.dlna.org: Interactive` check was inverted, rejecting images
  and accepting videos.
- `SIGTERM` and `SIGINT` could be ignored for up to `notify_interval`, and the
  `SIGHUP` handler ran code that is unsafe in a signal handler.
- Use-after-free at shutdown while a file transfer was still running.
- Out-of-bounds read for short file names without an extension.
- Out-of-bounds read when validating a short `--uuid`.
- Videos over 2 GiB (or seeks leaving more than 2 GiB to send) never used
  `sendfile` and fell back to 64 KiB read/write.
- A single `sendfile` error disabled zero-copy for the whole process until
  restart.
- A client closing the connection (typically on a seek) triggered a fallback to
  read/write on a dead socket.
- A file truncated while being served made the transfer thread spin at 100 % CPU
  forever.
- A valid but empty Browse result got no HTTP response.
- `--version` named the program `minidlna`.
- Wrong program name, log levels and `--verbose` description in the manual page.

## 1.1

### Changed

- The device description names this fork as manufacturer.
- The README describes the changes made in the fork.

## 1.0

First version of this fork.

### Added

- Development and release build modes.
- `install.sh` and `uninstall.sh` scripts, systemd unit and manual page
  installation.
- Commented configuration file, with media paths suited to a Raspberry Pi.

### Fixed

- Files larger than 2 GB are sent correctly, with a fallback when `sendfile()`
  fails or makes no progress.
- The `Host` header check (against DNS rebinding) could accept a prefix instead of
  the exact value.
- The path of a served file is built with bounds checking, and is no longer
  URL-decoded twice.
- More robust parsing of the network interface list.

### Included from upstream

Changes by Michael J. Walsh:

- Retry with increasing delays while no network interface is available, instead of
  failing at startup.
- Removal of a problematic `setpriority()` call.
