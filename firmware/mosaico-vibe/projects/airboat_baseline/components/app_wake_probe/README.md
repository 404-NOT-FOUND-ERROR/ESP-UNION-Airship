# app_wake_probe

W1A finite ESP32-S31 WakeNet resource diagnostic. The regular profile disables
it. No microphone, codec, I2S, network, settings or motor APIs are called.

`app_main` calls `app_wake_probe_run()` once after starting the normal services.
It waits up to 30 seconds for a priority-2 worker with a 16 KiB PSRAM stack,
then reaps the task before freeing its semaphore/context. Timeout retains that
worker for diagnosis; it never forcibly deletes code running in ESP-SR.
The caller must not invoke it again after timeout or concurrently.

The worker owns the ESP-SR process-global model loader. It loads the trusted
build-generated `wn9_nihaoxiaozhi` pack, requests 16 kHz/mono chunks, processes
100 all-zero blocks, destroys/releases the model, then repeats once. It reports
size, initialization time, block size, mean/max inference and heap snapshots.
This checks linking, model compatibility, resource use and repeatable release.
Silence is not a spoken wake-word accuracy test or an electrical power test.

Dependencies: the pinned ESP-SR compatibility overlay only when the audit
profile is enabled; ESP-IDF timer, heap, FreeRTOS and log. See
`research/concept/20261116-wake-word-audit/` for upstream provenance, patch,
build scripts, artifacts and results. A normal build returns
`ESP_ERR_NOT_SUPPORTED` and does not embed the wake model.
