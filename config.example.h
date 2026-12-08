#pragma once

// Copy this file to config.h and fill in the placeholders.
// config.h is gitignored. Do not commit real Wi-Fi credentials or the API key.

#define WIFI_SSID "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"

// Live endpoint. public_html is the web root on the server, so this URL
// serves public_html/post-sensor.php.
#define SERVER_URL "https://YOUR_SERVER_HOST/post-sensor.php"

// Must match api_key in the server's config.php.
#define API_KEY "YOUR_API_KEY"

// SHA1 of the server certificate: 20 hex bytes, separated by spaces or colons.
// Example: "AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD"
// Leave empty to use setInsecure() (see the comment in main.cpp).
#define SERVER_TLS_FINGERPRINT ""
