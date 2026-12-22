#include "HTTPConnection.hpp"

#include <new>
#include <strings.h>

namespace httpsserver {

HTTPConnection::HTTPConnection(ResourceResolver * resResolver):
  _resResolver(resResolver) {
  _socket = -1;
  _addrLen = 0;

  _bufferProcessed = 0;
  _bufferUnusedIdx = 0;

  _connectionState = STATE_UNDEFINED;
  _clientState = CSTATE_UNDEFINED;
  _http1_1 = false;
  _defaultHeaders = NULL;
  _isKeepAlive = false;
  _lastTransmissionTS = millis();
  _shutdownTS = 0;
  _handshakeStartTS = 0;
  _headerCount = 0;
  _requestContentLength = 0;
  _requestCount = 0;
#if HTTPS_ENABLE_WEBSOCKETS
  _wsHandler = nullptr;
#endif
}

HTTPConnection::~HTTPConnection() {
  // Close the socket
  closeConnection();
}

/**
 * Initializes the connection from a server socket.
 *
 * The call WILL BLOCK if accept(serverSocketID) blocks. So use select() to check for that in advance.
 */
int HTTPConnection::initialize(int serverSocketID, HTTPHeaders *defaultHeaders) {
  if (_connectionState == STATE_UNDEFINED) {
    _defaultHeaders = defaultHeaders;
    _addrLen = sizeof(_sockAddr);
    _socket = accept(serverSocketID, (struct sockaddr * )&_sockAddr, &_addrLen);

    // Build up SSL Connection context if the socket has been created successfully
    if (_socket >= 0) {
      HTTPS_LOGI("New connection. Socket FID=%d", _socket);
      // Non-blocking socket: reads never block, writes wait at most HTTPS_WRITE_TIMEOUT (see writeBuffer())
      int flags = fcntl(_socket, F_GETFL, 0);
      fcntl(_socket, F_SETFL, (flags < 0 ? 0 : flags) | O_NONBLOCK);
      // Responses are written in large blocks (HTTPResponse joins small writes), Nagle would only delay them
      int noDelay = 1;
      setsockopt(_socket, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay));
      _connectionState = STATE_INITIAL;
      _clientState = CSTATE_ACTIVE;
      _httpHeaders.clearAll();
      refreshTimeout();
      return _socket;
    }

    HTTPS_LOGE("Could not accept() new connection");

    _addrLen = 0;
    _connectionState = STATE_ERROR;
    _clientState = CSTATE_ACTIVE;

    // This will only be called if the connection could not be established and cleanup
    // variables  etc.
    closeConnection();
  }
  // Error: The connection has already been established or could not be established
  return -1;
}

/**
 * Returns the client's IPv4
 */
IPAddress HTTPConnection::getClientIP() {
  if (_addrLen > 0 && _sockAddr.sa_family == AF_INET) {
    struct sockaddr_in *sockAddrIn = (struct sockaddr_in *)(&_sockAddr);
    return IPAddress(sockAddrIn->sin_addr.s_addr);
  }
  return IPAddress(0, 0, 0, 0);
}

/**
 * True if the connection is timed out.
 *
 * An idle keep-alive connection waits HTTPS_KEEPALIVE_IDLE_TIMEOUT for the next request,
 * otherwise the limit is HTTPS_CONNECTION_TIMEOUT without any transmission.
 */
bool HTTPConnection::isTimeoutExceeded() {
  unsigned long limit = isIdleKeepAlive() ? HTTPS_KEEPALIVE_IDLE_TIMEOUT : HTTPS_CONNECTION_TIMEOUT;
  return millis() - _lastTransmissionTS > limit;
}

/**
 * Resets the timeout to allow again the full HTTPS_CONNECTION_TIMEOUT milliseconds
 */
void HTTPConnection::refreshTimeout() {
  _lastTransmissionTS = millis();
}

/**
 * Returns true, if the connection has been closed.
 */
bool HTTPConnection::isClosed() {
  return (_connectionState == STATE_ERROR || _connectionState == STATE_CLOSED);
}

/**
 * Returns true, if the connection has been closed due to error
 */
bool HTTPConnection::isError() {
  return (_connectionState == STATE_ERROR);
}

bool HTTPConnection::isIdleKeepAlive() {
  return _connectionState == STATE_INITIAL && _requestCount > 0 && _parserLine.text.empty() &&
    _bufferProcessed == _bufferUnusedIdx;
}

bool HTTPConnection::isBusy() {
  if (isClosed() || _connectionState == STATE_WEBSOCKET) {
    return false;
  }
  if (_connectionState == STATE_INITIAL) {
    return !_parserLine.text.empty() || _bufferProcessed != _bufferUnusedIdx;
  }
  return true;
}

bool HTTPConnection::isSecure() {
  return false;
}

void HTTPConnection::closeConnection() {
  // TODO: Call an event handler here, maybe?

  if (_connectionState != STATE_ERROR && _connectionState != STATE_CLOSED) {

    // First call to closeConnection - set the timestamp to calculate the timeout later on
    if (_connectionState != STATE_CLOSING) {
      _shutdownTS = millis();
    }

    // Set the connection state to closing. We stay in closing as long as SSL has not been shutdown
    // correctly
    _connectionState = STATE_CLOSING;
  }

  // Tear down the socket
  if (_socket >= 0) {
    HTTPS_LOGI("Connection closed. Socket FID=%d", _socket);
    close(_socket);
    _socket = -1;
    _addrLen = 0;
  }

  if (_connectionState != STATE_ERROR) {
    _connectionState = STATE_CLOSED;
  }

  HTTPS_LOGD("Free headers");
  _httpHeaders.clearAll();

#if HTTPS_ENABLE_WEBSOCKETS
  if (_wsHandler != nullptr) {
    HTTPS_LOGD("Free WS Handler");
    delete _wsHandler;
    _wsHandler = NULL;
  }
#endif
}

/**
 * This method will try to fill up the buffer with data from the socket.
 *
 * Returns the number of bytes read, 0 if there was nothing to read, -1 if the connection is broken or closed by the client.
 */
int HTTPConnection::updateBuffer() {
  if (!isClosed()) {

    // If there is buffer data that has been marked as processed, move the rest to the beginning:
    //
    // Previous configuration:
    // GET / HTTP/1.1\\Host: test\\Foo: bar\\\\[some uninitialized memory]
    //                 ^ processed             ^ unusedIdx
    //
    // New configuration after shifting:
    // Host: test\\Foo: bar\\\\[some uninitialized memory]
    // ^ processed             ^ unusedIdx
    if (_bufferProcessed > 0) {
      if (_bufferUnusedIdx > _bufferProcessed) {
        memmove(_receiveBuffer, _receiveBuffer + _bufferProcessed, _bufferUnusedIdx - _bufferProcessed);
      }
      _bufferUnusedIdx -= _bufferProcessed;
      _bufferProcessed = 0;
    }

    if (_bufferUnusedIdx < HTTPS_CONNECTION_DATA_CHUNK_SIZE && _clientState != CSTATE_CLOSED) {
      // The socket is non-blocking, the read returns immediately if there is no data
      int readReturnCode = readBytesToBuffer(
          // Only after the part of the buffer that has not been processed yet
          (byte*)(_receiveBuffer + _bufferUnusedIdx),
          // Only append up to the end of the buffer
          HTTPS_CONNECTION_DATA_CHUNK_SIZE - _bufferUnusedIdx
      );

      if (readReturnCode > 0) {
        _bufferUnusedIdx += readReturnCode;
        refreshTimeout();
        return readReturnCode;

      } else if (readReturnCode == READ_WOULD_BLOCK) {
        return 0;

      } else if (readReturnCode == 0) {
        // The connection has been closed by the client
        _clientState = CSTATE_CLOSED;
        HTTPS_LOGI("Client closed connection, FID=%d", _socket);
        return -1;

      } else {
        // An error occured
        HTTPS_LOGE("An receive error occured, FID=%d", _socket);
        if (_connectionState == STATE_WEBSOCKET) {
          // The websocket branch of loop() still holds the handler. Report a lost client and let
          // that branch close in order, rather than freeing the handler underneath it
          _clientState = CSTATE_CLOSED;
          return -1;
        }
        _connectionState = STATE_ERROR;
        closeConnection();
        return -1;
      }
    } // buffer can read more
  }
  return isClosed() || _clientState == CSTATE_CLOSED ? -1 : 0;
}

bool HTTPConnection::canReadData() {
  return waitSocket(true, 0);
}

bool HTTPConnection::waitSocket(bool forRead, unsigned long timeoutMs) {
  if (_socket < 0) {
    return false;
  }
  fd_set sockfds;
  FD_ZERO( &sockfds );
  FD_SET(_socket, &sockfds);

  timeval timeout;
  timeout.tv_sec  = timeoutMs / 1000;
  timeout.tv_usec = (timeoutMs % 1000) * 1000;

  // As by 2017-12-14, it seems that FD_SETSIZE is defined as 0x40, but socket IDs now
  // start at 0x1000, so we need to use _socket+1 here
  return select(_socket + 1, forRead ? &sockfds : NULL, forRead ? NULL : &sockfds, NULL, &timeout) > 0;
}

size_t HTTPConnection::readBuffer(byte* buffer, size_t length) {
  updateBuffer();
  size_t bufferSize = _bufferUnusedIdx - _bufferProcessed;

  if (length > bufferSize) {
    length = bufferSize;
  }

  memcpy(buffer, _receiveBuffer + _bufferProcessed, length);
  _bufferProcessed += length;

  return length;
}

bool HTTPConnection::waitForData(unsigned long timeoutMs, unsigned long idleLimitMs) {
  if (_bufferUnusedIdx > _bufferProcessed || pendingByteCount() > 0) {
    return true;
  }
  if (isClosed() || _clientState == CSTATE_CLOSED) {
    return false;
  }
  if (millis() - _lastTransmissionTS > idleLimitMs) {
    HTTPS_LOGW("Timeout while reading the request body. FID=%d", _socket);
    return false;
  }
  // Yield the CPU until there is data (or the slice is over), instead of polling in a busy loop
  waitSocket(true, timeoutMs);
  return true;
}

size_t HTTPConnection::pendingBufferSize() {
  updateBuffer();

  return _bufferUnusedIdx - _bufferProcessed + pendingByteCount();
}

size_t HTTPConnection::pendingByteCount() {
  return 0; // FIXME: Add the value of the equivalent function of SSL_pending() here
}

/**
 * Writes the whole buffer to the non-blocking socket. Waits at most HTTPS_WRITE_TIMEOUT for the client
 * to accept more data. Returns the number of bytes written (lower than length on error or timeout).
 */
size_t HTTPConnection::writeBuffer(byte* buffer, size_t length) {
  if (_socket < 0) {
    return 0;
  }
#ifdef MSG_NOSIGNAL
  const int flags = MSG_DONTWAIT | MSG_NOSIGNAL;
#else
  const int flags = MSG_DONTWAIT;
#endif
  size_t written = 0;
  unsigned long lastProgress = millis();
  while (written < length) {
    ssize_t res = send(_socket, buffer + written, length - written, flags);
    if (res > 0) {
      written += res;
      lastProgress = millis();
      continue;
    }
    if (res < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
      unsigned long waited = millis() - lastProgress;
      if (waited >= HTTPS_WRITE_TIMEOUT) {
        HTTPS_LOGW("Write timeout. FID=%d", _socket);
        break;
      }
      waitSocket(false, HTTPS_WRITE_TIMEOUT - waited);
      continue;
    }
    break;
  }
  if (written > 0) {
    refreshTimeout();
  }
  return written;
}

bool HTTPConnection::canWriteData() {
  return waitSocket(false, 0);
}

void HTTPConnection::abortConnection() {
  // STATE_ERROR skips the TLS close notify, which is a write and could block on a stalled peer.
  // The client state is left alone: the websocket branch reads it as a lost client and would
  // call onClose() a second time
  _connectionState = STATE_ERROR;
}

int HTTPConnection::readBytesToBuffer(byte* buffer, size_t length) {
  ssize_t res = recv(_socket, buffer, length, MSG_DONTWAIT);
  if (res >= 0) {
    return (int)res;
  }
  if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
    return READ_WOULD_BLOCK;
  }
  return -1;
}

int HTTPConnection::handshakeStep() {
  // No handshake for plain HTTP
  return 1;
}

void HTTPConnection::raiseError(uint16_t code, std::string reason) {
  _connectionState = STATE_ERROR;
  std::string body = intToString(code) + " " + reason;
  std::string response;
  response.reserve(body.size() * 2 + 112);
  response += "HTTP/1.1 ";
  response += body;
  response += "\r\nConnection: close\r\nContent-Type: text/plain;charset=utf-8\r\nContent-Length: ";
  response += intToString(body.size());
  response += "\r\n\r\n";
  response += body;
  writeBuffer((byte*)response.data(), response.size());
  closeConnection();
}

void HTTPConnection::readLine(int lengthLimit) {
  // Limit + CR size
  _parserLine.text.reserve(lengthLimit+1);
  while(_bufferProcessed < _bufferUnusedIdx) {
    char newChar = _receiveBuffer[_bufferProcessed];

    if (_parserLine.text.length() && _parserLine.text.back() == '\r') {
      if (newChar != '\n') {
        // Line has not been terminated by \r\n
        HTTPS_LOGW("Line without \\r\\n (got only \\r). FID=%d", _socket);
        raiseError(400, "Bad Request");
        return;
      }
      _bufferProcessed += 1;
      _parserLine.text.resize(_parserLine.text.length()-1);
      _parserLine.parsingFinished = true;
      return;
    }

    if ( newChar == '\r') {
      _parserLine.text += newChar;
      _bufferProcessed += 1;
      // A pending CR is not content: the length check is skipped, the next iteration requires '\n'
    } else if (static_cast<unsigned char>(newChar) < 32 && newChar != 9) {
      if (newChar == '\n') {
        HTTPS_LOGW("Line without \\r\\n (got only \\n). FID=%d", _socket);
      } else {
        HTTPS_LOGW("Recieved an invalid character (%d) in headers FID=%d", (int)newChar, _socket);
      }
      raiseError(400, "Bad Request");
      return;
    } else {
      _parserLine.text += newChar;
      _bufferProcessed += 1;
      if (_parserLine.text.length() > (size_t)lengthLimit) {
        HTTPS_LOGW("Header length exceeded. FID=%d", _socket);
        raiseError(431, "Request Header Fields Too Large");
        return;
      }
    }
  }
}

/**
 * Reads a line, refilling the receive buffer as long as there is data on the socket.
 * Returns true if a complete line is in _parserLine.
 */
bool HTTPConnection::readLineRefill(int lengthLimit) {
  while (true) {
    readLine(lengthLimit);
    if (_parserLine.parsingFinished) {
      return true;
    }
    if (isClosed() || updateBuffer() <= 0) {
      return false;
    }
  }
}

/**
 * Called by the request to signal that the client has closed the connection
 */
void HTTPConnection::signalClientClose() {
  _clientState = CSTATE_CLOSED;
}

/**
 * Called by the request to signal that an error has occured
 */
void HTTPConnection::signalRequestError() {
  raiseError(400, "Bad Request");
}

/**
 * Returns the size of the response buffer
 */
size_t HTTPConnection::getCacheSize() {
  return HTTPS_KEEPALIVE_CACHESIZE;
}

byte * HTTPConnection::getResponseBuffer() {
  if (!_responseBuffer) {
    _responseBuffer.reset(new (std::nothrow) byte[HTTPS_KEEPALIVE_CACHESIZE]);
  }
  return _responseBuffer.get();
}

bool HTTPConnection::isKeepAlive() {
  return _isKeepAlive;
}

void HTTPConnection::disableKeepAlive() {
  _isKeepAlive = false;
}

/**
 * Runs one step of the handshake. Returns true if something happened.
 */
bool HTTPConnection::processHandshake() {
  int res = handshakeStep();
  if (res > 0) {
    HTTPS_LOGD("Handshake done. FID=%d", _socket);
    _connectionState = STATE_INITIAL;
    refreshTimeout();
    return true;
  }
  if (res < 0) {
    _connectionState = STATE_ERROR;
    closeConnection();
    return true;
  }
  if (millis() - _handshakeStartTS > HTTPS_HANDSHAKE_TIMEOUT) {
    HTTPS_LOGW("Handshake timeout. FID=%d", _socket);
    _connectionState = STATE_ERROR;
    closeConnection();
    return true;
  }
  return false;
}

/**
 * Parses the request line in _parserLine. Returns false (after sending an error) if it is invalid.
 */
bool HTTPConnection::parseRequestLine() {
  // Find the method
  size_t spaceAfterMethodIdx = _parserLine.text.find(' ');
  if (spaceAfterMethodIdx == std::string::npos || spaceAfterMethodIdx == 0) {
    HTTPS_LOGW("Missing space after method");
    raiseError(400, "Bad Request");
    return false;
  }
  _httpMethod.assign(_parserLine.text, 0, spaceAfterMethodIdx);

  // Find the resource string:
  size_t spaceAfterResourceIdx = _parserLine.text.find(' ', spaceAfterMethodIdx + 1);
  if (spaceAfterResourceIdx == std::string::npos) {
    HTTPS_LOGW("Missing space after resource");
    raiseError(400, "Bad Request");
    return false;
  }
  _httpResource.assign(_parserLine.text, spaceAfterMethodIdx + 1, spaceAfterResourceIdx - spaceAfterMethodIdx - 1);

  // Check the protocol version
  const char * version = _parserLine.text.c_str() + spaceAfterResourceIdx + 1;
  if (strcmp(version, "HTTP/1.1") == 0) {
    _http1_1 = true;
  } else if (strcmp(version, "HTTP/1.0") == 0) {
    _http1_1 = false;
  } else {
    HTTPS_LOGW("Unsupported protocol version: %s", version);
    raiseError(505, "HTTP Version Not Supported");
    return false;
  }
  return true;
}

/**
 * Parses the header line in _parserLine. Returns false (after sending an error) if it is invalid.
 */
bool HTTPConnection::parseHeaderLine() {
  if (++_headerCount > HTTPS_REQUEST_MAX_HEADERS) {
    HTTPS_LOGW("Too many headers. FID=%d", _socket);
    raiseError(431, "Request Header Fields Too Large");
    return false;
  }

  const std::string &line = _parserLine.text;
  size_t idxColon = line.find(':');
  if (idxColon == std::string::npos) {
    HTTPS_LOGW("Malformed request header: %s", line.c_str());
    raiseError(400, "Bad Request");
    return false;
  }
  std::string name(line, 0, idxColon);
  if (!isValidHeaderName(name)) {
    HTTPS_LOGW("Invalid header name: %s", name.c_str());
    raiseError(400, "Bad Request");
    return false;
  }

  // The value without leading and trailing whitespace (OWS: spaces and tabs)
  size_t valueStart = idxColon + 1;
  size_t valueEnd = line.size();
  while (valueStart < valueEnd && (line[valueStart] == ' ' || line[valueStart] == '\t')) {
    valueStart++;
  }
  while (valueEnd > valueStart && (line[valueEnd - 1] == ' ' || line[valueEnd - 1] == '\t')) {
    valueEnd--;
  }
  std::string value(line, valueStart, valueEnd - valueStart);

  // Different Content-Length values make the length of the body ambiguous
  if (strcasecmp(name.c_str(), "Content-Length") == 0) {
    HTTPHeader * previous = _httpHeaders.get(name);
    if (previous != NULL && previous->_value != value) {
      HTTPS_LOGW("Conflicting Content-Length headers. FID=%d", _socket);
      raiseError(400, "Bad Request");
      return false;
    }
  }

  HTTPS_LOGD("Header: %s = %s (FID=%d)", name.c_str(), value.c_str(), _socket);
  _httpHeaders.set(name, value);
  return true;
}

/**
 * Checks the headers that define the body of the request. Returns false (after sending an error) if they are invalid.
 */
bool HTTPConnection::validateRequestHeaders() {
  // Only bodies with a Content-Length are supported. Ignoring a chunked body would make the server
  // parse it as the next request
  if (_httpHeaders.get("Transfer-Encoding") != NULL) {
    HTTPS_LOGW("Transfer-Encoding is not supported. FID=%d", _socket);
    raiseError(501, "Not Implemented");
    return false;
  }

  _requestContentLength = 0;
  HTTPHeader * contentLength = _httpHeaders.get("Content-Length");
  if (contentLength != NULL) {
    uint32_t length;
    if (!parseContentLength(contentLength->_value, length)) {
      HTTPS_LOGW("Invalid Content-Length: %s", contentLength->_value.c_str());
      raiseError(400, "Bad Request");
      return false;
    }
    _requestContentLength = length;
  }
  return true;
}

void HTTPConnection::resetRequestState() {
  _parserLine.parsingFinished = false;
  _parserLine.text.clear();
  _httpHeaders.clearAll();
  _headerCount = 0;
  _requestContentLength = 0;
}

namespace {

/**
 * Runs the validation middleware, the registered middleware functions and the resource callback.
 * The "next" functions capture only two words, so std::function stores them without a heap allocation.
 */
struct RequestChain {
  HTTPRequest * req;
  HTTPResponse * res;
  HTTPSCallbackFunction * callback;
  const std::vector<const HTTPSMiddlewareFunction*> * middleware;

  void run(size_t idx) {
    if (idx == 0) {
      validationMiddleware(req, res, [this]() { run(1); });
    } else if (idx - 1 < middleware->size()) {
      (*(*middleware)[idx - 1])(req, res, [this, idx]() { run(idx + 1); });
    } else {
      callback(req, res);
    }
  }
};

}

/**
 * Handles a request whose headers have been received completely
 */
void HTTPConnection::handleRequest() {
  HTTPS_LOGD("Resolving resource...");
  ResolvedResource resolvedResource;

#if HTTPS_ENABLE_WEBSOCKETS
  // Check which kind of node we need (Websocket or regular). Without a websocket node for this path
  // the request is handled as a regular one (the upgrade request is ignored)
  bool websocketRequested = checkWebsocket();
  if (websocketRequested) {
    _resResolver->resolveNode(_httpMethod, _httpResource, resolvedResource, WEBSOCKET, &_params);
    websocketRequested = resolvedResource.didMatch() && resolvedResource.getMatchingNode()->_nodeType == WEBSOCKET;
  }
  if (!websocketRequested)
#endif
  {
    _resResolver->resolveNode(_httpMethod, _httpResource, resolvedResource, HANDLER_CALLBACK, &_params);
  }

  // Is there any match (may be the defaultNode, if it is configured)
  if (!resolvedResource.didMatch()) {
    // No match (no default route configured, nothing does match)
    HTTPS_LOGW("Could not find a matching resource");
    raiseError(404, "Not Found");
    return;
  }

  // Keep-alive: default for HTTP/1.1, on request for HTTP/1.0, never if the client sent Connection: close
  _isKeepAlive = false;
  if (resolvedResource.getMatchingNode()->_nodeType == HANDLER_CALLBACK) {
    bool close = false;
    bool keepAlive = false;
    HTTPHeader * connectionHeader = _httpHeaders.get("Connection");
    if (connectionHeader != NULL) {
      const std::string &value = connectionHeader->_value;
      size_t pos = 0;
      while (pos <= value.size()) {
        size_t end = value.find(',', pos);
        if (end == std::string::npos) {
          end = value.size();
        }
        size_t tokenStart = pos;
        size_t tokenEnd = end;
        while (tokenStart < tokenEnd && (value[tokenStart] == ' ' || value[tokenStart] == '\t')) tokenStart++;
        while (tokenEnd > tokenStart && (value[tokenEnd - 1] == ' ' || value[tokenEnd - 1] == '\t')) tokenEnd--;
        std::string token(value, tokenStart, tokenEnd - tokenStart);
        if (strcasecmp(token.c_str(), "close") == 0) {
          close = true;
        } else if (strcasecmp(token.c_str(), "keep-alive") == 0) {
          keepAlive = true;
        }
        pos = end + 1;
      }
    }
    _isKeepAlive = !close && (_http1_1 || keepAlive) && _clientState != CSTATE_CLOSED;
  }
  HTTPS_LOGD("Keep-Alive %s. FID=%d", _isKeepAlive ? "activated" : "disabled", _socket);

  // Create request context
  HTTPRequest req(
    this,
    &_httpHeaders,
    resolvedResource.getMatchingNode(),
    _httpMethod,
    &_params,
    _httpResource,
    _requestContentLength
  );
  HTTPResponse res(this);

  // Add default headers to the response
  for(const HTTPHeader &header : _defaultHeaders->getAll()) {
    res.setHeader(header._name, header._value);
  }

  // Find the request handler callback
  RequestChain chain;
  chain.req = &req;
  chain.res = &res;
#if HTTPS_ENABLE_WEBSOCKETS
  if (websocketRequested) {
    // For the websocket, we use the handshake callback defined below
    chain.callback = &handleWebsocketHandshake;
  } else
#endif
  {
    // For resource nodes, we use the callback defined by the node itself
    chain.callback = ((ResourceNode*)resolvedResource.getMatchingNode())->_callback;
  }
  chain.middleware = &_resResolver->getMiddleware();

  // Call the whole chain
  chain.run(0);
  _requestCount++;

  if (isClosed()) {
    // The handler raised an error, the connection is gone
    return;
  }

  // The callback-function should have read all of the request body.
  // However, if it does not, we need to clear the request body now,
  // because otherwise it would be parsed in the next request.
  if (!req.requestComplete()) {
    HTTPS_LOGW("Callback function did not parse full request body");
    req.discardRequestBody();
  }

#if HTTPS_ENABLE_WEBSOCKETS
  // Finally, after the handshake is done, we create the WebsocketHandler and change the internal state.
  if(websocketRequested) {
    res.finalize();
    if (isClosed()) {
      return;
    }
    _wsHandler = ((WebsocketNode*)resolvedResource.getMatchingNode())->newHandler();
    _wsHandler->initialize(this);  // make websocket with this connection
    _connectionState = STATE_WEBSOCKET;
    return;
  }
#endif

  // Handling the request is done
  HTTPS_LOGD("Handler function done, request complete");
  res.finalize();
  if (isClosed()) {
    return;
  }

  // The connection can be reused if the client wants it and the length of the response was known
  if (_isKeepAlive && res.canKeepAlive() && _clientState != CSTATE_CLOSED) {
    // Refresh the timeout for the new request
    refreshTimeout();
    resetRequestState();
    // Go back to initial state
    _connectionState = STATE_INITIAL;
  } else {
    _connectionState = STATE_BODY_FINISHED;
  }
}

bool HTTPConnection::loop() {
  bool progress = false;

  if (_connectionState == STATE_HANDSHAKE) {
    if (!processHandshake()) {
      return false;
    }
    progress = true;
    if (_connectionState != STATE_INITIAL) {
      return true;
    }
  }

  // First, update the buffer
  if (updateBuffer() > 0) {
    progress = true;
  }

  if (_clientState == CSTATE_CLOSED) {
    HTTPS_LOGI("Client closed (FID=%d, cstate=%d)", _socket, _clientState);
  }

  if (_clientState == CSTATE_CLOSED && _bufferProcessed == _bufferUnusedIdx && _connectionState < STATE_HEADERS_FINISHED) {
    closeConnection();
    return true;
  }

  if (!isClosed() && _connectionState != STATE_WEBSOCKET && _connectionState != STATE_CLOSING && isTimeoutExceeded()) {
    HTTPS_LOGI("Connection timeout. FID=%d", _socket);
    closeConnection();
    return true;
  }

  // State machine (Reading request, reading headers, ...). Consecutive states are processed in one call
  // as long as the data is there, so a request does not wait for further calls of loop()
  for (int step = 0; step < 8 && !isError(); step++) {
    int stateBefore = _connectionState;

    switch(_connectionState) {
    case STATE_INITIAL: // Read request line
      if (readLineRefill(HTTPS_REQUEST_MAX_REQUEST_LENGTH) && !isClosed()) {
        if (parseRequestLine()) {
          _parserLine.parsingFinished = false;
          _parserLine.text.clear();
          HTTPS_LOGI("Request: %s %s (FID=%d)", _httpMethod.c_str(), _httpResource.c_str(), _socket);
          _connectionState = STATE_REQUEST_FINISHED;
        }
      }
      break;

    case STATE_REQUEST_FINISHED: // Read headers
      while (!isClosed() && readLineRefill(HTTPS_REQUEST_MAX_HEADER_LENGTH) && !isClosed()) {
        if (_parserLine.text.empty()) {
          HTTPS_LOGD("Headers finished, FID=%d", _socket);
          // Break, so that the rest of the body does not get flushed through
          _parserLine.parsingFinished = false;
          if (validateRequestHeaders()) {
            _connectionState = STATE_HEADERS_FINISHED;
          }
          break;
        }
        if (!parseHeaderLine()) {
          break;
        }
        _parserLine.parsingFinished = false;
        _parserLine.text.clear();
      }
      break;

    case STATE_HEADERS_FINISHED: // Handle body
      handleRequest();
      break;

    case STATE_BODY_FINISHED: // Request is complete
      closeConnection();
      break;

    case STATE_CLOSING: // As long as we are in closing state, we call closeConnection() again and wait for it to finish or timeout
      closeConnection();
      break;

#if HTTPS_ENABLE_WEBSOCKETS
    case STATE_WEBSOCKET: // Do handling of the websocket
      refreshTimeout();  // don't timeout websocket connection
      {
        // Once the client has closed, the socket has nothing more, but frames it sent before
        // closing are still in the buffer and are handed over, one per pass
        int buffered = _bufferUnusedIdx - _bufferProcessed;
        size_t pending = (_clientState == CSTATE_CLOSED) ? (size_t)buffered : pendingBufferSize();
        if(pending > 0) {
          HTTPS_LOGD("Calling WS handler, FID=%d", _socket);
          _wsHandler->loop();
        }

        // The client is lost once it has closed and the buffer is empty or no longer shrinking
        int left = _bufferUnusedIdx - _bufferProcessed;
        bool lost = _clientState == CSTATE_CLOSED && (left == 0 || left == buffered);

        // If the client closed the connection unexpectedly
        if (lost && !_wsHandler->closed()) {
          HTTPS_LOGI("WS lost client, calling onClose, FID=%d", _socket);
          _wsHandler->onClose();
        }

        // If the handler has terminated the connection, clean up and close the socket too
        if (_wsHandler->closed() || lost) {
          HTTPS_LOGI("WS closed, freeing Handler, FID=%d", _socket);
          delete _wsHandler;
          _wsHandler = nullptr;
          if (lost) {
            // Nobody is left to read a TLS close notify, and that write could block
            _connectionState = STATE_ERROR;
          } else if (_connectionState != STATE_ERROR) {
            _connectionState = STATE_CLOSING;
          }
        }
      }
      break;
#endif
    default:;
    }

    if (_connectionState == stateBefore || isClosed() || _connectionState == STATE_WEBSOCKET) {
      break;
    }
    progress = true;
  }

  return progress || isClosed();
}


#if HTTPS_ENABLE_WEBSOCKETS
bool HTTPConnection::checkWebsocket() {
  // Cheap check first: almost no request has an Upgrade header
  if (_httpMethod != "GET" || _httpHeaders.get("Upgrade") == NULL) {
    return false;
  }
  if(!_httpHeaders.getValue("Host").empty() &&
      _httpHeaders.getValue("Upgrade") == "websocket" &&
      _httpHeaders.getValue("Connection").find("Upgrade") != std::string::npos &&
     !_httpHeaders.getValue("Sec-WebSocket-Key").empty() &&
      _httpHeaders.getValue("Sec-WebSocket-Version") == "13") {

      HTTPS_LOGI("Upgrading to WS, FID=%d", _socket);
      return true;
  } else
      return false;
}
#endif

/**
 * Middleware function that handles the validation of parameters
 */
void validationMiddleware(HTTPRequest * req, HTTPResponse * res, std::function<void()> next) {
  bool valid = true;
  // Get the matched node
  HTTPNode * node = req->getResolvedNode();
  // Get the parameters
  ResourceParameters * params = req->getParams();

  // Iterate over the validators and run them
  std::vector<HTTPValidator*> * validators = node->getValidators();
  for(std::vector<HTTPValidator*>::iterator validator = validators->begin(); valid && validator != validators->end(); ++validator) {
    std::string param;
    if (params->getPathParameter((*validator)->_idx, param)) {
      valid = ((*validator)->_validatorFunction)(param);
    } else {
      valid = false;
    }
  }

  if (valid) {
    next();
  } else {
    res->setStatusCode(400);
    res->setStatusText("Bad Request");
    res->print("400 Bad Request");
  }
}

#if HTTPS_ENABLE_WEBSOCKETS
/**
 * Handler function for the websocket handshake. Will be used by HTTPConnection if a websocket is detected
 */
void handleWebsocketHandshake(HTTPRequest * req, HTTPResponse * res) {
  res->setStatusCode(101);
  res->setStatusText("Switching Protocols");
  res->setHeader("Upgrade", "websocket");
  res->setHeader("Connection", "Upgrade");
  res->setHeader("Sec-WebSocket-Accept", websocketKeyResponseHash(req->getHeader("Sec-WebSocket-Key")));
  res->print("");
}

/**
 * Function used to compute the value of the Sec-WebSocket-Accept during Websocket handshake
 */
std::string websocketKeyResponseHash(std::string const &key) {
  std::string newKey = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  uint8_t shaData[HTTPS_SHA1_LENGTH];
  esp_sha(SHA1, (uint8_t*)newKey.data(), newKey.length(), shaData);

  // Get output size required for base64 representation
  size_t b64BufferSize = 0;
  mbedtls_base64_encode(nullptr, 0, &b64BufferSize, (const unsigned char*)shaData, HTTPS_SHA1_LENGTH);

  // Do the real encoding
  unsigned char bufferOut[b64BufferSize];
  size_t bytesEncoded = 0;
  int res = mbedtls_base64_encode(
    bufferOut,
    b64BufferSize,
    &bytesEncoded,
    (const unsigned char*)shaData,
    HTTPS_SHA1_LENGTH
  );

  // Check result and return the encoded string
  if (res != 0) {
    return std::string();
  }
  return std::string((char*)bufferOut, bytesEncoded);
} // WebsocketKeyResponseHash
#endif

} /* namespace httpsserver */
