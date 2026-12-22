#ifndef SRC_HTTPSSERVERCONSTANTS_HPP_
#define SRC_HTTPSSERVERCONSTANTS_HPP_

#include "Arduino.h"

// 1: Error
// 2: Error + Warn
// 3: Error + Warn + Info
// 4: Error + Warn + Info + Debug

#ifndef HTTPS_LOGLEVEL
  #define HTTPS_LOGLEVEL 3
#endif

#ifdef HTTPS_LOGTIMESTAMP
  #define HTTPS_LOGTAG(LVL) Serial.printf("[HTTPS:" LVL ":%10lu] ", millis())
#else
  #define HTTPS_LOGTAG(LVL) Serial.print("[HTTPS:" LVL "] ")
#endif

#if HTTPS_LOGLEVEL > 0
  #define HTTPS_LOGE(...) HTTPS_LOGTAG("E");Serial.printf(__VA_ARGS__);Serial.println()
#else
  #define HTTPS_LOGE(...) do {} while (0)
#endif

#if HTTPS_LOGLEVEL > 1
  #define HTTPS_LOGW(...) HTTPS_LOGTAG("W");Serial.printf(__VA_ARGS__);Serial.println()
#else
  #define HTTPS_LOGW(...) do {} while (0)
#endif

#if HTTPS_LOGLEVEL > 2
  #define HTTPS_LOGI(...) HTTPS_LOGTAG("I");Serial.printf(__VA_ARGS__);Serial.println()
#else
  #define HTTPS_LOGI(...) do {} while (0)
#endif

#if HTTPS_LOGLEVEL > 3
  #define HTTPS_LOGD(...) HTTPS_LOGTAG("D");Serial.printf(__VA_ARGS__);Serial.println()
#else
  #define HTTPS_LOGD(...) do {} while (0)
#endif

// 1: compile the WebSocket support, 0: leave it out (upgrade requests are handled as regular requests).
// WebsocketInputStreambuf is a std::streambuf, which links std::locale with all its facets (over 100 KB)
#ifndef HTTPS_ENABLE_WEBSOCKETS
  #define HTTPS_ENABLE_WEBSOCKETS 0
#endif

// The following lines define limits of the protocol. Exceeding these limits will lead to a 4xx error

// Maximum number of header lines in a request (more lines: 431)
#ifndef HTTPS_REQUEST_MAX_HEADERS
#define HTTPS_REQUEST_MAX_HEADERS               20
#endif

// Maximum length of the request line (GET /... HTTP/1.1)
#ifndef HTTPS_REQUEST_MAX_REQUEST_LENGTH
#define HTTPS_REQUEST_MAX_REQUEST_LENGTH       128
#endif

// Maximum length of a header line (including name and value)
#ifndef HTTPS_REQUEST_MAX_HEADER_LENGTH
#define HTTPS_REQUEST_MAX_HEADER_LENGTH        384
#endif

// Chunk size used for reading data from the ssl-enabled socket
#ifndef HTTPS_CONNECTION_DATA_CHUNK_SIZE
#define HTTPS_CONNECTION_DATA_CHUNK_SIZE       512
#endif

// Size (in bytes) of the response buffer. A response that fits is sent with a computed Content-Length
// (and keep-alive), a longer one is streamed through this buffer, so that small writes are joined into
// larger TCP segments / TLS records. Keep it below the TCP MSS minus the TLS record overhead.
#ifndef HTTPS_KEEPALIVE_CACHESIZE
#define HTTPS_KEEPALIVE_CACHESIZE              1400
#endif

// Timeout for a connection without any transmission while a request is being received (ms)
#ifndef HTTPS_CONNECTION_TIMEOUT
#define HTTPS_CONNECTION_TIMEOUT               2000
#endif

// Timeout for an idle keep-alive connection between two requests (ms).
// An idle keep-alive connection is also closed early when a new client needs its slot.
#ifndef HTTPS_KEEPALIVE_IDLE_TIMEOUT
#define HTTPS_KEEPALIVE_IDLE_TIMEOUT          10000
#endif

// Maximum time of a TLS handshake (ms). The handshake is non-blocking, this limits the whole exchange
#ifndef HTTPS_HANDSHAKE_TIMEOUT
#define HTTPS_HANDSHAKE_TIMEOUT                5000
#endif

// Maximum time a single write may wait for the peer to accept data (ms). Writes block the server loop,
// so a client that stops reading is dropped after this time
#ifndef HTTPS_WRITE_TIMEOUT
#define HTTPS_WRITE_TIMEOUT                    3000
#endif

// While reading a request body, how long readBytes() waits for new data in one call (ms)
#ifndef HTTPS_BODY_WAIT_SLICE
#define HTTPS_BODY_WAIT_SLICE                    10
#endif

// A request body that the handler did not read is discarded up to this size (keeping the connection);
// a longer one makes the connection close after the response instead
#ifndef HTTPS_DISCARD_BODY_LIMIT
#define HTTPS_DISCARD_BODY_LIMIT               4096
#endif

// Timeout used to wait for shutdown of SSL connection (ms)
// (time for the client to return notify close flag) - without it, truncation attacks might be possible
#ifndef HTTPS_SHUTDOWN_TIMEOUT
#define HTTPS_SHUTDOWN_TIMEOUT                 5000
#endif

// Lifetime of TLS session tickets (s), 0 disables session tickets
#ifndef HTTPS_SESSION_TICKET_LIFETIME
#define HTTPS_SESSION_TICKET_LIFETIME         86400
#endif

// Length of a SHA1 hash
#ifndef HTTPS_SHA1_LENGTH
#define HTTPS_SHA1_LENGTH                      20
#endif

#endif /* SRC_HTTPSSERVERCONSTANTS_HPP_ */
