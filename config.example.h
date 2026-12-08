#pragma once

// Copy this file to config.h and fill in the placeholders.
// config.h is gitignored. Do not commit real Wi-Fi credentials or the API key.

#define WIFI_SSID "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"

// Live endpoint. public_html is the web root on the server, so this URL
// serves public_html/post-sensor.php.
#define SERVER_URL "https://YOUR_SERVER_HOST/post-sensor.php"

// Must match api_key in the server's config/config.php.
#define API_KEY "YOUR_API_KEY"

// PEM CA certificate used to verify the server. One string, with \n between
// lines. Preferred over a fingerprint, because a leaf fingerprint breaks
// when the certificate is renewed. Leave empty to use the fingerprint.
#define SERVER_TLS_CA_PEM ""

// SHA1 of the server certificate: 20 hex bytes, separated by spaces or colons.
// Used only when SERVER_TLS_CA_PEM is empty.
// Example: "AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD"
#define SERVER_TLS_FINGERPRINT ""

// Uncomment only for a bench test. The sketch then calls setInsecure(),
// prints a warning, and compiles with a #warning. Do not ship this.
// #define ALLOW_INSECURE_TLS

// Uncomment only on the bench, with the pump and solenoid disconnected.
// setup() hangs so the watchdog resets the chip. Confirm the relay stays OFF.
// #define FORCE_WDT_HANG
