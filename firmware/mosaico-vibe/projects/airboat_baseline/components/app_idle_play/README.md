# Idle play

Pure C scheduler owned by the GSP loop. Quiet waits last 60–120 seconds; each
expiry chooses left-first looking, right-first looking, swaying, a relaxed
face or a wink without an adjacent repeat. Two of five options are face-only. The seed is supplied once by the composition owner. No heap,
threads, I/O, camera, audio or motor calls; public app_flight snapshot types only.

Initialize once with `app_idle_play_init()`, then tick from the owning loop.
`eligible` means home settled, no voice/touch/manual/priority response, healthy
observations and no arriving person. A person already quietly watching does not
prevent play. Unknown camera data cannot stand in for an empty scene. Set
`quiet=false` throughout a running response; the next full wait starts afterwards.
`app_idle_play_interrupt()` drops pending work immediately. UINT32 millisecond
wrap is supported for gaps under half the clock range; backwards time resets.

The caller cancels its active idle response when eligibility is lost. Choices
map to bounded `app_response` timelines. Only a separately prepared motor session
can consume them through body adapter → arbiter → motor owner. At boot and in
BERTH, these same choices are expressions only. No delayed replay or motor
commands are produced here. `count` is diagnostic, not physical completion.

The response layer selects dedicated three-axis idle clips. Large-balloon LOOK
and SWAY coordinate all three axes with longer drive phases than the 1.31
baseline. The scheduler chooses and times episodes only; vector mapping,
per-motor limits, expiry and cancellation stay with their existing owners.

Prepared body sessions call `app_idle_play_settled` before ticking a quiet wait.
It requires continuous fresh (<100 ms) flight data, roll/pitch <=15 degrees and
all body gyro axes / yaw rate <=5 deg/s for 1.5 seconds. Bad samples, gaps,
epoch changes or clock regression drop the pending wait. Running play resets
this gate only for the next wait; its own movement does not self-cancel. BERTH
keeps expression-only scheduling. The UI cancels active play if the motor arbiter
reports bad posture/rate; no old episode is resumed.

Large-balloon LOOK lasts 8.3 s, SWAY 10.8 s. Each propulsion lobe is at least
twice its former duration, with >=1.2 s all-axis coasts before reversal and at
the end. These durations never replace the 100 ms intent expiry or 150 ms owner
heartbeat. Physical amplitude and airframe response need tethered acceptance.

In 1.38.0, face-only options still consume one complete 60–120 s quiet wait.
They finish after 3.2/2.6 s and restart a new full wait; no catch-up propulsion.
Response-level discretionary cooldown may additionally keep a body-style
expression motor-free. The scheduler never prepares a motor or replays skipped
actions, and observed choice counts do not imply physical movement.
