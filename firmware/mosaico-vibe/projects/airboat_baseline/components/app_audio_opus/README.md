# app_audio_opus

Single-owner Opus framing and bounded duplex buffers. This portable C component
uses the pinned `78/esp-opus` 1.0.5 implementation under `third_party/esp-opus`.
It does not own threads, hardware, network connections, UI or motor control.

## Ownership and lifetime

The audio worker creates and destroys the handle and serializes every call.
The public API is deliberately not thread safe. A future network callback copies
into the audio owner's bounded inbox; it must not call this component concurrently.
`create()` preallocates encoder/decoder states, two eight-packet rings, one 960-sample
input frame and one maximum 2,880-sample decoded frame. No transfer allocates heap
memory. Opus internally uses stack scratch; the audio worker budgets 40 KiB and
reports the measured stack watermark on target.

`begin()` validates the downstream format before resetting. Accepted output rates:
8/12/16/24/48 kHz, mono, 10/20/40/60 ms. The network owner must validate the server
hello and select the hardware rate or a resampler in stage C; accepting a decoder
format alone does not change the I2S clock. Invalid formats leave the old session
intact. Codec initialization/processing failure makes the current stream inactive.
`cancel()` erases queued packets and PCM scratch. `destroy()` releases the handle
after callers have stopped; a null handle is accepted.

## Data contract

Upstream: 16 kHz, PCM16 mono, 60 ms / 960 samples, VOIP, complexity 0, DTX enabled,
24 kbit/s target. `push_pcm()` accepts 1..960 samples atomically; arbitrary chunk
boundaries are assembled into frames. `FULL` consumes nothing. `finish_tx()` pads
the final partial frame and appends one silence frame to flush encoder lookahead;
it requires one or two free packet slots and is retryable/idempotent. Source sample
counts exclude padding. Empty input still produces the documented flush frame.

Downstream: each payload must be 1..1,275 bytes, mono and exactly the negotiated
duration. Structural validation precedes admission; decoding also checks the exact
sample count. There is no packet-loss concealment or automatic silent recovery in
this stage. `finish_rx()` marks the remote boundary; `rx_drained` becomes true only
after all packets and decoded PCM have been consumed. Hardware DMA completion is
separate and belongs to `app_audio`.

Each direction holds at most eight packets (480 ms at 60 ms, 80 ms at 10 ms).
`FULL` never drops or overwrites speech; the owner retries or aborts the utterance.
Packet memory is copied at admission and removal. `EMPTY` means no packet/sample
available; it is not an error or a playback-complete event. Calls do not wait.

Generation IDs are supplied by the owner for each connection/utterance. Old IDs
return `STALE` without changing buffers. FIFO packet sequence is local metadata;
only `data[0..size)` goes into Xiaozhi's wire payload. Transport timestamps and
headers belong to the future network adapter. The same generation must not be
reused while old producers remain active.

## Local integration

`app_audio` retains the B1 PCM source. Its OPUS PLAY path feeds this component,
copies encoded frames to its RX ring and decodes one frame at a time. It removes
the encoder's reported lookahead (104 samples in host checks), plays exactly the
source sample count, consumes codec padding, then performs the existing DMA drain.
STOP cancels both rings and mutes the hardware; the source recording remains for
replay. CLEAR also removes the recording. Network streaming integration follows
in C; this stage validates the reusable codec/framing boundary and local playback.

## Validation

From the application directory:

```powershell
pwsh -NoProfile -File components/app_audio/host/test-host.ps1
```

Real Opus tests include a fixed external silence packet, reference-decoder sample
comparison, all five output rates, partial input, FIFO/overflow, malformed and
wrong-duration packets, cancellation, generation mismatch and drain boundaries.
Audio integration checks source preservation, signal alignment, exact output
length, short writes, STOP, replay and independent codec/DMA drains.
