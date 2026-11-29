# Validation Record

Updated: 2026-11-22

## CSI runtime candidate · 2026-11-23

- Indoor-dock lifecycle and callback diagnostics: 2,608 C assertions.
- Finite traffic: host tests cover parameter bounds, stop acknowledgment, SDK
  failures, delayed completion and reuse.
- Python diagnosis: 12 tests, alongside the existing 11 analyzer, 23 review
  and 9 N1 checks. N1/R1 C tests and Windows concurrency remain passing.
- The isolated diagnostics overlay passes the original network-owner lifecycle
  and remote-protocol regressions, including full uint32 counters in JSON.
- Six translation units compile against the pinned ESP32-S31 SDK with warnings
  treated as errors: network owner, remote protocol, diagnostics, dock policy,
  traffic and S31 adapter. This is an object check, not a full application link.
- A real 1.35.2 export validates as zero frames, time-limit stop and all zero
  input/drop counters. Raw files remain in local ignored storage. No device
  installation or CSI sensing-effect result is included in this candidate.

See the [integration package](../integrations/mosaico-1.35.2/README.md).

## Desktop package

- N1 and CSI C cores compiled with Zig and warnings treated as errors.
- Windows CSI queue accounting passed 20,000 concurrent offer attempts.
- C-generated N1 and CSI fixtures passed the offline analyzers.
- CSI analyzer: 11 tests passed. Offline review: 23 tests passed.
- Package check: local links, 29 imported-file hashes, 2 fixture hashes,
  embedded report data and 4 planned power-measurement rows passed.
- Browser check: 8 groups passed at desktop and 390 px widths; no JavaScript
  errors or external requests.

## First real N1 export

The [first device export review](FIELD_NOTES/2026-11-22-n1-run6.md) confirms 170
valid observations over 88.207 seconds, no missed or overwritten reads, and
zero historical replay mismatches. All observations are unmarked, so movement
classification is pending. The raw capture stays local; the public field note
contains aggregate results and its SHA-256.

## First labeled N1 field round

The [six-capture review](FIELD_NOTES/2026-11-22-n1-labelled.md) validated all 2,165
device observations and found zero historical replay mismatches. Interval scores
show the old algorithm's weakening trend is also present in stationary
occlusion. The new scoring tool runs nine desktop tests; raw captures and their
interactive replay stay local. The repository's shipped fixtures remain
synthetic. Real CSI, held-out movement detection, coexistence and power retain
separate acceptance gates.

## Indoor CSI trial preparation

The [indoor trial card](CSI_DESK_TRIAL.zh-CN.md) separates quiet, person
movement and device motion. All 43 Python checks and the package check passed.
The simulated replay reconciled 120 frames across the three labels; all 40
device-motion frames remained in the export and were marked ineligible.
Real S31 capture, payload format and activity detection still need device data.
The integrating application supplies the fixed runtime and authenticated export.
Record firmware/SDK, capture ID, power source, packet counters and original-file
hashes. Outdoor RSSI repeats are deferred; the [N1 follow-up card](N1_NEXT_CAPTURE.zh-CN.md)
remains available.

Desktop verification is separate from target compilation, installation,
runtime identity, RF measurement and human acceptance. The [power plan](POWER_PLAN.md)
requires whole-device measurements before any energy-saving claim.
