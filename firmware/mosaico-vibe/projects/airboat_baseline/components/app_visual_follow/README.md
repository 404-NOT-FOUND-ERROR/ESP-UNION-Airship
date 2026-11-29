# Visual follow

The portable, allocation-free coordinator consumes upright person boxes and original
capture timestamps. One caller owns each instance; it has no camera, hardware,
clock or task. It depends on `app_person_follow` geometry and flight intent types.

`start` requires three distinct fresh single-person frames before producing outputs.
Box width anchors relative apparent distance; it is not a metre or identity estimate.
An overlap tracker retains only an unambiguous target. Frame/anchor age is bounded
at 1500 ms from capture, based on measured S31 full-frame age 0.5–0.8 s and roughly
0.4 s/frame. The preview keeps its independent 800 ms anchor default. A lost target
requires explicit restart; a cached frame cannot acquire or renew motion.

Yaw has a ±10% frame-width dead zone, gain 55 degrees/normalized-width and ±20°
maximum target offset. Smaller than 83% of starting width requests +350 permille;
larger than 125% requests -350. Push/coast lasts 2400/1600 ms, under saved motor caps.
Near the top/bottom (38%/62%) with consistent size change (86%/118%), two frames
request a 10° head step within center ±10°. Head changes are separated by 5 s.
The output then withdraws propulsion. Only caller-confirmed settle and three new
post-settle frames allow motion again; initial width remains the range reference.

`ui_follow_control` owns the runtime instance. It checks saved bow/stern and servo-up
calibration, PCA and height, disarms before each head step and waits 400 ms of quiet
fresh posture after the 1.5 s servo settle. The peripheral owner holds channel 0;
the motor owner compensates the settled one-axis joint on the onboard IMU while
disarmed and reanchors estimation. No propulsion uses samples during head motion.
No physical SG90 angle sensor exists: settle is time/IMU based, subject to mount
calibration and later powered acceptance.

Follow uses the existing motor arbiter FOLLOW source, 200 ms intents bounded by
original capture expiry, 150 ms UI heartbeat, 100 ms IMU and 350 ms BMP freshness.
M1 is closed-loop heading, M3 bounded thrust, M2 existing relative-height correction.
Voice can coexist with following. Explicit stop, face tap, navigation, manual takeover,
emergency, music/camera handoff and sensor failure disarm and release the head hold.
The GSP owner also rejects stale BMP/IMU snapshots and checks motor submit/pause
results on every follow tick. A failed precondition or runtime handoff fails closed;
host and remote status expose the specific stop reason. Lost targets require an
explicit restart instead of silently resuming propulsion.
Minimal use: start, call update for snapshots/ticks, execute a head request only after
zero propulsion, call head_settled, and stop on ownership loss.
