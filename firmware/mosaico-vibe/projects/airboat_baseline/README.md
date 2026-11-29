# AirBoat · 1.54.0

The UNION NO.1 application for ESP-Mosaico / ESP32-S31.

[Project overview](../../../../README.md) · [Status](../../../../docs/STATUS.md) · [Architecture](../../../../docs/ARCHITECTURE.md) · [Build and update](../../../../docs/BUILD.md)

- Xiaozhi dialogue, WakeNet “小酥肉”, Square Pop expressions and a shared semantic response path.
- Activity invitations, timers, photo transfer, activity journal and local music.
- Three motor outputs: M1 yaw, M2 lift, M3 forward/reverse. A single owner consumes bounded manual, performance and follow requests.
- Onboard BMI270 and BMP581 feed attitude/relative-height control. PCA9685 channel 0 controls SG90 tilt.
- Person tracking, visual follow, paired phone control and P1 workbench telemetry.
- Host tests live beside their components. Installation and physical acceptance are tracked independently in the root status page.

Run from `firmware/mosaico-vibe`:

```sh
python mosaico.py project sim --project projects/airboat_baseline --interactive
```

`main` composes service handles; components own audio, camera, network, display and actuator lifecycles. Public interfaces live in `include/`. Generated artifacts and machine runtime state stay local.
