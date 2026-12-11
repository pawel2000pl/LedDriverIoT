#ifndef SRC_HTTPREQUEST_HPP_
#define SRC_HTTPREQUEST_HPP_

#include <Arduino.h>
#include <IPAddress.h>
#include <string>

#include <mbedtls/base64.h>

#include "ConnectionContext.hpp"
#include "HTTPNode.hpp"
#include "HTTPHeader.hpp"
#include "HTTPHeaders.hpp"
#include "ResourceParameters.hpp"
#include "util.hpp"
#include "HTTPSServerConstants.hpp"

namespace httpsserver {

/**
 * \brief Represents the request stream for an HTTP request
 */
class HTTPRequest {
public:
  /**
   * method and requestString must stay valid for the lifetime of the request (they belong to the connection).
   * contentLength: the validated Content-Length of the request, 0 if there is no body.
   */
  HTTPRequest(ConnectionContext * con, HTTPHeaders * headers, HTTPNode * resolvedNode, const std::string &method, ResourceParameters * params, const std::string &requestString, size_t contentLength);
  virtual ~HTTPRequest();

  std::string getHeader(std::string const &name);
  void setHeader(std::string const &name, std::string const &value);
  HTTPNode * getResolvedNode();
  std::string getRequestString();
  std::string getMethod();
  std::string getTag();
  IPAddress getClientIP();

  size_t readChars(char * buffer, size_t length);
  size_t readBytes(byte * buffer, size_t length);
  /** Number of body bytes that have not been read yet */
  size_t getContentLength();
  /** True if the whole body has been read, or reading it was aborted (see requestAborted()) */
  bool   requestComplete();
  /**
   * True if the body could not be read completely: the client closed the connection or sent no data
   * for the body timeout (see setBodyTimeout()). The connection is closed after the response.
   */
  bool   requestAborted();
  /**
   * How long reading the body may wait for new data before it is aborted (ms), HTTPS_CONNECTION_TIMEOUT by default.
   * A longer limit lets large uploads survive stalls of a weak Wi-Fi link, but it also blocks the server
   * (it handles one connection at a time) for that long when a client stops sending.
   */
  void   setBodyTimeout(unsigned long timeoutMs);
  void   discardRequestBody();
  ResourceParameters * getParams();
  HTTPHeaders *getHTTPHeaders();
  std::string getBasicAuthUser();
  std::string getBasicAuthPassword();
  bool   isSecure();
  void setWebsocketHandler(WebsocketHandler *wsHandler);

private:
  std::string decodeBasicAuthToken();

  ConnectionContext * _con;

  HTTPHeaders * _headers;

  HTTPNode * _resolvedNode;

  const std::string &_method;

  ResourceParameters * _params;

  const std::string &_requestString;

  size_t _remainingContent;
  bool _aborted;
  unsigned long _bodyTimeout;
};

} /* namespace httpsserver */

#endif /* SRC_HTTPREQUEST_HPP_ */
