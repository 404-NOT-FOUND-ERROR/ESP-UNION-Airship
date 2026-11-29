# app_response

Contract v1 resolves conversation, experience state and local events into one
response. The GSP owner holds one instance and calls `app_response_update()`
every 50 ms. This component owns the existing expression timeline; the UI no
longer starts a competing timeline. No task, heap allocation, network, storage,
GPIO or audio operation runs here.

## Inputs and ownership

`context` is the current copied companion state, normalized voice phase,
voice generation, local audibility, normalized emotion and played emotion cue ID, home visibility and
manual-control observation. The UI adapter verifies the dialogue generation
against the voice snapshot and resolves emotion through the immutable EAF
catalog before calling the core. The borrowed emotion string is consumed
synchronously and copied into the output; no callback pointer survives a call.

An optional event contains its kind, monotonic sequence, occurrence time,
action epoch and voice generation. Gallery preview also carries a bounded
copied catalog name and listening flag. One owner serializes calls; the module
does not lock and is not ISR-safe. Call `init()` before the first update. Null
arguments or invalid voice enums return false; event rejection is instead
reported by `snapshot.event_result`, with the current response still updated.

## Arbitration

The order is hidden (110), safety (100), user control (90), conversation (70),
preview (50), touch (40), posture (30), walking (20), idle look (10), quiet (0).
Visibility suspends presentation; the independent safety service remains active.
Listening/thinking/reply are observations from the voice owner, not duplicate
network events. Actual local playback starts reply emotion. A draining reply
with the same emotion cue continues the same response revision. A new cue ID
restarts the expression even when its name is unchanged, matching DeskBot's
SetEmotion behavior. Sentence/subtitle updates alone do not restart it.

Only one transient response is stored. Equal priority can replace it with a
new sequence. Higher priority cancels it; it is not queued for later replay.
An otherwise valid sequence is consumed even when rejected as busy or cooling
down. Event identity is owner-wide; adapters merge source events before calling
the core. All counters use uint32 wrap-safe arithmetic, with sequence comparisons
within half the uint32 range. Clock gaps must stay below that same half range.

Events older than 500 ms, future timestamps or mismatched epochs/generations
are rejected. Touch and tilt have 3 s / 4 s cooldowns; idle looks have 18 s.
These are initial software parameters, adjustable after product testing.
Preview lasts at most 30 s; local clips use the timeline's canonical duration.
A new action epoch or voice generation invalidates an old transient response.

Cancel clears a transient and blocks that voice generation. Returning home
cannot revive a cancelled or hidden conversation; only a new voice generation
unblocks it. Cancellation of actual playback remains the audio/session owner's
job. The UI posts that cancel alongside the local response event.

## Outputs and adapters

The snapshot owns its emotion string, revision, start time, priority, semantic
gesture and sampled timeline. `duration_ms` is the body intent or transient
lifetime; observed voice phases keep their face until the input phase changes.
Face rendering calls the existing EAF player when the response revision or
visual phase (`face_cue`) changes. `emote` retains the semantic episode identity;
`face_emote` carries the current staged visual cue. A one-shot EAF may finish
naturally before its response expires. A visual change never resets the body
timeline, action generation or original target deadline.

Standby and listening use `neutral`, matching DeskBot's original state entry.
AirBoat additionally replays the neutral blink on quiet-only intervals of
3.6 / 4.8 / 3.2 / 5.2 seconds. The wait restarts after a higher priority response
or hidden page; missed intervals produce at most one blink. This quiet response
uses no body clip and does not postpone the existing 25 second idle look.

The semantic gesture families retain the existing emotion vocabulary. In the
shipping UI, variation is enabled once at boot: dialogue, listening and thinking
remain expression-only. Sad, angry, crying and tired cues are never randomized
into positive faces or propulsion. Source emotion identity remains exact.
Neither semantic gestures nor a visual phase grant motor preparation.

`read_motion()` returns a zeroed result unless the selected revision, finite
body interval, timeline revision, action epoch, sample lifetime (maximum 100 ms),
TETHERED mode and all safety gates agree. The UI hands permitted candidates through the existing calibrated body adapter,
arbiter and sole motor owner. Neither cloud emotion nor a response can ARM or
CLEAR the controller.

## Minimal use

```c
/* Allocate owner, context and output as instance members, then serialize calls. */
app_response_init(&instance->response);
app_response_update(&instance->response, &instance->context, NULL, now_ms,
                    &instance->snapshot);
/* Face adapter uses snapshot.emote/listening only on revision changes. */
```

Dependencies: public `app_companion_state` and `app_expression_timeline` APIs.
No other component's private header or mutable state is accessed. The host
suite covers cancellation, replay suppression, priorities, cooldowns, scope,
clock rollover, local playback timing and motion expiry. Run `host/test-host.ps1`.

## Posture and idle producer

`app_response_triggers.h` provides a separate caller-owned pure C producer.
Initialize it once, call `interact()` on pointer-down, and call `update()` on the
same GSP owner. Its copied posture uses Mosaico body axes (front, right, down),
g and degrees/second, acquisition timestamp in microseconds and age in ms.
The UI maps the existing IMU owner's sensor coordinates through its public API.
The trigger has no IMU, ESP-IDF or platform dependency.

The baseline settles for 800 ms within 4 degrees. A 22 degree deviation lasting
200 ms emits one TILT proposal. A 300 ms return within 10 degrees rearms it;
the response core retains its independent 4 second cooldown. Duplicate samples
do not accrue holds; invalid/stale/future/regressing samples reset the baseline.
Fresh samples after a consumer gap over 2 seconds reconfirm pending holds while
preserving an established baseline. Motion outside 0.85-1.15 g or 40 deg/s per
axis clears pending holds. Confirmation uses sample time, never UI tick count.

The `available` gate excludes dialogue, previews, hidden pages, manual/safety
states and pending user events. Exclusion rebases posture and restarts idle
timing; input is never queued for later replay. Pointer-down adds a 1.5 s grace.
The `quiet` gate restarts idle timing throughout an active local response.
After 25 s of quiet time one IDLE_LOOK is proposed, with or without an IMU.
The caller assigns the common event sequence and generations and passes the
proposal to `app_response_update()`. Counters count proposals, including any
rejected later by core cooldowns. `update()` returns false for bad arguments or
when no proposal is due; the output event is valid only on true. No lock or
allocation is used; the caller serializes all access and owns storage lifetime.

The host suite adds nine producer groups alongside the 14 response groups.
Native preview supplies a host-only IMU boundary; the device borrows the unique
`app_imu` service. The calibrated runtime submits eligible body candidates through the existing
sole motor owner; neither the trigger nor the response creates a new output path.
## Idle play in 1.30.0

The application uses `app_idle_play` for all random idle scheduling, so the old
25-second fallback producer remains callable but is disabled in this UI. Camera
unknown is never treated as absence. `app_response_cancel_idle()` withdraws only
an idle transient and does not block a voice generation. Left-first idle motion
mirrors yaw; beat_swing uses the bounded tail-wag clip. The preparation walking
acknowledgement expires after one clip, then yields to quiet. Native UI owns
submission through the body adapter and motor arbiter; only explicit TETHERED
preparation permits physical output.

Idle play in 1.31.0 selects dedicated IDLE_LOOK / IDLE_SWAY timeline clips:
M1 relative yaw plus finite M2 lift and M3 thrust. Ordinary reply/tilt/preview
clips remain unchanged. Left-first idle mirrors yaw only; lift/thrust retain
up/forward signs. The same response revision, cancellation and priority rules
own all axes, and BERTH remains expression-only.

## Expressive cadence · 1.38.0

After `init`, the composition enables `app_response_enable_variation(seed)`
once before the first update. The seed and accepted event identity choose a
small predefined variant once per event; rendering ticks never reroll it. The
base core without opt-in preserves deterministic legacy semantics for other
callers. A second enable or enable after the first update fails.

Idle choice is shared with `app_idle_play`: left/right look, sway, relaxed face,
or wink. The latter two have zero body intent for their entire finite lifetime.
A body episode requires TETHERED permission and retains all original safety gates.
Discretionary propulsion rests for at least 45 seconds after the previous
planned body finish; at most two candidate body episodes run before one is
visual-only. A suppression is fixed for that episode and cannot turn into a
delayed motor start when the cooldown expires. Direct motor diagnostics remain
deterministic and do not use this discretionary gate.

Idle LOOK keeps one 8.3 s body timeline while its face shifts at 2.6/4.4/7.1 s:
look toward the first side -> question -> opposite side -> relaxed. The mirrored
LOOK keeps its opposite order. SWAY keeps the 10.8 s timeline and changes at
2.7/5.4/8.1/9.6 s: beat_swing -> happy -> beat_swing -> funny -> relaxed. These
are existing catalog animations, without new resource assets.

TOUCH chooses wag+happy, happy-only, or loving-only; TILT chooses confused-only,
question+look, or question-only. The final 600 ms settles into a relaxed face.
Person arrival stays motor-free: surprised -> happy or wink after 1.1 s, all
within the same 2.2 s response. Voice emotion, explicit gallery selections,
safety, manual control and cancellation keep their existing meanings.

`body_enabled` is a discretionary decision, not physical proof that a motor ran.
The adapter still enforces finite fresh frames, generations, posture and source
ownership. Visual phase transitions preserve the exact response and timeline
revision, so they cannot reanchor the heading or replay an expired episode.

Current host suites: 16 response groups plus nine producer groups. Runtime UI
validation uses shared native code and real EAF playback; hardware motion, timing
and sound remain separately accepted on Mosaico.
