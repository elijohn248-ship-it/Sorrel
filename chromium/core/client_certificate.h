// Was a page refused because the site wanted a certificate (often from a
// smartcard) that it didn't get? The Mac's WebHost.needsCertificate, with
// Chromium's error codes.
#ifndef BIRCH_CORE_CLIENT_CERTIFICATE_H_
#define BIRCH_CORE_CLIENT_CERTIFICATE_H_

namespace birch::core {

// |net_error|: the load's error. |asked|: this same site asked for a
// certificate while the page was opening. A plainly ended connection counts
// only then.
bool NeedsClientCertificate(int net_error, bool asked);

}  // namespace birch::core

#endif  // BIRCH_CORE_CLIENT_CERTIFICATE_H_
