# app_expression_timeline

`app_expression_timeline` stores seven expression-and-motion clips as static
keyframes: wake, look-around, tail-wag, spin preview, quiet, idle-look and idle-sway. Each sample
contains gaze, eye openness, smile, expression, normalized axis intent
(`-1000..1000`) and a 100 ms maximum intent lifetime. Sampling is deterministic
and uses a wrap-safe millisecond clock.

Idle-look (2300 ms) and idle-sway (1700 ms) add signed lift/thrust pulses to the
existing yaw pattern. Axis order is lift (+up), yaw (+right), thrust (+forward).
Translation peaks at 350 permille, starts/finishes at zero and uses the same
sample identity and 100 ms lease. Only the idle recipe selects these clips;
legacy reply, tilt, gallery and preparation clips retain their previous axes.

`read_motion()` accepts a sample only when the live timeline still has the same
clip and revision, the sample is within its lifetime, and its action epoch,
mode and safety snapshot still permit motion. It returns zero intent after
expiry, replay, cancellation, in berth/preview, under a safety lock or for the
spin-preview clip. The spin remains visual-only until a separate physical
turning action has heading feedback and drift validation.

The component has no task, heap allocation, GPIO or driver dependency. It is
host-tested and part of the ESP-IDF build graph. The runtime UI has sampled it
since 1.3.x. In the 1.12.0 candidate, `app_response` owns that same timeline and
selects one response for its face/body adapters; the UI no longer owns a parallel
timeline. `duration_ms()` exposes the canonical clip duration so response expiry
does not duplicate keyframe constants. Physical body output has its own later
bench and tethered acceptance.
