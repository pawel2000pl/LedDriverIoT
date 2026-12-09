#ifndef SRC_UTIL_HPP_
#define SRC_UTIL_HPP_

#include <Arduino.h>

#include <cmath>
#include <string>

namespace httpsserver {

/**
 * \brief **Utility function**: Parse an unsigned integer from a string
 * 
 * The second parameter can be used to define the maximum value that is acceptable
 */
uint32_t parseUInt(std::string const &s, uint32_t max = 0xffffffff);

/**
 * \brief **Utility function**: Parse a signed integer from a string
 */
int32_t parseInt(std::string const &s);

/**
 * \brief **Utility function**: Transform an int to a std::string
 */
std::string intToString(int i);

/**
 * \brief **Utility function**: Strict parser for a Content-Length value
 *
 * Accepts only decimal digits (no sign, no spaces, no trailing characters) that fit in uint32_t.
 * Returns false for an invalid value.
 */
bool parseContentLength(std::string const &s, uint32_t &value);

}

/**
 * \brief **Utility function**: Removes URL encoding from the string (e.g. %20 -> space, + -> space)
 *
 * Invalid or incomplete escapes and %00 are kept as they are.
 */
std::string urlDecode(std::string input);

#endif /* SRC_UTIL_HPP_ */
