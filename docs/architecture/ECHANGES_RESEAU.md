# Network Exchanges Documentation — MicroDLNA

This document describes the protocols and formats of MicroDLNA's network exchanges, in enough detail to allow a compatible reimplementation (client or server).

**Code references:** SSDP `minissdp.c`, HTTP/streaming `upnphttp.c`, SOAP `upnpsoap.c` + `xmlregex.c`, GENA `upnpevents.c`, XML descriptions `upnpdescgen.c`, paths `microdlnapath.h`.

---

## 1. Protocol overview

| Protocol | Transport | Role |
|-----------|------------|------|
| **SSDP** | UDP, multicast 239.255.255.250:1900 | Discovery: receiving M-SEARCH, sending 200 responses and NOTIFY (alive/byebye) |
| **HTTP/1.1** | TCP | Descriptions (root + SCPD), SOAP control, GENA events, icons, media streaming |
| **SOAP** | Body of HTTP POST requests | ContentDirectory actions (Browse, GetSearchCapabilities, GetSortCapabilities) and ConnectionManager (GetProtocolInfo) |
| **GENA** | HTTP SUBSCRIBE/UNSUBSCRIBE + outgoing TCP NOTIFY | Event subscription and sending of NOTIFY |
| **DLNA** | HTTP headers on media GET | Range, transferMode, contentFeatures, realTimeInfo, subtitles |

**Default HTTP port:** 2800 (configurable, e.g. `-p` / `microdlna.conf`).  
**SSDP port:** 1900 (fixed).  
**SSDP multicast address:** 239.255.255.250.

---

## 2. SSDP (discovery)

### 2.1 Transport

- **Receive:** UDP socket bound on each interface (or on the multicast address depending on the OS), port 1900.
- **Send:** to 239.255.255.250:1900 for NOTIFY; unicast to the sender's address:port for M-SEARCH responses.

### 2.2 Service types (ST / NT / USN)

The server handles exactly the following types (in the order used in the code):

| Index | Type (ST/NT) | USN |
|-------|---------------------|-----|
| 0 | `uuid:<device-uuid>` | `uuid:<device-uuid>` (no suffix) |
| 1 | `upnp:rootdevice` | `uuid:<device-uuid>::upnp:rootdevice` |
| 2 | `urn:schemas-upnp-org:device:MediaServer:` | `uuid:...::urn:schemas-upnp-org:device:MediaServer:1` |
| 3 | `urn:schemas-upnp-org:service:ContentDirectory:` | `...::urn:schemas-upnp-org:service:ContentDirectory:1` |
| 4 | `urn:schemas-upnp-org:service:ConnectionManager:` | `...::urn:schemas-upnp-org:service:ConnectionManager:1` |
| 5 | `urn:microsoft.com:service:X_MS_MediaReceiverRegistrar:` | `...::urn:microsoft.com:service:X_MS_MediaReceiverRegistrar:1` |

For types 2–5, the `urn:...` prefix is followed by **`1`** in ST/NT and USN.  
`<device-uuid>` is the device UUID (e.g. `uuid:4d696e69-444c-164e-9d41-...`).

### 2.3 Incoming request: M-SEARCH

- **Request line (exact):** `M-SEARCH * HTTP/1.1\r\n`
- **Mandatory headers (otherwise the request is ignored):**
  - **MAN:** value `"ssdp:discover"` (quotes included in the comparison).
  - **MX:** integer (max wait in seconds). Missing or invalid → ignored.
  - **ST:** one of the targets above, or `ssdp:all`.

Behaviour:

- If **ST** matches a known type → one 200 response per matching type (for an exact `uuid:...`, a single response; for `ssdp:all`, one response per type in the list).
- Strict matching: no extra character after the type (e.g. no space before `\r\n`).

### 2.4 M-SEARCH response (outgoing)

Sent as unicast to the address/port of the M-SEARCH sender. Format:

```http
HTTP/1.1 200 OK\r\n
CACHE-CONTROL: max-age=<v>\r\n
DATE: <RFC 2822 GMT date>\r\n
ST: <search target>\r\n
USN: <usn>\r\n
EXT:\r\n
SERVER: MicroDLNA/1.0\r\n
LOCATION: http://<host>:<port>/rootDesc.xml\r\n
Content-Length: 0\r\n
\r\n
```

- **max-age:** `(notify_interval * 2) + 10` (integer, e.g. 895 → 1800).
- **DATE:** e.g. `%a, %d %b %Y %H:%M:%S GMT`.
- **LOCATION:** URL of the root description; `<host>` = interface IP, `<port>` = HTTP listening port (e.g. 2800).

### 2.5 NOTIFY ssdp:alive

Sent at startup (twice, 200 ms apart) then periodically according to `notify_interval` (default 895 s). Destination: 239.255.255.250:1900.

```http
NOTIFY * HTTP/1.1\r\n
HOST:<ssdp_mcast>:<1900>\r\n
CACHE-CONTROL:max-age=<(notify_interval*2)+10>\r\n
LOCATION:http://<host>:<port>/rootDesc.xml\r\n
SERVER: MicroDLNA/1.0\r\n
NT:<service type>\r\n
USN:<usn>\r\n
NTS:ssdp:alive\r\n
\r\n
```

One NOTIFY per service type (same list as above).

### 2.6 NOTIFY ssdp:byebye

Sent at shutdown (two complete series). Destination: 239.255.255.250:1900. No CACHE-CONTROL or LOCATION.

```http
NOTIFY * HTTP/1.1\r\n
HOST: 239.255.255.250:1900\r\n
NT: <service type>\r\n
USN: <usn>\r\n
NTS: ssdp:byebye\r\n
\r\n
```

---

## 3. HTTP — Base and paths

### 3.1 Base URL

- **Scheme:** `http://`
- **Host:** must be exactly the IP of the interface the client connected to (strict check against rebinding). If the port is not 80, the Host must be `IP:port` (e.g. `192.168.1.10:2800`).
- **Default port:** 2800.

Any request without a Host header that is valid for the interface gets **400 Bad Request**.

### 3.2 Paths (defined in microdlnapath.h)

| Method(s) | Path | Role |
|------------|--------|------|
| GET, HEAD | `/rootDesc.xml` | Root description (device + services + URLs) |
| GET, HEAD | `/ContentDir.xml` | ContentDirectory SCPD |
| GET, HEAD | `/ConnectionMgr.xml` | ConnectionManager SCPD |
| GET, HEAD | `/X_MS_MediaReceiverRegistrar.xml` | X_MS_MediaReceiverRegistrar SCPD |
| GET, HEAD | `/MediaItems/<relative_path>` | Media file (streaming) or directory (treated as a path) |
| GET, HEAD | `/icons/sm.png`, `lrg.png`, `sm.jpg`, `lrg.jpg` | Embedded icons (PNG/JPEG) |
| POST | (see SOAP) | SOAP control; the action is determined by the SOAPAction header, not by the path |
| SUBSCRIBE | `/evt/ContentDir`, `/evt/ConnectionMgr`, `/evt/X_MS_MediaReceiverRegistrar` | GENA: subscription |
| UNSUBSCRIBE | (same paths) | GENA: cancellation with SID |

Any other path → **404 Not Found**.

For `/MediaItems`, the prefix is removed internally; the rest is the path relative to the media directory, normalised and validated (no `..`, etc.) via `sanitise_path`.

---

## 4. XML descriptions (GET)

- **Content-Type:** `text/xml; charset=utf-8`
- **Connection:** close
- **Transfer-Encoding:** chunked (for generated XML/HTML responses)
- **Server:** MicroDLNA/1.0

The content of `/rootDesc.xml` notably includes:

- Device: friendlyName, deviceType (MediaServer), UDN (uuid), manufacturer, modelName, etc.
- **serviceList** with, for each service: serviceType, serviceId, **controlURL**, **eventSubURL**, **SCPDURL** (absolute paths as in microdlnapath.h).

The SCPDs describe the actions and state variables (ContentDirectory, ConnectionManager, X_MS_MediaReceiverRegistrar). The control and event URLs used by clients are those of this description.

---

## 5. SOAP (control)

### 5.1 Method and URL

- **Method:** POST
- **Body:** SOAP XML, **max size 2048 bytes** (beyond → 400 Bad Request). Chunked Transfer-Encoding accepted; the chunk size read is limited to 2048.
- **Dispatch:** only via the **SOAPAction** header. The request path is not used to choose the action.

SOAPAction format: `"urn:...service:...:1#<ActionName>"`. The server takes the part after `#` and truncates it at the first `'` or `"`.

### 5.2 Recognised actions

| Action (after #) | Service (implicit) | Behaviour |
|------------------|---------------------|--------------|
| Browse | ContentDirectory | Browses the directory; see 5.4 |
| GetSearchCapabilities | ContentDirectory | Returns SearchCaps |
| GetSortCapabilities | ContentDirectory | Returns SortCaps |
| GetProtocolInfo | ConnectionManager | Returns Source/Sink |
| Search | ContentDirectory | **708** Unsupported Action |
| (other) | — | **401** Invalid Action |

No specific action for X_MS_MediaReceiverRegistrar (SCPD exposed, control not implemented).

### 5.3 SOAP body parsing (request)

The server does not parse full SOAP: it looks for top-level XML elements and takes the **first** text value of the following tags:

- **ObjectID** or **ContainerID** → `remote_dirpath` (directory to list; `"0"` = root).
- **StartingIndex** → integer → `starting_index` (0 if missing or invalid).
- **RequestedCount** → integer → `requested_count` (number of entries to return; if &lt; 1, treated as unlimited in the business logic).

Tag names are recognised in ASCII (letters only for the name, not namespace prefixes). No XML escaping is required on the client side beyond the standard (the server decodes `&amp;`, `&lt;`, etc. for the values used).

### 5.4 Browse response (ContentDirectory)

- **SOAP 1.1 envelope** with `<s:Body>` containing:
  - **Result**: a single DIDL-Lite document **XML-escaped** (content placed in a single string, with `<` and `>` escaped as `&lt;` / `&gt;`, etc.).
  - **NumberReturned**: number of entries in this fragment.
  - **TotalMatches**: total number of entries in the container.
  - **UpdateID**: 0.

**DIDL-Lite (conceptual):**

- **Namespaces used:**  
  `xmlns:dc="http://purl.org/dc/elements/1.1/"`  
  `xmlns:upnp="urn:schemas-upnp-org:metadata-1-0/upnp/"`  
  `xmlns="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/"`

- **Container (folder):**  
  `<container id="..." parentID="..." restricted="1" searchable="0">`  
  `<dc:title>...</dc:title>`  
  `<upnp:class>object.container.storageFolder</upnp:class>`  
  `<upnp:storageUsed>-1</upnp:storageUsed>`  
  `</container>`

- **Item (file):**  
  `<item id="..." parentID="..." restricted="1">`  
  `<dc:title>...</dc:title>`  
  `<upnp:class>object.item.<audio|image|video>Item</upnp:class>`  
  `<res size="..." protocolInfo="http-get:*:<mime>:DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000">http://<host>:<port>/MediaItems/<URL_escaped_path></res>`  
  `</item>`

The `id` is the relative path (e.g. `/folder/file.mp3`, or empty for the root). The **protocolInfo** and the URL in `<res>` are generated from the MIME type and the server address.

### 5.5 GetSearchCapabilities / GetSortCapabilities responses

- **GetSearchCapabilitiesResponse:**  
  `<SearchCaps>@id, @parentID, @refID </SearchCaps>`
- **GetSortCapabilitiesResponse:**  
  `<SortCaps>dc:title,</SortCaps>`

### 5.6 GetProtocolInfo (ConnectionManager)

- **Source:** comma-separated list of profiles `http-get:*:<type>/<subtype>:*`, derived from the internal `supported_mime_types` list (audio, image, text, video, etc.).
- **Sink:** empty string `<Sink></Sink>`.

### 5.7 SOAP errors (Fault)

- **HTTP code:** equal to the UPnP error code (401, 402, 708, etc.).
- **Body:** SOAP 1.1 Fault:
  - `faultcode`: `s:Client`
  - `faultstring`: `UPnPError`
  - **detail**:  
    `<UPnPError xmlns="urn:schemas-upnp-org:control-1-0">`  
    `<errorCode><code></errorCode>`  
    `<errorDescription><description></errorDescription>`  
    `</UPnPError>`

Examples: 401 Invalid Action, 402 Invalid Args (e.g. RemoteDirpath), 708 Unsupported Action (Search).

---

## 6. GENA (events)

### 6.1 SUBSCRIBE

- **Method:** SUBSCRIBE
- **Path:** `/evt/ContentDir`, `/evt/ConnectionMgr` or `/evt/X_MS_MediaReceiverRegistrar`
- **Required headers:**
  - **Callback:** `<http://host:port/path>` (client URL to receive the NOTIFY).
  - **NT:** `upnp:event`
  - **Timeout:** optional, format `Second-<n>`; otherwise renewal is imposed at 300 s.

For a **new** subscription, do not send **SID**.  
Successful response: **200 OK** with:

- **Timeout:** `Second-<n>` (n used for expiry; if 0, 300).
- **SID:** subscription identifier (UUID generated from the device UUID + suffix).

The server immediately sends a first NOTIFY to the Callback URL.

### 6.2 RENEW (SUBSCRIBE with SID)

- Same SUBSCRIBE method, same path, with **SID** instead of Callback/NT.  
Timeout renewed; no new immediate NOTIFY required (current behaviour).

### 6.3 UNSUBSCRIBE

- **Method:** UNSUBSCRIBE
- **Header:** **SID:** `<subscription-uuid>`
- Response: **200 OK** or **412 Precondition Failed** (unknown SID).

### 6.4 NOTIFY (server → client)

The server opens a TCP connection to the Callback URL (host:port) and sends:

```http
NOTIFY <path> HTTP/1.1\r\n
Host: <host><:port>\r\n
Content-Type: text/xml; charset="utf-8"\r\n
Transfer-Encoding: chunked\r\n
NT: upnp:event\r\n
NTS: upnp:propchange\r\n
SID: <subscription-uuid>\r\n
SEQ: <sequence>\r\n
Connection: close\r\n
Cache-Control: no-cache\r\n
\r\n
<chunked body>
```

- **path:** path part of the Callback URL (or `/` if empty).
- **SEQ:** integer incremented on each send for this subscription.

**Body (ContentDirectory):**  
**e:propertyset** XML document (namespace `urn:schemas-upnp-org:event-1-0`), with service namespace `urn:schemas-upnp-org:service:ContentDirectory:1`:

- **e:property** → **TransferIDs** (empty)
- **e:property** → **SystemUpdateID** = 0

**Body (ConnectionManager):**  
Same principle, namespace `urn:schemas-upnp-org:service:ConnectionManager:1`:

- **e:property** → **SourceProtocolInfo** (same list as GetProtocolInfo, comma-separated string)
- **e:property** → **SinkProtocolInfo** (empty)
- **e:property** → **CurrentConnectionIDs** = 0

**X_MS_MediaReceiverRegistrar:** subscription accepted but no event body sent (no branch in the code).

---

## 7. Streaming (GET /MediaItems/...)

### 7.1 Methods and path

- **GET** or **HEAD**
- Path: `/MediaItems/<relative_path>` (the relative path is normalised and restricted to the media directory; no `..`).

### 7.2 Request headers (DLNA/HTTP)

| Header | Role |
|---------|------|
| **Range** | Optional. `bytes=start-end` or `bytes=start-`. If only start → end = end of file. Invalid or out of range → 400 or 416. |
| **transferMode.dlna.org** | `Streaming` \| `Interactive` \| `Background`. Rules: no Streaming for an image; no Interactive for a non-image without realTimeInfo; no Interactive for an image (the server forces Interactive for images). |
| **realTimeInfo.dlna.org** | Present → FLAG; if used with Interactive on a non-image → 400. |
| **TimeSeekRange.dlna.org** / **PlaySpeed.dlna.org** | Require **Range**; otherwise 406. |
| **getcontentFeatures.dlna.org** | Must be `1` if present; any other value → 400. |
| **getAvailableSeekRange.dlna.org** | Must be `1` if present; any other value → 400. |
| **getCaptionInfo.sec** | Subtitle info request → if video and a same-name .srt file exists, a **CaptionInfo.sec** header in the response. |

### 7.3 Response (200 or 206)

- **realTimeInfo.dlna.org:** `DLNA.ORG_TLAG=*`
- **transferMode.dlna.org:** `Streaming` | `Interactive` | `Background` (depending on MIME type and request)
- **Content-Type:** `<type>/<subtype>` (deduced from the extension)
- **Content-Length** (and **Content-Range** on 206)
- **Accept-Ranges:** bytes
- **contentFeatures.dlna.org:**  
  `DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=<32 bits hex>000000000000000000000000`

**DLNA.ORG_FLAGS (examples):**  
- Always: `0x00100000` (DLNA v1.5), `0x00200000` (connection stalling), `0x00400000` (Background).  
- Image: additionally `0x00800000` (Interactive).  
- Audio/Video: additionally `0x01000000` (Streaming).  
E.g. image: `01700000` then 24 zeros; audio/video: `01F00000` then 24 zeros.

**CaptionInfo.sec (optional):**  
If a subtitle is requested and a .srt is found:  
`CaptionInfo.sec: http://<host>:<port>/MediaItems/<escaped_path>.srt`

Body: the file bytes (or the range). For HEAD, no body. The connection is closed after sending.

---

## 8. Icons

- **GET** `/icons/sm.png`, `lrg.png`, `sm.jpg`, `lrg.jpg`
- **Content-Type:** image/png or image/jpeg
- **transferMode.dlna.org:** Interactive
- 200 response with binary body (embedded icons). Any other name under `/icons/` → 404.

---

## 9. Summary of HTTP codes used

| Code | Usage |
|------|--------|
| 200 | OK (descriptions, SOAP OK, GENA SUBSCRIBE/UNSUBSCRIBE, full media, icons) |
| 206 | Partial Content (Range on media) |
| 400 | Bad Request (invalid Host, SOAP body > 2048, getcontentFeatures/getAvailableSeekRange ≠ 1, invalid Range, inconsistent realTimeInfo+Interactive, etc.) |
| 401 | Invalid Action (SOAP) |
| 402 | Invalid Args (SOAP) |
| 403 | Forbidden (non-regular file) |
| 404 | Not Found (unknown path, missing file) |
| 406 | Not Acceptable (TimeSeek/PlaySpeed without Range; transferMode vs MIME type) |
| 412 | Precondition Failed (GENA UNSUBSCRIBE, unknown SID) |
| 416 | Range Not Satisfiable |
| 500 | Internal Server Error |
| 501 | Not Implemented |
| 503 | Service Unavailable (e.g. media_dir inaccessible) |
| 708 | Unsupported Action (SOAP, e.g. Search) |

---

## 10. Typical exchange order (reimplementation)

1. **Discovery**
   - Client sends M-SEARCH (ST at least one of the types or ssdp:all), MAN `"ssdp:discover"`, MX present.
   - Server answers 200 with LOCATION pointing to `/rootDesc.xml`.
   - Optional: client listens for ssdp:alive NOTIFY on 239.255.255.250:1900.

2. **Description**
   - GET `http://<host>:<port>/rootDesc.xml` (Host = exact IP:port).
   - Then GET the SCPDs: `/ContentDir.xml`, `/ConnectionMgr.xml`, `/X_MS_MediaReceiverRegistrar.xml` if needed.

3. **Control**
   - POST to a controlURL (e.g. `/ctl/ContentDir`) with SOAPAction `...:#Browse`, SOAP body with ObjectID/ContainerID, BrowseFlag, StartingIndex, RequestedCount, etc.
   - SOAP response with Result (DIDL-Lite), NumberReturned, TotalMatches, UpdateID.
   - GetProtocolInfo on `/ctl/ConnectionMgr` for the list of supported MIME types.

4. **Streaming**
   - GET `http://<host>:<port>/MediaItems/<path>` with the correct Host, optionally Range and DLNA headers (transferMode, getcontentFeatures.dlna.org: 1, etc.).
   - 200/206 response with DLNA headers and binary body.

5. **Events (optional)**
   - SUBSCRIBE to the eventSubURL with Callback and NT: upnp:event.
   - Receive the NOTIFY on the Callback URL (the server opens TCP to the client).
   - UNSUBSCRIBE with SID to cancel.

This documentation covers the formats and rules needed to reimplement a client or server compatible with MicroDLNA.

---

## Appendix A — Concrete examples (received / sent)

The examples below use typical values: IP `192.168.1.10`, HTTP port `2800`, UUID `uuid:4d696e69-444c-164e-9d41-554e4b4e4f57`, media directory with a `Musique` folder and a `titre.mp3` file. Line breaks are shown as `\r\n`.

---

### A.1 SSDP

**Received (client → server) — M-SEARCH:**

```
M-SEARCH * HTTP/1.1\r\n
HOST: 239.255.255.250:1900\r\n
MAN: "ssdp:discover"\r\n
MX: 3\r\n
ST: urn:schemas-upnp-org:device:MediaServer:1\r\n
\r\n
```

**Received — M-SEARCH with ssdp:all:**

```
M-SEARCH * HTTP/1.1\r\n
HOST: 239.255.255.250:1900\r\n
MAN: "ssdp:discover"\r\n
MX: 5\r\n
ST: ssdp:all\r\n
\r\n
```

**Sent (server → client) — M-SEARCH response (one of the six, here ContentDirectory):**

```
HTTP/1.1 200 OK\r\n
CACHE-CONTROL: max-age=1800\r\n
DATE: Thu, 19 Feb 2025 14:30:00 GMT\r\n
ST: urn:schemas-upnp-org:service:ContentDirectory:1\r\n
USN: uuid:4d696e69-444c-164e-9d41-554e4b4e4f57::urn:schemas-upnp-org:service:ContentDirectory:1\r\n
EXT:\r\n
SERVER: MicroDLNA/1.0\r\n
LOCATION: http://192.168.1.10:2800/rootDesc.xml\r\n
Content-Length: 0\r\n
\r\n
```

**Sent — NOTIFY ssdp:alive (example for ContentDirectory):**

```
NOTIFY * HTTP/1.1\r\n
HOST:239.255.255.250:1900\r\n
CACHE-CONTROL:max-age=1800\r\n
LOCATION:http://192.168.1.10:2800/rootDesc.xml\r\n
SERVER: MicroDLNA/1.0\r\n
NT:urn:schemas-upnp-org:service:ContentDirectory:1\r\n
USN:uuid:4d696e69-444c-164e-9d41-554e4b4e4f57::urn:schemas-upnp-org:service:ContentDirectory:1\r\n
NTS:ssdp:alive\r\n
\r\n
```

**Sent — NOTIFY ssdp:byebye:**

```
NOTIFY * HTTP/1.1\r\n
HOST: 239.255.255.250:1900\r\n
NT: urn:schemas-upnp-org:service:ContentDirectory:1\r\n
USN: uuid:4d696e69-444c-164e-9d41-554e4b4e4f57::urn:schemas-upnp-org:service:ContentDirectory:1\r\n
NTS: ssdp:byebye\r\n
\r\n
```

---

### A.2 HTTP — Root description

**Received — GET /rootDesc.xml:**

```
GET /rootDesc.xml HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
\r\n
```

**Sent — 200 response (excerpt of the XML body):**

```
HTTP/1.1 200 OK\r\n
Content-Type: text/xml; charset=utf-8\r\n
Connection: close\r\n
Transfer-Encoding: chunked\r\n
Server: MicroDLNA/1.0\r\n
Date: Thu, 19 Feb 2025 14:30:00 GMT\r\n
EXT:\r\n
\r\n
<chunked body, e.g.:>
<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0">
  <specVersion><major>1</major><minor>0</minor></specVersion>
  <device>
    <deviceType>urn:schemas-upnp-org:device:MediaServer:1</deviceType>
    <friendlyName>MicroDLNA</friendlyName>
    <manufacturer>Michael J. Walsh</manufacturer>
    <manufacturerURL>https://github.com/mjfwalsh/microdlna</manufacturerURL>
    <modelDescription>MicroDLNA</modelDescription>
    <modelName>MicroDLNA Media Server</modelName>
    <serialNumber>00000000</serialNumber>
    <UDN>uuid:4d696e69-444c-164e-9d41-554e4b4e4f57</UDN>
    <presentationURL>/</presentationURL>
    <iconList>...</iconList>
    <serviceList>
      <service>
        <serviceType>urn:schemas-upnp-org:service:ContentDirectory:1</serviceType>
        <serviceId>urn:upnp-org:serviceId:ContentDirectory</serviceId>
        <controlURL>/ctl/ContentDir</controlURL>
        <eventSubURL>/evt/ContentDir</eventSubURL>
        <SCPDURL>/ContentDir.xml</SCPDURL>
      </service>
      ...
    </serviceList>
  </device>
</root>
```

---

### A.3 SOAP — Browse

**Received — POST Browse (root, 50 entries):**

```
POST /ctl/ContentDir HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
Content-Type: text/xml; charset="utf-8"\r\n
SOAPAction: "urn:schemas-upnp-org:service:ContentDirectory:1#Browse"\r\n
Content-Length: 285\r\n
\r\n
<?xml version="1.0" encoding="utf-8"?>
<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" s:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/">
  <s:Body>
    <u:Browse xmlns:u="urn:schemas-upnp-org:service:ContentDirectory:1">
      <ObjectID>0</ObjectID>
      <BrowseFlag>BrowseDirectChildren</BrowseFlag>
      <Filter>*</Filter>
      <StartingIndex>0</StartingIndex>
      <RequestedCount>50</RequestedCount>
      <SortCriteria></SortCriteria>
    </u:Browse>
  </s:Body>
</s:Envelope>
```

**Sent — Browse response (one folder + one file):**

```
HTTP/1.1 200 OK\r\n
Content-Type: text/xml; charset=utf-8\r\n
Connection: close\r\n
Transfer-Encoding: chunked\r\n
Server: MicroDLNA/1.0\r\n
Date: Thu, 19 Feb 2025 14:30:00 GMT\r\n
EXT:\r\n
\r\n
<?xml version="1.0" encoding="utf-8"?>
<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" s:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>
<u:BrowseResponse xmlns:u="urn:schemas-upnp-org:service:ContentDirectory:1">
<Result>&lt;DIDL-Lite xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:upnp="urn:schemas-upnp-org:metadata-1-0/upnp/" xmlns="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/"&gt;
&lt;container id="Musique" parentID="" restricted="1" searchable="0"&gt;&lt;dc:title&gt;Musique&lt;/dc:title&gt;&lt;upnp:class&gt;object.container.storageFolder&lt;/upnp:class&gt;&lt;upnp:storageUsed&gt; -1 &lt;/upnp:storageUsed&gt;&lt;/container&gt;
&lt;item id="Musique/titre.mp3" parentID="Musique" restricted="1"&gt;&lt;dc:title&gt;titre.mp3&lt;/dc:title&gt;&lt;upnp:class&gt;object.item.audioItem&lt;/upnp:class&gt;&lt;res size="1234567" protocolInfo="http-get:*:audio/mpeg:DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000"&gt;http://192.168.1.10:2800/MediaItems/Musique/titre.mp3&lt;/res&gt;&lt;/item&gt;
&lt;/DIDL-Lite&gt;</Result>
<NumberReturned>2</NumberReturned>
<TotalMatches>2</TotalMatches>
<UpdateID>0</UpdateID>
</u:BrowseResponse></s:Body></s:Envelope>
```

---

### A.4 SOAP — GetProtocolInfo, GetSearchCapabilities, GetSortCapabilities

**Received — GetProtocolInfo:**

```
POST /ctl/ConnectionMgr HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
Content-Type: text/xml; charset="utf-8"\r\n
SOAPAction: "urn:schemas-upnp-org:service:ConnectionManager:1#GetProtocolInfo"\r\n
Content-Length: 2\r\n
\r\n

```

**Sent — GetProtocolInfo response (excerpt of the Source list):**

```
HTTP/1.1 200 OK\r\n
...
<u:GetProtocolInfoResponse xmlns:u="urn:schemas-upnp-org:service:ConnectionManager:1">
  <Source>http-get:*:audio:adpcm:*,http-get:*:audio:basic:*,http-get:*:audio:mpeg:*,http-get:*:audio:ogg:*,http-get:*:audio:x-flac:*,http-get:*:image:jpeg:*,http-get:*:image:png:*,http-get:*:video:mpeg:*,...</Source>
  <Sink></Sink>
</u:GetProtocolInfoResponse>
```

**Received — GetSearchCapabilities:**

```
POST /ctl/ContentDir HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
SOAPAction: "urn:schemas-upnp-org:service:ContentDirectory:1#GetSearchCapabilities"\r\n
Content-Length: 0\r\n
\r\n
```

**Sent — GetSearchCapabilities response:**

```
...<SearchCaps>@id, @parentID, @refID </SearchCaps>...
```

**Sent — GetSortCapabilities response:**

```
...<SortCaps>dc:title,</SortCaps>...
```

---

### A.5 SOAP — Error (401 Invalid Action)

**Received — POST with unknown action:**

```
POST /ctl/ContentDir HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
SOAPAction: "urn:schemas-upnp-org:service:ContentDirectory:1#CreateObject"\r\n
Content-Length: 0\r\n
\r\n
```

**Sent — 401 + Fault:**

```
HTTP/1.1 401 Invalid Action\r\n
Content-Type: text/xml; charset=utf-8\r\n
...
\r\n
<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" ...>
  <s:Body>
    <s:Fault>
      <faultcode>s:Client</faultcode>
      <faultstring>UPnPError</faultstring>
      <detail>
        <UPnPError xmlns="urn:schemas-upnp-org:control-1-0">
          <errorCode>401</errorCode>
          <errorDescription>Invalid Action</errorDescription>
        </UPnPError>
      </detail>
    </s:Fault>
  </s:Body>
</s:Envelope>
```

**Sent — 708 Unsupported Action (e.g. Search):** same structure with `errorCode` 708 and `errorDescription` "Unsupported Action".

---

### A.6 GENA — SUBSCRIBE / UNSUBSCRIBE

**Received — SUBSCRIBE:**

```
SUBSCRIBE /evt/ContentDir HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
Callback: <http://192.168.1.100:49152/upnp/event>\r\n
NT: upnp:event\r\n
Timeout: Second-300\r\n
\r\n
```

**Sent — SUBSCRIBE 200 response:**

```
HTTP/1.1 200 OK\r\n
Content-Type: text/xml; charset=utf-8\r\n
Connection: close\r\n
Transfer-Encoding: chunked\r\n
Server: MicroDLNA/1.0\r\n
Timeout: Second-300\r\n
SID: uuid:4d696e69-444c-164e-9d41-554e4b4e4f57-0001\r\n
Date: Thu, 19 Feb 2025 14:30:00 GMT\r\n
EXT:\r\n
\r\n
```

**Received — UNSUBSCRIBE:**

```
UNSUBSCRIBE /evt/ContentDir HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
SID: uuid:4d696e69-444c-164e-9d41-554e4b4e4f57-0001\r\n
\r\n
```

**Sent — UNSUBSCRIBE 200 response:** `HTTP/1.1 200 OK\r\n` + the usual headers, optional body.

---

### A.7 GENA — NOTIFY (server → client)

The server opens a TCP connection to `192.168.1.100:49152` and sends:

**ContentDirectory:**

```
NOTIFY /upnp/event HTTP/1.1\r\n
Host: 192.168.1.100:49152\r\n
Content-Type: text/xml; charset="utf-8"\r\n
Transfer-Encoding: chunked\r\n
NT: upnp:event\r\n
NTS: upnp:propchange\r\n
SID: uuid:4d696e69-444c-164e-9d41-554e4b4e4f57-0001\r\n
SEQ: 0\r\n
Connection: close\r\n
Cache-Control: no-cache\r\n
\r\n
<e:propertyset xmlns:e="urn:schemas-upnp-org:event-1-0" xmlns:s="urn:schemas-upnp-org:service:ContentDirectory:1"><e:property><TransferIDs></TransferIDs></e:property><e:property><SystemUpdateID>0</SystemUpdateID></e:property></e:propertyset>
```

**ConnectionManager (excerpt of the body):**

```
<e:propertyset xmlns:e="urn:schemas-upnp-org:event-1-0" xmlns:s="urn:schemas-upnp-org:service:ConnectionManager:1">
  <e:property><SourceProtocolInfo>http-get:*:audio:adpcm:*,http-get:*:audio:mpeg:*,...</SourceProtocolInfo></e:property>
  <e:property><SinkProtocolInfo></SinkProtocolInfo></e:property>
  <e:property><CurrentConnectionIDs>0</CurrentConnectionIDs></e:property>
</e:propertyset>
```

---

### A.8 Streaming — media GET

**Received — GET audio file (no Range):**

```
GET /MediaItems/Musique/titre.mp3 HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
getcontentFeatures.dlna.org: 1\r\n
transferMode.dlna.org: Streaming\r\n
\r\n
```

**Received — GET with Range and subtitle (video):**

```
GET /MediaItems/Films/film.mkv HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
Range: bytes=0-1048575\r\n
getcontentFeatures.dlna.org: 1\r\n
getCaptionInfo.sec: 1\r\n
transferMode.dlna.org: Streaming\r\n
\r\n
```

**Sent — 200 response (full audio):**

```
HTTP/1.1 200 OK\r\n
Connection: close\r\n
Date: Thu, 19 Feb 2025 14:30:00 GMT\r\n
Server: MicroDLNA/1.0\r\n
EXT:\r\n
realTimeInfo.dlna.org: DLNA.ORG_TLAG=*\r\n
transferMode.dlna.org: Streaming\r\n
Content-Type: audio/mpeg\r\n
Content-Length: 1234567\r\n
Accept-Ranges: bytes\r\n
contentFeatures.dlna.org: DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01F00000000000000000000000000000\r\n
\r\n
<file bytes>
```

**Sent — 206 response + subtitle (video):**

```
HTTP/1.1 206 Partial Content\r\n
...
transferMode.dlna.org: Streaming\r\n
Content-Type: video/x-matroska\r\n
Content-Length: 1048576\r\n
Content-Range: bytes 0-1048575/50000000\r\n
CaptionInfo.sec: http://192.168.1.10:2800/MediaItems/Films/film.srt\r\n
Accept-Ranges: bytes\r\n
contentFeatures.dlna.org: DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01F00000000000000000000000000000\r\n
\r\n
<range bytes>
```

---

### A.9 Icons

**Received:**

```
GET /icons/sm.png HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
\r\n
```

**Sent:**

```
HTTP/1.1 200 OK\r\n
Connection: close\r\n
Date: ...\r\n
Server: MicroDLNA/1.0\r\n
EXT:\r\n
realTimeInfo.dlna.org: DLNA.ORG_TLAG=*\r\n
transferMode.dlna.org: Interactive\r\n
Content-Type: image/png\r\n
Content-Length: <size>\r\n
\r\n
<PNG binary data>
```

---

### A.10 HTTP errors (examples)

**Received with invalid Host:**

```
GET /rootDesc.xml HTTP/1.1\r\n
Host: autre.domaine.local:2800\r\n
\r\n
```

**Sent — 400 Bad Request:**

```
HTTP/1.1 400 Bad Request\r\n
Content-Type: text/html; charset=utf-8\r\n
...
<body><h1>Bad Request</h1></body>
```

**Received — unknown path:**

```
GET /autre/chemin HTTP/1.1\r\n
Host: 192.168.1.10:2800\r\n
\r\n
```

**Sent — 404 Not Found:** `HTTP/1.1 404 Not Found` + HTML page.
