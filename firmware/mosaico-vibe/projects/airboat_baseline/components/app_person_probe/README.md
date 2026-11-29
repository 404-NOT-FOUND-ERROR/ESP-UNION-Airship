# app_person_probe

This component is the opt-in P0 target probe. It embeds the fixed repository
JPEG, decodes it to RGB888, creates app_person_detect, runs one first inference
and three steady inferences, then logs result boxes, timings and heap metrics.
The first inference includes lazy model loading; the steady summary reports the
average, minimum and maximum of the following three calls on the same detector.

The probe does not open /dev/video2, own a camera, start a servo, or submit a
motor request. The normal AirBoat profile leaves it disabled. Build a separate
probe profile with sdkconfig.person-probe.defaults, then inspect the boot log
for decoded fixed JPEG, first inference, steady inference summary, box, and
after probe.

Target probe acceptance is recorded separately from the normal firmware:

- the fixed JPEG decodes with its expected dimensions;
- the detector loads and returns a bounded result list;
- JPEG decode, detector creation, first-inference and steady-inference times are logged;
- free and largest internal/PSRAM blocks, plus boot-wide minimum-free watermarks, are logged at each probe boundary;
- the device returns to the normal UI path after the probe;
- no motor or camera task is started by this component.
