#include "HTTPSServer.hpp"

#ifdef HTTPS_MBEDTLS_PSA
#include <psa/crypto.h>
#endif

namespace httpsserver {


HTTPSServer::HTTPSServer(SSLCert * cert, const uint16_t port, const uint8_t maxConnections, const in_addr_t bindAddress):
  HTTPServer(port, maxConnections, bindAddress),
  _cert(cert) {

  // Configure runtime data
  mbedtls_ssl_config_init(&_ssl_config);
  mbedtls_x509_crt_init(&_ssl_cert);
  mbedtls_pk_init(&_ssl_pk);
  _ssl_configured = false;
#ifdef HTTPS_SESSION_TICKETS
  mbedtls_ssl_ticket_init(&_ssl_ticket);
  _ssl_ticket_ready = false;
#endif
#ifndef HTTPS_MBEDTLS_PSA
  mbedtls_entropy_init(&_ssl_entropy);
  mbedtls_ctr_drbg_init(&_ssl_ctr_drbg);

  mbedtls_ctr_drbg_seed(&_ssl_ctr_drbg, mbedtls_entropy_func, &_ssl_entropy, nullptr, 0);
#endif
  // Mbed TLS 4.x: no cryptographic operations here - this object may be constructed
  // statically, before PSA Crypto is initialized. psa_crypto_init() is called in setupSocket().
}

HTTPSServer::~HTTPSServer() {

#ifdef HTTPS_SESSION_TICKETS
  mbedtls_ssl_ticket_free(&_ssl_ticket);
#endif
#ifndef HTTPS_MBEDTLS_PSA
  mbedtls_ctr_drbg_free(&_ssl_ctr_drbg);
  mbedtls_entropy_free(&_ssl_entropy);
#endif
  mbedtls_pk_free(&_ssl_pk);
  mbedtls_x509_crt_free(&_ssl_cert);
  mbedtls_ssl_config_free(&_ssl_config);
}

/**
 * This method starts the server and begins to listen on the port
 */
uint8_t HTTPSServer::setupSocket() {
  if (isRunning()) {
    return 1;
  }

#ifdef HTTPS_MBEDTLS_PSA
  // Required before parsing keys/certificates or performing a handshake.
  // ESP-IDF normally initializes PSA at startup; calling it again is harmless.
  if (psa_crypto_init() != PSA_SUCCESS) {
    Serial.println("PSA crypto initialization failed");
    return 0;
  }
#endif

  // A restarted server (start() after stop()) configures everything again: mbedtls_ssl_conf_own_cert() and
  // mbedtls_x509_crt_parse() would otherwise add a second certificate, and the certificate may have changed
  if (_ssl_configured) {
    mbedtls_ssl_config_free(&_ssl_config);
    mbedtls_x509_crt_free(&_ssl_cert);
    mbedtls_pk_free(&_ssl_pk);
    mbedtls_ssl_config_init(&_ssl_config);
    mbedtls_x509_crt_init(&_ssl_cert);
    mbedtls_pk_init(&_ssl_pk);
  }
  _ssl_configured = true;

  int res = mbedtls_ssl_config_defaults(&_ssl_config,
    MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
  if (res != 0) {
    Serial.println("Setting SSL default config failed");
    return 0;
  }
#ifndef HTTPS_MBEDTLS_PSA
  mbedtls_ssl_conf_rng(&_ssl_config, mbedtls_ctr_drbg_random, &_ssl_ctr_drbg);
#endif
  setupSessionTickets();

  if (setupCert() != 0) {
    Serial.println("setupCert failed");
    return 0;
  }

  if (!HTTPServer::setupSocket()) {
    Serial.println("setupSockets failed");
    return 0;
  }

  return 1;
}

void HTTPSServer::teardownSocket() {

  HTTPServer::teardownSocket();
}

/**
 * Enables TLS session tickets (the key is generated once and kept while the server object exists)
 */
void HTTPSServer::setupSessionTickets() {
#if defined(HTTPS_SESSION_TICKETS) && HTTPS_SESSION_TICKET_LIFETIME > 0
  if (!_ssl_ticket_ready) {
#ifdef HTTPS_MBEDTLS_PSA
    int res = mbedtls_ssl_ticket_setup(&_ssl_ticket, PSA_ALG_GCM, PSA_KEY_TYPE_AES, 256, HTTPS_SESSION_TICKET_LIFETIME);
#else
    int res = mbedtls_ssl_ticket_setup(&_ssl_ticket, mbedtls_ctr_drbg_random, &_ssl_ctr_drbg,
                                       MBEDTLS_CIPHER_AES_256_GCM, HTTPS_SESSION_TICKET_LIFETIME);
#endif
    _ssl_ticket_ready = res == 0;
    if (!_ssl_ticket_ready) {
      HTTPS_LOGW("Session tickets disabled, setup failed (-0x%04x)", (unsigned)-res);
    }
  }
  if (_ssl_ticket_ready) {
    mbedtls_ssl_conf_session_tickets_cb(&_ssl_config, mbedtls_ssl_ticket_write, mbedtls_ssl_ticket_parse, &_ssl_ticket);
  }
#endif
}

int HTTPSServer::createConnection(int idx) {
  HTTPSConnection * newConnection = new HTTPSConnection(this);
  _connections[idx] = newConnection;
  return newConnection->initialize(_socket, &_ssl_config, &_defaultHeaders);
}

/**
 * This method configures the certificate and private key for the given
 * ssl context
 */
int HTTPSServer::setupCert() {
  int res = 0;

  res = mbedtls_x509_crt_parse(&_ssl_cert, _cert->getCertData(), _cert->getCertLength());
  if (res != 0) {
    return res;
  }

#if defined(HTTPS_MBEDTLS_PSA)
  res = mbedtls_pk_parse_key(&_ssl_pk, _cert->getPKData(), _cert->getPKLength(), nullptr, 0);
#elif ESP_IDF_VERSION_MAJOR > 4
  res = mbedtls_pk_parse_key(&_ssl_pk, _cert->getPKData(), _cert->getPKLength(), nullptr, 0,
                             mbedtls_ctr_drbg_random, &_ssl_ctr_drbg);
#else
  res = mbedtls_pk_parse_key(&_ssl_pk, _cert->getPKData(), _cert->getPKLength(), nullptr, 0);
#endif
  if (res != 0) {
    return res;
  }

  return mbedtls_ssl_conf_own_cert(&_ssl_config, &_ssl_cert, &_ssl_pk);
}

} /* namespace httpsserver */
