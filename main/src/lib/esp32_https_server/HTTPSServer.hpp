#ifndef SRC_HTTPSSERVER_HPP_
#define SRC_HTTPSSERVER_HPP_

// Standard library
#include <string>

// Arduino stuff
#include <Arduino.h>

// Required for SSL
#include "mbedtls/ssl.h"
#include "mbedtls/ssl_ciphersuites.h"
#if defined(MBEDTLS_SSL_TICKET_C) && defined(MBEDTLS_SSL_SESSION_TICKETS)
#include "mbedtls/ssl_ticket.h"
#define HTTPS_SESSION_TICKETS 1
#endif
#undef read

// Internal includes
#include "HTTPServer.hpp"
#include "HTTPSServerConstants.hpp"
#include "HTTPHeaders.hpp"
#include "HTTPHeader.hpp"
#include "ResourceNode.hpp"
#include "ResourceResolver.hpp"
#include "ResolvedResource.hpp"
#include "HTTPSConnection.hpp"
#include "SSLCert.hpp"

namespace httpsserver {

/**
 * \brief Main implementation of the HTTP Server with TLS support. Use HTTPServer for plain HTTP
 */
class HTTPSServer : public HTTPServer {
public:
  HTTPSServer(SSLCert * cert, const uint16_t portHTTPS = 443, const uint8_t maxConnections = 4, const in_addr_t bindAddress = 0);
  virtual ~HTTPSServer();

private:
  // Static configuration. Port, keys, etc. ====================
  // Certificate that should be used (includes private key)
  SSLCert * _cert;
 
  //// Runtime data ============================================
#ifndef HTTPS_MBEDTLS_PSA
  // Mbed TLS 4.x uses the PSA random generator internally, no RNG context is needed
  mbedtls_entropy_context _ssl_entropy;
  mbedtls_ctr_drbg_context _ssl_ctr_drbg;
#endif
  mbedtls_ssl_config _ssl_config;
  mbedtls_x509_crt _ssl_cert;
  mbedtls_pk_context _ssl_pk;
#ifdef HTTPS_SESSION_TICKETS
  // Session tickets let a client resume a session without a full handshake (no RSA / ECDHE operations)
  mbedtls_ssl_ticket_context _ssl_ticket;
  bool _ssl_ticket_ready;
#endif
  // setupSocket() has configured _ssl_config, _ssl_cert and _ssl_pk before (start() after stop())
  bool _ssl_configured;

  // Status of the server: Are we running, or not?

  // Setup functions
  virtual uint8_t setupSocket();
  virtual void teardownSocket();
  int setupCert();
  void setupSessionTickets();

  // Helper functions
  virtual int createConnection(int idx);
};

} /* namespace httpsserver */

#endif /* SRC_HTTPSSERVER_HPP_ */
