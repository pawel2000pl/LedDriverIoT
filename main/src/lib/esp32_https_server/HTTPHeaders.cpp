#include "HTTPHeaders.hpp"

namespace httpsserver {

HTTPHeaders::HTTPHeaders(size_t limit, size_t reserved):
  _limit(limit) {
  _headers.reserve(reserved < limit ? reserved : limit);
}

HTTPHeaders::~HTTPHeaders() {
}

HTTPHeader * HTTPHeaders::get(std::string const &name) {
  std::string normalizedName = normalizeHeaderName(name);
  for(HTTPHeader &header : _headers) {
    if (header._name == normalizedName) {
      return &header;
    }
  }
  return NULL;
}

std::string HTTPHeaders::getValue(std::string const &name) {
  HTTPHeader * header = get(name);
  return header != NULL ? header->_value : std::string();
}

bool HTTPHeaders::set(std::string const &name, std::string const &value) {
  std::string normalizedName = normalizeHeaderName(name);
  for(HTTPHeader &header : _headers) {
    if (header._name == normalizedName) {
      header._value = value;
      return true;
    }
  }
  if (_headers.size() >= _limit) {
    return false;
  }
  _headers.emplace_back(normalizedName, value);
  return true;
}

void HTTPHeaders::set(HTTPHeader * header) {
  set(header->_name, header->_value);
  delete header;
}

const std::vector<HTTPHeader> & HTTPHeaders::getAll() const {
  return _headers;
}

size_t HTTPHeaders::size() const {
  return _headers.size();
}

/**
 * Deletes all headers (the capacity is kept for the next request)
 */
void HTTPHeaders::clearAll() {
  _headers.clear();
}

} /* namespace httpsserver */
