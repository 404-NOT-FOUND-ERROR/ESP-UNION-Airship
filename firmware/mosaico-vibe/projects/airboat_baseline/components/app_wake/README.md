# Local wake-word adapter

The existing `app_audio` worker exclusively owns this adapter. It borrows no I2S,
UI or network resources and creates no task. ESP-SR 2.6.2, S31 WakeNet9 and the
single `wn9_xiaosurou_tts2` model (spoken phrase: 小酥肉) are fixed for this candidate.
The model is shipped in `model/airboat_wake_model.bin`; `model/manifest.json` records
the official 2.6.2 ZIP entries, CRC32 and SHA256 provenance. The single pack is
291,040 bytes, replacing the prior 290,551-byte 你好小智 pack. The embedded loader is
process-global; one lease is enforced. The finite resource probe excludes this owner.

Create, reset, detect and destroy run on the same PSRAM-stack audio task. Creation
validates 16 kHz / mono / 512 samples and prewarms eight silence frames before
opening capture. Reset destroys and rebuilds the detector before a new window;
the pinned S31 WN9 `clean` call faults on device and is not used. Reset returns
false on allocation or format failure and leaves no detector; capture must stay
closed until a later successful window. No allocation occurs during detection.
Destroy releases the detector before the loader. The loader lease remains
resident between windows; the detector has a fresh streaming state each time.

`app_wake_create(&model)` then `app_wake_detect(model, pcm, 512, &us)` is the minimal
usage. The PC adapter accepts an explicit monotonically changing token file;
synthetic PCM never wakes it. PC results verify orchestration, not acoustic quality.
