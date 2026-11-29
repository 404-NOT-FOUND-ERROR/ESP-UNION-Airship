# Desktop invitation

Pure C, single-caller scene state, composed by the existing GSP UI owner.
Dependencies: `app_time` and standard C. It never opens audio or controls motors.

`init -> request -> tick -> dispatched -> finish`. Requests carry increasing uint32
sequences; wrap is supported. A booking is 1 ms to 24 h and clears at reboot.
A due booking remains cancellable until dispatch. A manual immediate invitation
replaces a previous booking. Delivery expires 30 s after the original due time.
Explicit phone requests and
timers run at the chosen time; future autonomous sensors apply a cooldown at admission.
Active conversations are never replaced by another invitation.

The UI submits a fixed Opus prompt via `app_xiaozhi_prompt`, which opens a
receive-first turn and sends `listen/start → Opus → listen/stop`. The prompt
is context for Xiaozhi; Xiaozhi generates the actual spoken reply. Once playback
ends, voice input reopens. The registered time tool writes confirmed bookings
through the UI owner, and the same time core holds countdowns and clock alarms.
The opening prompt asks only for an invitation now. The time tool describes
when to offer a later time, ask for a different delay, or end the invitation,
based on the user's actual subsequent reply. Its worker rejects mutations
tagged as originating from the device prompt before they reach the UI mailbox.
The UI owner also rejects time mutations before the opening reply completes.
Generate another scene asset with `tools/make-scene-prompt.ps1`, supplying an
opening only; later user-reply branches belong in tool dialogue guidance. The script checks the
voice transport's frame and byte limits. The current booking destination is walk.

Phone pairing authenticates scene requests; it does not grant motor ownership.
Cancellation uses the existing priority voice cancel and retires its transport.
Snapshots distinguish scheduled/pending/active/finished/error; they do not claim
the user accepted a walk or that a physical action happened.

Host checks establish state and protocol behavior. Cloud semantic response and
real sound/touch remain separate device acceptance steps.
