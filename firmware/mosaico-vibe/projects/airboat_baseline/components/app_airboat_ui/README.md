# app_airboat_ui

The shared C controller owns the AirBoat GSP pages, navigation, pointer handling,
companion state and a single `app_response` owner. That owner selects the existing
expression timeline. A 50 ms GSP timer refreshes the view and
reads the independent `app_motor_control` service. PC and ESP32-S31 use the same
controller and authored `ui/main.json`; platform adapters provide time and frames.

The paired phone's performance mailbox is consumed on this same GSP owner loop.
It admits finite look/sway recipes and catalog expression previews on a settled,
idle home page. Body preparation uses the existing saved profile and attitude;
only explicit preparation can enable it. Remote previews and ordinary voice both
use the existing response/player ownership. A first local face tap cancels the
remote performance without starting chat; a subsequent tap uses normal conversation.
The top-right home decoration is a noninteractive 12px dot, with stop controls kept
on the phone and local control pages.

Social presence accepts capture-age bounds up to 2500 ms: measured full-frame
S31 inference publishes about every 700 ms with about 1400 ms of frame age.
Expired frames still reset observation and idle waits; this does not change
the motor heartbeat, attitude freshness, or preview target-selection limits.
Native `slow_missing` / `slow_visible` fixtures replay 750 ms publication and
1450 ms capture age. Accepted idle choices are logged on-device by the existing
response adapter for bounded startup verification without preparing motors.

## Pages and input

- Home: original DeskBot EAF playback, tap-to-talk and tap-to-cancel. A 480 x 480
  Canvas fits the original 360 x 360 logical face; eyes mirror and the listening
  bar overlays independently. The shared Xiaozhi/audio services provide automatic
  endpointing, response playback and relistening. Two native Chinese subtitle
  lines show recognized user speech while thinking and the current assistant
  sentence while it plays. The server emotion selects the existing EAF asset.
- Menu: four 208 x 172 tiles for camera, control, expressions and settings. Control opens the action session: one start/stop, look/sway, manual control, phone and installation. Manual motors are a separate child page; installation opened from tools returns to tools.
- Settings directory: sound/display, connection and device tools. Audio
  and single-motor bench tests are separate tools pages. Each right swipe or 60 x 56 arrow returns one parent.
- Navigation: private `ui_navigation` owns eleven sibling page roots, a fixed parent
  map and a 240 ms cubic ease-out. Its 16 ms timer moves only two dynamic roots;
  it adds no framebuffer or worker. Inputs during transitions are ignored.
  Resource owners open after settling. The expression picker returns home.
- Sound/display: native volume/brightness sliders post percentages to `app_settings`
  and render requested/applied/save status. Slider drags consume pointer input
  without turning into page swipes. The owner persists edits; the UI does no I/O.

Home and detail backgrounds are true black for AMOLED. Deep gray cards, muted
white text and Mosaico orange identify surfaces and active controls. Defaults
are volume 20%, brightness 20%; zero volume mutes and brightness has a 5% floor.

`ui_device` services Xiaozhi's device mailbox on the same GSP owner. Voice
volume/brightness/wake edits use `app_settings`, so sliders and persisted values
share one source. Preview/home/music requests wait for their own reply generation
to reach COMPLETE. Touch, navigation, error, old generation or a 60-second
deadline withdraw the pending request. Camera uses the normal page and cleanup.
Music reuses `app_audio`; the home caption says it is playing, and one face touch
stops it without starting chat. A second touch starts the normal conversation.
Wake, social greetings, idle play and body response stay paused while music owns
audio. Voice action startup uses the same session controller as the page and phone; the tool completes only after the motor owner confirms preparation. Current preview
exit uses the original right swipe; playback-time voice commands are not enabled.

A follow selection commits on pointer release. Travel over 12 px cancels the
tap. Horizontal travel of at least 72 px and twice the vertical displacement
navigates on release. A gesture beginning in either 64 px-high slider stays
with that slider, including a release outside its bounds. The flight controls
post ARM, DISARM, E-STOP and CLEAR to the control service. Leaving the control
page posts DISARM. E-STOP remains latched across pages until CLEAR.
The separate motor bench page starts inert. Its private `ui_motor_bench` holds
only borrowed handles and snapshots; no additional task, timer or framebuffer.
Prepare explicitly enables H1, direction buttons enqueue 200ms pulses at
10/20/30%, and Stop closes the session. E-STOP locks direction buttons; Reset
clears the latch while remaining disarmed. Back/swipe posts priority DISARM
before navigation starts. Re-entry resets the selector to 10% and requires
Prepare again. Hardware faults show a restart action in place of preparation.
Normal ARM controls remain virtual; only the bench service reaches GPIO/PWM.

## Frame and resource ownership

T4's private `ui_presence` borrows the same vision owner while home is settled,
BERTH is active, the IMU is fresh/still, and chat/manual/comfort/invitation owners
are idle. It requests stop on preemption and polls cleanup without blocking GSP.
Unknown or stale frames clear observation history; they never arm a new arrival.
Fresh empty frames for 900 ms arm one reaction, then at least three person
frames spanning 400 ms produce SPOTTED. The 750 ms expression beat precedes one
short cloud greeting; entry reactions have a 20 second cooldown. Continuous
presence does not repeatedly greet, and startup presence does not count as entry.
Idle choices now belong to `app_idle_play`: after 18–40 quiet seconds, select
left-first looking, right-first looking or swaying, with no adjacent repeat.
The shared response timeline ends in at most 2.3 seconds, then a full new wait
begins. A quiet viewer may stay; a fresh arrival interrupts before SPOTTED.
Unknown camera data cancels the active play and resets the wait. During an
explicitly prepared TETHERED home session the camera stays active through body
motion; otherwise it requires the existing stillness gate. Prepared home reuses
the body adapter/arbiter/M1 profile. BERTH remains expression only.

Touch-down withdraws idle motion; voice, page departure, manual/phone ownership,
stale data and E-STOP also preempt. The current motor owner is sampled even when
its page is closed. Interrupted plays never resume. Voice phases pause body
output. The preparation acknowledgement is finite, allowing home to become quiet.

The shared controller alone owns the home emergency-stop visibility. It combines
phone availability and prepared body state, and posts a visibility update only
on a successful state change. `ui_remote` owns its detail page, not that shared
home component. Repeating the same GSP visibility update can invalidate a full
face repaint and must not be used as a heartbeat.

The admitted voice generation identifies the module's own greeting.
`one_shot` returns to idle after the audio drains. A tap cancels on release,
page departure/manual takeover cancels immediately, and later user conversations
are outside the presence module's ownership. Native fixtures validate these
transitions; recognition rate, cloud tool selection and audible coexistence
require the linked T4 device experience card.

Private `app_follow_view` coordinates `app_vision` and pure C `app_person_follow`.
It borrows an immutable RGB565 preview slot with that frame's detector results,
maps image/boxes/touch through the same geometry, and renders through a GSP Canvas
at `(132, 64)`, size 216 x 384. Nearest-neighbour display preserves the source
180 x 320 aspect ratio. White boxes are candidates; orange marks selection.
Selection currently updates the view only; servo and motion intents follow P2/P3.

The camera worker owns camera/PPA/detector operations. The GSP owner owns canvas
callbacks, navigation and preview leases. An old displayed lease is returned
before replacing it. Each tick expires the frame from its capture-time lower
bound, including ticks with no new frame; after 600 ms the picture, boxes and
selection are cleared. A camera generation change requires a new selection.

Closing stops the canvas, returns both possible leases, requests camera stop
with a zero wait, then polls cleanup on later ticks. Re-entry waits for the old
session to finish. Timeout or cleanup failure retains the handle and error;
resources still used by a worker or callback are not freed.

Expression and audio canvases release their slots after leaving their page.
The expression slot is retained until the outgoing transition finishes; its
player/context remain allocated across releases. Audio data remains available
for replay after reopening. This respects the existing two-slot Canvas budget
when navigating through home, audio and camera in one session.

## API, context and lifetime

Dependencies are GSP, `app_motor_control`, `app_companion_state`,
`app_response`, `app_person_follow`, and the borrowed audio, network,
Xiaozhi and settings services. The IDF adapter additionally
uses `app_vision`; the host adapter supplies synthetic frames. Each UI instance
uses the GSP event and pointer-observer slots, so it is the sole controller for
its GSP handle. All public calls and callbacks are serialized on the GSP owner;
the API has no internal lock and is not ISR-safe.

```c
app_airboat_ui_handle_t view = NULL;
esp_gsp_err_t err = app_airboat_ui_create(gsp, control, &view);
/* On the GSP owner loop, read when err == ESP_GSP_OK. */
/* During shutdown, destroy view before control and gsp. */
```

`create` requires live GSP/control handles and an output initialized to NULL.
It allocates its context, initializes the view, registers callbacks and creates
the timer. A failed setup normally rolls back. If callback detachment fails it
returns the error with a retained output handle; the caller must preserve and
destroy that handle. `read` copies page, target, last error and the latest safety
snapshot without borrowing storage. Invalid arguments return INVALID_ARG.

`destroy` posts DISARM and attempts follow cleanup, callback detachment and timer
deletion. It returns an error and retains the handle when cleanup is incomplete;
call again on the owner loop while GSP and the control service remain alive.
Success frees the context and sets the handle to NULL. The caller subsequently
destroys the control service and GSP; this component does not own their lifetime.

Private `app_expression_view` owns one `ui_face_raster` and its Canvas callback.
The raster worker exclusively owns `app_expression_player`, playback and composition.
One coalescing mailbox carries immutable catalog cues, activation epochs and original
UI times; stale completed frames are discarded. Two 480-square RGB565 buffers
(921,600 bytes, PSRAM on device) separate producer and display ownership. Only the
GSP owner promotes a completed back buffer, and that front image stays immutable
through the next paint. Canvas callbacks only copy rows; they never wait for rendering.
The priority-1 device worker has a 6 KiB PSRAM stack and never touches GSP, motors
or audio. Windows uses the same worker algorithm with its own thread/event adapter.
A navigation drag cancels the current interaction
and stops frame advancement. Settling back home starts idle; gallery requests are
applied only after home settles. Canvas retains its coherent frozen face during
the page transition. Destroy stops and flushes that Canvas before freeing the
callback context; a failed flush retains the handle. Destruction then requests
worker stop and joins for at most 1 second; a timeout retains all resources for retry.
Player/raster buffers are allocated once and reused; allocation failure aborts
view creation without leaking a running worker. `airboat_face` reports display
copy time, not worker composition time. The catalog
and decoder contracts live in their owning component READMEs. The control page groups physical M1/M2/M3 hold controls separately. The Xiaozhi adapter normalizes
voice snapshots and verifies local playback/generation before submitting them
to `app_response`. Gallery, tap cancellation and navigation share that same
response owner. Listening and thinking retain priority; reply emotion starts
with actual local playback and does not restart every refresh or on the
transition to draining. Preview is finite (30 s maximum); a tap cancels it.
`create_observant()` additionally borrows an `app_imu` owner, created before
the view and stopped only after the view is quiesced and destroyed. Existing
creation APIs stay compatible and allow idle-only behavior. The view copies the
public IMU snapshot without blocking on I/O and maps the measured sensor axes
to body axes. Its `app_response_triggers` instance proposes posture/idle events
only when no user event is pending. One mailbox and sequence source arbitrate
all events. Pointer-down, dialogue, preview and navigation reset idle/posture
observations; after automatic responses, a face tap still starts voice directly.
`read()` includes trigger proposal counts and current baseline readiness.
Host `platform_posture_pc.c` supplies an IMU fixture through the same public
interface and sparse automatic-event diagnostics. Device diagnostics use
`platform_response_idf.c`. No extra UI task or polling allocation is added.
The UI does not forward response motion intents to the motor control service.

## C3 captions and fonts

The UI instance owns an `app_xiaozhi_dialogue_t` snapshot and private
`dialogue_layout_t`; only the GSP owner accesses them. The session service owns
the bounded event model. `read_dialogue` copies it under that service's mutex;
no callback-owned string is retained. Voice generation must match the text
generation. Stop, new turn and page exit clear the visible lines.

Each line holds 136 bytes and at most 44 half-width cells, including 22 Chinese
characters. Long sentences use two-line pages. Reply paging follows played
sample counts; if the following sentence boundary is already known, pages share
that playback interval, otherwise they advance every five seconds. A late
boundary never rewinds a page. User text pages use the UI's monotonic clock.
Unsupported characters render as `?`; the bounded model appends `...` when a
server string exceeds its storage.

Device font setup is explicit: `main` creates the immutable GSP font catalog
before display creation and keeps it alive through the GSP lifetime. Release
GSP first, then the catalog. If display initialization fails, the catalog is
released. The 2.40 MB precompiled catalog resides in application flash; the
622,224-byte linked UI image fits the existing 1 MiB UI partition. Native
preview uses the same glyphs embedded in its bundle. The TTF is a build input,
not a runtime allocation. See `ui/fonts/NotoSansSC-SOURCE.md` for origin/license.

Use the generated `airboat-linked-ui.bin` for system-update packaging. The old
`ui_apps.bin` may remain in an incremental build directory and is not the C3
resource image. Packaging verifies the bundle against the linked image.

## Verification

Private `app_audio_view` borrows the single `main`-owned `app_audio` service.
Menu AUDIO opens
a separate detail layer with REC 3s / PLAY / STOP / CLEAR, sampled duration and
PCM peak history. It posts requests and polls snapshots on the GSP owner; no
audio I/O runs on that loop. Drag/navigation closes the page and posts priority
STOP. Returning keeps the previous valid recording. Destroy stops/flushes the
audio Canvas before releasing callback context; `main` retains the worker until
all views and borrowers have closed. Its native
simulator uses the same C engine/UI with explicitly synthetic PCM; speaker and
microphone acceptance is separate. See B1's research evidence and
`app_audio/README.md` for format, queue, drain and lifetime contracts.

The P1B native simulator uses synthetic camera frames with real pointer presses
and swipes. Fifteen checks cover selection/switch/loss/staleness, navigation and
flight interlocks. Ten camera sessions close with zero outstanding leases;
selected-box pixels are checked as well as backend state. Run from the AirBoat
root:

```powershell
python research/concept/20261109-person-follow-p1b/verify-simulator.py
```

The frozen P1B candidate remains 1.4.0. The 1.5.0 assistant profile includes the
native expression player and the P1B pages. Its fifteen expression checks and
fifteen P1B regression checks use actual pointer/swipe input on the shared C UI.
See the A2 research record for target build and candidate hashes. Next device
acceptance covers animations, navigation, real camera direction/color, frame
alignment, memory/USB coexistence and physical touch.

## Manual control page · 1.20.0

ui_manual_control owns a small instance borrowed by the single GSP owner, using
the existing 50ms UI timer. Main retains the boot-lifetime motor service. Native
and IDF builds compile the same view/core. No extra task, Canvas or steady-path
allocation is added. Entering is inert. Six 196x64 touch pads control one physical
channel at a time, with 10/20/30% selection and prepare/stop/E-STOP/reset.

Raw pointer down acquires the acknowledged epoch; ticks renew complete vectors.
Up/cancel (pressed=false) or leaving the captured rectangle releases motion.
A captured gesture stays captured until up, preventing slide-in restart and
navigation. Out-of-screen coordinates also cancel. Returning closes the mode
before the 240ms page transition. Re-entry requires prepare. The top blank area
retains right-swipe return. Power/config/expiry invalidates the token; the view
ends the hold without rearming. Buttons do not initiate movement on release.

read() includes the manual snapshot; PC diagnostics label simulated HAL plans.
Native validation covers 30 manual/navigation and 30 existing bench checks.
Device touch/display and three physical motors remain separate acceptance.

## Phone pairing page · 1.21.0

The flight page opens page 12 from its top-right 手机 button. ui_remote borrows
the boot-lifetime app_remote service; UI destruction precedes service destruction.
The shared GSP owner reads copied snapshots on its existing timer. The page shows
one function group: local listener toggle, device URL, temporary PIN and return
to companion. The compact page-local CJK font set avoids expanding every font.

Returning directly home preserves the session. While it is open, home has a large
top-right 急停 target excluded from face-tap handling. Opening local flight/bench
control or Wi-Fi setup revokes remote first. Autonomous idle/tilt responses pause
while remote is open; face conversation remains available. No remote PIN/token
is written to native diagnostic JSON. Native pointer validation covers 15 local
pairing, home stop, takeover, back and close/reopen checks; phone/physical-device
acceptance is recorded separately.


## Persistent action mode and finite performances

The GSP owner holds one `ui_body_session_t`: OFF, STARTING, ON, SUSPENDED or
FAILED. Cold boot is OFF. Voice, page and phone share preparation, saved profile,
pose checks and a 700ms confirmation deadline. A cancelled voice generation or
one-second tool startup limit withdraws pending preparation. Phone preparation
is not ownership of a finite performance. Dialogue/tap/browser suspension withdraw
the current phone episode without disabling mode. Explicit close-actions, emergency
stop, sensor/motor failure or manual takeover releases mode. Navigation stops
outputs, retaining an explicit suspend state; home/action page rechecks preparation.
The action page pauses background output and admits only its local test buttons.
Natural music/performance completion returns to listening; an explicit face stop
stays stopped. Music errors and a three-second unacknowledged start exit busy state.
No new worker owns actuators or audio, and motor heartbeat/attitude leases remain
unchanged. Native PC coverage uses simulated posture/cloud/actuator I/O.

Visual following is coordinated by `ui_follow_control` on the GSP owner. Voice and
authenticated phone requests share this instance, saved installation directions,
background camera and the motor FOLLOW source. Follow suppresses idle body output,
allows dialogue, and withdraws on touch/navigation/manual or device handoff. The
phone exposes install directions inside one collapsed setup group and a follow/stop
pair beside the existing choreography controls. See `app_visual_follow/README.md`.
Forward follow requires M3 to have a nonzero propulsion limit and no yaw mix;
the start response directs the user to the saved installation profile when either
setting blocks follow.

Four body performances now use `app_body_choreography` on this same GSP owner.
Device buttons, authenticated phone verbs look/sway/bubble/peek and voice
perform values 0..3 enter the same measured-arrival sequencer. Its stage only
changes after fresh attitude/pressure settle at a goal; display cues never issue
a new episode. The response completion revision ends the finite performance and
lets the existing voice completion path reopen listening. Cancellation, lost
arbitration or navigation withdraw it without replay. Legacy dialogue/song
scores and the separate FOLLOW source remain independently bounded. This round
does not move the servo. On the action page, Manual is in the top row and the
four performances use a two-by-two button group.

Dialogue expressions and body movement have independent lifetimes. A new
semantic updates the face and conversation immediately while the current body
episode continues. Body candidates arriving during that episode are discarded;
they are never queued or replayed after it ends. Explicit stop, emergency stop,
manual takeover, navigation and sensor/safety withdrawal can still cancel the
active body episode. Song propeller-on intervals are three times longer while
the original pauses remain unchanged; audio keeps its original playback rate.
