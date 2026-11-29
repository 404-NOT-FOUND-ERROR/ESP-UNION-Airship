# Build, preview and update

## Environment

Use Python 3.10+, Git and ESP-IDF at exactly `7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe`. The target is `esp32s31`. Mosaico utilities and BSP source are included at their recorded pins; the BSP includes the display and external-I²C changes used by this app. ESP-SR and ESP-DL overlays remain at the relative paths consumed by CMake.

Follow the [Mosaico environment guide](../firmware/mosaico-vibe/.agents/skills/espressif-env-setup/SKILL.md) and [build workflow](../firmware/mosaico-vibe/.agents/skills/idf-low-noise-build/SKILL.md). Activate that SDK's environment, verify its commit, then run from `firmware/mosaico-vibe`:

```sh
python submodule/esp-mosaico-utils/mosaico-tools/skills/idf-low-noise-build/scripts/idf_low_noise_build.py --project projects/airboat_baseline doctor
python submodule/esp-mosaico-utils/mosaico-tools/skills/idf-low-noise-build/scripts/idf_low_noise_build.py --project projects/airboat_baseline build
python mosaico.py project sim --project projects/airboat_baseline --interactive
```

The build resolves managed components and compiles the UI. A first build needs access to the Espressif component registry. Local cache paths are not part of the source package.

## Expressions and P1

From the repository root, `python -m http.server 8000` serves the expression library. Open `/expression-library/docs/product/expression-square-review.html`.

For P1, connect the computer, Mosaico and tablet to the same phone hotspot. Open **控制 → 手机 → 开启遥控** on Mosaico, then run `python -B start-tablet.py` from `experience/p1-tablet` and enter the displayed Mosaico address, including `:8080`. Open the printed computer URL on the tablet and pair with the six-digit code. See the [P1 card](../experience/p1-tablet/TABLET-START.zh-CN.md).

## Validation

```sh
python tools/verify-publication.py
python -m unittest discover -s experience/p1-tablet/tests -p "test_*.py"
```

The firmware's component `host/` directories contain control, audio, perception and protocol tests. Existing Windows scripts use a local Zig installation under the Mosaico workspace's `.tools/host-compiler`; the portable C source can also be compiled directly by a host C compiler.

## Device update

Disconnect propulsion and servo power, keep Mosaico USB and logic connections, then follow the [official device workflow](../firmware/mosaico-vibe/.agents/skills/mosaico-device-operations/SKILL.md). Use `python mosaico.py` to select the actual device and inspect its current identity, partitions and UI resources. Choose `iris app-update` for unchanged resources/layout, or `iris system-update` for a changed resource bundle. Record build, installation, live firmware and physical acceptance separately.

## Music

The snapshot retains the current three Opus streams and their choreography. Their source MP3/Opus downloads stay outside the repository. Audio rendering is documented in the [audio component](../firmware/mosaico-vibe/projects/airboat_baseline/components/app_audio/README.md).
