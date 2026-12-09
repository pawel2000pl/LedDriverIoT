#include "HTTPSConnection.hpp"
#include "mbedtls/net_sockets.h"

namespace httpsserver {


HTTPSConnection::HTTPSConnection(ResourceResolver * resResolver):
  HTTPConnection(resResolver) {
  _sslCreated = false;
  _socket = 0;
}

HTTPSConnection::~HTTPSConnection() {
  // Close the socket
  closeConnection();
}

bool HTTPSConnection::isSecure() {
  return true;
}

bool HTTPSConnection::setup(mbedtls_ssl_config *sslConfig) {
  mbedtls_ssl_init(&_ssl);
  int res = mbedtls_ssl_setup(&_ssl, sslConfig);
  if (res == 0) {
    return true;
  } else {
    mbedtls_ssl_free(&_ssl);
    return false;
  }
}

/**
 * One step of the non-blocking TLS handshake: 1 = done, 0 = waiting for the client, -1 = failed
 */
int HTTPSConnection::handshakeStep() {
  int res = mbedtls_ssl_handshake(&_ssl);
  if (res == 0) {
    return 1;
  }
  if (res == MBEDTLS_ERR_SSL_WANT_READ || res == MBEDTLS_ERR_SSL_WANT_WRITE) {
    return 0;
  }
  HTTPS_LOGE("SSL handshake failed (-0x%04x). FID=%d", (unsigned)-res, _socket);
  return -1;
}

/**
 * Initializes the connection from a server socket.
 *
 * The call WILL BLOCK if accept(serverSocketID) blocks. So use select() to check for that in advance.
 */
int HTTPSConnection::initialize(int serverSocketID, mbedtls_ssl_config *sslConfig, HTTPHeaders *defaultHeaders) {
  if (_connectionState == STATE_UNDEFINED) {
    // Let the base class connect the plain tcp socket (non-blocking)
    int resSocket = HTTPConnection::initialize(serverSocketID, defaultHeaders);

    // Build up SSL Connection context if the socket has been created successfully
    if (resSocket >= 0) {

      _socket = resSocket;
      _sslCreated = setup(sslConfig);

      if (_sslCreated) {
        // Bind SSL to the socket. On the non-blocking socket mbedtls_net_recv/send return WANT_READ/WANT_WRITE
        // instead of blocking, so a client that sends nothing cannot stop the server loop
        mbedtls_ssl_set_bio(&_ssl, &_socket, mbedtls_net_send, mbedtls_net_recv, NULL);

        // The handshake continues in loop(), HTTPS_HANDSHAKE_TIMEOUT limits it
        _connectionState = STATE_HANDSHAKE;
        _handshakeStartTS = millis();
        int res = handshakeStep();
        if (res > 0) {
          _connectionState = STATE_INITIAL;
        }
        if (res >= 0) {
          return resSocket;
        }
      } else {
        HTTPS_LOGE("SSL setup failed. Aborting handshake. FID=%d", resSocket);
      }

    } else {
      HTTPS_LOGE("Could not accept() new connection. FID=%d", resSocket);
    }

    _connectionState = STATE_ERROR;
    _clientState = CSTATE_ACTIVE;

    // This will only be called if the connection could not be established and cleanup
    // variables like _ssl etc.
    closeConnection();
  }
  // Error: The connection has already been established or could not be established
  return -1;
}


void HTTPSConnection::closeConnection() {
  // FIXME: Copy from HTTPConnection, could be done better probably
  if (_connectionState != STATE_ERROR && _connectionState != STATE_CLOSED) {

    // First call to closeConnection - set the timestamp to calculate the timeout later on
    if (_connectionState != STATE_CLOSING) {
      _shutdownTS = millis();
    }

    // Set the connection state to closing. We stay in closing as long as SSL has not been shutdown
    // correctly
    _connectionState = STATE_CLOSING;
  }

  // Try to tear down SSL while we are in the _shutdownTS timeout period or if an error occurred
  if (_sslCreated) {
    if (_connectionState == STATE_ERROR || mbedtls_ssl_close_notify(&_ssl) == 0) {
      // SSL shutdown will return 0 as soon as the client answered with close notify
      // This means we are safe to close the socket
      mbedtls_ssl_free(&_ssl);
      _sslCreated = false;
    } else if (millis() - _shutdownTS > HTTPS_SHUTDOWN_TIMEOUT) {
      // The timeout has been hit, we force SSL shutdown now by resetting the session
      mbedtls_ssl_free(&_ssl);
      _sslCreated = false;
      HTTPS_LOGW("SSL shutdown did not receive close notification from the client");
      _connectionState = STATE_ERROR;
    }
  }

  // If SSL has been brought down, close the socket
  if (!_sslCreated) {
    HTTPConnection::closeConnection();
  }
}

/**
 * Writes the whole buffer. mbedtls_ssl_write() writes at most one record (MBEDTLS_SSL_OUT_CONTENT_LEN)
 * per call, so it is repeated for the rest. Waits at most HTTPS_WRITE_TIMEOUT for the client to accept data.
 * Returns the number of bytes written (lower than length on error or timeout).
 */
size_t HTTPSConnection::writeBuffer(byte* buffer, size_t length) {
  if (!_sslCreated) {
    return 0;
  }
  size_t written = 0;
  unsigned long lastProgress = millis();
  while (written < length) {
    int res = mbedtls_ssl_write(&_ssl, buffer + written, length - written);
    if (res > 0) {
      written += res;
      lastProgress = millis();
      continue;
    }
    if (res == MBEDTLS_ERR_SSL_WANT_READ || res == MBEDTLS_ERR_SSL_WANT_WRITE) {
      // Repeat the call with the same data once the socket is ready
      unsigned long waited = millis() - lastProgress;
      if (waited >= HTTPS_WRITE_TIMEOUT) {
        HTTPS_LOGW("Write timeout. FID=%d", _socket);
        break;
      }
      waitSocket(res == MBEDTLS_ERR_SSL_WANT_READ, HTTPS_WRITE_TIMEOUT - waited);
      continue;
    }
    HTTPS_LOGW("SSL write failed (-0x%04x). FID=%d", (unsigned)-res, _socket);
    break;
  }
  if (written > 0) {
    refreshTimeout();
  }
  return written;
}

int HTTPSConnection::readBytesToBuffer(byte* buffer, size_t length) {
  if (!_sslCreated) {
    return -1;
  }
  int res = mbedtls_ssl_read(&_ssl, buffer, length);
  if (res > 0) {
    return res;
  }
  if (res == MBEDTLS_ERR_SSL_WANT_READ || res == MBEDTLS_ERR_SSL_WANT_WRITE) {
    // Not a complete record yet: the rest comes with the next calls
    return READ_WOULD_BLOCK;
  }
  if (res == 0 || res == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || res == MBEDTLS_ERR_SSL_CONN_EOF) {
    return 0;
  }
  return -1;
}

size_t HTTPSConnection::pendingByteCount() {
  return _sslCreated ? mbedtls_ssl_get_bytes_avail(&_ssl) : 0;
}

bool HTTPSConnection::canReadData() {
  return pendingByteCount() > 0 || HTTPConnection::canReadData();
}

} /* namespace httpsserver */
