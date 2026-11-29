# Peripheral bench diagnostics

This optional boot-lifetime owner checks PCA9685 at `0x40`, BMP581 at
`0x47` then `0x46`, and optionally the external BMI270 at `0x69` on
the existing BSP external I2C bus (GPIO0/SDA, GPIO1/SCL).
It borrows the bus and never deletes, resets or recreates it. Start it from
`main` before camera/UI owners; slot setup is never repeated from a page event.

## Ownership and interface

`app_peripherals_start()` allocates one worker with a 4096-byte stack at priority
6 and returns an optional handle. Startup failure returns a null handle and lets
the normal application continue. There is no application shutdown/destructor;
the service and its device handles live until reboot.

`app_peripherals_request()` is a thread-safe, nonblocking start/stop mailbox.
The worker alone owns the Bosch API state, device handles and transmit buffer.
The UI copies snapshots through `app_peripherals_read()`; it never performs I2C
transactions. The critical section protects only fixed-size copies/mailbox state.
A newer request suppresses stale worker publication. Stop invalidates the public
sample immediately; already-started bus operations finish on the worker.
`app_peripherals_request_servo_test()` queues one test for the current
diagnostics session after all outputs have been verified off. Stop and
reopen discard queued requests and cancel an active test on the worker.

## Discovery and data

- PCA9685 has no unique chip-ID register. Its expected address and mode-register
  reads establish a compatible response, not an independently verified identity.
  Discovery writes `ALL_LED_OFF_H=0x10`. Its control bits are write-only;
  all sixteen readable `LEDn_OFF_H` registers must show full-off. The worker
  logs the failed stage and number of channels already verified.
  Discovery generates no servo pulse.
- A manual test configures nominal 50 Hz while all channels are off, then
  sends 1.50, 1.35, 1.65 and 1.50 ms on channel 0 only. Steps are spaced
  at least 550 ms apart, with a 2.6 s software deadline. Completion,
  cancellation and errors request full-off and verify the readable off bits.
  The service can post only propulsion DISARM for manual head requests, and
  waits for applied propulsion outputs to become zero before PWM. It never
  starts propulsion. If the shared bus fails, the PCA may
  retain the last pulse; use independent servo power that can be unplugged.
- BMP581 must report chip ID `0x50` before any configuration write. The vendored
  Bosch SensorAPI is unchanged from the original AirPuff reference (see
  `third_party/bmp5_sensorapi/SOURCE.md`). A sensor-local reset permits repeated
  opening after the API consumes the power-on status. Reset waits round up to
  whole scheduler ticks, including tick phase, because this firmware uses 100 Hz.
- Configuration is normal mode, pressure 16x and temperature 2x oversampling,
  with a 10 Hz data rate. The worker polls every 10 ms and reads new sensor data
  at most every 100 ms, gated by the data-ready status. Pressure is Pa, temperature
  is degrees Celsius, and timestamps are monotonic microseconds from boot.
- A sample aged 350 ms or more is invalid. Failed reads never replace the last
  good observation or renew its timestamp. A still-fresh observation and height
  reference may bridge a transient failure only within that original lease.
  Transfer failure, missing data and invalid/range-failing values permit at most
  three read-only recovery attempts spaced 100 ms apart. Rejected values never
  enter flight. Expiry invalidates height and discards its baseline; subsequent
  recovery requires five fresh stable samples. After three fast failures,
  health checks back off to one per two seconds. If the interrupt register is
  readable but DRDY remains absent, reidentify chip `0x50`, then reset and
  reconfigure only that BMP581. Wait for fresh samples before restoring height.
  A bus transfer failure or wrong chip ID permits no reset writes. Shared-bus
  reset, rediscovery, PCA writes and motor preparation never occur here.
  Explicit stop stays stopped until
  explicitly reopened. Snapshots distinguish transfer failure,
  missing data and invalid values, with failure/recovery counters.
  Five pressure samples spanning no more than 1.5Pa establish this detection
  session's relative zero. Pressure-ratio height and filtered vertical rate are
  snapshots for the motor owner; the peripheral worker never writes propulsion.
- H1 shares this bus with the SC101IOT camera at `0x68`. The external
  BMI270 must be strapped to `0x69`; diagnostics never probe or register
  `0x68` and must report chip ID `0x24` before configuration.
  The fixed-head production build leaves external IMU discovery disabled and
  uses the independent onboard IMU. External discovery requires an explicit
  adapter opt-in; absence does not generate recurring probes.
  The peripheral worker uses the pinned Bosch base initializer, 32-byte upload
  chunks, and its existing 100 kHz transfers. Closing the page interrupts the
  remaining upload between transfers. The chip runs at 25 Hz, while the worker
  reads at about 10 Hz when both data-ready bits are set. It publishes raw
  sensor axes in g and deg/s with a monotonic timestamp. Data expire after 1 s,
  and the next explicit check can reopen the sensor after a failure. Stop
  requests accelerometer and gyroscope standby. Board orientation and flight
  input selection are separate from this diagnostic.

## Shared bus and failure bounds

I2C device speed is 100 kHz with a 25 ms timeout per transfer. Multiple transfers
and sensor waits can span more than 25 ms; only the peripheral worker waits.
An initial stuck-bus timeout stops discovery. Only an already configured BMP581
receives the bounded-rate recovery above; it does not reset the shared bus,
repeat discovery or spin on failed transfers. A responsive configured BMP581 receives a standby
request on stop. A stuck electrical bus can still affect the camera sharing it;
the service cannot make wiring faults harmless.

## UI and validation

The existing UI exposes this owner at Settings -> Device tools -> Peripheral
diagnostics. Entering starts an attempt, Stop halts it, Retry begins discovery
again. Leaving retains the shared pressure source for flight. A null owner displays an unavailable-service state.
The host adapter uses clearly marked simulated data and a fixture file for
missing-board/timeout cases; it performs no hardware I/O.

The portable core is tested against simulated registers while executing the
actual vendored Bosch API. Real board identity, pressure drift, shared camera/
voice operation and servo power remain separate device acceptance steps.

Initial use:

```c
app_peripherals_handle_t peripherals = NULL;
esp_err_t err = app_peripherals_start(&peripherals);
/* Log optional failure; inject the handle (possibly NULL) into the UI. */
```

Follow head requests use the same channel-zero interlock and 1.5 s settle, then
remain HOLDING at a calibrated offset. `head_follow && head_settled` permits the
explicit flight adapter to compensate a stationary joint; ordinary manual head
operation retains its propulsion inhibit. Cancel clears follow permission before
the worker verifies all PWM outputs off. SG90 has no measured-angle feedback.
