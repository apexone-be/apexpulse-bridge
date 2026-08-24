# APEXpulse Bridge

APEXpulse Bridge is an ESP32-based network bridge for Marstek battery systems.
It is designed to provide a reliable, always-on connection between Marstek batteries and multiple Modbus TCP clients, including [APEXpulse](https://github.com/apexone-be) and Home Assistant.

> [!IMPORTANT]
> APEXpulse Bridge is currently experimental and under active development. It is not yet intended for production use.

## Goals

The initial goal is to provide a transparent Modbus TCP proxy that allows multiple clients to communicate with one or more Marstek batteries without requiring changes to those clients.

```text
APEXpulse ───────┐
                 │
Home Assistant ──┼──► APEXpulse Bridge ──► Marstek battery
                 │
Other clients ───┘
```

Clients connect to APEXpulse Bridge using standard Modbus TCP as if they were connecting directly to the battery.

The bridge serializes access to each battery and forwards Modbus TCP requests and responses transparently.

Planned capabilities

Development is expected to progress incrementally.

* Transparent Modbus TCP proxy
* Multiple simultaneous Modbus TCP clients
* Support for multiple Marstek batteries
* Automatic network discovery
* Simple Wi-Fi provisioning
* Configuration through APEXpulse
* Register caching
* Continuous battery monitoring
* Short-term history buffering
* Historical data synchronization with APEXpulse
* Home Assistant interoperability
* OTA firmware updates
* Diagnostics and connection monitoring

The roadmap may change as the architecture is validated on real hardware.

## Current development hardware

Initial development is being performed on:

* ESP32-D0WD-V3
* Dual-core 240 MHz CPU
* 4 MB flash
* Wi-Fi and Bluetooth

The project is intended to support more capable ESP32 variants in the future, particularly ESP32-S3 devices with additional flash and PSRAM.

## Architecture

APEXpulse Bridge is intended to remain independent of Home Assistant and other home automation platforms.

The bridge communicates directly with Marstek batteries using Modbus TCP.

```text
                         ┌── APEXpulse
                         │
Marstek ◄── APEXpulse Bridge ── Home Assistant
                         │
                         └── Other Modbus TCP clients
```

Future versions may also act as an always-on data collector, allowing APEXpulse to retrieve battery observations recorded while the iOS app was not running.

## Development status

The current proof of concept implements the firmware portion of the intentionally
small first milestone:

1. Connect the ESP32 to Wi-Fi.
2. Connect to a Marstek battery over Modbus TCP.
3. Listen for incoming Modbus TCP client connections.
4. Forward complete Modbus TCP requests and responses transparently.
5. Serialize concurrent access to the battery.

Simultaneous operation with APEXpulse and Home Assistant still requires validation
on the development hardware.

History, caching, provisioning, discovery and other higher-level functionality will be added only after the basic proxy architecture has been validated.

The proxy accepts multiple client connections and serializes complete Modbus TCP
transactions over one persistent connection to one configured Marstek battery.
It parses only the MBAP fields needed for framing and logging; forwarded ADUs are
not modified. An uncertain upstream failure closes the affected client connection
and is never replayed automatically.

## Building

APEXpulse Bridge uses the Espressif ESP-IDF framework.

Install and activate ESP-IDF 6.x, then create the local configuration:

```sh
cp main/config.example.h main/config.h
```

Edit `main/config.h` with the Wi-Fi credentials and Marstek IPv4 address. This file
is ignored by Git. Build for the classic ESP32 target and flash the board:

```sh
idf.py set-target esp32
idf.py build
idf.py -p /dev/your-serial-device flash monitor
```

The default configuration selects a 4 MB flash layout. Modbus TCP clients connect
to the ESP32's assigned IPv4 address on port 502.

## Testing

The framing and proxy transaction core is portable C and is tested on the
development host with real local sockets, fake Modbus endpoints, fragmented I/O,
disconnects and concurrent downstream sessions. ESP-IDF is not needed for these
tests:

```sh
cmake -S tests -B build-host
cmake --build build-host --parallel
ctest --test-dir build-host --output-on-failure
```

Hardware-dependent manual checks are documented separately in
`tests/hardware/README.md` and are not part of the host CTest suite.

## APEXpulse

APEXpulse is an iOS application for monitoring and analysing compatible Marstek battery systems over the local network.

APEXpulse Bridge is intended to complement APEXpulse by providing an optional always-on local component. APEXpulse does not require the bridge for direct communication with supported batteries.

## License

License information will be added before the first public release.
