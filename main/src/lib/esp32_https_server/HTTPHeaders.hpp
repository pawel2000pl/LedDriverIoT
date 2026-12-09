#ifndef SRC_HTTPHEADERS_HPP_
#define SRC_HTTPHEADERS_HPP_

#include <string>
// Arduino declares it's own min max, incompatible with the stl...
#undef min
#undef max
#include <vector>

#include "HTTPSServerConstants.hpp"
#include "HTTPHeader.hpp"

namespace httpsserver {

/**
 * \brief Groups and manages a set of HTTPHeader instances
 *
 * Headers are stored by value; the storage is kept between requests (clearAll() does not free it).
 */
class HTTPHeaders {
public:
  /** limit: maximum number of different headers, set() refuses more; reserved: initial capacity */
  HTTPHeaders(size_t limit = HTTPS_REQUEST_MAX_HEADERS, size_t reserved = HTTPS_REQUEST_MAX_HEADERS);
  virtual ~HTTPHeaders();

  // The headers are owned by this object
  HTTPHeaders(const HTTPHeaders &) = delete;
  HTTPHeaders &operator=(const HTTPHeaders &) = delete;

  /** The returned pointer is valid until the next call to set() or clearAll() */
  HTTPHeader * get(std::string const &name);
  std::string getValue(std::string const &name);
  /** Sets (or replaces) a header. Returns false if the limit was reached and the header was not added */
  bool set(std::string const &name, std::string const &value);
  /** Legacy interface: copies the header and deletes the object */
  void set(HTTPHeader * header);

  const std::vector<HTTPHeader> & getAll() const;
  size_t size() const;

  void clearAll();

private:
  std::vector<HTTPHeader> _headers;
  size_t _limit;
};

} /* namespace httpsserver */

#endif /* SRC_HTTPHEADERS_HPP_ */
