# app_person_follow

This component owns the portable P1B geometry and target-selection rules. It
does not open the camera, draw GSP objects, or send motor commands. The same
letterbox mapping is used for the preview image, detector boxes, and touch
coordinates. A selected target follows the next frame only when the camera
generation is unchanged and its box overlaps the last confirmed box. A short
miss enters REACQUIRING, with no selected box or motion target. A unique match
can restore selection for 800 ms after the last confirmed capture; ambiguity,
deadline expiry, and camera reset clear the anchor.

P1B integrates these rules through the private follow view on the GSP owner loop.
`app_vision` supplies paired image/result leases. This component has no dynamic
allocation, clock, lock or platform dependency; callers own its snapshot and
serialize publish/select/tick/reset. Separate instances are independent. Calls
are unsuitable for concurrent mutation of the same snapshot.

## Data and rules

Image dimensions are 1..32768 pixels, with up to six boxes. Rectangles use
half-open bounds `[x1, x2)` and `[y1, y2)`, lie inside the source image, and have
positive area. The integer letterbox mapping centers the full image in a valid,
nonnegative viewport. Map and hit-test use identical rounding; empty padding
does not select a box. Rotation is applied upstream; these coordinates are upright.

Each publication supplies a nonzero camera generation and frame sequence, a
nonnegative capture-time lower bound, and the current monotonic time in ms.
P1B uses a 600 ms maximum age. Within one generation, sequence must advance
(signed modular delta) and capture time cannot move backwards. A new generation
or image size clears selection. Continuity requires one overlapping candidate:
IoU >= 0.30 to match, with no second candidate at IoU >= 0.15. IoU is intersection
area divided by union area. A missing match enters REACQUIRING. Its deadline
uses the last confirmed capture time and is never renewed by empty results.
Current boxes still expire at 600 ms, independently of the 800 ms anchor.
At expiry or with two overlapping candidates, LOST requires a fresh tap.
A camera generation/size change or reset clears the anchor immediately.

This is spatial continuity, without biometric identity. Future motion consumers
must require a fresh SELECTED result and a valid selected_index; REACQUIRING
supplies no control target. The last_selected fields are matching metadata only.

## Minimal use and errors

```c
app_person_follow_init(&target);
/* publish(... now_ms, APP_PERSON_FOLLOW_MAX_AGE_MS) on a new paired frame */
/* tick(... now_ms, APP_PERSON_FOLLOW_MAX_AGE_MS) on every owner tick */
/* select(... mapping, display_x, display_y) after a confirmed tap */
/* reset(&target) when closing the camera */
```

`mapping_init`, `map_box` and `hit_test` return false for invalid geometry or a
miss. `publish` returns false for invalid, stale or out-of-order input; a valid
structural input still ticks the previous result before rejecting stale data.
Call `tick` even without publications: it returns true only when expiry changes
the snapshot. It removes expired displayed boxes, may enter REACQUIRING, and
enters LOST once the anchor expires. `select` requires
freshness to have been checked by the caller; a miss preserves selection, while
a point inside multiple boxes clears it and returns false. `reset` restores IDLE.
The module owns no handles, so it requires no resource teardown.

## Verification

`host/test-host.ps1` compiles the shared implementation and runs nine groups:
mapping/hit boundaries, selection/continuity/loss, stale frames without arrivals,
invalid/generation/order cases, short gaps, exact deadline, separate frame age,
ambiguity/unrelated candidates, and generation changes during gaps.
It is included in the root offline checks.
P1B's GSP simulator separately verifies actual pointer input and rendered boxes.

Visual flight follow uses its own instance with `reacquire_ms=1500` for measured
full-frame capture/inference latency. Zero retains the established 800ms default;
values above 1500 fall back to that default. Reset clears this override, so the
visual coordinator explicitly reapplies it. Empty frames never renew the anchor.
