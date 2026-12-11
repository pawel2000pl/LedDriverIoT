#ifndef SRC_CONNECTIONCONTEXT_HPP_
#define SRC_CONNECTIONCONTEXT_HPP_

#include <Arduino.h>
#include <IPAddress.h>

// Required for SSL
#include "mbedtls/ssl.h"
#undef read

namespace httpsserver {

class WebsocketHandler;

/**
 * \brief Internal class to handle the state of a connection
 */
class ConnectionContext {
public:
  ConnectionContext();
  virtual ~ConnectionContext();

  virtual void signalRequestError() = 0;
  virtual void signalClientClose() = 0;
  /** Size of the response buffer (see getResponseBuffer()) */
  virtual size_t getCacheSize() = 0;
  /** Response buffer of getCacheSize() bytes owned by the connection, NULL if it could not be allocated */
  virtual byte * getResponseBuffer() { return NULL; }

  virtual size_t readBuffer(byte* buffer, size_t length) = 0;
  virtual size_t pendingBufferSize() = 0;
  /**
   * Called while reading a request body when no data is buffered. Waits up to timeoutMs for new data.
   * Returns false if no more data can arrive (client closed, connection closed, or nothing received
   * for idleLimitMs).
   */
  virtual bool waitForData(unsigned long timeoutMs, unsigned long idleLimitMs) { return false; }

  /** Writes the whole buffer. A return value lower than length means an error (the connection is broken) */
  virtual size_t writeBuffer(byte* buffer, size_t length) = 0;
  /** True if the socket reports writable. A write larger than the free send buffer can still block. */
  virtual bool canWriteData() { return true; }
  /** Drop the connection without writing anything further to it */
  virtual void abortConnection() {}

  /** True if the connection is going to be kept open after the current response */
  virtual bool isKeepAlive() { return false; }
  /** The connection must be closed after the current response */
  virtual void disableKeepAlive() {}

  virtual bool isSecure() = 0;
  virtual void setWebsocketHandler(WebsocketHandler *wsHandler);
  virtual IPAddress getClientIP() = 0;

  WebsocketHandler * _wsHandler;
};

} /* namespace httpsserver */

#endif /* SRC_CONNECTIONCONTEXT_HPP_ */
