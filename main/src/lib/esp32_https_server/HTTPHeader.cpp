#include "HTTPHeader.hpp"

#include <cctype>
#include <cstring>

namespace httpsserver {

HTTPHeader::HTTPHeader(const std::string &name, const std::string &value):
  _name(normalizeHeaderName(name)),
  _value(value) {
    
}

HTTPHeader::~HTTPHeader() {

}

std::string HTTPHeader::print() {
  return _name + ": " + _value;
}

std::string normalizeHeaderName(std::string const &name) {
  // Plain <cctype> on purpose: std::locale and streams add over 100 KB to the binary
  std::string result = name;
  bool upper = true;
  for (char &c : result) {
    unsigned char original = c;
    if (upper) {
      c = toupper(original);
      upper = false;
    } else {
      c = tolower(original);
      if (!isalnum(original)) {
        upper = true;
      }
    }
  }
  return result;
}

bool isValidHeaderName(std::string const &name) {
  if (name.empty()) {
    return false;
  }
  for (unsigned char c : name) {
    if (isalnum(c)) {
      continue;
    }
    if (strchr("!#$%&'*+-.^_`|~", c) == NULL || c == 0) {
      return false;
    }
  }
  return true;
}

bool isValidHeaderValue(std::string const &value) {
  for (char c : value) {
    if (c == '\r' || c == '\n' || c == '\0') {
      return false;
    }
  }
  return true;
}

} /* namespace httpsserver */
