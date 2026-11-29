# app_expression_player

Single-owner AFM1 playback and RGB565 composition for Square Pop. The EAF decoder
remains only for the transparent `listen.eaf` overlay. GSP, audio and motor events
stay outside this component; expression drawing never emits body actions.

## Ownership and lifetime

Create one player on a single serialized owner. AirBoat's raster worker owns its
player; the GSP view copies completed frames through the separate raster service.
The immutable 4.61 MB AFM payload, sprite
metadata, keyframes and palettes are linked in application Flash. The player allocates
one bounded PSRAM renderer (91,288 bytes on the 64-bit host ABI) containing row checkpoints for the active sprite set,
two reusable 480-byte decoded rows, bridge coordinate maps and scanline workspaces. It never expands the
480x480 animation to a full-frame cache. The listen EAF uses a separate 4,600-byte
indexed buffer. Draw and playback do not allocate. No timer, thread or mutable global
state is introduced.

The generator validates the AFM container, decoded RLE pixel counts, palette indices,
frame references and every 19-frame entry/exit pose. Invalid content fails closed.

All APIs are serialized by the caller and are not ISR-safe. Decoded views and the
input assets belong to the player/catalog. `read` copies diagnostics; the emote
string is immutable. The caller must keep the player alive until its GSP Canvas
callback has stopped and a successful GSP flush has drained the callback context.

## Timing and transitions

```c
app_expression_player_handle_t p = app_expression_player_create(now_ms);
/* Check p, then call on the display owner: */
app_expression_player_play(p, "happy", now_ms);
if (app_expression_player_tick(p, next_ms)) { /* invalidate the Canvas */ }
/* Destroy only after the display callback has detached. */
```

Times are monotonic uint32 milliseconds with wraparound subtraction. At 25 fps, a
selection plays the authored 19-frame entry and then the full authored body. Loops
repeat only the body. One-shot cues play the authored 19-frame exit and hold the last
frame. A visual-only 160 ms pose bridge handles interruption without restarting the
response timeline or three-axis motion owner. Rapid requests coalesce to the latest
semantic cue until the current bridge settles. Home-page exit cancels pending bridges.
Native poses use a 256-entry eye-white/pupil RGB565 lookup table; only pixels affected
by colored accents use RGB888 blending. Overlapping eyes and interrupted pose bridges
retain the generic compositor. Both paths preserve the validated source frame pixels.
Bridge sampling interpolates source rows sequentially, avoiding row-cache eviction
between two poses. Q16 coordinate interpolation uses the original floating-point
expression near rounding boundaries. Coordinate maps are prepared once per pose;
draw still allocates nothing and cannot trigger body actions.
Independent eyes without a colored accent on that row use a background/white lookup
and direct RGB565 composition. Overlapping eyes and accent rows retain the generic
layer compositor. The shared UI polls every 20 ms, leaving scheduling room before
the unchanged 150 ms motor heartbeat deadline.
`neutral`/`idle` share the approved symmetric idle art; `sleepy`/`tried` remain distinct
events while sharing the `tried` file. The listen EAF black matte is blended as
coverage over the current colored expression.
Leaving the homepage deactivates playback and cancels the active interaction;
returning restarts neutral. Unknown names return false without changing the selection.

All original files are 8-bit indexed RLE with one metadata entry. The decoder skips
metadata, validates checksum/table/frame/block ranges and accepts exact or padded
final blocks. Other codecs and bit depths return false. A decode error is sticky;
the instance must be destroyed/recreated after the error has been reported.

## Geometry

The AFM face uses its full 480 x 480 authored canvas, centered without stretching.
Layer references include their individual sprite flips; the completed face is drawn
once. Pupil coverage is clipped by the paired eye-white mask. The 100 x 46 listening
bar keeps its legacy 360-logical coordinate (130,25), mapped to the 480 canvas, with
the verified RGB565 coverage blend. Every supplied region is fully initialized using
its stride, so tiled GSP repaint and full repaint match. Invalid rectangles or strides
return false. Legacy baseline EAF comparisons retain the previous 360 layout.

## Verification

`research/experience/20261124-square-pop-integration/verify-renderer.py` compiles
the production C player and renderer. It renders 1,954 frames in 21 clips and checks
stage boundaries, transition bridges, loop/one-shot timing, listening overlay,
tile/full-frame equality, cancellation and malformed-pack rejection. Host composition
averaged 0.663 ms/frame with a 1.95 ms peak after lookup optimization. Installed
1.41.2 measured approximately 9.7 ms/480x480-equivalent idle draw on S31, down from
about 50 ms. This is callback composition time, not guaranteed LCD presentation FPS;
the existing 50 ms main UI timer is unchanged. Real expression switches and listening
overlay cost are measured separately from idle.
The 1.46.4 bridge regression compared 1,323 interrupted-pose frames (304,819,200
pixels), covering all 21-by-21 clip pairs and three target stages, against the
preceding renderer with exact equality. Host bridge composition was about 5.37
times faster. S31 transition cost is verified separately on device.
