# Device settings

One worker owns the requested volume and display brightness. UI callers post
percentages and read synchronized snapshots. `main` creates the owner after the
display and audio; it outlives the view. No codec or NVS operations run on UI callbacks.

- Default: volume 20%, brightness 20%. Volume range 0–100%; brightness 5–100%.
- Audio gain uses the fixed codec component's default curve: −50 to 0 dB.
  At zero, the codec and PA are muted. Audio changes run on the audio owner.
- Brightness uses the Mosaico CO5300 BSP API. AMOLED pages use black backgrounds.
- A 1-second edit debounce coalesces writes. `ab_ui/levels` stores both values in
  one NVS u16. The independent `ab_ui/wake` u8 stores local wake enablement;
  a missing key defaults off and preserves existing 20/20 levels. Commits wait
  until local/live audio and the wake window are idle. Enabling detection waits
  for the save acknowledgement, allowing a quick return home without deferring
  persistence indefinitely.
- Snapshots distinguish requested/applied values, pending, saved and errors.
- PC uses the same controller with synthetic audio/display. Set
  `AIRBOAT_SETTINGS_FILE` for a persistence fixture; it never accesses board NVS.
  Legacy two-column fixtures are accepted; saved fixtures append a 0/1 wake field.
- Quiesce callers, then destroy settings before destroying audio. A join timeout
  retains the handle and dependencies for retry.

## Body installation profile · 1.29.0 candidate

`set_motion()` copies a valid profile under the existing settings lock, advances
its revision and marks it unsaved. The same worker waits for quiet audio, writes
the versioned 32-byte blob to the separate `ab_body/profile` NVS key, commits and
reads back identical bytes before reporting saved. UI and motor tasks never write
NVS. An I/O failure remains visible and stops automatic retry; a new explicit save
retries. An older completion cannot acknowledge a newer revision.

Missing storage starts with a valid uncalibrated profile; corrupt storage falls
back to that default and reports I/O error. Existing volume, brightness, wake and
identity keys retain their own layout. The PC adapter uses the explicit
`AIRBOAT_MOTION_PROFILE_FILE` fixture and checks its readback. Profile APIs have the
same threading and lifecycle contract as the existing settings methods.

The caller stops motion before editing and waits for both persistence and motor
profile acknowledgement before preparing. Retention means configuration is saved;
it never restores motor preparation. Native UI tests cover save and process restart;
profile decoding tests cover version, CRC and bounds. Target NVS acceptance follows
installation.

## Accepted balanced installation · 1.48.0

A V3 32-byte profile stores signed whole-degree roll/pitch neutral in bytes 26/27,
with existing CRC and motor/follow fields retained. V1/V2 remain readable. The
project explicitly opts into one-time legacy migration for the user-confirmed
3/-40 degree installation; IDF settings startup saves and verifies it before the
motor owner exists. Existing V3 values are never replaced or auto-zeroed on boot.
Flight applies base mount, settled head pitch and then Ry(pitch0) Rx(roll0) to
both specific force and angular velocity. All motion gates use balanced-frame
angles, with the previous thresholds and freshness limits unchanged.
