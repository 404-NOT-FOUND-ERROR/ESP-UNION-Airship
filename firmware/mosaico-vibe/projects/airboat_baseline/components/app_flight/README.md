# app_flight · F0 attitude and yaw preview

Portable C estimation and leased yaw-correction preview, plus a read-only ESP-IDF
observer. Public dependency: `app_imu` types/reader. Private dependencies:
FreeRTOS, `esp_timer`, logging and C math. No motor, GPIO, PWM, UI or network calls.

## Data and units

`app_imu` alone samples BMI270. Pass its existing **g / degrees per second**
snapshot; do not apply the original AirPuff raw scaling again. The checked
Mosaico reference mounting uses `body=(-sensor_y,-sensor_x,-sensor_z)`.
FRD means X forward, Y right, Z down; positive roll lowers the right side,
positive pitch raises the nose, positive yaw turns right. Check the final
board-to-airframe mounting separately; configuration accepts a proper rotation
(orthonormal matrix, determinant +1), not a reflection.

Quaternion order is `(w,x,y,z)`, body FRD to world NED (north/east/down). World
north is an arbitrary initial heading. Accelerometer is **specific force**:
neutral FRD is `(0,0,-1)g`; its negative is the down vector used by the six-axis
Madgwick gradient. Trusted gravity norm defaults to 0.85..1.15g. Initial/recovery
anchor needs trusted gravity and sets relative yaw to zero. Subsequent dynamic
acceleration uses gyro only. Default beta 0.08 rad/s is a provisional preview
gain; sensor-frame gyro bias defaults to zero. Absolute heading, magnetic
fusion, altitude and displacement are later work.

`yaw_rate_dps` is Euler yaw rate, corrected for current roll/pitch. Heading is
invalid near pitch singularity (`abs(cos(pitch))<0.17`); preview also clears its
target above the configured 60-degree roll/pitch cap. Angles use degrees,
quaternion is unitless, `dt_s` seconds, timestamps monotonic microseconds.

## Ownership and lifecycle

`app_flight_create` validates configuration and allocates one opaque context.
Each handle has **one caller**. Update, read, targets and destroy must be
serialized by that owner; there are no globals or per-sample allocations.
Creation returns false on invalid arguments/configuration/allocation; output is
NULL on failure. Destroy accepts NULL and clears the caller's handle.
Update returns ACCEPTED / DUPLICATE / REJECTED; read returns false only for
invalid arguments, while data quality is carried by `snapshot.valid/state`.

```c
app_flight_config_t config;
app_flight_default_config(&config);
app_flight_handle_t flight = NULL;
if (app_flight_create(&config, &flight)) {
    /* Owner passes snapshots and now_us from the same device clock. */
    app_flight_update(flight, &imu_snapshot, now_us);
    app_flight_read(flight, now_us, &attitude);
    app_flight_destroy(&flight);
}
```

The IDF adapter `app_flight_observer_start` borrows the already-started IMU and
owns a 4KiB priority-3 task, one estimator and reusable input/publication buffers.
It polls every 20ms and logs `F0 ... preview_only=1` once per second. It creates
**no motion targets**. Its read API copies under a critical section and recomputes
age; stop accepts 0..1000ms, returns timeout if unfinished, and quiesces before
the borrowed IMU stops. Startup rolls back partial allocations. Like app_imu,
the publication context/semaphore lives until reboot after stop, avoiding a
cross-core give/delete race; reads remain defined. The composition root starts
one observer per boot. A new estimator is released by its task at exit.

## Time and target contracts

- Each new `timestamp_us` integrates once; saturated `sample_count` is irrelevant.
  Repeated reads do not integrate; real inter-sample dt is used.
- Input must be RUNNING/valid, finite, within configured sensor full scale,
  no more than 100ms old and not in the future. Age exactly 100ms is accepted.
- Out-of-order samples, backward caller clock, invalid data or staleness end
  continuity and clear the preview target. A gap greater than 100ms rejects that
  sample; the **next** timely trusted sample establishes a new epoch/zero yaw.
  Sparse 1Hz diagnostics cannot be treated as continuous attitude samples.
- Explicit targets carry epoch, increasing sequence, original issuance and
  expiry, at most 250ms apart. A new sample never extends the target lease.
  At `now>=expires` output becomes zero. Invalid target submission clears preview.
- RATE requests deg/s; HEADING requests an angle in this epoch, -180..180 degrees.
  Heading uses the shortest angular error, proportional heading-to-rate then
  proportional rate correction; both stages are bounded. No integrator is used
  in F0. Default gains 1.5 and 4, caps 45deg/s and 300permille are preview values.
- Cancel takes monotonic `now_us`, clears the target and rejects pre-stop
  issuance/replayed sequence. A new target requires explicit current-epoch
  submission; sensor recovery cannot revive a previous target.

Preview is a semantic **body yaw correction**. Physical M1/M2/M3 polarity and
allocation belong to later airframe calibration. F1 will adapt valid body
targets through the existing sole `app_motor_control` owner; F0 has no such link.

## Verification

`host/test-host.ps1`: 21 groups, analytical pose and quaternion truth, left/right
yaw with varying dt, gravity correction, dynamic acceleration, timestamp faults,
target expiry/cancel/replay, tilt and malformed inputs. `host/flight_trace.c`
builds the same estimator for six visual scenarios and timestamp-preserving
real-log replay. `--map` creates a fresh estimator per recorded sample for axis
checks only; `--replay` preserves gaps. Device execution, dense cadence/performance
and final airframe mounting are accepted separately after candidate installation.

## Accepted balanced installation · 1.48.0

A V3 32-byte profile stores signed whole-degree roll/pitch neutral in bytes 26/27,
with existing CRC and motor/follow fields retained. V1/V2 remain readable. The
project explicitly opts into one-time legacy migration for the user-confirmed
3/-40 degree installation; IDF settings startup saves and verifies it before the
motor owner exists. Existing V3 values are never replaced or auto-zeroed on boot.
Flight applies base mount, settled head pitch and then Ry(pitch0) Rx(roll0) to
both specific force and angular velocity. All motion gates use balanced-frame
angles, with the previous thresholds and freshness limits unchanged.

## Expressive arrival control · 1.49.0

`APP_FLIGHT_EXPRESSIVE_HEADING` is reserved for body choreography. Its 12 deg/s
desired-rate cap and 95 permille/(deg/s) feedback can request the full saved cap
while far from target, reduce drive near the goal, and counter measured residual
rotation. Error <=3 degrees and rate <=3 deg/s give zero yaw. Ordinary HEADING,
RATE and visual follow retain their existing gains. IMU freshness, epochs,
sequence and lease checks, physical output caps and reversal blanking still apply.
