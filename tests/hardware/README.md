# Hardware verification

This document records physical-device validation separately from host-side
simulated tests. Unless explicitly listed as validated here, a host-tested failure
scenario should not be assumed to have been reproduced on real hardware.

## Test platform

- ESP32-D0WD-V3
- Dual-core 240 MHz CPU
- 4 MB flash
- No PSRAM
- Marstek battery reachable over local Modbus TCP

## Validated on hardware

The following behavior has been observed with the physical ESP32 and Marstek
battery:

- the firmware builds, flashes, starts, and runs on the development board;
- the ESP32 joins Wi-Fi and exposes the proxy on Modbus TCP port 502;
- APEXpulse communicates with the battery through the Bridge;
- Home Assistant communicates with the battery through the Bridge using its
  normal Modbus TCP support;
- APEXpulse and Home Assistant operate simultaneously through the Bridge;
- requests to the real Marstek battery are serialized by the Bridge.

## Ongoing validation

An overnight soak test under continuous Home Assistant polling completed with an
approximately 20-minute interruption in battery data. The cause has not yet been
determined, and long-term reliability remains under investigation.

## Soak-test diagnostics

The firmware emits a compact `diagnostics` summary every 60 seconds containing:

- uptime in seconds;
- startup reset reason;
- current and minimum free heap;
- Wi-Fi disconnect and successful reconnect counts;
- downstream client connection and disconnection counts;
- upstream connection and disconnect/failure counts;
- upstream timeout/error count;
- successfully completed Modbus transaction count.

The startup reset reason is also logged once during boot. Wi-Fi disconnects,
successful reconnections, and upstream failures retain clear event logs in
addition to the periodic summary. Counters are RAM-only and restart at zero after
a reboot.

During a soak test, capture the complete serial log and watch for:

- unexpected reset reasons or uptime returning to zero;
- steadily falling minimum free heap or unexpectedly low current free heap;
- Wi-Fi disconnects without matching successful reconnects;
- repeated upstream failures or errors;
- client disconnect growth not explained by client behavior;
- a stopped transaction counter while polling should still be active.

When a soak test completes, retain the runtime, final diagnostic summary, relevant
failure logs, and whether manual intervention was required.

## Pending physical failure tests

The following scenarios are covered by host-side simulated tests but remain
pending on physical hardware unless separately recorded later:

1. Interrupt the upstream battery connection during a request.
2. Confirm that the affected transaction is not automatically replayed.
3. Confirm that the affected downstream client connection closes cleanly.
4. Restore the battery connection.
5. Confirm that a subsequent transaction reconnects upstream and succeeds.

Writes require particular care during this test because the battery may have
executed a request even when the response is lost.

## Host-side automated coverage

The CTest suite does not require ESP32 hardware. It uses fake local Modbus
servers, local sockets, controlled fragmentation, delays, and disconnects to
cover:

- MBAP framing and malformed lengths;
- fragmented receives and partial sends;
- maximum and oversized ADUs;
- concurrent downstream clients;
- single-upstream serialization and response routing;
- disconnects before, during send, and during response receive;
- no automatic replay after uncertain failure;
- successful reconnection by a subsequent transaction.

Run the host suite from the repository root:

```sh
cmake -S tests -B build-host
cmake --build build-host --parallel
ctest --test-dir build-host --output-on-failure
```
