#pragma once
// Root certificates for the uploads and the firmware update. Each upload connection loads only the root its site uses
// (every root loaded costs RAM during the handshake); the full set is the fallback when that fails, e.g. after a change
// of provider. The full sets are put together when needed: only in upload / update mode, without Bluetooth.
#include <Arduino.h>

// Strava, Telegram: GoDaddy (RSA-4096 chain: only in upload mode). intervals.icu, Runalyze: Google Trust Services.
// ntfy.sh: Let's Encrypt ECDSA (ISRG Root X2). SportTracks: Amazon. Smashrun: Let's Encrypt RSA (ISRG Root X1).
// Pushover: DigiCert.
extern const char kCaGoDaddyG2[], kCaGtsR4[], kCaIsrgX2[], kCaIsrgX1[], kCaAmazon1[], kCaDigicertG2[];

extern const char* const kUploadRoots[];  // any other site (webhook, self-hosted ntfy)
// github.com / api.github.com send an ECC (USERTrust ECC, Sectigo E46) or an RSA chain (USERTrust RSA, Sectigo R46);
// release-assets.githubusercontent.com uses ISRG.
extern const char* const kUpdateRoots[];
String caBundle(const char* const* roots);
