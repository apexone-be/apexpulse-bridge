# APEXpulse Bridge

APEXpulse Bridge is an experimental ESP32-based network bridge for Marstek
battery systems. Its current implementation is a transparent Modbus TCP proxy
that allows several clients to share one battery connection.

> [!IMPORTANT]
> APEXpulse Bridge is under active development and is not yet intended for
> production use. Long-term reliability testing is still in progress.

## Current architecture

One physical Bridge supports exactly one Marstek battery:

```text
APEXpulse / Home Assistant / other Modbus TCP clients
                         |
                         v
              APEXpulse Bridge :502
                         |
                         v
              Marstek battery :configured-port
```

Every Bridge listens on the standard Modbus TCP port 502. The upstream battery
IPv4 address and port are configured locally. Deploy one Bridge for each battery.
Each Bridge derives a stable identity from its factory MAC address and advertises
`axpbridge-<bridge-id>.local` on the LAN. Generic Modbus TCP clients may use that
hostname; APEXpulse may discover Bridges through the
`_apexpulse-bridge._tcp` DNS-SD service.

This deliberate one-to-one design provides predictable socket usage, simple
configuration and deployment, and a straightforward mapping between a physical
Bridge and battery. It also leaves socket capacity available for future Bridge
services such as an API, local history, a shared cloud connection, and OTA.

## What currently works

The current firmware:

- runs on the ESP32-D0WD-V3 development board with 4 MB flash and no PSRAM;
- connects to Wi-Fi using temporary compile-time configuration;
- provides a stable `.local` hostname and best-effort mDNS/DNS-SD discovery;
- listens for Modbus TCP clients on port 502;
- admits up to four simultaneous downstream clients;
- uses TCP keepalive to recover slots held by abandoned clients;
- serializes all requests through one persistent battery connection;
- forwards complete Modbus TCP ADUs without changing transaction identifiers,
  protocol identifiers, unit identifiers, function codes, or payloads;
- handles TCP fragmentation, partial sends, and the standard 260-byte maximum;
- closes and reconnects a failed upstream connection for a later transaction;
- never automatically replays a request after an uncertain upstream failure;
- emits periodic socket, client, Wi-Fi, heap, and transaction diagnostics.

APEXpulse and Home Assistant have both communicated successfully through the
Bridge, including simultaneous operation. Home Assistant uses its normal Modbus
TCP support and requires no Bridge-specific integration.

An overnight soak test under continuous Home Assistant polling completed with an
approximately 20-minute interruption in battery data. The cause has not yet been
determined, and long-term reliability remains under investigation.

## Roadmap

Later work may include persistent configuration, provisioning, a
management API, OTA, history collection, and optional cloud services. These
services will build on the one-Bridge/one-battery model. Any future service that
communicates with the battery must use the same proxy arbitration path rather
than bypassing it.

See [Architecture](docs/architecture.md) for the detailed design and longer-term
decisions.

## Building

APEXpulse Bridge uses Espressif ESP-IDF 6.x and targets the classic `esp32`.
Install and activate ESP-IDF, then run commands from the repository root.

Create the ignored local configuration:

```sh
cp main/config.example.h main/config.h
```

Configure one battery and the Wi-Fi credentials:

```c
#define APEXPULSE_WIFI_SSID "your-wifi-ssid"
#define APEXPULSE_WIFI_PASSWORD "your-wifi-password"
#define APEXPULSE_MARSTEK_IPV4 "192.168.1.100"
#define APEXPULSE_MARSTEK_PORT 502
#define APEXPULSE_UPSTREAM_TIMEOUT_MS 10000
```

The downstream listening port is fixed at 502 and is not configurable.

Build and optionally flash:

```sh
idf.py set-target esp32
idf.py build
idf.py -p /dev/your-serial-device flash monitor
```

The tracked defaults select a 4 MB flash layout and 16 lwIP sockets. The proxy
uses at most six sockets during normal operation: one listener, one battery
connection, and four downstream clients.

## Testing

The identity generation, framing, upstream transaction, session, and
client-admission code is portable C. Host tests exercise deterministic identity
and hostname generation and use local sockets and fake Modbus servers to cover
fragmented I/O, malformed messages, disconnects, reconnection, client churn,
concurrency, serialization, admission accounting, and response routing:

```sh
cmake -S tests -B build-host
cmake --build build-host --parallel
ctest --test-dir build-host --output-on-failure
```

Physical validation results and pending hardware scenarios are recorded in
[Hardware verification](tests/hardware/README.md).

## APEXpulse

[APEXpulse](https://apps.apple.com/co/app/apexpulse-battery-control/id6762008373)
is an iOS application for monitoring and analysing compatible Marstek battery
systems over the local network. The Bridge is optional: APEXpulse can continue
communicating directly with supported batteries when no Bridge is used.

## License

License information will be added before the first public release.
