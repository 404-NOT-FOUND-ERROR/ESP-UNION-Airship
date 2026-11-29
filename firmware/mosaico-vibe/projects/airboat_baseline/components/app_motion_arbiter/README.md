# app_motion_arbiter · automatic motion ownership

Portable C arbitration between body-expression and future person-follow yaw
targets. An explicit guard gives emergency stop, manual control and conversation
priority. Public dependency: `app_flight` target/snapshot types. No tasks, UI,
hardware, network, GPIO, motor calls or per-tick allocation. Runtime composition
belongs to F1 after electrical, mounting and tether validation.

Body requests may also carry lift/thrust (-1000..1000 permille). They are part
of the immutable source frame, published only with an accepted heading target,
and cleared on every withdrawal. A duplicate sequence cannot mutate translation;
expiry, pause, stale IMU, takeover and E-STOP stop the full vector. Follow mode
rejects translation until its own control contract is implemented. Physical
mapping and per-motor caps remain the motor owner's responsibility.

## Ownership and lifecycle

`create` validates bounds and allocates one opaque instance; failure leaves the
output handle NULL. `destroy` accepts NULL and clears the caller's handle.
One composition owner serializes prepare/stop/clear/update and is the **only**
target writer to its associated F0 estimator. Stop before destroying the instance
and consume the pending cancellation while the estimator still exists.

```c
app_motion_config_t config;
app_motion_default_config(&config);
app_motion_arbiter_create(&config, &motion);
app_motion_arbiter_prepare(motion, APP_MOTION_BODY_MODE, now_us);
/* Publish both source snapshots every tick; inactive generations are retained. */
app_motion_arbiter_update(motion, &guard, &attitude,
                          &body_request, &follow_request, now_us, &result);
if (result.cancel_target) app_flight_cancel_target(flight, now_us);
if (result.submit_target && !app_flight_set_target(flight, &result.target, now_us)) {
    /* Composition owner closes the session on a downstream rejection. */
    app_motion_arbiter_stop(motion, false, now_us);
}
```

The example omits return handling for brevity; check create/prepare/update in real
composition. `update` returns false for invalid pointers/manual source; it closes
preparation and withdraws its target. A supplied result still carries the pending
cancel. With NULL result, cancellation remains pending for the next valid call.
Other timing/permission outcomes return true with a non-active state.

`submit_target`/`cancel_target` are **one-call events**, consumed in the serialized
call that generated them. They are never both true. A repeated snapshot must not
be resubmitted to F0. Cancellation is deferred until an update publishes it;
the future composition owner consumes it in the same control iteration. Existing
motor stop/E-STOP stays with the existing sole motor task. This module is not a
replacement for that immediate stop path.

## Sources, episodes and handover

- The guard represents emergency stop, motion permission, an active manual
  session (TOUCH/PHONE even when no button is held), and paused automatic action
  (conversation/navigation). Emergency stop latches; clear returns to disarmed.
- Explicit prepare chooses BODY or FOLLOW mode. FOLLOW never falls back to an
  idle expression when the target disappears. Mode changes stop the old target.
- Each source has a nonzero, strictly increasing **generation** identifying an
  episode. For BODY it is the adapter's monotonic mapping of response identity;
  for FOLLOW it is a future explicit person selection/run episode. Resetting a
  source component also needs a new generation. `generation=0` means no episode.
- Request sequence is source-local and increasing within the episode. All fields
  of a duplicate sequence are immutable. Old generation/sequence messages cannot
  replace or renew a valid current target. Mutating the current sequence cancels
  the episode. A global output sequence is assigned to newly accepted targets
  for F0, avoiding collisions when source-local sequences restart.
- Publish **both** source snapshots every update, including their last generation
  while inactive. Inactivity, being unselected, manual takeover, pause, data loss,
  expiry and mode preparation consume observed episodes. Recovery requires a new
  generation. Events arriving during takeover cannot replay after release.
- Once a pending stop is published, the cancellation call establishes F0's
  issuance floor. The following target must be a new episode issued after that
  floor; the stopping tick never cancels and submits together.

## Time and data

All timestamps share the estimator's monotonic microsecond clock. Preparation,
stop and recovery advance an issuance floor; requests predating it are rejected.
Original target issue/expiry are preserved; reading new IMU data never renews the
lease. A previous target expiring at `now` is cancelled before accepting another
frame, including a newer frame of the same episode. Clock regression disarms and
requires explicit preparation after time catches up.

Defaults: target lifetime <=250000us, attitude age <100000us, roll/pitch <=60deg,
measured rate on every body axis and commanded rate <=45deg/s, default correction cap 300permille; configurable up to 1000permille. All bounds are validated and should
match the associated F0 configuration. Epoch changes while active, stale/future
data, invalid heading, nonfinite/excessive gyro rates or excessive tilt cancel
the source episode. The motor owner uses a 25-degree episode tilt limit, while
its independent 60-degree hard stop still disarms. A posture abort retains
preparation but blocks the same episode after recovery. Positions,
altitude, body-to-motor allocation and physical gains remain later work.

## Verification

`host/test-host.ps1` compiles the production C with strict warnings and runs
17 behavioral groups. It composes the actual response/timeline/body adapter,
arbiter and F0 estimator, plus deterministic source handover, replay, expiry,
invalid inputs, manual sessions, conversation, E-STOP and data recovery cases.
`host/motion_trace.c` emits deterministic traces for the offline viewer; FOLLOW
inputs there are synthetic targets, not results of a live person detector.
Target compilation and runtime/physical acceptance are recorded separately.
