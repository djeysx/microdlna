# Functional Specification — MicroDLNA

**Version:** 1.0  
**Project:** MicroDLNA (fork of minidlna)  
**Date:** 2025

---

## 1. Purpose of this document

This document describes the features of the **MicroDLNA** server: objectives, users, use cases and functional limits.

---

## 2. Context and objectives

### 2.1 Context

MicroDLNA is a lightweight, **stateless** **DLNA/UPnP-AV** server, derived from minidlna and from the microdlna project (SourceForge). It targets use on resource-constrained devices (NAS, set-top boxes, Raspberry Pi, etc.).

### 2.2 Objectives

- **Serve media** (audio, video, images) from a local directory to DLNA **renderers** (TVs, network players, mobile apps).
- **Small memory footprint**: no database, no indexing at startup.
- **Independence**: no external dependencies (optional libraries).
- **Startup robustness**: the media directory may not exist at launch; the server starts anyway.

### 2.3 Non-objectives (out of scope)

- No **database** and no **search** (Search).
- No server-side **sorting** (GetSortCapabilities returns an empty list).
- No **thumbnails** and no **format conversion**.
- No **multiple directories**: a single `media_dir` per instance.

---

## 3. Users and actors

| Actor | Description |
|-------|-------------|
| **Administrator** | Installs and configures the server (configuration file, command-line options). |
| **DLNA client / Renderer** | TV, network player or mobile app that discovers the server via SSDP and browses / plays the media. |

---

## 4. Main features

### 4.1 UPnP discovery (SSDP)

- **Periodic announcements**: the server sends SSDP NOTIFY messages on the multicast address `239.255.255.250:1900` at a configurable interval (`notify_interval`, default 895 s).
- **M-SEARCH responses**: clients' SSDP requests are handled (device and service search).
- **Bye-bye**: at shutdown, SSDP "bye" messages are sent to remove the server from the list of visible devices.

### 4.2 Device and service description (UPnP)

The server exposes the XML documents required for a DLNA Media Server:

- **Root Device**: `/rootDesc.xml`
- **Content Directory**: `/ContentDir.xml`, control `/ctl/ContentDir`, events `/evt/ContentDir`
- **Connection Manager**: `/ConnectionMgr.xml`, control `/ctl/ConnectionMgr`, events `/evt/ConnectionMgr`
- **X_MS_MediaReceiverRegistrar** (optional): `/X_MS_MediaReceiverRegistrar.xml` and associated URLs

The descriptions are generated dynamically (URLs, UUID, friendly name, interfaces).

### 4.3 Content Directory

- **Browse**: browsing of the media directory by ObjectID.  
  - ObjectID = path relative to `media_dir` (empty string = root).  
  - DIDL-Lite response with folders (`container`) and recognised files (`item`), with pagination (StartingIndex, RequestedCount).
- **GetSearchCapabilities**: returns an empty string (search not supported).
- **GetSortCapabilities**: returns an empty string (sorting not supported).
- **GetProtocolInfo**: returns the list of supported MIME profiles (derived from the types in `mime.c`).
- **Search**: not supported (appropriate error response).

### 4.4 Media streaming

- **Playback URL**: items are available at `/MediaItems/<relative_path>`.
- **HTTP**: GET with support for **Range** for resuming and time-seeking.
- **DLNA headers**: `Content-Type`, `Transfer Mode`, `TimeSeekRange.dlna.org` where applicable.
- **Subtitles**: automatic lookup of a `.srt` file with the same name as a media file, and sending of its URL in a header (e.g. `CaptionInfo.sec`).
- **File sending**: use of `sendfile()` (Linux, etc.) when available, for good performance.

### 4.5 Device icons

- **URL**: `/icons/<name>` (e.g. `sm.png`, `lrg.png`, `sm.jpg`, `lrg.jpg`).
- Embedded icons (data in `icons.h`).

### 4.6 UPnP events (GENA)

- **SUBSCRIBE**: registration of subscribers with Callback and Timeout.
- **UNSUBSCRIBE**: unsubscription via SID.
- Timeout handling and sending of notifications to subscribers (integrated in the main loop with `select`).

---

## 5. Configuration and execution

### 5.1 Mandatory options

- **`-D` / `--media-dir`**: directory to publish (mandatory).

### 5.2 Configuration options

| Option | Description | Default |
|--------|-------------|---------|
| `-f` / `--config-file` | Configuration file (`key=value` format) | — |
| `-p` / `--port` | HTTP port (1–65535) | 2800 |
| `-i` / `--network-interface` | Interfaces (comma-separated list) | All |
| `-c` / `--max-connections` | Max number of simultaneous file transfers | 16 |
| `--max-connections-per-ip` | Max number of simultaneous transfers for a single client | 8 |
| `--transfer-timeout` | Seconds without progress before a transfer is cut off (0 = never) | 0 |
| `-t` / `--notify-interval` | SSDP announcement interval (seconds) | 895 |
| `-U` / `--uuid` | Device UUID | Generated if not provided |
| `-F` / `--friendly-name` | Name shown on clients | Hostname (without domain) |
| `-u` / `--user` | User (uid or name) to run as | Current user |
| `-L` / `--log-file` | Log file | — |
| `-l` / `--log-level` | Level: off, error, info, debug | — |
| `-P` / `--pid-file` | PID file | — |
| `-d` / `--debug` | Debug mode (no daemonisation, debug log) | — |
| `-v` / `--verbose` | Verbose messages | — |
| `-S` / `--mode-systemd` | systemd-compatible mode (foreground, no timestamps) | — |
| `-g` / `--foreground` | Stay in the foreground | — |

### 5.3 Configuration file

Format: one option per line, `name=value`. Dashes on the command line are written as underscores (e.g. `media_dir`, `log_file`). Example:

```ini
media_dir=/var/media
user=nobody
pid_file=/var/run/microdlna.pid
log_file=/var/log/microdlna.log
```

### 5.4 Startup behaviour

- `media_dir` is resolved to an absolute path (`realpath`) on first access; the directory may be absent at startup.
- Opening of the SSDP socket (UDP receive 1900) and the HTTP socket (TCP, configured port).
- Loading of the network interfaces (optional: restriction to a list).
- On first access to the media directory, `chdir(media_dir)`; if the directory does not exist, Browse or playback requests fail (503 / 404 depending on the case).

### 5.5 Signals

- **SIGTERM / SIGINT**: clean shutdown (SSDP goodbye, sockets closed, PID file removed).
- **SIGHUP**: reload of the network interfaces (SSDP notify sockets).
- **SIGPIPE**: ignored.

---

## 6. Recognised media types

Types are defined in `mime.c` by extension. Main examples:

- **Video**: avi, mkva, mkv, mp4, m4v, mov, webm, wmv, etc.
- **Audio**: aac, flac, mp3, oga, ogg, wav, wma, etc.
- **Image**: bmp, gif, jpeg, jpg, png, webp, etc.

Files whose extension is not recognised are **ignored** in the listing (Browse) and are not served as media items.

---

## 7. Security and constraints

- **Path confinement**: every path (ObjectID, file URL) is validated to stay under `media_dir` (no escape via `..` or unresolved symbolic links).
- **Interface filtering**: HTTP connections can be limited to the configured interfaces; connections from an unauthorised IP are rejected (except localhost).
- **Privileges**: the server can switch to a given user (`-u`) after opening the sockets (reduced rights for the rest of its execution).

---

## 8. Technical limits and dependencies

- **A single media directory** per instance.
- **No cache**: each Browse reads the file system on demand.
- **No transcoding**: clients must accept the native formats.
- **Threads**: one HTTP connection per request, handled in a dedicated thread; `max_connections` caps simultaneous file transfers, with 4 additional threads remaining available for browsing and descriptions.
- **Build**: C11, pthreads, built with GNU `make` (no external dependencies beyond libc and the POSIX/Linux headers).

---

## 9. References

- Project README
- `microdlnad.8` man page (generated from `microdlna.pod`)
- Standards: UPnP Device Architecture, UPnP AV ContentDirectory, DLNA Guidelines
