# Third-party components

The root repository retains its MIT license. Files with SPDX headers and imported components retain their declared licenses, including Apache-2.0 application components and upstream asset notices.

| Component | Origin / pin | License and location |
| --- | --- | --- |
| ESP-Mosaico Vibe workspace | `esp-mosaico/esp-mosaico-vibe` at `1872fd88c01d7807556d01fd2a19864e40a307c9` | Upstream workspace rules and notices retained under `firmware/mosaico-vibe` |
| Mosaico utilities | `esp-mosaico/esp-mosaico-utils` at `be151ae047014e79a9c7ae0092dd203844499003` | See the component's `LICENSES.md` |
| Mosaico BSP | `esp-mosaico/esp-mosaico-bsp` at `5f88b91e1be055d1d3674364123b2779a1758377` | Apache-2.0; local display/I²C patches retained |
| ESP-SR | Component 2.6.2, upstream `bb552f1a559396a17681299cb3e199a0f1a4520a` with S31 overlay | Retained license under `research/concept/20261116-wake-word-audit/esp-sr` |
| ESP-DL and pedestrian model | ESP-DL 3.3.15 / pedestrian_detect 0.3.3 with local S31 compile overlay | Retained licenses in the dependency tree |
| ESP Xiaozhi | Source and patch provenance in `third_party/esp_xiaozhi-source.json` | See `third_party/esp_xiaozhi/license.txt` |
| Opus | Vendored source used by the firmware audio component | See `third_party/esp-opus/COPYING` |
| Bosch BMP5 Sensor API | Vendored API | Retained license under `third_party/bmp5_sensorapi` |
| Noto Sans SC / DejaVu | Firmware subtitle and UI fonts | SIL OFL / Bitstream Vera notices retained beside the fonts |
| Square Pop | Project expression collection, 21 visual clips and 29 semantics | See `expression-library/LICENSE` and its notices |

The retained source trees are included directly so the snapshot contains its pinned dependencies. Local credentials, device runtime state, original radio captures and temporary build outputs stay outside the repository. Upstream prebuilt assets used by the official recovery tooling are retained.

## Music and scene media

The firmware contains the current three user-supplied Opus tracks, alongside the original demo tune. Those recordings retain their respective rights; the repository's software license applies to playback and choreography code.

P1 scenes include generated imagery, user-supplied product references and Unsplash images. Their provenance is recorded in `experience/p1-tablet/assets/images/provenance.json`. Scene images and videos illustrate the experience; physical test results are recorded separately in the status page.
