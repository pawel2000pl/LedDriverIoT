# esp32_https_server - known issues

> This file was generated with the help of Claude (Anthropic) during a review of the locally patched
> copy of [meshtastic/esp32_https_server](https://github.com/meshtastic/esp32_https_server) used in this project.
> It is kept up to date while the issues are being fixed.

Review date: 2026-12-09. Scope: the whole library in this directory and the way the project uses it
(`main/src/server.cpp`, `main/src/dynamic_buffers.cpp`, `main/src/endpoints/update.cpp`, `main/main.cpp`).

Status legend: **fixed** - fixed in this copy, **open** - not fixed (yet), **n/a** - not relevant for this project.

## Summary

| # | Severity | Issue | Status |
|---|---|---|---|
| 1 | critical | Endless loop when the request body is shorter than `Content-Length` | fixed |
| 2 | critical | WebSocket upgrade request on a path of the default node: type confusion, crash/reboot | fixed |
| 3 | critical | Blocking TLS I/O without a timeout (handshake, partial records, writes) | fixed |
| 4 | critical | Blocking `send()` on plain HTTP when the client stops reading | fixed |
| 5 | medium | Lax `Content-Length` parsing, duplicates, `Transfer-Encoding` ignored | fixed |
| 6 | medium | Headers over the limit silently dropped | fixed |
| 7 | medium | Slowloris: unlimited number of header lines, timeout refreshed by every byte | partly fixed (line limit) |
| 8 | medium | Partial TLS writes ignored, negative return values cast to `size_t` | fixed |
| 9 | medium | `Connection: close` of HTTP/1.1 clients ignored, lax version check, stale `_http1_1` | fixed |
| 10 | medium | Response without a body on a non keep-alive connection sends no headers | fixed |
| 11 | low | `millis()` wrap-around in timeouts | fixed |
| 12 | low | `urlDecode`: out-of-bounds read for a trailing `%`, `%00` decoded to NUL | fixed |
| 13 | low | `SSLCert::clear()` uses `delete` instead of `delete[]`, key leaked on error, no size check in the project | fixed |
| 14 | low | RSA-1024 certificate without subjectAltName | open |
| 15 | low | Strict/lax header parsing, CR/LF not rejected in response headers | fixed |
| 16 | low | `HTTPHeaders` can be copied (double free) | fixed |
| 17 | low | `raiseError()` without `Content-Length`, error after the headers corrupts the response | fixed |
| 18 | low | Unused modules (WebSocket, body parsers, validators, Basic Auth) have their own bugs | open (unused, WebSocket not compiled) |
| 19 | low | Restarting `HTTPSServer` adds the certificate to the TLS config again | fixed |
| 20 | low | `ResourceResolver::unregisterNode()` does nothing | fixed |
| 21 | low | Pipelined request discarded after a request without `Content-Length` | fixed |
| 22 | low | The default node answers every method (e.g. `POST /index.html` returns the file) | open |
| 23 | medium | Body timeout of 2 s aborts large uploads over a weak Wi-Fi link | fixed (per request) |
| P1 | perf | Every response larger than 1400 B closes the connection (new TLS handshake) | fixed |
| P2 | perf | No TLS session resumption | fixed |
| P3 | perf | Keep-alive idle timeout of 2 s | fixed |
| P4 | perf | Many small writes (each header, 256 B body pieces) + Nagle | fixed |
| P5 | perf | One state per `loop()` call, `main.cpp` waits 20 ms between them | fixed |
| P6 | perf | `normalizeHeaderName()` builds `std::locale` + streams on every call | fixed |
| P7 | perf | Many heap allocations per request | fixed (mostly) |
| P8 | perf | Containers without `reserve()` | fixed |
| P9 | perf | Byte-by-byte copy loops | fixed |
| P10 | perf | `HTTPS_LOGLEVEL` 3: `Serial.printf()` on every connection/request | open |
| P11 | memory | ~21 KB per HTTPS connection (`MBEDTLS_SSL_IN_CONTENT_LEN` 16384) | open (sdkconfig) |

## Details

### 1. Endless loop when the request body is shorter than `Content-Length` - fixed

`HTTPRequest::readBytes()` returned 0 when no data was buffered and `requestComplete()` stayed false forever,
also after the client had closed the connection. `discardRequestBody()` (called after every handler that did not
read the body, e.g. `GET /color.json` with `Content-Length: 10`) and the project loops
(`server::readBuffer()`, `RequestReader::readBuffer()`, `endpoints::update()`) spun forever. The task watchdog
only prints a warning, so the web panel and `checkReset()` stopped until a power cycle. A negative
`Content-Length` (`-1` → 4294967295) had the same effect.

Fix: `readBytes()` waits up to `HTTPS_BODY_WAIT_SLICE` ms for data (`select()`, no busy loop). When the client
has closed the connection or sent nothing for `HTTPS_CONNECTION_TIMEOUT` ms, the body is aborted:
(the limit can be changed per request, see 23) `requestComplete()` becomes true, `requestAborted()` tells the handler, and the connection is closed after the
response. `discardRequestBody()` does not read bodies over `HTTPS_DISCARD_BODY_LIMIT`, the connection is closed instead.

### 2. WebSocket upgrade on a path of the default node - fixed

`ResourceResolver` returned the default node (a `ResourceNode`) for `WEBSOCKET` requests and `HTTPConnection`
cast it to `WebsocketNode` and called `newHandler()`: a jump to an address taken from a `std::string`
(panic and reboot). Any client could trigger it with the `Upgrade: websocket` headers, although the project does
not use WebSockets.

Fix: the default node is used only for requests of its own type; a WebSocket request without a matching
WebSocket node is handled as a regular request. The WebSocket code itself was not changed.

### 3. Blocking TLS I/O without a timeout - fixed

The accepted socket was blocking, `HTTPSConnection::handshake()` ran in a loop inside `accept`, and
`mbedtls_ssl_read()` waited for the rest of a record after `select()`. A client that opened a TCP connection to
port 443 and sent nothing (or half of a TLS record) stopped the whole `loop()`, including the HTTP server.

Fix: sockets are non-blocking. The handshake is a connection state (`STATE_HANDSHAKE`) advanced by `loop()`,
limited by `HTTPS_HANDSHAKE_TIMEOUT`. An incomplete record makes the read return "no data" (`READ_WOULD_BLOCK`).
Writes wait at most `HTTPS_WRITE_TIMEOUT` for the client (`select()`), then the connection is dropped.
Note: the ESP-IDF port of `mbedtls_net_recv()` returns `WANT_READ` on `EAGAIN` also for blocking sockets,
so socket timeouts alone would not have been enough.

### 4. Blocking `send()` on plain HTTP - fixed

Same mechanism as in 3: non-blocking socket, partial sends are continued, at most `HTTPS_WRITE_TIMEOUT` ms
without progress. `MSG_NOSIGNAL` is used where it exists.

### 5. `Content-Length` and `Transfer-Encoding` - fixed

`parseInt()` accepted `"12abc"`, negative values and clamped large ones inconsistently; duplicate headers
silently replaced each other; a chunked body was parsed as the next request.
Fix: `parseContentLength()` accepts only digits fitting `uint32_t` (else 400); different duplicate values → 400;
`Transfer-Encoding` → 501. A request without `Content-Length` has no body.

### 6, 7. Header limits - fixed (7: only the line limit)

More than `HTTPS_REQUEST_MAX_HEADERS` header lines → 431 (before: silently dropped, so e.g. a 21st
`Content-Length` was lost). Not done: an overall deadline for receiving the headers (the inactivity timeout is
still refreshed by every byte, so a very slow client can keep a slot for up to ~20 header lines).

### 8. Partial TLS writes - fixed

`CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN=4096` limits one `mbedtls_ssl_write()` call; the rest was lost, errors were
returned as huge `size_t` values and ignored. `writeBuffer()` now writes everything (or reports less on error),
`HTTPResponse` stops writing and drops the connection after a failed write.

### 9. Keep-alive and version - fixed

The `Connection` header is parsed as a token list (`close`, `keep-alive`); HTTP/1.1 keeps the connection unless
`close` is sent, HTTP/1.0 only with `keep-alive`. Only `HTTP/1.1` and `HTTP/1.0` are accepted (else 505), the
version is set for every request.

### 10. Response without a body - fixed

`finalize()` now always sends the headers (e.g. a 304 from `sendResource()` to an HTTP/1.0 client was an empty
response). 1xx/204/304 responses get no `Content-Length`.

### 11. `millis()` wrap-around - fixed

`_lastTransmissionTS + TIMEOUT < millis()` and the TLS shutdown timeout use unsigned differences now.

### 12. `urlDecode` - fixed

Rewritten as a single pass with correct bounds; incomplete escapes and `%00` are kept as they are.

### 13. Certificate memory handling - fixed

`SSLCert::clear()` uses `delete[]` and wipes the data; `createSelfSignedCert()` wipes and frees the key when the
certificate cannot be created; the temporary key buffer is wiped (Mbed TLS 3 path).
Project: `server::generateCert()` checks the result and the sizes against `max_cert_size` before `memcpy()`.

### 14. Certificate parameters - open

RSA-1024 is weak, and without subjectAltName browsers ignore the CN, so the certificate cannot be trusted for
`<hostname>.local` even when installed. Options: RSA-2048 or ECDSA P-256 (measure the handshake time) and a SAN
`DNS:<hostname>.local`. Less important with session tickets (P2).

### 15. Header parsing - fixed

`Name:value` (no space) and trailing whitespace are accepted, header names are validated (RFC 9110 token).
`HTTPResponse::setHeader()` refuses invalid names and values with CR/LF/NUL (logged).

### 16. `HTTPHeaders` copy - fixed

Copying is deleted; headers are stored by value in a member vector (the storage is reused between requests).

### 17. `raiseError()` - fixed

One write with `Content-Length`. `HTTPResponse::error()` after the headers were sent drops the connection
instead of writing a second status line.

### 18. Unused modules - open (unused by the project)

WebSocket: `discard()` counts bytes it did not read, 64-bit payload lengths are truncated incorrectly, frames are
written in pieces. `HTTPURLEncodedBodyParser` allocates `Content-Length + 1` bytes. They are not used by the
project. The WebSocket code is compiled only with `HTTPS_ENABLE_WEBSOCKETS=1` (default 0, `HTTPSServerConstants.hpp`),
because `WebsocketInputStreambuf` is a `std::streambuf` and links `std::locale` with all its facets. Without it
an upgrade request is handled as a regular request.

### 19. Restarting `HTTPSServer` - fixed

`server::configure()` starts and stops the secure server once, then `server::start()` starts it again.
`setupCert()` parsed the certificate again into the same chain and `mbedtls_ssl_conf_own_cert()` added a second
entry. The TLS configuration, certificate and key are now freed and set up again on every start.

### 20. `unregisterNode()` - fixed

It was empty, so `server::configure()` called twice would register every route twice. It removes the node now.

### 21. Pipelined requests - fixed

Without `Content-Length`, `requestComplete()` meant "nothing buffered", so `discardRequestBody()` dropped a
pipelined request that was already in the buffer. A request without `Content-Length` has no body now.

### 22. Default node for every method - open

`resolveNode()` uses the default node for any method, so e.g. `POST /index.html` returns the file with 200.
Harmless here, could be 405.

### 23. Body timeout too short for uploads over a weak Wi-Fi link - fixed (per request)

Found 2026-12-11: firmware uploads (`POST /update`, ~1.5 MB) to a controller with a weak Wi-Fi signal were cut off
after 80-1100 KB. The device measured flash writes of at most ~0.3 s, but gaps of 1.2-2 s without any data
(TCP retransmissions after lost frames). After `HTTPS_CONNECTION_TIMEOUT` (2 s) without data `readBytes()` aborted
the body; the browser then got a TCP reset (`NS_ERROR_NET_RESET`), because the connection was closed with unread data.
Over HTTPS the gap is longer still: the timeout is refreshed only by decrypted data, which `mbedtls_ssl_read()`
delivers per record (up to 16 KB), so the time needed to receive a whole record also counts. A metre from the router
the same upload worked.

Fix: `HTTPRequest::setBodyTimeout()` sets the limit per request (default `HTTPS_CONNECTION_TIMEOUT`);
`ConnectionContext::waitForData()` takes it as a parameter. `endpoints::update()` uses 15 s and no longer
activates a truncated image: it checks `requestAborted()`, logs the received size and aborts the update
(before, `Update.end(true)` reported the misleading "Could Not Activate The Firmware").
Other requests keep 2 s, so a client that stops sending blocks the server only briefly (see 7).

### P1. Keep-alive for responses over 1400 B - fixed

A response that did not fit `HTTPS_KEEPALIVE_CACHESIZE` got `Connection: close` even when the handler had set
`Content-Length` (all static resources, larger JSONs), so the next request needed a new TLS handshake.
Now the connection stays open when the length is known and the handler wrote exactly that many bytes.

### P2. TLS session tickets - fixed

`CONFIG_MBEDTLS_SERVER_SSL_SESSION_TICKETS` was enabled but not configured. `HTTPSServer` sets up a ticket
context (AES-256-GCM, `HTTPS_SESSION_TICKET_LIFETIME`, 0 disables it); a resumed session skips the RSA and
ECDHE operations.

### P3. Keep-alive idle timeout - fixed

Separate `HTTPS_KEEPALIVE_IDLE_TIMEOUT` (10 s) for a connection waiting for its next request. When all slots
are taken and a new client connects, an idle keep-alive connection is closed for it.

### P4. Small writes - fixed

The response buffer is used for the whole response: headers are serialized in one block, small body writes
are joined (up to 1400 B per write / TLS record). `TCP_NODELAY` is set (Nagle only delayed the joined writes).

### P5. State machine steps - fixed

`HTTPConnection::loop()` processes consecutive states in one call (request line, headers, handler) as long as
the data is there. `HTTPServer::loop()` and `server::loop()` return true while work is in progress (handshake,
partial request), `main.cpp` keeps calling the server instead of waiting for the next `loop()`.

### P6. `normalizeHeaderName()` - fixed

It built `std::locale`, `std::stringbuf` and `std::ostream` on every header lookup (and linked them into the binary).
It uses `toupper()` / `tolower()` / `isalnum()` on a copy of the name now, with the same results.

### P7, P8, P9. Allocations, `reserve()`, copy loops - fixed

Per request: no `new ResourceParameters` (reused by the connection), no `new byte[1400]` (buffer owned by the
connection), no `new HTTPHeader` per header (stored by value), no `std::bind`/`std::function` heap chain for the
middleware, no copy of the middleware vector, no `substr()` in route matching (static routes compare in place),
`HTTPRequest` refers to the method/URL of the connection instead of copying them. `reserve()` for query
parameters, routes (`reserveNodes()`), header vectors. `memmove`/`memcpy` instead of byte loops,
`intToString()` with `snprintf()`.

### P10. Logging level - open

`HTTPS_LOGLEVEL` 3 prints on every connection and request (`Serial.printf()`).

### P11. Memory per HTTPS connection - open (sdkconfig)

`MBEDTLS_SSL_IN_CONTENT_LEN` 16384 + `OUT_CONTENT_LEN` 4096 per connection; `CONFIG_MBEDTLS_DYNAMIC_BUFFER`
would free them while idle (at the cost of heap fragmentation).

## Verification

- ESP-IDF 6.1.1 build (2026-12-09): no warnings from `main/`, `iot-led-driver.bin` 0x173670 B (77% of the app partition).
- Plain HTTP part tested on a PC (library compiled with small Arduino/lwIP stubs, real sockets): 23 test
  requests (body shorter than `Content-Length`, negative/garbage/duplicate `Content-Length`, chunked body,
  41 headers, WebSocket upgrade on the default node, `Connection: close`, HTTP/1.0 304, `Name:value`, trailing `%`,
  keep-alive with 5000 B responses, idle keep-alive, eviction of idle connections, pipelining, unread POST body,
  client that stops reading / disconnects during an 8 MB response). Before the fixes: 6/23 passed (the WebSocket
  request crashed the process with SIGSEGV), after: 23/23.
- Not tested yet: the TLS part (non-blocking handshake, session tickets, partial writes) on the device.

## Changed interfaces (internal)

- `HTTPServer::loop()` and `HTTPConnection::loop()` return `bool` (work in progress).
- `ResourceResolver::resolveNode()` takes the `ResourceParameters` to fill; `getMiddleware()` returns a reference;
  `reserveNodes()` added. `ResolvedResource` does not own the parameters.
- `HTTPHeaders` stores `HTTPHeader` by value: `getAll()` returns `const std::vector<HTTPHeader>&`,
  `set(name, value)` added (`set(HTTPHeader*)` still works and deletes the object).
- `HTTPRequest`: constructor takes the validated content length; `requestAborted()` and `setBodyTimeout()` added;
  `getContentLength()` returns the number of body bytes not read yet.
- `HTTPResponse`: `canKeepAlive()` added; it cannot be copied.
- `HTTPS_ENABLE_WEBSOCKETS` (default 0): `WebsocketHandler`, `WebsocketNode` and `WebsocketInputStreambuf` do not exist without it.
- New constants in `HTTPSServerConstants.hpp`: `HTTPS_KEEPALIVE_IDLE_TIMEOUT`, `HTTPS_HANDSHAKE_TIMEOUT`,
  `HTTPS_WRITE_TIMEOUT`, `HTTPS_BODY_WAIT_SLICE`, `HTTPS_DISCARD_BODY_LIMIT`, `HTTPS_SESSION_TICKET_LIFETIME`.
