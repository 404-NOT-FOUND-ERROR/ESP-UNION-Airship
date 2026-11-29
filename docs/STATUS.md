# Current status

This summary follows the mainline records through firmware **1.54.0**.

## Implemented and exercised

- The companion uses the Square Pop eye pack, semantic expression routing, listening and thinking states, and authored transitions.
- Xiaozhi dialogue, the WakeNet phrase “小酥肉”, voice-driven companion actions, timers, invitations, activity notes and photo transfer are integrated.
- Camera capture, person detection, touch selection, camera reopen and photo capture have been exercised on the device.
- Three DRV8833 outputs are assigned to yaw, lift and forward/reverse. A browser controller supports paired manual control, expressions and body actions.
- The P1 tablet workbench receives paired firmware telemetry for expression frames, voice state and hardware paths.
- The bundled P1 frontend matches `Airboat-Manual-Control` commit `4c6fe2a`, including rounded hardware routes and directional flow. [Source receipt](evidence/p1-source.json).
- Onboard BMI270 attitude and BMP581 height samples feed the flight and motion components. PCA9685 controls the SG90 head tilt.

## Firmware and evidence

The recorded candidate is **1.54.0**. The mainline record reports a successful fixed-toolchain S31 build, official Mosaico update, matching live application fingerprint, healthy status and zero crash count. The installed application left 17,232 bytes free in `main_app`; the linked UI used 905,360 bytes of its 1 MiB resource partition. The installed UI resource and partition layout match the retained device layout.

Host tests cover flight mixing, motor deadlines and stop paths, follow geometry, sensor freshness and local recovery, dialogue/audio workers, expression-to-body arbitration, phone authentication and P1 telemetry. These tests use simulated sensor and motor adapters where noted in their component records.

## Still to verify on the assembled airship

| Item | State |
| --- | --- |
| Follow with all three powered motors | Software installed; complete tethered direction and stopping acceptance remains open |
| Voice while following and target-loss stop | Covered in host flow; confirm with the assembled airship |
| BMP581 over a long same-boot session | Bounded local recovery is implemented; repeated physical bus stability remains open |
| P1 over the phone hotspot | Frontend and telemetry are ready; shared-hotspot test across computer, Mosaico and tablet remains open |
| CSI sensing | Experimental; latest device trial returned zero frames; disabled by default |
| Outdoor movement and wind response | Planned after tethered tests and power/response measurements |

## Open technical constraints

- Person-box size supplies relative near/far trends. Calibrated distance is a separate extension.
- The fixed `main_app` partition has little free space, so firmware additions should be budgeted before implementation.
- BMP581, camera SCCB and PCA9685 share the external I²C bus. Sensor recovery is scoped to BMP581; electrical bus causes still need physical isolation if timeouts recur.
- The snapshot retains the three current Opus tracks and their choreographies. Music rights remain with the respective owners; source downloads stay outside the repository.

## Publication verification

The 1.54.0 application inputs were matched to the recorded build manifest. The pinned S31 build was rerun successfully: application 13,548,720 bytes, two warnings. The current publication checks and component results are recorded in [publication-checks.json](evidence/publication-checks.json).

The [1.54.0 evidence summary](evidence/1.54.0.json) records the earlier installation and 502-second observation window. This publication task changes documentation and packaging; the next physical acceptance remains the assembled-airship session above.

For the full technical sequence, see [Architecture](ARCHITECTURE.md) and [Roadmap](ROADMAP.md).
