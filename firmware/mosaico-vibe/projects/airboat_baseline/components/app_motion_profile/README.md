# Installation profile

Pure C value and encoding module. Depends on the public `app_flight` configuration
types; owns no tasks, hardware, flash handles or mutable global state.

`app_motion_profile_default()` returns an uncalibrated profile, all yaw channels
disabled and each output capped at 300 permille. Four fixed-main-unit mounting
orientations transform sensor axes into the existing forward/right/down frame.
Their matrices are proper rotations; the selected orientation must still be
confirmed against actual installation and sensor readings.

Each physical M1..M3 has a signed yaw coefficient (-1000..1000), minimum nonzero
duty and cap (0..1000 permille, minimum <= cap). Zero coefficient disables that
channel for automatic yaw. These settings do not replace the existing manual
three-axis mapping. `ready()` requires a valid profile, explicit calibration and
at least one enabled yaw output. The calibration flag records user confirmation,
not a measurement performed by this module.

`adopt_airframe()` applies this project's accepted M1 yaw / M2 lift / M3 forward
roles only to an already ready profile with usable M1 yaw and power. It preserves
M1 polarity, mount, neutral, minima and nonzero limits; M2/M3 have zero yaw mix
and a zero power limit inherits M1's limit. Zero yaw mix leaves their translation
outputs available. The operation is idempotent and never arms motors. The
settings owner saves and verifies a changed profile before motor startup; the
installation page applies the same rule on save.

The 32-byte little-endian V3 wire representation has magic, version, size,
follow directions, accepted neutral roll/pitch and CRC32. V1/V2 decode remains
compatible, with their then-reserved fields required to be zero. Decode rejects unknown versions, corruption and
out-of-range values without altering the output. Encoding has no struct padding.

Usage: default -> fill from installation measurements -> valid/ready -> encode.
The settings owner persists bytes and checks readback; the motor owner receives
a copied profile through its priority stop path. Value functions are reentrant
with separate buffers; callers synchronize access to shared values.

`app_motor_control/host/test-motion.ps1` covers encoding, all 32 corruptions,
unknown versions, limits and all mount matrices alongside the real motor owner.
