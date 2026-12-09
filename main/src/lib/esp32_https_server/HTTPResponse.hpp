#ifndef SRC_HTTPRESPONSE_HPP_
#define SRC_HTTPRESPONSE_HPP_

#include <Arduino.h>
#include <string>
// Arduino declares it's own min max, incompatible with the stl...
#undef min
#undef max
#undef write
#include <vector>

#include <mbedtls/ssl.h>

#include "util.hpp"

#include "ConnectionContext.hpp"
#include "HTTPHeaders.hpp"
#include "HTTPHeader.hpp"

namespace httpsserver {

/**
 * \brief Represents the response stream of an HTTP request
 *
 * The response is collected in the connection's response buffer. If it fits, it is sent by finalize()
 * with a computed Content-Length. Otherwise the headers are sent when the buffer overflows and the body
 * is streamed through the buffer (small writes are joined). A streamed response keeps the connection
 * alive only if the handler set Content-Length and wrote exactly that many bytes.
 */
class HTTPResponse : public Print {
public:
  HTTPResponse(ConnectionContext * con);
  virtual ~HTTPResponse();

  // The response refers to the buffer of the connection
  HTTPResponse(const HTTPResponse &) = delete;
  HTTPResponse &operator=(const HTTPResponse &) = delete;

  void setStatusCode(uint16_t statusCode);
  void setStatusText(std::string const &statusText);
  uint16_t getStatusCode();
  std::string getStatusText();
  /** Headers with an invalid name or a value with CR/LF/NUL are refused (logged) */
  void setHeader(std::string const &name, std::string const &value);
  std::string getHeader(std::string const &name);
  bool isHeaderWritten();

  void printStd(std::string const &str);

  // From Print:
  size_t write(const uint8_t *buffer, size_t size);
  size_t write(uint8_t);

  void error();

  /** True while the whole response is still collected in the buffer (nothing has been sent yet) */
  bool isResponseBuffered();
  /** Sends the headers (if not sent yet) and everything that is still buffered */
  void finalize();
  /** True if the response was sent completely with a known length, so the connection can be reused */
  bool canKeepAlive();

  ConnectionContext * _con;
  
private:
  bool hasBody();
  bool sendHeader(bool complete);
  bool writeOut(const void * data, size_t length);
  bool flushOut();
  bool sendRaw(const void * data, size_t length);

  uint16_t _statusCode;
  std::string _statusText;
  HTTPHeaders _headers;
  bool _headerWritten;
  bool _isError;

  // Response buffer (owned by the connection)
  byte * _responseCache;
  size_t _responseCacheSize;
  size_t _responseCachePointer;

  // Body bytes passed to write() and the length announced in the headers (-1: unknown)
  size_t _bodyWritten;
  int64_t _announcedLength;
  bool _connectionClose;
};

} /* namespace httpsserver */

#endif /* SRC_HTTPRESPONSE_HPP_ */
