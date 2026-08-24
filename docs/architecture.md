# APEXpulse Bridge architecture

This document is the authoritative durable design record for APEXpulse Bridge.
It distinguishes the current implementation from decided architecture and
longer-term plans. Future behavior described here is not necessarily implemented.

## Purpose

APEXpulse is currently an iOS-only application that communicates with Marstek batteries over local Modbus TCP, either directly or using a Home Assistant Modbus TCP proxy. Both of those paths remain supported, and the Bridge must remain optional.

The longer-term Bridge architecture is intended to address three limitations:

1. Marstek batteries currently support only one Modbus TCP client connection at a time, preventing multiple clients such as APEXpulse and Home Assistant from communicating with the battery independently.
2. APEXpulse itself must be running to collect observations and history.
3. APEXpulse currently needs to be on the same local network as the battery.

The Bridge begins with a reliable local proxy and may later add independent
collection, storage, synchronization, and optional remote-access services around
that proxy.

Overview of how AxP Bridge solves the 3 current limitations of APEXpulse:

```text
Limitation 1: Single-client battery limitation → Proxy
Limitation 2: App must remain running          → Collector
Limitation 3: Local-network requirement        → Remote/cloud access
```

## Architectural principles

- The transparent Modbus TCP proxy is core infrastructure and the central battery
  communication layer.
- Local clients use standard Modbus TCP. They do not need a Bridge-specific
  protocol to communicate with a battery.
- Requests targeting one battery are serialized.
- Independent batteries should be able to operate concurrently.
- History collection, cloud relays, and other internal services use the same
  proxy arbitration path as external clients.
- Proxy operation remains independent of history, analytics, cloud storage, and
  APEXpulse-specific battery semantics.
- Local operation never depends on cloud availability.
- An uncertain upstream transaction is never replayed automatically.
- Additional Bridge services are clients of the proxy, not extensions of its transaction path.

## Current implementation

### Topology

The current firmware exposes one Marstek battery through one local Modbus TCP
listener:

```text
APEXpulse / Home Assistant / other Modbus TCP clients
                         |
                         v
              APEXpulse Bridge :502
                         |
                         v
                Marstek battery :502
```

The firmware currently targets the classic ESP32 and uses compile-time Wi-Fi and
battery configuration from `main/config.h`.

### Proxy behavior

The current proxy:

- listens for multiple downstream TCP client connections;
- creates an independent FreeRTOS task for each client session;
- maintains one shared persistent upstream battery socket;
- uses a FreeRTOS mutex to serialize complete upstream transactions;
- parses the MBAP header to frame complete Modbus TCP ADUs;
- accepts ADUs up to the standard 260-byte maximum;
- handles TCP fragmentation and partial sends;
- forwards request and response ADUs unchanged;
- preserves transaction ID, protocol ID, unit ID, function code, and payload;
- records client, upstream, transaction, length, wait, and timing information in
  ESP logs.

The upstream socket is established when needed and retained between successful
transactions. Connection, send, or receive failure invalidates the socket. A
later transaction can establish a new connection.

The failed transaction is not automatically replayed. This is especially
important for writes because the Bridge may not know whether the battery executed
a command before the connection failed. The affected downstream connection is
closed instead of receiving a fabricated response.

### Component boundaries

Portable code under `components/modbus_proxy_core` owns:

- Modbus TCP framing;
- exact receive and complete-send behavior;
- downstream session processing;
- serialized upstream transaction handling;
- upstream failure and reconnect semantics.

The ESP-IDF application under `main` supplies:

- NVS initialization required by Wi-Fi;
- Wi-Fi station setup and reconnection;
- BSD/lwIP listener and upstream sockets;
- FreeRTOS tasks and mutex;
- monotonic timing and ESP logging;
- temporary compile-time configuration.

The portable boundary allows framing, concurrency, routing, and failure behavior
to be tested on a development host without ESP32 hardware.

## Multiple battery endpoints

**Status: decided architecture; next implementation milestone.**

Each configured battery will have one independent local Modbus TCP proxy endpoint
and port:

```text
Bridge :502  -> Battery A :502
Bridge :5502 -> Battery B :502
Bridge :5503 -> Battery C :502
```

The exact local ports are configurable. Each endpoint owns its own:

- local listener and port;
- upstream host and port;
- persistent upstream socket;
- transaction mutex or queue;
- reconnect state;
- diagnostics and statistics.

Requests to the same battery remain serialized. Requests to different batteries
can proceed concurrently. A failure or timeout involving one battery must not
unnecessarily block or disturb another endpoint.

The current single-upstream implementation is expected to evolve into multiple
instances of the same endpoint abstraction rather than being replaced by an
unrelated proxy architecture.

## History collection

**Status: decided subsystem boundary; future implementation.**

History collection is independent from the proxy. It owns its own:

- polling schedules;
- Modbus addresses and register lists;
- sampling intervals;
- filters;
- aggregation and downsampling policy;
- retention and storage policy.

The collector acts as another client of the local proxy:

```text
History collector
       |
       v
localhost:502 / :5502 / :5503
       |
       v
Modbus TCP proxy endpoints
       |
       v
Marstek batteries
```

A literal TCP loopback connection is currently preferred because it forces the
collector through exactly the same arbitration and connection-management path as
APEXpulse, Home Assistant, and other clients. If an internal API is introduced
later for efficiency, it must preserve the same arbitration semantics and must
not bypass the proxy.

Stopping, disabling, or crashing the collector must not affect normal proxy
operation.

## History storage

**Status: direction decided; format and retention undecided.**

The Bridge initially acts as an acquisition and history buffer rather than
necessarily becoming the permanent authoritative historical database. A possible
retention hierarchy is:

- high-resolution recent observations for hours;
- lower-resolution history for days;
- significant events retained longer.

APEXpulse may later synchronize Bridge observations into its own persistent
history database. Exact storage formats, aggregation rules, and retention periods
have not been decided.

## Timekeeping

**Status: future collector requirement.**

Normal timestamps use UTC obtained through NTP/SNTP after Wi-Fi connection. The
monotonic ESP32 clock remains appropriate for elapsed durations such as proxy
wait and response timing.

If wall-clock time is temporarily unavailable, monotonic elapsed time may be kept
until a UTC anchor becomes available. Samples from the same boot period could then
be assigned UTC retrospectively. APEXpulse could also provide a UTC anchor if
needed. This is a robustness fallback; normal operation should use NTP-derived
UTC without a more elaborate time system.

## Persistent configuration

**Status: future implementation.**

Compile-time `main/config.h` is temporary. Firmware and user configuration will
be separated, likely using ESP32 NVS for persistent configuration including:

- Wi-Fi settings;
- battery upstream addresses and ports;
- local proxy ports;
- history collector configuration;
- optional cloud configuration.

APEXpulse should eventually be the normal management and configuration UI for
the Bridge.

## Discovery and provisioning

**Status: planned; provisioning protocol not finalized.**

### Discovery

APEXpulse can already discover Bridge instances using its existing Modbus TCP
network scan, which detects devices listening on port 502. Note that this doesn't work for proxies, such as AxP Bridge or the HA Modbus TCP Proxy, which can run on abbritary ports such as 5502, 5503, etc. 

The Bridge may additionally advertise itself using Bonjour/mDNS. This would provide
explicit Bridge identification without requiring a network-wide port scan and could
expose Bridge-specific metadata or management-service discovery in the future.

mDNS is therefore an enhancement to discovery, not a prerequisite for APEXpulse
to find a Bridge.

### Provisioning

The preferred direction is BLE provisioning directly from APEXpulse. A temporary
Wi-Fi access point with a captive setup page remains an alternative. The exact
provisioning protocol has not been finalized.

## Management and diagnostics

**Status: future implementation.**

A local management API should eventually expose information such as:

- Bridge identity and firmware version;
- uptime and reboot reason;
- configured battery endpoints;
- battery connection state;
- proxy statistics and communication failures;
- collector and storage state;
- network state.

APEXpulse should be the main UI. A small local web interface may exist for
diagnostics, recovery, Wi-Fi reset, restart, or factory reset, but should not
become a second full configuration application.

## OTA firmware updates

**Status: required before end-user appliance use; not implemented.**

Routine users should not need USB flashing. OTA design must include firmware
authenticity and integrity. Secure updates become particularly important before
cloud-based remote control is introduced.

## Optional cloud architecture

Cloud functionality is optional. Local APEXpulse access, Home Assistant, other
local clients, proxy operation, local collection, and local buffering must never
depend on Internet or cloud availability.

### Cloud history

The intended direction is asynchronous batch synchronization:

```text
Bridge collector
      -> local history buffer
      -> authenticated HTTPS/TLS batch upload
      -> cloud storage
      -> APEXpulse
```

Internet outages result in continued local buffering and later synchronization,
not loss of local Bridge functionality.

### Remote live access

APEXpulse Bridge must not require or support exposing its local Modbus TCP endpoints directly to the public Internet for remote access. The intended model
uses a persistent secure outbound connection initiated by the Bridge:

```text
APEXpulse
    -> cloud service
    -> secure outbound Bridge connection
    -> Bridge remote relay
    -> local Modbus TCP proxy
    -> battery
```

The remote relay behaves as another client of the local proxy. It must not bypass
proxy serialization or battery connection management.

## Security

**Status: required design work before remote writes.**

Secure remote operations require at least:

- unique Bridge identity;
- authenticated encrypted transport;
- secure pairing;
- authorization for remote operations;
- replay protection;
- remote-access revocation;
- rate limiting;
- an audit trail for remote writes;
- secure OTA updates.

No inbound Internet-facing Modbus service should be required.

## Home Assistant

Home Assistant is an important Modbus TCP client, not an architectural
dependency. Basic interoperability requires no custom integration: Home Assistant
points its normal Modbus configuration at the appropriate Bridge IP address and
port.

A future Home Assistant-specific integration may expose additional Bridge
features but remains optional. A future Linux or HAOS implementation of related
proxy or collector functionality also remains possible; the ESP32 Bridge does not
depend on Home Assistant.

## Hardware direction

Current proxy development and validation use:

- ESP32-D0WD-V3;
- dual-core 240 MHz CPU;
- 4 MB flash;
- no PSRAM.

This is sufficient for the current proxy proof of concept. A likely future
packaged-hardware direction is an ESP32-S3-class device with substantially more
flash and PSRAM; approximately 16 MB flash and 8 MB PSRAM is a sensible target.

CPU performance is not currently expected to be the primary constraint. Flash
capacity, working RAM, networking reliability, OTA support, provisioning, and
maintainability are more important. The architecture should not depend
unnecessarily on one exact development board.

## Product direction

Public firmware for DIY flashing and a preconfigured, tested commercial Bridge
are compatible approaches. Local Bridge functionality should not require a cloud
subscription.

An optional APEXpulse Cloud offering may eventually include APEXpulse Pro and
services such as remote access, cloud history, notifications, and related cloud
features. Pricing is a product decision and is not part of this architecture.

## Development sequence

This sequence is current guidance, not a version-number commitment:

1. Complete sustained validation of the current single-battery proxy.
2. Add multiple independent battery proxy endpoints.
3. Replace compile-time configuration with persistent configuration.
4. Add discovery and user-friendly provisioning.
5. Add local management and diagnostics.
6. Add OTA firmware updates.
7. Add the independent history collector.
8. Add persistent local history buffering.
9. Add history synchronization with APEXpulse.
10. Add optional cloud history synchronization.
11. Add optional secure remote live access and control.
12. Add alerts and additional cloud services.
