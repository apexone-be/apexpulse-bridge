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

An overnight soak test under continuous Home Assistant polling completed with an approximately 20-minute interruption in battery data. The cause has not yet been determined, and long-term reliability remains under investigation.

Useful observations to retain when the soak test completes include runtime,
request and failure counts, reconnects, client disconnects, free-heap behavior,
and whether manual intervention was required.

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
