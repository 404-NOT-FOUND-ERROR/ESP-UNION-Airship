# Local phone control

`app_remote` serves the embedded, dependency-free `remote.html` on the connected
station address, port 8080. The local UI opens and closes it. `main` owns this
boot-lifetime service; it borrows `app_network` and `app_motor_control` until its
worker and HTTP server have stopped. Destroy it before either dependency.

The 20 ms service worker owns listener start/stop. A mutex serializes protocol,
public requests and copied snapshots. Network and HTTP lifecycle calls occur
outside that mutex. IDF service / HTTP stacks are 4 / 6 KiB, priority 2. Instance
buffers hold 256-byte requests and 1024-byte replies; no per-frame allocation.
`remote_http_pc.c` is a loopback adapter for the same service and motor worker,
with simulated GPIO. The native GSP UI uses this adapter too.

## Ownership and timing

The motor's original 10 ms worker alone touches the six-output HAL. Phone
requests use MANUAL mode with PHONE source, mutually exclusive with local touch
and bench. Local takeover closes the phone session before changing pages.
Returning directly to the companion preserves the session and a 12px status dot.
Emergency stop remains on the phone control/performance and local control pages.
Opening is inert; explicit preparation is required. Clear only unlatches
emergency stop. Stop, closed session, expired control and failed preparation
require new preparation. Release zeros all axes and changes the motor epoch,
retaining ready and the shared 3.3 V rail.

The motor tab uses an ordered `/control` WebSocket, sending the latest complete
held vector every 25ms without waiting for a round trip. Outstanding frames are
bounded at 12 and queued bytes at 2048. Its exact Host/Origin handshake plus the
normal credentials in every frame authenticate it. The HTTP fallback schedules
50ms from request start, rather than adding 50ms after each response. Each frame carries
all three axes, -1000..1000 permille. Unused axes are zero. The motor enforces a
250 ms command lease independently of HTTP. Status never renews movement.
Commands use boot ID, session token, browser ID, monotonic sequence, motor epoch
and a server-issued ticket. HTTP prepare/move/clear require the latest ticket;
streaming allows any of the last 16 issued tickets aged less than 250ms, since
several replies can be in flight. Stop/epoch change clears that history. The
remaining ORIGINAL ticket lifetime becomes the motor lease, so a
late packet cannot obtain a fresh 250 ms. Stop/release/estop do not require a
fresh ticket, but still require identity and a new sequence. Sequence and time
comparisons are unsigned and wrap-safe. Acknowledgements have an independent
1000 ms deadline; status replies cannot extend it.

Touch cancellation releases all held axes without suspending a visible page.
Background/blur/offline still suspend, stop and require fresh preparation.
Buttons and descendants suppress selection, callouts, context menus and dragging;
form inputs and journal text remain editable. Transport loss clears holds and
resumes the existing pairing, never an old movement.

## Phone performances

The companion's nested expression/action page uses `perform` operations over the
same authenticated protocol: prepare, look, sway, face/catalog-token, stop and
clear. A single bounded mailbox goes to the GSP owner; stop replaces pending mail.
Admitted work expires after 1000ms; unavailable contexts reject rather than queue.
The GSP controller alone validates the real home/voice/device context, saved motion
profile and fresh attitude before requesting preparation. Look/sway require existing
preparation and reuse `app_response` and the body adapter. Explicit performance events
bypass random omission/rest but keep the ordinary priority, finite timeline, motor
ownership, IMU and command deadlines. Faces never prepare motors.

The phone publishes admission/result/prepared/active snapshots. Close, resume,
idle timeout, local navigation/touch, dialogue and manual takeover withdraw remote
performance work; automatic commands never compete with phone manual vectors.
The Win32 loopback adapter accepts `X-AirBoat-Stream: 1` only as a test bridge to
the real streaming protocol; actual WebSocket framing is provided by ESP HTTP server.

## Pairing and transport

Local open issues a random 128-bit capability and a six-digit PIN. A random
128-bit boot ID isolates restarts; each browser generates a random 128-bit ID.
One browser tab holds the session. Five incorrect PIN attempts impose 30 s backoff.
Unpaired open expires in 120 s. Once paired, inactivity stops control after 5 s
without destroying pairing; the independent 250 ms motor lease remains unchanged.
Browser backgrounding sends stop and clears held inputs and queued operations.
Returning, refreshing or recovering from a failed request authenticates `resume`,
which disarms and invalidates old tickets before fetching fresh state. No movement,
preparation or scene trigger is replayed. Visible retries back off from 250 ms to 2 s;
hidden pages do not poll. Credentials and the last issued sequence are kept in
per-tab `sessionStorage` for reload/session restore, not in NVS or shared across tabs.
Storage denial falls back to RAM. Local close/takeover, reboot, station address
change and Wi-Fi setup revoke pairing. Same-address Wi-Fi reconnect preserves it
and restarts the listener; offline always suspends control. Snapshots expose only
the local PIN, never the token.

`GET /` returns the embedded page. `POST /api` accepts one ASCII text frame,
1..255 bytes, with exact Host, same Origin and `X-AirBoat-Control: 1`. Responses
are JSON with no-store, CSP, nosniff and no-referrer headers. The device accepts
only sockets addressed to its current station IPv4 address. Both AF_INET and the
dual-stack listener's IPv4-mapped AF_INET6 representation are normalized before
comparison; native IPv6 and other destinations are rejected. The PC harness uses
an IPv6 dual-stack listener bound to mapped loopback to cover this device path.
This is a local HTTP
control interface for the current Wi-Fi network.

```text
pair <browser32hex> <6digitpin>
status <boot32hex> <token32hex> <browser32hex>
resume <boot32hex> <token32hex> <browser32hex>
prepare|release|stop|estop|clear <boot> <token> <browser> <seq> <epoch> <ticket>
move <boot> <token> <browser> <seq> <epoch> <ticket> <m1> <m2> <m3>
photo-ack <boot> <token> <browser> <photo_id> <crc32>
photo-discard <boot> <token> <browser> <photo_id>
```

Replies contain error, phase, boot, epoch, seq, ticket, ready, three last applied
motor plans and simulated. Only a successful pairing reply includes the token.
Applied plans are software output values, not measured motor speed.
HTTP 400 means malformed frame; 403 means identity/origin/PIN; 409 means closed,
busy, stale or unprepared; 429 means pairing backoff. An authenticated invalid
axis or expired ticket stops preparation. Replayed sequences do not extend any
deadline. Browser cancellation/background sends stop; the independent motor
deadline handles missing packets. Returning to the page requires preparation.

## Photo delivery

`app_remote_offer_photo(context, NULL, 0)` checks the single pending slot and
disarmed state. The same call with an owned JPEG (4 bytes to 256 KiB) transfers
ownership on success; failure leaves it with the caller. Only one producer
offers photos. The service owns the buffer until a matching receipt, explicit
discard or destruction. Pairing, closing and Wi-Fi loss do not discard it;
reboot clears it. Status includes the pending ID, byte length and CRC32.

`POST /photo` uses the same Host, Origin and pairing checks. It accepts
`photo-get <boot> <token> <browser> <photo_id> <offset>` and returns up to 4096
raw bytes at that byte offset. Chunks are copied under the service lock and
sent after unlocking. Photo commands require an idle control session and do not
grant a motor lease. The browser album commits the JPEG to IndexedDB, reads it
back and checks length and CRC32 before sending the receipt on `/api`. Boot ID
and photo ID deduplicate a retry after a lost receipt. Export downloads a
separate copy; local album storage is scoped to the browser and station origin.

## Activity journal

`app_remote_apply_activity` is the local voice tool callback for starting,
noting or finishing an activity. Its synchronous reply reports the committed
outcome. Duration comes from the monotonic clock. The service locks journal
changes and JPEG admission together, so a photo carries its activity at capture.
The 16-event queue reserves a finish slot while an activity is active.

`journal-get <boot> <token> <browser> <event_id>` reads the pending head over
`POST /api`; `journal-ack` with the same fields releases that head. Neither
operation issues a motor ticket. The browser commits and reads back the event
before acknowledgement. IndexedDB version 2 retains the photos store and adds
activities. Boot-scoped identities make retries idempotent and preserve user
edits. Pending events survive re-pair until the current device boot ends.
Browser storage is per origin. Export writes a separate offline HTML file that
includes the photos and edited text.

## Hotspot sensing experiment

The paired companion page has a nested “热点感知实验” section with a live RSSI
chart, fixed/carried phone role, activity/distance marks, start/stop and JSON
export. No display scene or additional top-level phone tab is added.

`app_network` alone samples Wi-Fi. The remote worker feeds its copied `link`
snapshot to `app_radio_probe` under the remote mutex. The 1,200-record context is
allocated once in PSRAM. Failure leaves the rest of remote control available.
Capture continues while the listener is closed or the phone is disconnected.
Labels become unknown when the annotator loses Wi-Fi, has no authenticated
contact for 5 seconds, resumes the page or closes the session. The `paired`
record flag now means a live annotator, independently of the retained pairing
capability. Unlock/reload reuses the mainline resume handshake and requires
marking the next segment explicitly. Re-pair can also retrieve the current
boot's records. Reboot clears them.

Commands use the existing `/api`, Origin/Host checks and boot/token/browser
identity. Successful radio requests refresh only the paired connection's idle
deadline; they never issue a motor ticket, change motor sequence or grant a
command lease. Radio mutation commands use a separate boot-lifetime monotonic
command ID and expected run. An exact duplicate is idempotent; delayed older
commands or a different payload under the same ID are rejected. Status returns
the last committed radio command ID so re-pairing can continue.

```text
radio-status <boot> <token> <browser>
radio-start  <boot> <token> <browser> <command> <expected_run> <role>
radio-mark   <boot> <token> <browser> <command> <run> <label> <distance_mm>
radio-stop   <boot> <token> <browser> <command> <run>
radio-get    <boot> <token> <browser> <run> <after_record_id>
```

Role: 1 fixed, 2 carried. Labels: 0 unknown, 1 quiet, 2 away, 3 toward, 4 turn,
5 pocket, 6 occluded, 7 body motion. Distance: 0 unspecified, 1–100,000 mm.
Start requires no active motor owner. Starting replaces the previous run.
The browser disables start during capture; stop preserves it for export.

Status publishes record bounds, overwrite/missed-read counts, source freshness,
signal fields and provisional trend parameters. Get returns at most four rows
within the existing 1 KiB response buffer, with explicit run/gap metadata.
Row fields: ID, read sequence, read ms, network generation, validity, RSSI,
channel, BSSID hex, FTM flag, error, label, distance mm, trend enum, paired.
Export first stops the run, verifies contiguous rows/count and downloads
`airboat.hotspot-probe.v1` JSON. It retains source fields and labels, simulated
status, boot/run identity and the actual filter parameters. HTTP polls remain
serialized with motor/scene commands, which retain priority.

## Usage and verification

Create once with `app_remote_create(control, network, &remote)`, pass the borrowed
handle to `app_airboat_ui_create_remote`, then open from 控制 → 手机. On teardown,
quiesce UI, destroy remote, then network/control. Destroy timeout retains its
handle and resources for retry. Error snapshots let the UI request reopening.

`host/build-host.ps1` builds the same service with a real Windows motor task and
loopback HTTP. Research acceptance scripts drive real HTTP and browser pointer
events; GPIO, Wi-Fi and physical motion are simulated. Target builds, device
identity and physical control are recorded separately.


Action-mode preparation uses the UI's persistent session controller and publishes
STARTING until the motor owner confirms. The phone's explicit `perform stop`
closes that mode. Browser close/suspend/timeout queues an internal CANCEL only
for phone-owned finite work; it cannot replace an explicit STOP or disable the
persistent session. Starting speech or tapping similarly cancels the episode.
Manual control still loses its motor lease on browser suspension and requires
fresh preparation; pairing resume never restores an old manual vector.
