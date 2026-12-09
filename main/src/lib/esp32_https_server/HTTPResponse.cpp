#include "HTTPResponse.hpp"

#include <Arduino.h>
#include <cstring>
#include <strings.h>
#include "lwip/sockets.h"

namespace httpsserver {

HTTPResponse::HTTPResponse(ConnectionContext * con):
  _con(con),
  _headers((size_t)-1, 8) {

  // Default status code is 200 OK
  _statusCode = 200;
  _statusText = "OK";
  _headerWritten = false;
  _isError = false;
  _bodyWritten = 0;
  _announcedLength = -1;
  _connectionClose = false;

  _responseCache = con->getResponseBuffer();
  _responseCacheSize = _responseCache != NULL ? con->getCacheSize() : 0;
  _responseCachePointer = 0;
}

HTTPResponse::~HTTPResponse() {
}

void HTTPResponse::setStatusCode(uint16_t statusCode) {
  _statusCode = statusCode;
}

void HTTPResponse::setStatusText(std::string const &statusText) {
  _statusText = statusText;
}

uint16_t HTTPResponse::getStatusCode() {
  return _statusCode;
}

std::string HTTPResponse::getStatusText() {
  return _statusText;
}

void HTTPResponse::setHeader(std::string const &name, std::string const &value) {
  if (!isValidHeaderName(name) || !isValidHeaderValue(value)) {
    HTTPS_LOGE("Invalid response header refused: %s", name.c_str());
    return;
  }
  _headers.set(name, value);
}

std::string HTTPResponse::getHeader(std::string const &name) {
  HTTPHeader * h = _headers.get(name);
  if (h != NULL) {
    return h->_value;
  } else {
    return std::string();
  }
}

bool HTTPResponse::isHeaderWritten() {
  return _headerWritten;
}

bool HTTPResponse::isResponseBuffered() {
  return !_headerWritten && _responseCache != NULL;
}

/**
 * Responses with these status codes never have a body (RFC 9110, 6.4.1)
 */
bool HTTPResponse::hasBody() {
  return !(_statusCode < 200 || _statusCode == 204 || _statusCode == 304);
}

void HTTPResponse::finalize() {
  if (_isError) {
    return;
  }
  if (!_headerWritten) {
    // The whole response is in the buffer (or nothing has been written at all): its length is known
    sendHeader(true);
  }
  flushOut();
}

bool HTTPResponse::canKeepAlive() {
  if (_isError || !_headerWritten || _connectionClose) {
    return false;
  }
  if (!hasBody()) {
    return _bodyWritten == 0;
  }
  return _announcedLength >= 0 && (uint64_t)_announcedLength == _bodyWritten;
}

/**
 * Writes a string to the response. May be called several times.
 */
void HTTPResponse::printStd(const std::string &str) {
  write((uint8_t*)str.c_str(), str.length());
}

/**
 * Writes bytes to the response. May be called several times.
 */
size_t HTTPResponse::write(const uint8_t *buffer, size_t size) {
  if (_isError) {
    return 0;
  }
  if (!_headerWritten) {
    if (_responseCache != NULL && size <= _responseCacheSize - _responseCachePointer) {
      // Still collecting the whole response
      memcpy(_responseCache + _responseCachePointer, buffer, size);
      _responseCachePointer += size;
      _bodyWritten += size;
      return size;
    }
    // The response does not fit: send the headers (and what was collected so far) and stream the rest
    if (!sendHeader(false)) {
      return 0;
    }
  }
  if (!writeOut(buffer, size)) {
    return 0;
  }
  _bodyWritten += size;
  return size;
}

/**
 * Writes a single byte to the response.
 */
size_t HTTPResponse::write(uint8_t b) {
  return write(&b, 1);
}

/**
 * Sends the status line and the headers, followed by the body collected in the buffer.
 * complete: the whole body is in the buffer, so its length is known
 */
bool HTTPResponse::sendHeader(bool complete) {
  if (_headerWritten) {
    return true;
  }
  _headerWritten = true;

  // Framing of the body
  if (!hasBody()) {
    _announcedLength = 0;
  } else if (complete) {
    _announcedLength = _responseCachePointer;
    _headers.set("Content-Length", intToString(_responseCachePointer));
  } else {
    HTTPHeader * contentLength = _headers.get("Content-Length");
    uint32_t length;
    if (contentLength != NULL && parseContentLength(contentLength->_value, length)) {
      _announcedLength = length;
    } else {
      _announcedLength = -1;
    }
  }

  // Connection header: keep the connection only if the length of the body is known
  HTTPHeader * connection = _headers.get("Connection");
  if (connection != NULL) {
    _connectionClose = strcasecmp(connection->_value.c_str(), "close") == 0;
  } else {
    _connectionClose = !_con->isKeepAlive() || _announcedLength < 0;
    _headers.set("Connection", _connectionClose ? "close" : "keep-alive");
  }
  if (_connectionClose) {
    _con->disableKeepAlive();
  }

  // Status line, like: "HTTP/1.1 200 OK\r\n", then each header, like: "Host: myEsp32\r\n"
  std::string head;
  size_t headLength = 32 + _statusText.size();
  for (const HTTPHeader &header : _headers.getAll()) {
    headLength += header._name.size() + header._value.size() + 4;
  }
  head.reserve(headLength);
  head += "HTTP/1.1 ";
  head += intToString(_statusCode);
  head += ' ';
  head += _statusText;
  head += "\r\n";
  for (const HTTPHeader &header : _headers.getAll()) {
    head += header._name;
    head += ": ";
    head += header._value;
    head += "\r\n";
  }
  head += "\r\n";

  // The buffer holds the collected body: put the headers in front of it if they fit, otherwise send them first
  size_t bodyLength = _responseCachePointer;
  if (_responseCache != NULL && head.size() + bodyLength <= _responseCacheSize) {
    memmove(_responseCache + head.size(), _responseCache, bodyLength);
    memcpy(_responseCache, head.data(), head.size());
    _responseCachePointer = head.size() + bodyLength;
    return true;
  }
  return sendRaw(head.data(), head.size());
}

/**
 * This method can be called to cancel the ongoing transmission and send the error page (if possible)
 */
void HTTPResponse::error() {
  if (_isError) {
    return;
  }
  _isError = true;
  if (_headerWritten) {
    // A part of the response has been sent already, the connection can only be dropped
    _con->abortConnection();
  } else {
    _con->signalRequestError();
  }
}

/**
 * Writes the data through the response buffer (small writes are joined)
 */
bool HTTPResponse::writeOut(const void * data, size_t length) {
  if (_responseCache == NULL) {
    return sendRaw(data, length);
  }
  if (length <= _responseCacheSize - _responseCachePointer) {
    memcpy(_responseCache + _responseCachePointer, data, length);
    _responseCachePointer += length;
    return true;
  }
  if (!flushOut()) {
    return false;
  }
  if (length >= _responseCacheSize) {
    return sendRaw(data, length);
  }
  memcpy(_responseCache, data, length);
  _responseCachePointer = length;
  return true;
}

bool HTTPResponse::flushOut() {
  if (_responseCachePointer == 0) {
    return true;
  }
  size_t length = _responseCachePointer;
  _responseCachePointer = 0;
  return sendRaw(_responseCache, length);
}

bool HTTPResponse::sendRaw(const void * data, size_t length) {
  if (_isError) {
    return false;
  }
  if (length == 0) {
    return true;
  }
  if (_con->writeBuffer((byte*)data, length) != length) {
    HTTPS_LOGW("Response write failed, dropping the connection");
    _isError = true;
    _con->abortConnection();
    return false;
  }
  return true;
}

} /* namespace httpsserver */
