#pragma once

/* Copy this file to config.h and replace the values for your local network. */
#define APEXPULSE_WIFI_SSID "your-wifi-ssid"
#define APEXPULSE_WIFI_PASSWORD "your-wifi-password"

/* One physical Bridge connects to exactly one Marstek battery. */
#define APEXPULSE_MARSTEK_IPV4 "192.168.1.100"
#define APEXPULSE_MARSTEK_PORT 502

/* A stalled upstream transaction is treated as a failed, uncertain transaction. */
#define APEXPULSE_UPSTREAM_TIMEOUT_MS 10000
