# app_vision

`app_vision` owns one Mosaico left-slot camera session and converts each borrowed
UYVY frame to upright BGR888 through the S31 PPA. The P1A probe runs the fixed
local PICO S8 pedestrian model at a bounded cadence and publishes a timestamped
latest result. The component owns the camera, PPA client, detector and worker
task; it does not own the display, audio, network, servo or motor task.

The normal profile leaves both camera options disabled. The dedicated P1A
camera probe opens the left-slot camera after the UI starts, processes 120 frames, logs
capture age, conversion and inference times plus bounded person boxes, then
stops and deletes the camera. The detector is loaded and validated during camera
setup. Code, fonts and model weights remain in Flash; camera pixels and the
inference arena use PSRAM. The AirBoat panel remains under its existing GSP
owner throughout the probe; this profile does not draw camera frames or boxes.

A result's `acquired_after_us` is the time before the frame is requeued and is
the freshness lower bound. The inference completion time is diagnostic only and
does not extend the result's valid lifetime. P1B adds an on-demand continuous
preview. Single-photo JPEG jobs share this owner and use a separate configuration.

## Background detection and admission

T4 uses `background=true`, `frame_limit=0`, `enable_preview=false` and
`capture_photo=false`. The same process-wide owner admits at most one live
session and retains its admission gate until destruction succeeds. Background
detection targets a 250 ms cadence and allocates no preview slots or JPEG buffer.
It publishes capture-time freshness and person boxes through the existing snapshot;
the UI reduces them to unknown/empty/person without identifying an individual.
Only the first and every fortieth background frame log timing; background box
coordinates are omitted. Preview and bounded diagnostic profiles retain their logs.

The GSP presence owner requests stop with zero wait, then polls stop/destroy on
later ticks. A new preview waits for admission; the tools worker retries
`ESP_ERR_NOT_FINISHED` within its existing capture/scan deadline and checks
cancellation between attempts. A failed cleanup retains the handle and gate.
No caller opens a parallel camera to bypass the owner.

## 2V single-photo profile

Start with `capture_photo=true`, `frame_limit=1`, `enable_preview=false` and a
nonzero `camera_epoch`. The same process-wide admission gate excludes preview
and other photo sessions. This path does not load the pedestrian model.

The sensor starts in 1280 x 720 UYVY at 15 fps (one 1,843,200-byte buffer).
On SC101IOT this avoids the sensor window used by the VGA profile. PPA reads
the whole frame, rotates 90 degrees counterclockwise and scales both axes by
0.375 to a 270 x 480 upright BGR image. It returns the borrowed frame and releases camera/DMA/PPA before
converting BGR to RGB and encoding with `esp_new_jpeg`, quality 75, single task.
The image is 388,800 bytes (388,864 bytes with DMA alignment); JPEG output capacity is 256 KiB.
The image stays in PSRAM and is not saved to a file.

After a COMPLETED snapshot and successful cleanup, `app_vision_take_photo`
transfers the JPEG to a caller-owned, zero-initialized `app_vision_photo_t`.
The terminal snapshot can become visible before the worker signals its completion
fence. In that interval the nonblocking take returns `ESP_ERR_NOT_FOUND`; the
caller retries with cancellation checks within its original capture deadline.
Call `app_vision_photo_release` exactly once when finished. Until transfer,
the session owns the JPEG and destroy releases it. The returned dimensions,
size and capture-time lower bound travel with the buffer. Read/take/stop/destroy
must be serialized by the caller; no pointer may outlive its owner.

The photo coordinator budgets 8 seconds for capture and 30 seconds for the whole
capture/upload job. Stop checks occur between bounded driver operations; a
timeout retains the session for later cleanup. A cleanup failure prevents upload.
JPEG/PPA orientation, colors and camera/HTTPS reopen require device checks;
host fixtures cover orchestration and resource ownership.

## P1B preview profile

`sdkconfig.camera-preview.defaults` enables `CONFIG_AIRBOAT_CAMERA_PREVIEW` and
disables both boot probes. The follow view starts a session with a nonzero
`camera_epoch`, `frame_limit=0` and `enable_preview=true` after navigation settles.
The worker uses the same uncropped 1280 x 720 source. PPA rotation
and 0.25 scaling produce 180 x 320 BGR888 (172,800 bytes) for the detector;
same-frame RGB565 pixels populate the two 180 x 320 preview leases.
The camera page fits the full image into 252 x 448 pixels; the same rectangle
is used for box drawing and touch hit tests.
After the blocking PPA copy and cache synchronization, the worker returns the
raw frame before inference. Camera DMA may refill that buffer while the model
reads the separate owner-held BGR image; neither detector nor UI borrows raw
camera memory. The capture lower bound is saved before requeue and travels
with that frame's pixels/boxes. A failed requeue skips inference and enters
the existing cleanup path.
Detection boxes use the smaller upright frame's coordinates. ESP-DL resizes
that input to its 224 x 224 tensor and maps boxes back to the supplied frame.
The camera, BGR image and two previews total 2,246,400 bytes before driver,
model and task costs. Photo and preview are mutually exclusive. A reused
sdkconfig must select the 1280 x 720 UYVY defaults for both supported modules; the CMake gate enforces
this because V4L2 S_FMT does not change the sensor's native resolution.

Two preallocated slots pair preview pixels with the same frame's boxes, sequence
and timestamps. `acquire_preview` borrows the newest unpublished slot without
blocking; NOT_FOUND is a normal empty-mailbox result. The pixels are immutable
until exactly one `release_preview` using that lease. The worker skips publishing
when both slots are borrowed; a borrowed slot is never overwritten. Result boxes
remain in upright full-image coordinates, independent of preview resolution.

The UI owns leases and returns them before camera teardown. Stop/destroy retain
a session with outstanding leases. The view requests stop with timeout 0 and
polls on later owner ticks, keeping the display responsive while the worker
finishes a capture. Successful destroy clears the caller's handle. Cleanup failure
preserves it for diagnosis. The worker retries transient camera teardown failure
at most three times, spaced 100 ms apart, while retaining each unreleased handle.

## Ownership and lifecycle

The composition root retains the returned session handle. One worker is the
only caller of camera, PPA and detector operations; it publishes a value snapshot
under a mutex. `read` copies that snapshot and reports freshness using the capture
lower bound. Callers serialize `stop` and `destroy` and keep the handle alive
while any reader exists. A stop timeout retains the handle and resources until
the worker finishes. Destroy succeeds only after worker completion and successful
cleanup; a cleanup error retains the session for diagnosis.
Camera open/close temporarily run at priority 6 so the shared I2C bus holder is
not starved by UI/audio work. Capture and inference return to priority 1. The
display owner never performs this hardware work; final failure preserves resources.

The worker uses an explicitly allocated 16 KiB PSRAM task stack, one camera buffer, an aligned reusable PSRAM
BGR buffer and at most six result boxes. Conversion is blocking in the pinned
SDK. Every borrowed camera frame is returned before stop/close/delete. Cleanup
attempts all independent resources and reports the first failure; valid failed
camera/PPA handles remain retained. After a successful probe the camera, PPA,
model and BGR buffer are released, while the small session and final snapshot
remain available to the composition root until `destroy`.

The PSRAM stack is required for the pinned S31 ESP-DL SIMD path: the ordinary
INTERNAL/8BIT heap also includes RTC RAM, where a stack-resident pointer operand
caused the first-frame resize fault. `xTaskCreateWithCaps` selects SPIRAM/8BIT;
the effective SDK must allow external task stacks. The worker publishes completion
and parks without further session access. `destroy` calls `vTaskDeleteWithCaps`
from the owning task before freeing semaphores/context, joining any other core
and releasing the stack/TCB without a temporary cleanup task. Completion with a
cleanup error or outstanding preview lease keeps the worker and session retained.
Before PPA writes, its output buffer is cleaned; after the blocking conversion,
CPU reads invalidate it, matching the BSP camera-photo cache sequence.

Frame acquisition has a 1000ms timeout and aborts after three consecutive
retryable timeouts. Other capture/conversion errors stop the probe. The 100ms
period targets up to 10 frames/s; actual throughput includes capture, conversion,
inference and preview publication. Logs separate those timings. Each loop
yields at least one scheduler tick. No public function is
ISR-safe. Preview, selection and single-photo jobs share this owner.

## API context and validation

The component depends on the Mosaico camera BSP, PPA/FreeRTOS/ESP Timer and
`app_person_detect` and `esp_new_jpeg`. `start` requires an output initialized to NULL; probes accept
1..120 frames, while 0 means continuous. Invalid configuration returns
INVALID_ARG. The worker rolls back partial setup and records its cleanup result.
`read` returns a copied, synchronized snapshot and a freshness flag; callers
serialize lifetime changes and keep the handle alive while readers exist.
Long waits are reported with the worker's capture/convert/inference/close phase
after 5 seconds, at most once every 15 seconds. This does not renew frame ages,
interrupt the worker, or release hardware still owned by it.
Acquire/release use the session lock and return errors for invalid or mismatched
leases. Stop has a caller-supplied timeout in ms; TIMEOUT preserves the session.
Destroy requires a finished worker, no leases and successful cleanup.

P1A has device evidence for 120 frames and resource release. On 1.14.4 the user
confirmed real preview and page exit/re-entry. A captured 150-frame run processed
about 5 frames/s with no capture errors, 99.368ms mean inference and successful
cleanup. Version 1.14.5's early requeue and 100ms cadence require new device
timings and visual comparison. Color/orientation, selection and photo Q&A retain
their separate acceptance records.
