#include "HTTPRequest.hpp"

namespace httpsserver {

HTTPRequest::HTTPRequest(
    ConnectionContext * con,
    HTTPHeaders * headers,
    HTTPNode * resolvedNode,
    const std::string &method,
    ResourceParameters * params,
    const std::string &requestString,
    size_t contentLength):
  _con(con),
  _headers(headers),
  _resolvedNode(resolvedNode),
  _method(method),
  _params(params),
  _requestString(requestString),
  _remainingContent(contentLength),
  _aborted(false),
  _bodyTimeout(HTTPS_CONNECTION_TIMEOUT) {
}

void HTTPRequest::setBodyTimeout(unsigned long timeoutMs) {
  _bodyTimeout = timeoutMs;
}

HTTPRequest::~HTTPRequest() {
}


ResourceParameters * HTTPRequest::getParams() {
  return _params;
}

HTTPHeaders * HTTPRequest::getHTTPHeaders() {
  return _headers;
}

std::string HTTPRequest::getHeader(std::string const &name) {
  HTTPHeader * h = _headers->get(name);
  if (h != NULL) {
    return h->_value;
  } else {
    return std::string();
  }
}

void HTTPRequest::setHeader(std::string const &name, std::string const &value) {
  _headers->set(new HTTPHeader(name, value));
}

HTTPNode * HTTPRequest::getResolvedNode() {
  return _resolvedNode;
}

IPAddress HTTPRequest::getClientIP() {
  return _con->getClientIP();
}

size_t HTTPRequest::readBytes(byte * buffer, size_t length) {
  // Limit reading to content length
  if (length > _remainingContent) {
    length = _remainingContent;
  }
  if (length == 0) {
    return 0;
  }

  size_t bytesRead = _con->readBuffer(buffer, length);
  if (bytesRead == 0 && !_con->waitForData(HTTPS_BODY_WAIT_SLICE, _bodyTimeout)) {
    // Nothing more will arrive: end the body here instead of letting the caller wait forever
    HTTPS_LOGW("Request body incomplete, %u bytes missing", (unsigned)_remainingContent);
    _aborted = true;
    _remainingContent = 0;
    _con->disableKeepAlive();
  }
  _remainingContent -= bytesRead;

  return bytesRead;
}

size_t HTTPRequest::readChars(char * buffer, size_t length) {
  return readBytes((byte*)buffer, length);
}

size_t HTTPRequest::getContentLength() {
  return _remainingContent;
}

std::string HTTPRequest::getRequestString() {
  return _requestString;
}

std::string HTTPRequest::getMethod() {
  return _method;
}

std::string HTTPRequest::getTag() {
  return _resolvedNode->_tag;
}

bool HTTPRequest::requestComplete() {
  return _remainingContent == 0;
}

bool HTTPRequest::requestAborted() {
  return _aborted;
}

/**
 * This function will drop whatever is remaining of the request body.
 * A body longer than HTTPS_DISCARD_BODY_LIMIT is not read, the connection is closed after the response instead.
 */
void HTTPRequest::discardRequestBody() {
  if (_remainingContent > HTTPS_DISCARD_BODY_LIMIT) {
    _con->disableKeepAlive();
    _aborted = true;
    _remainingContent = 0;
    return;
  }
  byte buf[128];
  while(!requestComplete()) {
    readBytes(buf, sizeof(buf));
  }
}

std::string HTTPRequest::getBasicAuthUser() {
  std::string token = decodeBasicAuthToken();
  size_t splitpoint = token.find(":");
  if (splitpoint != std::string::npos && splitpoint > 0) {
    return token.substr(0, splitpoint);
  } else {
    return std::string();
  }
}

std::string HTTPRequest::getBasicAuthPassword() {
  std::string token = decodeBasicAuthToken();
  size_t splitpoint = token.find(":");
  if (splitpoint != std::string::npos && splitpoint > 0) {
    return token.substr(splitpoint+1);
  } else {
    return std::string();
  }
}

std::string HTTPRequest::decodeBasicAuthToken() {
  std::string basicAuthString = getHeader("Authorization");
  // Get the length of the token
  size_t sourceLength = basicAuthString.length();
  // Only handle basic auth tokens
  if (basicAuthString.substr(0, 6) != "Basic ") {
    return std::string();
  }
  // If the token is too long, skip
  if (sourceLength > 100) {
    return std::string();
  } else {
    // Try to decode. As we are using mbedtls anyway, we can use that function
    unsigned char * bufOut = new unsigned char[basicAuthString.length()];
    size_t outputLength = 0;
    int res = mbedtls_base64_decode(
        bufOut,
        sourceLength,
        &outputLength,
        ((const unsigned char *)basicAuthString.substr(6).c_str()), // Strip "Basic "
        sourceLength - 6 // Strip "Basic "
    );
    // Failure of decoding
    if (res != 0) {
      delete[] bufOut;
      return std::string();
    }
    std::string tokenRes = std::string((char*)bufOut, outputLength);
    delete[] bufOut;
    return tokenRes;
  }
}

bool HTTPRequest::isSecure() {
  return _con->isSecure();
}


void HTTPRequest::setWebsocketHandler(WebsocketHandler *wsHandler) {
  _con->setWebsocketHandler(wsHandler);
}

} /* namespace httpsserver */
