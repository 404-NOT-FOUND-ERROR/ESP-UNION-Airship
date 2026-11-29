# app_body_response · shared response to relative-heading candidate

Portable C adapter from the existing `app_response` / `app_expression_timeline`
to a heading candidate and optional copied lift/thrust pulses sharing its lease.
Public dependencies: `app_response`, `app_flight`.
No tasks, allocation, hardware, UI, network or motor calls. This component is
compiled for S31 and exercised on the host; runtime composition is the F1 step.

## Ownership and use

The caller owns one `app_body_response_t`. Initialize once per boot/lifetime;
serialize update and cancel with the response owner. Inputs are borrowed only
during a call; output is a copied snapshot. `init` returns false for invalid
configuration and leaves an uninitialized zero object. `update` returns false
for invalid arguments, clears the output and withdraws an existing target.
Data/permission/timing outcomes return true with a non-active state.

```c
app_body_response_config_t config;
app_body_response_default_config(&config);
/* Instance storage belongs to the composition owner. */
app_body_response_init(&body, &config);
app_body_response_update(&body, &response, &selected, &companion,
                         &attitude, now_us, &candidate);
```

`now_us` shares a monotonic origin with response milliseconds; conversion uses
`(uint32_t)(now_us/1000)`, preserving millisecond wrap. An upstream source
arbiter consumes the candidate. When this source is selected, submit each new
sequence once to the **same** F0 estimator used for the attitude snapshot;
otherwise withdraw it. Cancellation of F0 belongs to that arbiter, so an
inactive expression cannot cancel a manual/follow source. The sole
`app_motor_control` output task remains the future actuator owner.

## Mapping and timing

- Reuses the canonical LOOK (2300ms) and TAIL_WAG (1700ms) clips. Other gestures,
  quiet/listen/think levels, face-gallery preview and spin have no body target.
- Song dance keeps the original music clock and pause intervals. Only each
  propeller-on pulse lasts three times as long; audio speed and length, motor
  leases, cancellation, and safety deadlines stay unchanged.
- Idle-only LOOK/SWAY variants carry lift/thrust (-350..350 permille) alongside
  the mirrored yaw offset (idle LOOK +/-15 degrees). Large-balloon LOOK/SWAY
  last 8.3/10.8 s; an all-zero idle vector sets the yaw correction cap to zero
  too, so reversal pauses coast rather than driving back to the anchor.
  Both translations clear on every withdrawal. They
  share heading generation, sequence and expiry through the motor arbiter.
- Normalized yaw intent is interpreted as an **offset from the heading at the
  beginning of this response**. Default scale: 30 degrees per 1000 intent,
  capped at 15 degrees. Legacy LOOK peaks at +/-6.6 degrees and TAIL_WAG at
  +4.5/-3.9 degrees. These are software preview parameters for tether tuning.
- FRD yaw is positive right. Absolute epoch-relative targets wrap to +/-180
  degrees. F0 computes the shortest heading error and bounded correction.
- Each target retains the frame's original issue instant. Expiry is the
  earliest of the frame's remaining lifetime, configured lease (<=100ms), and
  flight data freshness. Repeated reads return the **same sequence/deadline**.
  Neither new sensor data nor a delayed duplicate read renews that frame.
- Scope is response revision + action epoch + voice generation; flight epoch
  is anchored too. A response must begin within 100ms of its first frame.
  Once cancelled, expired, suppressed, stale or reanchored, that scope cannot
  resume. A new response revision is required; old revisions are rejected.
- The same scope loses eligibility on invalid/out-of-range pose, clock
  regression, stale response, wrong epoch, leaving TETHERED/motion permission,
  manual control, higher-priority response or timeline completion. A target
  sequence increases across all scopes/cancels; exhaustion withdraws it.
- `cancel()` synchronously clears this source's candidate and blocks its
  current scope. Sensor recovery and returning to the screen do not replay it.

## Verification

`host/test-host.ps1` compiles real response/timeline/body/F0 C under strict
warnings; 20 behavioral groups cover eye/body keyframes, F0 composition,
original deadlines, delayed/duplicate frames, preemption/no replay, sensor
epoch changes, clock wrap, heading wrap, bounded config and audible replies.

`host/response_trace.c` uses the actual EAF C decoder/player/compositor and
exports seven scenarios, 483 timestamped samples and 103 unique RGB565 frames.
The HTML viewer only reads traces and interpolates view geometry. Its hull
shows a **requested heading**, not a simulated plant or measured airframe.
Actual EAF animation is preserved; timeline gaze values are not substituted
for those frames. UI/runtime integration and physical tuning are later stages.

1.38.0 adds an upstream discretionary participation flag: current/snapshot body
permission must both be true to read motion. `face_emote` and `face_cue` may
change within one response revision; they do not alter this adapter's scope,
anchor, sequence or source lease. A visual-only response is suppressed for the
whole scope, including when the cooldown later elapses. Host groups total 19,
including four face phases with one continuously fresh heading candidate.
