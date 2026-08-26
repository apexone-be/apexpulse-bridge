# Hardware verification

This document records physical-device validation separately from host-side
simulated tests. Unless explicitly listed as validated here, a host-tested
scenario should not be assumed to have been reproduced on real hardware.

## Architecture under test

One physical Bridge connects to exactly one Marstek battery. Multiple clients
connect to the Bridge on TCP port 502. The battery upstream port is configurable
and normally 502.

The firmware permits four active downstream Modbus clients. The tracked ESP-IDF
default is `CONFIG_LWIP_MAX_SOCKETS=16`, giving this normal maximum:

```text
1 listener + 1 battery upstream + 4 downstream = 6 proxy sockets
```

## Test platform

- ESP32-D0WD-V3
- Dual-core 240 MHz CPU
- 4 MB flash
- No PSRAM
- One Marstek battery reachable over local Modbus TCP

## Validated on hardware

The following behavior has been observed with a physical ESP32 and Marstek
battery:

- the firmware builds, flashes, starts, and runs on the development board;
- the ESP32 joins Wi-Fi and exposes the proxy on TCP port 502;
- APEXpulse communicates with the battery through the Bridge;
- Home Assistant communicates through the Bridge using ordinary Modbus TCP;
- APEXpulse and Home Assistant operate simultaneously through the Bridge;
- requests to the real battery are serialized by the Bridge.

These results predate the current socket-capacity and single-battery cleanup.
Repeat the relevant checks after flashing the refactored firmware.

## Ongoing validation

An overnight soak test under continuous Home Assistant polling completed with an
approximately 20-minute interruption in battery data. The cause has not yet been
determined, and long-term reliability remains under investigation.

## Soak-test diagnostics

The firmware logs startup reset reason and emits one compact summary every 60
seconds. The summary includes:

- uptime, reset reason, current free heap, and minimum free heap;
- Wi-Fi disconnect and successful reconnect counts;
- downstream connection and disconnection counts;
- current, peak, and rejected downstream client counts;
- all accept failures and accept failures attributed to socket exhaustion;
- current upstream-connected state;
- upstream connection attempts, successful connections, failures, and
  transaction errors;
- successful upstream request/response exchange count;
- age of the last logged transaction attempt and successful upstream exchange.

`upstream_connected` is the last-known state rather than an active health probe;
an idle stale socket is detected by the next transaction. `tx_ok` confirms a
successful upstream exchange, not delivery to a downstream client that may have
disappeared. Connection and disconnection totals include accepted sockets that
are immediately rejected or closed during setup.

Counters are RAM-only and restart at zero after a reboot. During a soak test,
watch for:

- an unexpected reset reason or uptime returning to zero;
- falling minimum heap or unexpectedly low current heap;
- Wi-Fi disconnects without later successful recovery;
- `clients_active` failing to fall after clients leave;
- increasing `clients_rejected`, `accept_fail`, or `accept_exhaust`;
- an unexpected loss of `upstream_connected`;
- repeated upstream attempts/failures without successful reconnection;
- increasing last-success age while polling should be active.

Retain the complete serial log, total runtime, final summary, client-side errors,
and whether manual intervention was required.

## Pending post-refactor hardware validation

### Basic one-battery operation

1. Configure one battery IPv4 address and upstream port in ignored
   `main/config.h`.
2. Build and verify that `CONFIG_LWIP_MAX_SOCKETS=16` appears in the resolved
   configuration.
3. Flash and monitor the ESP32.
4. Confirm the startup log reports listening on local port 502 and the configured
   battery address/port.
5. Poll through the Bridge with APEXpulse and Home Assistant simultaneously.
6. Confirm both clients receive correct data and upstream transaction logs remain
   serialized.

### Stable identity and mDNS discovery

1. Record the startup `id=...`, `hostname=axpbridge-<bridge-id>.local`, and
   acquired `ipv4=...` values.
2. From another device on the same LAN, resolve the recorded hostname and confirm
   it returns the Bridge IPv4 address. On macOS, use
   `dns-sd -G v4 axpbridge-<bridge-id>.local`.
3. Browse `dns-sd -B _apexpulse-bridge._tcp local` and confirm an instance
   matching this Bridge ID appears.
4. Resolve that instance with:

   ```sh
   dns-sd -L '<instance-name>' _apexpulse-bridge._tcp local
   ```

   Confirm port 502, the stable hostname, and TXT `id=<bridge-id>`.
5. Connect a generic Modbus TCP client to the `.local` hostname on port 502 and
   confirm ordinary proxy operation without an APEXpulse-specific protocol.
6. Reboot the Bridge. Confirm the ID and hostname are unchanged, the current IPv4
   address is logged, hostname resolution and DNS-SD advertisement return, and
   Modbus operation resumes.
7. Cause the DHCP lease/address to change, then reconnect Wi-Fi. Confirm the
   `Bridge network reconnected` log retains the same ID and hostname with the new
   IPv4 address. Confirm `.local` resolution updates, DNS-SD still resolves to
   port 502, and Modbus clients can reconnect using the unchanged hostname.
8. Confirm any mDNS initialization/configuration error is clearly logged while
   the listener on port 502 and direct-IP Modbus operation still work.
9. After a later firmware update, confirm the factory-derived ID and hostname
   remain unchanged.

Actual multicast propagation, resolver behavior, DNS-SD visibility, and recovery
after interface/address changes require hardware and LAN validation; host tests
cover only deterministic identity and hostname generation.

### Four-client admission and socket headroom

1. Establish four downstream TCP connections and keep them open.
2. Confirm `clients_active=4` and `clients_peak=4`.
3. Attempt a fifth connection. Confirm it is closed without creating a client
   task and `clients_rejected` increases.
4. Close one admitted client and confirm `clients_active` falls to three.
5. Connect a replacement and confirm it is admitted.
6. Confirm `accept_exhaust` remains zero throughout normal admission testing.

### Client churn and abrupt disconnects

1. Repeatedly connect, perform one or more reads, and disconnect for several
   thousand cycles.
2. In parallel, keep Home Assistant polling continuously.
3. Terminate clients without an orderly TCP close and disconnect one client host
   from the network.
4. Confirm keepalive eventually releases abandoned sessions.
5. Confirm `clients_active` returns to the true live-client count, heap remains
   stable, and new clients continue to connect.
6. Confirm connection and disconnection totals converge after all clients leave.

### Battery refusal, disconnect, and recovery

1. Start with the configured battery unavailable and issue a read.
2. Confirm one upstream attempt/failure and no fabricated response or replay.
3. Restore the battery and issue a new transaction. Confirm it connects and
   succeeds.
4. While polling, disconnect the battery during a request.
5. Confirm the current transaction fails, the upstream socket is invalidated,
   and that transaction is not replayed.
6. Restore the battery and confirm a later transaction reconnects successfully.
7. Avoid write requests during failure injection unless uncertain execution is
   acceptable.

Serial logs alone cannot conclusively prove that an uncertain request was not
transmitted twice or whether the battery executed it. Use an upstream packet
capture or instrumented test server for conclusive no-replay validation.

### Socket-exhaustion recovery

1. Run the admission and churn tests while also exercising any other enabled
   network services.
2. Confirm the proxy never exceeds four active downstream sessions.
3. If `accept_fail` or `accept_exhaust` increases, retain the surrounding log and
   the nearest diagnostic summaries.
4. After releasing client connections, confirm new clients can connect without
   rebooting the ESP32.

## Host-side automated coverage

The CTest suite covers deterministic Bridge identity and hostname generation. It
also uses local sockets and fake Modbus servers to cover MBAP framing,
fragmentation, partial sends, malformed/truncated traffic, concurrent clients,
single-upstream serialization and routing, admission accounting, client churn,
connection refusal, upstream failure, no replay, and later reconnection. It does
not exercise ESP-IDF task creation, lwIP keepalive, actual mDNS multicast, or
hardware descriptor reclamation.

Run it from the repository root:

```sh
cmake -S tests -B build-host
cmake --build build-host --parallel
ctest --test-dir build-host --output-on-failure
```
