# Feedback-driven body choreography

One GSP owner holds this allocation-free sequencer. It consumes fresh accepted-frame
IMU and pressure observations and publishes semantic yaw/height goals and catalog
face cues. Motor ownership, caps and PWM remain in the existing motor task.

Four programs: look (-30/+30/0 deg), sway (-25/+35/-15/0), bubble (+25/0 cm with a
15-degree turn), and peek (40/20/0 deg). Each starts with a short visual anticipation.
Movement stages require error <=4 deg and yaw speed <=4 deg/s for 600 ms before
their dwell counts as complete; bubble also requires <=6 cm and <=5 cm/s. Repeated
observations cannot complete a stage. Disturbance resets its settling/dwell window.
Phase face cues are display updates, never new movement events.

The sequence is tied to the initial flight epoch and monotonic clock. Lost permission,
100 ms attitude expiry, 350 ms height expiry, >=150 ms owner gap, >25 deg relative
tilt or >45 deg/s measured body rate withdraw the episode. A turn has a 25 s deadline,
a rise 30 s, and the whole performance 90 s. Reaching a deadline means failure, not
arrival. No stage skips forward to catch up; no servo calls, re-zero or auto-rearm.
No position in metres is inferred; bubble uses the existing relative barometer.
