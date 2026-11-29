# app_motor_control

## Runtime diagnostics

The 10 ms priority-8 motor owner publishes fixed-size copies under its snapshot
spinlock; it does not format or print routine diagnostics. A priority-1 observer
owns formatting buffers, samples published state every 100 ms, and emits the
existing motion/IMU summaries once per second plus 10-second timing maxima.
The raw IMU copy comes from the already-bound read-only sensor snapshot; the
observer never touches hardware, command queues or heartbeat timestamps.

Motor transitions are sampled diagnostics and may coalesce between observations.
Automatic stops additionally retain the latest captured reason/heartbeat age
with a monotonically increasing stop count, independent of later preparation.
Slow logging can delay these messages but never holds the control snapshot lock
or a command/lifecycle mutex. Allocation of the diagnostic completion semaphore is checked;
observer task creation failure leaves the inhibited control service available
without routine logs. Destroy waits for both owners; on timeout the context
remains valid for retry. The observer's 4 KiB stack and formatting buffers are
owned by the component and allocated once, not per sample.

This component owns the motor-safety state, continuous manual control and three-motor bench adapter on a dedicated periodic
task. The ESP-IDF task and Windows simulator worker use a nominal 10 ms cycle
and a monotonic clock. Both expose the same public API.

`app_motor_control_post()` accepts ARM, DISARM, E-STOP, CLEAR, BENCH_PREPARE and
BENCH_M1/M2/M3/ALL requests. Selection stops all outputs and requires preparation
again. Selection uses the priority slot and flushes ordinary requests; the newest
selection wins, while a pending stop or E-STOP retains precedence.
`app_motor_control_submit()` accepts a three-axis command in the range
`-1000..1000` and records its receipt time before enqueueing. The shared private
inbox holds at most eight ordinary requests. A full inbox rejects ordinary
requests with `APP_MOTOR_CONTROL_QUEUE_FULL`. DISARM and E-STOP use a separate
priority slot and discard pending ordinary requests; E-STOP takes precedence
over a pending DISARM. Both platform workers take requests under the same
lifecycle lock used by producers, so priority and FIFO ordering have identical
semantics. At most eight ordinary requests are processed between safety ticks,
followed by a final priority check.

Only the worker calls `app_motor_safety`. It applies queued command timestamps,
ticks the safety state on a nominal 10 ms cycle, and publishes a snapshot. A
priority request posted during a cycle is handled by the owner loop on its
final priority check or following cycle. This describes software state
handling. BENCH_PREPARE explicitly claims the GPIO/PWM adapter; ordinary ARM
only changes virtual safety state. A separate physical power switch belongs to the harness. UI and future
input adapters exchange requests and copied snapshots; they do not access the
safety handle. Call these APIs from task/thread context, not an ISR. Stop all
producers and readers before `app_motor_control_destroy()`. Destroy requests a
final DISARM and waits up to 1000 ms; on timeout the handle remains valid so
the caller can retry after the worker exits.

The command watchdog is 250 ms and reversal dead time is 50 ms. The owner
allocates an inert `app_motor_drv8833` at creation; boot and navigation do not
claim H1 pins. BENCH_PREPARE starts the adapter at zero, then `bench_pulse()`
accepts signed 100..1000 commands in steps of 100 for M1. `bench_pulse_axis()` targets the
acknowledged selection: M1=0, M2=1, M3=2, ALL=3. A mismatched request is rejected.
ALL sets three identical commands in the same owner cycle, sharing one deadline.
General submit() remains virtual outside physical modes and is rejected inside them.
The pulse deadline is fixed at receipt + 200ms; queued or repeated taps cannot
extend an active pulse. Clock wrap uses unsigned subtraction. A normal expiry
returns to ready at zero; a delayed owner at >=250ms closes the session.

Every owner tick applies safety -> output gate -> DRV8833, then publishes both
safety and bench snapshots. `read_bench()` reports the last successful HAL
plan in `applied_motor[3]`, not measured electrical output or actual rotation.
The compatibility `applied` field reports the selected motor, or M1 for ALL.
The IDF HAL uses timer2/channels2..7 to preserve BSP haptics and power-ramp resources.

DISARM, E-STOP, leave-page and destroy stop all six inputs. Pending priority stops
flush the ordinary queue and reject new prepare/pulse requests until consumed.
E-STOP remains latched; CLEAR leaves the session disarmed. Adapter faults latch
for the boot and require a restart. A failed stop does not claim a successful
zero in the applied snapshot. GPIOs stay low after first use until reboot;
remove Interaction before preparation and reboot before reattaching it.

The 200ms bound assumes the owner remains scheduled; it is not an independent
hardware watchdog. The HAL path does not allocate per tick. The shared 3.3V
rail stays enabled on stop so display/audio/IMU remain available.

Run `host/test-host.ps1` for the Windows worker and shared inbox tests. These
tests validate ownership, deterministic queue capacity and priority ordering,
command receipt time, the command watchdog and shutdown. They do not validate
ESP-IDF scheduling or physical motors.

## Continuous manual mode · 1.20.0

MANUAL_PREPARE starts at zero. Preparing bench/manual stops the other mode first;
same-mode prepare is idempotent. manual_submit copies a complete three-axis
vector (-1000..1000 permille), source, epoch, nonzero sequence and 1..250ms
validity. Receipt time is assigned under the producer lock. Touch renews every
50ms. Sources are TOUCH and PHONE; app_remote owns phone pairing and cross-boot
identity. Epochs are valid only in this boot-lifetime owner instance.

The owner validates mode, source, epoch, order, received age and the previous
lease before renewal. Old packets do not renew; delayed packets cannot revive a
timed-out session. Expiry closes preparation. Sequence comparison uses unsigned
half-range ordering, skips zero and supports wrap; age uses unsigned subtraction.
The original >=50ms reversal gap remains. MANUAL_RELEASE writes all-zero inputs,
clears the command, renews the token and stays ready. It retains PWM and the shared
3.3V rail. DISARM, page exit, configuration, E-STOP and destroy close preparation;
CLEAR only clears the latch. Only the owner calls safety/gate/HAL.

The shared inbox has one latest complete manual packet beside the eight-entry
FIFO and priority slot. Only newer packets of the same epoch/source replace it.
Stops clear both queues; E-STOP wins, DISARM cannot be downgraded to RELEASE.
Pending priority stops reject prepare/pulse/manual requests. Workers recheck
priority before HAL. Stop latency follows owner scheduling (nominal 10ms).

manual_configure copies a RAM-only mapping through the priority stop path.
Each physical output sums three signed coefficients (-1000..1000), divides by
1000, applies minimum nonzero duty, then clamps to its limit (0..1000 permille).
Zero stays zero. Defaults: identity, minimum 0, limit 1000. Configuration stops
both modes and requires preparation; pending E-STOP rejects configuration.
Installation, polarity, starting duty and thrust are calibrated separately.

read_manual copies mode/source/token/order/age, mapping, timeout/fault and last
successful HAL plan. Post success means copied to inbox; read for acknowledgement.
Public calls are thread/task-safe, not ISR-safe. Buffers remain stable during
the call. Stop readers/producers before destroy. No per-tick allocations; request
objects are under 128 bytes, snapshots are instance-owned. Private IDF dependency
esp_timer supplies the monotonic clock. Lifecycle and error contracts above apply.

Usage: create → MANUAL_PREPARE → observe enabled/new epoch → full vector every
50ms → MANUAL_RELEASE → observe zero/new epoch → DISARM → destroy.
Run host/test-manual.ps1 for 8 injected-HAL/public-owner groups, plus the 7 legacy
owner and 10 driver groups. Native pointers and target build evidence live in
research/stage5-motors/20261117-manual-control/. Physical operation is separate.

## Phone source · 1.21.0

REMOTE_PREPARE and REMOTE_RELEASE select PHONE. Preparing PHONE is rejected while
local touch or bench is enabled; local touch preparation is rejected while PHONE
is enabled. All sources share the same owner, latest packet slot, reversal gap,
mapping and stop priority. REMOTE_RELEASE accepts only PHONE and renews the epoch
at zero. DISARM and E-STOP remain source-independent priority requests.

The network adapter passes the remaining server-ticket lifetime as valid_for_ms,
so network delay consumes the 250ms lease. Status traffic does not renew movement.
Public post success acknowledges copying, not application: the adapter observes
the source/epoch in read_manual before accepting movement. Protocol and real-owner
HTTP/browser evidence: research/stage5-motors/20261117-phone-control/.

## Automatic body motion · 1.29.0 candidate

`app_motor_motion.h` adds AUTOMATIC to the same boot-lifetime owner. Its 10 ms
worker alone holds F0 estimation, motion arbitration, safety/gate and GPIO/PWM.
The former independent F0 observer is no longer started by `main`. The bound
IMU callback only copies a nonblocking snapshot, and its context outlives motor
destruction. Configuration and lifecycle allocations happen outside sample
processing; there is no per-tick allocation. UI never calls the driver.

Lifecycle: create -> bind sensor once -> configure installation -> observe saved
and matching profile, fresh attitude/new epoch -> explicit prepare -> submit
copied body candidates and heartbeat -> scoped stop -> destroy. Configuration
success means queued; preparation also needs an observed acknowledgement.
Public APIs use the existing owner synchronization, are thread/task safe and
are not ISR safe. Keep input buffers stable through each call. Existing error
codes, quiesce-before-destroy and timeout-retains-handle contracts apply.

Automatic commands carry owner epoch, original monotonic microsecond timestamp,
pause and a body candidate with generation, sequence and original deadline.
The UI refreshes its heartbeat every nominal 50 ms; 150 ms without a fresh
heartbeat, invalid/100 ms old IMU or >60-degree tilt closes preparation. An old
packet cannot reopen it. All clocks share the IMU monotonic origin. The arbiter
and flight target retain absolute expiry; output conversion never awards a new
lease. Pause/cancel blocks the old episode; resuming needs a new generation.

The automatic path controls relative yaw and finite play translation. It maps the yaw correction
through signed physical-channel coefficients, minimum nonzero duty and per-output
caps, preserving zero and the existing 50 ms reversal gap and 1000-permille hardware ceiling and saved per-channel caps.
Heading uses six-axis relative integration, not a compass or absolute position.
Controller gains and actual response remain subject to tethered calibration.

For the confirmed installation, body lift drives M2 (+up) and thrust drives M3
(+forward). These pulses are accepted only on motors excluded from yaw mixing
(their installation label "不参与" means yaw only). No additive double mapping
occurs. Nonzero translation has a 300-permille breakaway floor, then saved minimum
and cap are applied; a lower saved cap still wins. Zero stays zero. Direction
changes use the existing 50 ms dead time. All three axes share arbiter ownership
and the original frame deadline. NVS profile format remains version 1 / 32 bytes.
M3 remains finite open-loop choreography; no displacement/position estimate is made.
An optional environment callback supplies BMP581 relative height and vertical rate.
When present, preparation waits for a stable pressure baseline; M2 combines the
finite lift cue with bounded height/rate correction. The session anchors height
at prepare and integrates lift intent at at most 20cm/s, bounded to +/-50cm from
that anchor. Correction is capped at 40%, then the saved motor cap still wins.
Quiet idle/coast may hold height; explicit pause, invalid/expired action, strong
tilt, head movement, stale data, heartbeat expiry and E-STOP cut outputs. Height
data cannot disappear into open-loop operation after the session has used it.
These are uncalibrated candidate gains until tethered physical acceptance.

Touch or phone preparation may take over AUTOMATIC at zero. Late automatic
prepare/input/scoped stop cannot steal or cancel the newer manual session.
E-STOP remains source independent and latched; clear returns disarmed. Restart
does not restore preparation, even when the installation profile is retained.

The motion snapshot retains `stop_reason` and the heartbeat age measured at
automatic expiry. Reasons distinguish UI heartbeat, attitude availability and
tilt. The IDF owner captures these on the prepared-to-stopped edge and the read-only
observer prints the latest captured stop; the manual
snapshot's timeout flag is a separate manual-control diagnostic.

UI owns `app_body_response`; it only submits copied finite expression candidates.
The body page provides bounded left/right 10-degree (3 s), three-axis look
(8.3 s) and sway (10.8 s) requests using the same clips as idle play.
Only its explicit return-to-companion preserves preparation; other
navigation stops it. Finite eligible expression timelines can then reach the
same owner. D1/D3 scene choreography and physical outcomes are separate work.

Run `host/test-motion.ps1`: 13 groups exercise real estimator/arbiter/safety,
injected HAL and the public PC worker. Shared native GSP additionally exercises
14 UI/persistence flows. Hardware installation and motor acceptance are recorded
separately under `research/stage5-motors/20261119-221500-body-control/`.

The IDF motor task runs at priority 8, onboard IMU at 7 and the GSP owner at 6.
WebSocket's configured priority is 5, but the real task was observed at inherited
priority 18 during TLS reconnect. Priority settings alone do not bound that work;
the pinned connect-lock patch is documented in `app_xiaozhi/README.md`.
Every 10 seconds, `timing` reports the maximum motor loop interval and valid
attitude age for that window. This is observation, not a watchdog renewal.
The 150 ms UI lease, 100 ms attitude limit and explicit preparation are unchanged.

Large-balloon body episodes withdraw on roll/pitch >25 degrees or any body gyro
axis / yaw rate >45 deg/s (or nonfinite values). This clears all three outputs
and blocks that generation, while retaining preparation. The 60-degree hard
stop, 100 ms stale cutoff, 150 ms heartbeat and physical saved caps remain
independent. Dedicated idle zero frames also set heading correction cap zero;
all-axis coast still passes through fresh short requests, never a long lease.
