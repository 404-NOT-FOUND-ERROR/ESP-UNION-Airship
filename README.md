# UNION NO.1 · 悠米一号

**A playful floating companion that talks, sees and expresses itself through animated eyes and movement.**

[简体中文](README_CN.md) · [Progress](docs/STATUS.md) · [Architecture](docs/ARCHITECTURE.md) · [Roadmap](docs/ROADMAP.md) · [Build guide](docs/BUILD.md)

UNION NO.1 turns an ESP-Mosaico airship into a curious, mischievous companion for home and short walks. Call “小酥肉” to talk, ask it to take a photo, make plans for a walk, or play a song with its own dance.

<p align="center"><img src="docs/media/union-no1.png" alt="UNION NO.1 prototype" width="500"></p>

## What it does

| Experience | How it works |
| --- | --- |
| **Talk with a face** | Xiaozhi dialogue and WakeNet wake detection drive listening, thinking and 29 expression semantics. |
| **Move with emotion** | Four authored performances, sparse idle play and three song choreographies combine expression with yaw, lift and forward/reverse motion. |
| **Respond to the world** | Camera detection, IMU motion and pressure-derived height feed person tracking, shake-and-comfort interaction and motion control. |
| **Keep a little diary** | Voice-triggered photos, activity notes and recaps are delivered to the paired phone. Invitations and reusable timers support “let’s go later”. |
| **Stay within reach** | A local HTML controller provides manual control, expressions, actions and reconnect support. A P1 tablet view displays voice, expression and hardware telemetry. |

![Square Pop expression collection](docs/media/square-pop-sheet.png)

**Square Pop:** 21 animations, 29 semantic entries, 480 × 480, authored entry and exit transitions. Face, speech and body have separate timing: conversation keeps flowing while a movement finishes; body requests received during that movement are discarded.

## How it connects

```mermaid
flowchart LR
    V[Voice / touch] --> X[Xiaozhi dialogue and tools]
    X --> R[Semantic response]
    R --> E[Square Pop eyes]
    R --> A[Motion arbitration]
    C[Camera / person tracking] --> F[Visual follow]
    F --> A
    A --> FC[Attitude and height control]
    I[BMI270 + BMP581] --> FC
    FC --> M[M1 yaw · M2 lift · M3 forward]
    P[Paired phone / P1 tablet] <--> T[Local control and telemetry]
    T <--> R
    T <--> FC
```

The firmware gives audio, camera, display, networking and motor output their own owners. Fresh sensor snapshots and expiring commands connect perception to physical movement. [Read the architecture →](docs/ARCHITECTURE.md)

## Current milestone

**Firmware 1.54.0** has a complete ESP32-S31 build and a successful official Mosaico update, with matching live firmware identity and healthy startup recorded on November 27, 2026.

| Progress | State |
| --- | --- |
| Voice, wake phrase, Square Pop, photos, activity journal, invitations and timers | Device acceptance recorded across development rounds |
| Three motors, manual control, SG90 and music playback | Device exercises recorded; full-size gesture tuning continues |
| Feedback-driven performances, visual follow and BMP581 recovery | Host regressions passed; current powered follow and extended bus stability await acceptance |
| P1 tablet telemetry | Integrated and installed; computer/Mosaico/tablet hotspot test is next |
| N1 / CSI | Hotspot sampling and export implemented; CSI remains an experimental capture path, off by default |

[Status and evidence](docs/STATUS.md) · [1.54.0 build and installation record](docs/evidence/1.54.0.json)

## Explore the project

| Folder | Contents |
| --- | --- |
| [Firmware](firmware/mosaico-vibe/projects/airboat_baseline) | AirBoat application, component tests and pinned Mosaico workspace |
| [Expressions](expression-library) | Square Pop pack, authoring tools and interactive preview |
| [P1 tablet](experience/p1-tablet) | Scene experience, expression graph and hardware telemetry view |
| [Radio experiments](experiments/radio-perception-wifi-detect) | Hotspot/CSI sampling, replay and analysis |
| [Hardware](hardware/README.md) | Motor directions, sensor bus, servo and power connections |

![P1 scene and hardware telemetry preview](docs/media/p1-hardware-overview.png)

The P1 image shows the scene preview. Live hotspot acceptance is tracked in the status page.

## Run it

Start with the [build and preview guide](docs/BUILD.md). Firmware uses ESP-IDF `7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe` and targets `esp32s31`. Device updates use the official Mosaico CLI.

```sh
git clone https://github.com/404-NOT-FOUND-ERROR/ESP-UNION-Airship.git
cd ESP-UNION-Airship
python -m http.server 8000
```

Open `http://localhost:8000/expression-library/docs/product/expression-square-review.html` for the expression preview. P1 startup is documented in [TABLET-START.zh-CN.md](experience/p1-tablet/TABLET-START.zh-CN.md).

## Next

Complete tethered follow and long-running sensor checks, then refine “you caught me”, catch-up/reunion, walk invitations and the photo diary. Phone weather context and CSI presence cues are planned extensions. Each proposal includes its hardware path and acceptance step in the [roadmap](docs/ROADMAP.md).

## Credits and licensing

Built on [ESP-Mosaico](https://github.com/esp-mosaico/esp-mosaico-vibe), Xiaozhi, ESP-SR, ESP-DL and Bosch SensorAPI; inspired by [ESP-AirPuff](https://gitee.com/esp-friends/esp-airpuff). The root repository retains its MIT license; component source, fonts, expression references and music retain their respective rights. See [third-party notices](docs/THIRD_PARTY.md).
