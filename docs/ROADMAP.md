# Experience roadmap

[中文体验路线](ROADMAP.zh-CN.md)

The goal is a lively floating companion for home, short walks and light activity. Voice leads the interaction; expressions, body motion, camera and physical sensing make the response visible in the real world.

## 1. Finish the current assembled experience

| Result | Technical path | Completion signal |
| --- | --- | --- |
| Follow a selected person at a comfortable pace | Tune M1 yaw and bounded M3 corrections against the full-size balloon; use BMI270/BMP581 feedback and current camera frames | Repeatable left/right and approach/retreat trials; target loss and stop always withdraw propulsion |
| Talk while staying engaged | Keep the camera lease during speech; preserve separate face and body owners | Conversation continues through follow, music completion and action completion without unintended mode exit |
| Stable sensors and local control | Record one long same-boot session, isolate recurring external I²C faults, finish phone-lock and hotspot reconnect cases | Continuous camera/height samples, clean reconnect and no replay of old movement |
| Readable physical expression | Tune turn targets, braking and dwell time from the measured balloon response | The four authored performances are recognizable from across the room |

## 2. Add character through the hardware already present

| Experience | What the user sees | Best path with current hardware |
| --- | --- | --- |
| **“You caught me.”** | It plays quietly while idle, then pauses and changes expression when a person appears | Reuse idle-play scheduling, person detection and the expression/body arbiter; add a cooldown and a few short reaction variants |
| **“Wait for me.”** | When a selected person steadily moves away, it asks for a pause, turns toward them and makes a short catch-up attempt | Use person-box trend plus heading, confidence and target continuity; validate as a relative cue and tune the stopping distance |
| **A tiny daily outing** | It invites a short walk, accepts “later”, negotiates a time and returns once | Reuse the invitation state and timer tool; connect the same event to a small authored expression/action sequence |
| **A living photo diary** | “Remember this” saves a note or photo; at the end it recalls a few moments | Extend the existing photo/notes journal and phone transfer with explicit capture acknowledgement and a short recap |
| **“That made me dizzy.”** | Sustained external movement produces a dizzy expression and a request for comfort; calm handling helps it recover | Combine IMU energy, duration and settling with action-state exclusion so its own dance is not treated as a shake |
| **A personal dance style** | Music uses sparse rhythmic turns and long rests, with different expression accents | Keep the existing music progress timeline; tune motor-on duration independently from rest duration and preserve the stop path |

These are planned refinements of existing components. Each enters the mainline after a complete interaction can be repeated on the assembled prototype.

## 3. Extend context carefully

Three additional candidates use the current hardware: an **outing ritual** with a short proud turn, a **ten-minute walk agreement** built on timers, and a **photo director** that waits for stable framing before capture. A **floating rhythm game** can combine timed voice prompts with existing turn/settle sequences. Each reuses the current semantic and motion owners.

| Opportunity | Feasible first step | Hardware or data needed |
| --- | --- | --- |
| Weather-aware personality | Let the paired web companion provide a weather summary; map it to a small set of phrases and expressions | Phone/network weather data; this is context, not a local wind measurement |
| Step and break companion | Start with user-triggered short walks and a timer; evaluate a phone bridge for step data afterward | Browser timers now; OS health/step access needs a separate phone integration |
| Presence beyond the camera | Obtain stable CSI frames, collect labelled still/approach/retreat trials and evaluate held-out examples | Current Wi-Fi hardware and a reliable CSI capture path; the latest trial is still zero-frame |
| More independent head movement | Add an independently verified body IMU before using moving-head posture for flight control | External IMU identity, axis mapping, mount stiffness and SG90 repeatability |
| Endurance and battery personality | Measure combined current and supply sag; add an external battery observation path before low-energy behavior | Electrical measurement and a suitable battery-sensing circuit |

## Working order

1. Tethered powered follow and stop acceptance.
2. Long sensor/camera/audio observation and P1 hotspot acceptance.
3. Four physical performances and expression timing refinement.
4. Complete the “caught me”, invitation and diary interactions.
5. CSI capture recovery and labelled desktop evaluation.
6. Weather/phone context and independent moving-head sensing.

The next release should improve a small number of complete interactions while preserving the same voice, expression and control owners.
