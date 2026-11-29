# System architecture

The companion has three cooperating paths: conversation and expression, sensing and motion, and a paired local web interface.

```mermaid
flowchart LR
    U[Voice or touch] --> X[Xiaozhi session]
    X --> R[Semantic response]
    R --> E[Square Pop expression player]
    E --> D[Mosaico display]
    R --> A[Motion arbiter]
    C[Camera and person detector] --> F[Visual follow]
    I[BMI270 attitude] --> FC[Flight controller]
    B[BMP581 relative height] --> FC
    F --> A
    A --> FC
    FC --> M[Single motor owner]
    M --> P[M1 yaw · M2 lift · M3 forward]
    F --> S[PCA9685 and SG90 tilt]
    W[Paired phone or P1 tablet] <--> T[Local remote service]
    T --> A
    T <--> X
    T <--> E
    T <--> M
```

## Conversation and expression

The Xiaozhi session is the network/dialogue owner. The audio worker owns capture, Opus, codec, I²S and speaker state. Wake detection enters the same conversation path as tapping the face.

`app_response` routes semantic events into the expression timeline and body requests. Square Pop renders full 480 × 480 frames from a pinned AFM pack. Entry, body and exit phases follow their authored keyframes. Rendering updates the display; it does not retrigger semantic events or motor actions.

Dialogue and body timing are independent. New semantics may update the face and speech while a body movement is active. The active movement continues; new body requests arriving during it are dropped. Explicit stop, manual takeover, navigation and safety faults may stop the movement.

## Sensing and motion

The camera has one owner and bounded frame leases. Person detection produces current boxes; selection and overlap continuity choose a target for the current follow session. M1 corrects horizontal error, M3 uses relative person-box size for short forward/reverse corrections, and M2 uses relative height feedback. Near a vertical image edge, the controller stops propulsion before a bounded 10° head adjustment, waits for stillness and fresh frames, then resumes.

The motor service owns the three hardware outputs. It consumes finite requests, current attitude/height snapshots and command deadlines. Stale observations, target loss, actuator failure and explicit stop withdraw propulsion. Recovery of a sensor does not automatically restart a stopped follow session.

The onboard BMI270 supplies attitude for the current fixed/known head arrangement. BMP581 supplies pressure-derived relative height and vertical-rate observations. PCA9685 channel 0 supplies SG90 control pulses. The current installation uses M1 for yaw, M2 for lift and M3 for forward/reverse; M3's zero yaw mix means it does not assist turning.

## Local web interface

The Mosaico opens its HTTP controller after an explicit user request. A six-digit code establishes a paired session. Resume tickets support reconnecting after a phone locks or the browser is suspended. Motor control still uses fresh, expiring requests and stops when those requests cease.

The P1 tablet uses the same paired device path through a computer on the same hotspot. Workbench telemetry carries expression frame/state, listening state, recognized input, reply text and motor-driver request values. The hardware view visualizes those values; it does not create a second flight controller.

## Build and update

- ESP32-S31, pinned ESP-IDF `7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe`.
- AirBoat app version 1.54.0 in the normal build; CSI remains an explicit opt-in profile.
- Official Mosaico product CLI for build/simulator/device workflows.
- Code-only update when the complete partition table and UI resources match; system update when resources change.
- Retained Vibe Mode, NVS settings and device identity stay owned by the Mosaico update contract.

Dependency origins and retained licenses are listed in [Third-party components](THIRD_PARTY.md).
