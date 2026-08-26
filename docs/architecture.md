# APEXpulse Bridge architecture

This document is the authoritative durable design record for APEXpulse Bridge.
It distinguishes the current implementation from decided architecture and
longer-term plans. Future behavior described here is not necessarily implemented.

## Purpose

APEXpulse communicates with Marstek batteries over local Modbus TCP, either
directly or through a proxy. Direct access remains supported and the Bridge is
optional.

The Bridge begins with a reliable local proxy and may later add collection,
storage, synchronization, management, updates, and optional remote access. It
addresses three limitations:

1. A Marstek battery supports only one Modbus TCP client connection at a time.
2. APEXpulse must otherwise remain running to collect observations and history.
3. APEXpulse normally needs to be on the battery's local network.

```text
Single-client battery limitation -> transparent proxy
App must remain running          -> future collector
Local-network requirement        -> future optional remote access
```

## One Bridge, one battery

One physical APEXpulse Bridge supports exactly one Marstek battery.

```text
Multiple local Modbus clients
             |
             v
       APEXpulse Bridge :502
             |
             | one serialized persistent connection
             v
       One Marstek battery :configured-port
```

Deploy another physical Bridge for another battery. The firmware does not use
battery endpoint arrays, alternate downstream ports, or Modbus-level routing.

This is a deliberate product and reliability decision:

- every Bridge uses the standard Modbus TCP port 502;
- configuration contains one unambiguous battery address;
- socket and task use is predictable on the current ESP32 hardware;
- failures and diagnostics map directly to one physical battery;
- deployment and discovery have a straightforward one-to-one identity;
- socket headroom remains available for future Bridge services.

The one-to-one product model is independent of the processor used by future
production hardware. The classic ESP32 is the current implementation and test
platform, not a permanent hardware requirement.

Multiple consumers can still access the battery concurrently. Home Assistant,
APEXpulse on several devices, and other standard Modbus TCP clients connect to
the Bridge rather than opening competing connections directly to the battery.
The Bridge serializes their complete transactions through its single upstream
connection.

## Architectural principles

- The transparent Modbus TCP proxy is core infrastructure and the central
  battery communication layer.
- One physical Bridge owns one battery connection.
- Local clients use standard Modbus TCP and connect on port 502.
- Complete requests to the battery are serialized.
- An uncertain upstream transaction is never replayed automatically.
- Proxy operation remains independent of battery semantics, history, analytics,
  cloud storage, and APEXpulse-specific protocols.
- Local operation never depends on cloud availability.
- Future internal services that communicate with the battery must use the same
  proxy arbitration path as external clients and must not bypass connection
  management.

## Current implementation

### Hardware and configuration

The firmware targets the classic ESP32 and has been run on an ESP32-D0WD-V3 with
4 MB flash and no PSRAM. Wi-Fi and battery settings currently come from ignored
compile-time `main/config.h`:

```c
#define APEXPULSE_WIFI_SSID "..."
#define APEXPULSE_WIFI_PASSWORD "..."
#define APEXPULSE_MARSTEK_IPV4 "192.168.1.100"
#define APEXPULSE_MARSTEK_PORT 502
#define APEXPULSE_UPSTREAM_TIMEOUT_MS 10000
```

The local listener port is fixed at 502. The firmware validates the upstream
IPv4 address, upstream port, listener creation, bind, and listen operation before
proxy startup succeeds.

The Bridge derives a stable 12-hexadecimal-character identifier from the full
factory base MAC address. Its deterministic hostname is
`axpbridge-<bridge-id>`. After Wi-Fi obtains an IPv4 address, the firmware starts
mDNS and advertises both `axpbridge-<bridge-id>.local` and an
`_apexpulse-bridge._tcp` DNS-SD service on port 502 with TXT metadata
`id=<bridge-id>`. mDNS failure is logged but does not prevent proxy operation.
The mDNS component follows network-interface changes after Wi-Fi reconnects.

### Proxy behavior

The ESP-IDF adapter owns:

- one local listener socket and listener task;
- up to four admitted downstream sockets and one task per client session;
- one persistent upstream battery socket;
- one FreeRTOS mutex that covers a complete upstream request and response;
- one thread-safe downstream admission pool;
- lwIP socket setup, monotonic timing, logging, and diagnostics.

The four-client limit prevents downstream churn from exhausting the lwIP socket
table. Downstream sockets use TCP keepalive to detect abandoned peers and a send
timeout to prevent a blocked response from retaining a client slot indefinitely.
The tracked configuration provides 16 lwIP sockets. Normal proxy use is bounded
to six sockets:

```text
1 listener + 1 upstream + 4 downstream = 6 proxy sockets
```

The remaining capacity is reserved for future services and transient networking.
`SO_LINGER` is not used as the normal close policy.

The selected mDNS component uses its default raw-lwIP networking backend rather
than a BSD socket, so it does not change the proxy's six-socket bound or consume
one of `CONFIG_LWIP_MAX_SOCKETS`. It still consumes heap and lwIP protocol state,
which must be included in hardware soak validation.

### Portable proxy core

Code under `components/modbus_proxy_core` owns:

- MBAP parsing and complete Modbus TCP ADU framing;
- exact receive and complete-send behavior across arbitrary TCP boundaries;
- the standard 260-byte ADU maximum;
- downstream session processing;
- serialized upstream transactions;
- persistent upstream reuse;
- upstream failure invalidation and later reconnection;
- thread-safe downstream admission accounting.

The proxy forwards request and response ADUs unchanged. Transaction ID, protocol
ID, unit ID, function code, and payload are preserved.

If upstream connect, send, or receive fails, the current transaction fails and
the affected downstream session closes. Send or receive failure invalidates the
upstream socket. A later client transaction may create a new connection, but the
uncertain request is never replayed.

### Diagnostics

Runtime log diagnostics are implemented. A compact summary is emitted every 60
seconds with:

- reset reason and uptime;
- current and minimum free heap;
- Wi-Fi disconnect and reconnect counts;
- downstream connection, disconnection, active, peak, and rejected counts;
- accept failures and socket-exhaustion accept failures;
- upstream connected state, connection attempts, successful connections,
  failures, and transaction errors;
- successful upstream request/response exchange count;
- age of the last logged transaction attempt and successful upstream exchange.

Transaction logs retain transaction ID, function, request/response lengths,
queue wait time, upstream response time, and total request time. Counters are in
RAM and reset at boot.

## Future history collection

**Status: decided subsystem boundary; not implemented.**

History collection remains independent from the proxy. It will own its polling,
register selection, sampling, filtering, aggregation, retention, and storage
policy. The collector behaves as another client of the one local proxy:

```text
History collector -> localhost:502 -> proxy arbitration -> battery
```

A literal loopback connection is currently preferred because it guarantees the
same arbitration and connection-management path as APEXpulse, Home Assistant,
and other clients. If an internal API is introduced for efficiency, it must
preserve the same serialization semantics.

A loopback collector would consume one of the downstream admission slots plus
both a local client socket and its accepted proxy socket. Client limits and total
socket budgeting must therefore be revisited before enabling the collector; the
current six-socket proxy bound does not include future internal clients.

Stopping or disabling the collector must not affect ordinary proxy operation.

## Future history storage and timekeeping

**Status: direction decided; format and retention undecided.**

The Bridge may act as an acquisition and history buffer, with high-resolution
recent observations and progressively reduced older data. APEXpulse may later
synchronize those observations into its own persistent database.

Future history timestamps normally use UTC from NTP/SNTP. The monotonic ESP32
clock remains appropriate for proxy wait, timeout, and response durations.

## Persistent configuration and provisioning

**Status: future implementation.**

Compile-time `main/config.h` is temporary. Persistent configuration will contain
one battery address and upstream port, Wi-Fi settings, and settings for future
Bridge services. It will not introduce multiple battery routing.

APEXpulse should eventually be the normal management UI. BLE provisioning is the
preferred direction; a temporary Wi-Fi access point remains an alternative.

Generic Modbus TCP clients can use the stable
`axpbridge-<bridge-id>.local` hostname. APEXpulse may discover Bridge instances
through the advertised `_apexpulse-bridge._tcp` DNS-SD service. This is generic
mDNS/DNS-SD advertisement, not a proprietary requirement for Modbus clients.
Future management services may add their own discovery metadata.

## Future management, OTA, and cloud services

A local management API may expose Bridge identity, firmware version, uptime,
reset reason, the configured battery, upstream state, proxy statistics, network
state, and future collector/storage state. The existing serial-log diagnostics
remain separate from that future API.

OTA is required before appliance-style deployment. Update design must provide
firmware authenticity and integrity.

Cloud functionality is optional. Local clients, proxy operation, collection,
and buffering must never depend on Internet availability. One future secure
outbound Bridge connection may support history synchronization or remote access:

```text
APEXpulse -> cloud -> outbound Bridge connection -> local proxy -> battery
```

Remote services behave as clients of the same one-battery proxy. The local
Modbus service must not be exposed directly to the public Internet.

## Security

Secure remote operation requires unique Bridge identity, authenticated encrypted
transport, secure pairing, authorization, replay protection, revocation, rate
limiting, auditability for writes, and secure OTA. This work is not implemented.

## Home Assistant

Home Assistant is an important standard Modbus TCP client, not an architectural
dependency. It points its normal Modbus configuration to the Bridge IPv4 address
and port 502. No custom integration is required for basic interoperability.

## Development sequence

This sequence is guidance, not a version commitment:

1. Continue sustained reliability and client-churn validation of the one-battery
   proxy.
2. Replace compile-time settings with persistent one-battery configuration.
3. Add discovery and user-friendly provisioning.
4. Add a local management API.
5. Add OTA firmware updates.
6. Add the independent history collector and local buffering.
7. Add history synchronization with APEXpulse.
8. Add optional cloud history and secure remote access.
9. Add alerts and additional optional services.
