#include "core/client_certificate.h"

namespace birch::core {

bool NeedsClientCertificate(int net_error, bool asked) {
  switch (net_error) {
    case -110:  // SSL_CLIENT_AUTH_CERT_NEEDED
    case -117:  // BAD_SSL_CLIENT_AUTH_CERT
    case -134:  // SSL_CLIENT_AUTH_PRIVATE_KEY_ACCESS_DENIED
    case -135:  // SSL_CLIENT_AUTH_CERT_NO_PRIVATE_KEY
    case -141:  // SSL_CLIENT_AUTH_SIGNATURE_FAILED
    case -164:  // SSL_CLIENT_AUTH_CERT_BAD_FORMAT
    case -177:  // SSL_CLIENT_AUTH_NO_COMMON_ALGORITHMS
      return true;
    case -15:   // SOCKET_NOT_CONNECTED: TLS 1.3 servers hang up after the greeting
    case -100:  // CONNECTION_CLOSED
    case -101:  // CONNECTION_RESET
    case -107:  // SSL_PROTOCOL_ERROR
    case -324:  // EMPTY_RESPONSE
      return asked;
    default:
      return false;
  }
}

}  // namespace birch::core
