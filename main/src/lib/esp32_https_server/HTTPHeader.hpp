#ifndef SRC_HTTPHEADER_HPP_
#define SRC_HTTPHEADER_HPP_
#include <Arduino.h>

#include <string>

namespace httpsserver {

/**
 * \brief Represents a single name/value pair of an HTTP header
 */
class HTTPHeader {
public:
  HTTPHeader(const std::string &name, const std::string &value);
  virtual ~HTTPHeader();
  // Not const, so that HTTPHeaders can store headers by value (and reuse the storage between requests)
  std::string _name;
  std::string _value;
  std::string print();
};

/**
 * \brief Normalizes case in header names
 * 
 * It converts the first letter and every letter after a non-alnum character
 * to uppercase. For example, "content-length" becomes "Content-Length" and
 * "HOST" becomes "Host".
 */
std::string normalizeHeaderName(std::string const &name);

/**
 * \brief True if the name is a valid header field name (RFC 9110 token)
 */
bool isValidHeaderName(std::string const &name);

/**
 * \brief True if the value can be sent in a header (no CR, LF or NUL)
 */
bool isValidHeaderValue(std::string const &value);

} /* namespace httpsserver */

#endif /* SRC_HTTPHEADER_HPP_ */
