# app_audio

PCM recording, PCM/Opus playback and live voice for Mosaico. The public headers have no ESP-IDF or UI dependency. GSP posts actions and reads snapshots; one worker owns all PCM, Opus, I2S, codec and PA operations. It never calls the motor service.

## Contract

- `create()` allocates a reusable 96,000-byte PCM buffer, a 640-byte zero tail, Opus states/rings and worker context. Hardware opens on an explicit local/live request or an enabled quiet-home wake window.
- PCM is signed 16-bit, 16,000 Hz, mono, at most 48,000 samples / 3 seconds. A new recording replaces the previous one. STOP preserves a valid partial recording; CLEAR zeros it. A recording I/O error discards its partial result. A playback error retains the original recording.
- One ordinary pending request; repeated/busy RECORD/PLAY returns BUSY. STOP/CLEAR clear pending work and run first at the next worker iteration. CLEAR dominates STOP. Commands are nonblocking apart from a short snapshot/mailbox critical section; no allocation, I/O or logging inside that lock. Snapshots are copied under the same lock. An in-flight admission flag covers initialization.
- Call `destroy()` only after quiescing API callers/UI. It requests shutdown and waits at most 1,500ms per join attempt. On timeout or failed cleanup the handle remains valid for a retry. Worker exit precedes buffer/OS deletion.
- State progression: IDLE → RECORDING → IDLE; IDLE → PLAYING → DRAINING → IDLE. Errors enter ERROR; CLEAR retries cleanup. STOP/CLEAR acknowledge only after muting/closing. Counters distinguish completed recording/playback from cancellation.

## S31 adapter

Uses the pinned BSP's power, I2C and audio pin/address definitions and the same upstream ES8311 driver. It owns its I2S0 channels and codec/control interfaces, instead of borrowing BSP's lifetime-global audio singletons (which expose no deinit). No other component may call `bsp_audio_init()` or open I2S0 while this service exists. Shared BSP I2C and power rails stay available to display/IMU.

The adapter checks ES8311 interface return codes, configures Philips mono16 with explicit RX LEFT and TX MONO+BOTH (duplicate mono onto both wire slots), MCLK×256, mic gain 30dB and playback −12dB. On S31, the default BOTH receive mask does not select a single microphone slot. Configuration logging precedes RX enable; close logs actual transferred samples, elapsed time and overflow. PA GPIO45 is independently held low during initialization, recording, idle and cleanup; raised only for playback. Init failure runs the same cleanup path. Existing SDK/driver return-code limits are captured in the stage source audit; electrical operation is validated on device.

Direct I2S transfers expose exact byte counts, including timeout/short-transfer counts, with a 40ms timeout. Odd counts and oversized results fail. Upstream `esp_codec_dev_read/write` discard byte counts; direct I2S also avoids software-volume mutation of stored PCM. No-progress expires after 250ms; drain expires after 500ms. Initialization/I2C and cleanup can take longer than a single transfer; user-visible stop timing is measured on device.

Playback DMA uses at most 16 descriptors ×160 mono samples, capped at 120ms
for each negotiated rate (106.7ms at 24kHz, 120ms at 16kHz). Capture retains 24
descriptors ×160 samples /240ms. The full-duplex driver allocates both directions;
this absorbs scheduling/codec bursts but cannot replace sustained throughput.
RX overflow ends the turn explicitly. Close logs samples, duration, overflow,
maximum I/O duration and inter-transfer gaps. Startup primes 40ms of clocked
zeros while ES8311/PA are muted, then applies volume; zero volume stays muted.

After the last local voice sample the engine writes 1,280 zero samples (80ms at 16kHz), then waits ≥60ms before mute/close and completion. Their combined 140ms covers the capped 120ms queue. The silence ring pushes queued speech out before the final mute, assuming the configured I2S clock is running; completion does not follow directly from `i2s_channel_write()` returning. STOP immediately mutes PA and discards queued audio. Each operation recreates channels, preventing stale RX/old TX data on a later run. Codec control interfaces are deleted once; upstream delete calls close and always frees.

Worker stack: 40KiB for Opus alloca scratch and the board driver call chain. Large PCM, configs and UI history are instance-owned. Steady transfer paths allocate no application buffers. Local music allocates its two buffers once per start and releases them after completion/stop. `platform_os_idf.c` uses priority 6, sharing the display/GSP priority and remaining below IMU (7) and motor (8). The 1.45.0 field trace had software PCM underruns=0 but up to 411ms between music I2S writes; scheduling changes require a new timing/listening comparison. Steps that call bounded I2S read/write yield without an extra fixed delay; hardware clocks pace their transfers. Idle, cloud wait and final settle steps sleep one tick. Voice snapshots include the maximum worker-step duration (I2S waits, codec and open/close included). Target build verifies compilation; stack watermark, throughput, sound, tail and display/IMU/USB coexistence are field acceptance.

## Standby wake contract

`app_audio_wake.h` adds one quiet-home window and one generation-tagged event.
The existing worker exclusively loads/prewarms the model, accumulates exact
512-sample blocks and runs detection. The model remains resident between windows;
official `clean()` resets its state before each new capture. PCM is local to this
owner and is not sent to the network by the detector.

Voice and local RECORD/PLAY/STOP/CLEAR invalidate the wake window and its event.
The worker closes wake capture before opening another audio lease. Short reads
and timeout samples are accumulated; stalled capture fails after 250ms. A match
is published only after successful capture cleanup, once per window. Navigation,
settings-off, a new generation and shutdown discard queued events.

The 40KiB audio task stack is explicitly allocated in PSRAM for S31 SIMD address
compatibility. A completed task parks; join reaps it with `vTaskDeleteWithCaps`
before releasing its context. Creation/detection and model destruction run on that
worker. The finite W1A probe excludes the production model owner.

The default setting is off. GSP opens detection only on the quiet home page with
saved settings and a ready/standby Xiaozhi session. A match invokes the same
immediate-capture entry as face tap. Playback-time detection belongs to W2.
Snapshots/logs expose generation, frames, matches, short reads and maximum inference
time. Host tests use explicit synthetic events, not the computer microphone.

## Opus playback

`APP_AUDIO_MUSIC` plays local mono 16kHz Opus tracks. The original 12-second Cloud
Walk tune remains track ID 0. Tracks 1–3 are the user's coffin dance, General's tune
and Imperial March. Their generated packet streams total 140,058 bytes in immutable
Flash. The engine feeds the existing codec and roundtrip block directly; it adds no
task, song-sized PCM buffer, second I2S owner or filesystem. Per-track Opus pre-skip
is trimmed and the exact source sample duration is retained, followed by the
existing zero tail and hardware drain. Recording PCM remains intact. Short writes
retain the exact decoder position; STOP cancels/reclaims the shared decoder and
mutes. Live voice is excluded through the existing audio lease.

`tools/prepare-local-track.py --encoder <encoder.exe> [--wav <mono16kHz.wav>]`
generates the original short demo track. User songs are generated separately by
`research/experience/20261124-music-body-session/prepare-songs.py` into
`private/music_tracks.inc`. That tool records source/stream hashes, packet counts,
duration and byte size in `songs.json`; it converts the supplied MP3/Opus sources
to fixed mono 16kHz/60ms Opus packets. It does not modify the source audio.

`test_track` uses the real Opus decoder against all four installed streams to check
exact sample count, silence tail, short writes, repeat, cancellation and unchanged
recordings. The service/UI tests cover deferred start and stop; PC output is
synthetic, without a speaker.

The UI's PLAY action selects `APP_AUDIO_PLAY_OPUS`; `APP_AUDIO_PLAY` remains the
original PCM API for regression. A private `app_audio_roundtrip` adapter feeds the
portable `app_audio_opus` component, then writes decoded samples through the same
board adapter. It trims the encoder's reported algorithmic delay, preserves the
original sample count, consumes codec padding and finally enters hardware DRAINING.
Codec RX completion is a separate boundary from DMA completion. Each source stream
remains immutable across playback, STOP and replay; CLEAR removes only recordings.

The Opus component owns fixed TX/RX rings and preallocated codec/scratch memory;
the audio owner borrows its handle. Queue operations have no waits or allocations.
STOP closes hardware and cancels the codec; stale packets cannot reappear in a new
generation. Snapshots/logs include packet/byte counts, high-water marks, encoder
delay and codec-drained state. See `app_audio_opus/README.md` for its contract.

## Host and usage

`host/test-host.ps1` tests the shared engine and mailbox/worker with synthetic PCM paced against cumulative sample deadlines. Its 300ms capture regression checks recorded sample count. The same engine/service and C UI are linked into GSP_SIM; the PC codec opens no computer audio devices and marks snapshots `simulated=true`.

```c
app_audio_handle_t audio = NULL;
app_audio_create(&audio);
app_audio_post(audio, APP_AUDIO_RECORD);
// Poll app_audio_read() until state=IDLE and ready=true.
app_audio_post(audio, APP_AUDIO_PLAY_OPUS);
// On page exit: app_audio_post(audio, APP_AUDIO_STOP).
// Quiesce callers before app_audio_destroy(&audio).
```

## Live voice contract

`app_audio_voice.h` leases the same worker and codec for one session generation.
Local RECORD/PLAY and live voice are mutually exclusive. The session borrows the
audio handle and must be destroyed before the audio service. Network admission,
hello and protocol ordering belong to `app_xiaozhi`; this component owns PCM,
Opus, codec rate changes and PA control.

- START reserves the owner without doing hardware I/O on the caller. The nonzero
  generation identifies the lease. FINISH closes capture and flushes partial and
  encoder-tail frames; TX is finished only after the last packet is available.
- Uplink is 16,000 Hz / 60 ms / mono. Downlink accepts negotiated Opus rates
  8/12/16/24/48 kHz and frames 10/20/40/60 ms. The adapter recreates I2S/ES8311 at
  that rate. Network speech preserves all decoded samples; local roundtrip delay
  trimming does not apply to network TTS.
- Instance-owned TX/RX bridges hold 128/128 packets. Callbacks perform bounded
  copies without codec or I2S calls. EMPTY means poll later; FULL ends the turn
  explicitly; STALE rejects another generation. No queue overwrites old speech.
  Allocation happens at create, not in the transfer loop.
- Reply START precedes packets. Reply END closes input after queued packets;
  codec drain, 80 ms of silence and a further 60 ms DMA settling period precede
  COMPLETE. Playback prefills 180 ms, with a 400 ms maximum wait measured from
  the first actual packet, then re-enters prefill after an underrun while outputting
  silence. Snapshots track the wait, underruns, silence samples and maximum RX gap.
  The first block is decoded before hardware playback opens; cloud generation time
  does not consume prefill.
- CANCEL takes priority on the next owner step, clears both bridges and closes
  hardware. Failed cleanup retains the lease and resources for a retry. STOP,
  cancellation and completed speech have distinct snapshots.
- All API and snapshot copies use the mailbox lock. Codec, I2S, logging and cleanup
  run outside it. The 40 KiB worker stack also covers Opus scratch; large packets,
  PCM and snapshots are instance-owned.

`host/test-host.ps1` additionally exercises the shared live engine at multiple
sample rates, short transfers, tails, generation rejection, cancellation, queue
limits and real Opus service rounds. GSP_SIM uses an explicit voice fixture;
cloud answers, microphone sound and speaker quality require device acceptance.
Echo cancellation and simultaneous listening/playback belong to later work.

`app_audio_voice_prepare()` starts local capture independently of network work.
The 128 x 60 ms TX bridge retains up to 7.68 seconds of first-utterance audio;
the local negotiation deadline is 6 seconds. The worker samples its deadline
clock under the same mailbox lock as the request timestamp, preventing a new
request from appearing older than a cached worker time. `set_downstream()` configures
the negotiated decoder without resetting that TX stream. Generation checks and
priority cancellation apply throughout preparation and normal playback.

The host suite includes deterministic request/worker interleaving, the exact
six-second boundary, clock wrap, late first packets and the 400ms prefill bound.
Hardware priming, Wi-Fi timing and speaker quality are accepted on the device.

`app_audio_set_volume()` posts a percentage to the same owner; codec and PA
changes run outside the mailbox lock. Range is 0–100, default 20. The pinned
codec curve is -50 + 0.5 x percent dB; zero mutes the codec and PA. Settings
persistence belongs to `app_settings`. Only one owner opens or alters I2S/codec.

## C2 automatic dialogue

`app_audio_voice_reply(..., false)` also requests microphone finish. The owner
retains the reply request until the encoder tail is flushed, then opens playback.
Incoming packets remain in the existing bounded mailbox during this transition.
TTS end is applied only after that mailbox empties. A final network poll may read
the completed generation's TX mailbox; an empty completed mailbox returns EMPTY.
The session owner restarts listening only after local COMPLETE plus 200ms.


## Local songs

The supplied songs are stored as length-prefixed mono 24kHz /20kbit/s /60ms Opus
packets in Flash. A 9,600-sample PCM ring and 240-sample I/O block use PSRAM on
S31; startup prefills 7,680 samples. Refill drains at most one newly decoded
packet per worker step, interleaving output instead of decoding a whole buffer
in one burst. Partial writes keep the block cursor. Allocation failure publishes
ERROR and rolls back both buffers, allowing the UI to stop and return to listening.
Natural completion includes DMA drain and releases music memory before dialogue
can reacquire audio. STOP has priority and never auto-resumes a cancelled song.
`music_underruns` counts software PCM starvation, not measured hardware gaps;
source compression loss and physical speaker quality still require listening.
