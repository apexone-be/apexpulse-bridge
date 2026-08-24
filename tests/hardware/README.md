# Hardware verification

Hardware-dependent checks are intentionally separate from the host-side automated
tests. After the host suite passes, verify this proof of concept on the target
ESP32-D0WD-V3 board and a test Marstek battery:

1. Configure, build, flash and monitor the firmware as described in the project
   README.
2. Confirm that the ESP32 joins Wi-Fi and logs an address.
3. Connect two Modbus TCP clients to the ESP32 address on port 502.
4. Issue reads concurrently and confirm both clients receive responses with their
   original transaction identifiers.
5. Interrupt the battery connection during a request. Confirm that the affected
   client is disconnected and the request is not replayed automatically.
6. Restore the battery connection and confirm that a new client request reconnects
   upstream and succeeds.

These are manual checks because they depend on the development board, local Wi-Fi,
and battery behavior. They are not run by CTest.
