# APEXpulse Bridge

APEXpulse Bridge is an experimental ESP32-based network bridge for Marstek
battery systems. Its current implementation is a transparent Modbus TCP proxy
that allows multiple clients to share one battery connection.

> [!IMPORTANT]
> APEXpulse Bridge is under active development and is not yet intended for
> production use. Long-term reliability testing is still in progress.

## What currently works

The current firmware:

- runs on the ESP32-D0WD-V3 development board with 4 MB flash;
- connects to Wi-Fi using compile-time configuration;
- exposes one Marstek battery as a standard Modbus TCP endpoint;
- accepts multiple simultaneous downstream Modbus TCP clients;
- serializes requests to the battery;
- forwards complete Modbus TCP messages transparently without changing their
  transaction identifiers or payloads;
- keeps a persistent upstream battery connection and reconnects after failure;
- never automatically replays a request after an uncertain upstream failure.

APEXpulse and Home Assistant have both communicated successfully through the
Bridge, including simultaneous operation. Home Assistant uses its normal Modbus
TCP support and requires no Bridge-specific integration.

An overnight soak test under continuous Home Assistant polling completed with an approximately 20-minute interruption in battery data. The cause has not yet been determined, and long-term reliability remains under investigation.

## Current topology

```text
APEXpulse ───────┐
                 │
Home Assistant ──┼──► APEXpulse Bridge ──► Marstek battery
                 │
Other clients ───┘
```

Clients connect to the Bridge using ordinary Modbus TCP as if they were
connecting directly to the battery. The current firmware supports one battery.

## Next milestone and roadmap

Multi-battery support is the next major implementation milestone. It will expose
one independent local Modbus TCP port per configured battery, allowing different
batteries to operate concurrently while requests to each battery remain
serialized.

Later work is expected to include persistent configuration, discovery and
provisioning, diagnostics, OTA, and history collection. History collection will
be an independent subsystem that uses the proxy rather than becoming part of
proxy transaction handling. The proxy is intended to remain the central battery
communication layer.

See [Architecture](docs/architecture.md) for the detailed current design and
longer-term architectural decisions.

## Development hardware

Current development and validation use:

- ESP32-D0WD-V3;
- dual-core 240 MHz CPU;
- 4 MB flash;
- no PSRAM.

More capable ESP32 variants, particularly ESP32-S3 devices with additional flash
and PSRAM, are likely candidates for future packaged hardware.

## Building

APEXpulse Bridge uses the Espressif ESP-IDF framework. Install and activate an
ESP-IDF 6.x environment, then run all ESP-IDF commands from the repository root.

Create the local configuration:

```sh
cp main/config.example.h main/config.h
```

Edit `main/config.h` with the Wi-Fi credentials and Marstek IPv4 address. This
file is ignored by Git.

Build for the classic ESP32 target and flash the board:

```sh
idf.py set-target esp32
idf.py build
idf.py -p /dev/your-serial-device flash monitor
```

The default configuration selects a 4 MB flash layout. Modbus TCP clients connect
to the ESP32's assigned IPv4 address on port 502.

## Testing

The framing and proxy transaction core is portable C. Host tests use local
sockets and fake Modbus endpoints to exercise fragmented I/O, malformed messages,
disconnects, reconnection, concurrent clients, serialization, and response
routing without ESP32 hardware:

```sh
cmake -S tests -B build-host
cmake --build build-host --parallel
ctest --test-dir build-host --output-on-failure
```

Physical validation results and pending hardware scenarios are recorded in
[Hardware verification](tests/hardware/README.md).

## APEXpulse

[APEXpulse](https://apps.apple.com/co/app/apexpulse-battery-control/id6762008373) is an iOS application for monitoring
and analysing compatible Marstek battery systems over the local network. The
Bridge is optional: APEXpulse can continue communicating directly with supported
batteries when no Bridge is used.

## License

License information will be added before the first public release.
