# DRV8833 three-motor adapter

Owns H1 GPIO46/47 (M1), GPIO11/10 (M2), GPIO38/5 (M3), LEDC low-speed
timer2 and channels2..7. BSP reserves
timer0/channel0 for haptics and timer1/channel1 for the shared 3.3V rail.
Bench PWM is 10kHz, 10-bit, supports 0..1000/1000 per motor. Two dual-bridge
boards provide three motor channels; individual and all-three plans are supported.

`create()` allocates instance state without touching pins. Only the control
task calls `start()`, `apply()`, `stop()` and `destroy()`; calls are synchronous,
single-owner and require no locks. No allocations occur in the 10ms output path.
The private HAL provides the IDF implementation and host fault injection.
Dependencies: output-gate plan, GPIO/LEDC and the Mosaico BSP. UI is a consumer
of the control service and never calls this adapter.

`start()` claims the pins low, enables BSP 3.3V, configures PWM at zero and
coasts all six inputs. The caller must first remove the H1 Interaction module.
After the first start, stopped pins stay driven low until reboot. `stop()`
never disables shared 3.3V. Only D2's unused B-bridge inputs are wired to driver GND.

`apply()` checks each bridge's duty, mutual exclusion and gate permission; it
writes every zero input before any powered input. Invalid plans, partial
initialization and write errors attempt to stop all six inputs and latch a fault
for this boot. IDF stop
uses LEDC idle-low and falls back to GPIO low on an API failure. Fault snapshots
report software failures, not motor wiring, battery voltage or actual rotation.
Duty/stop API success is not electrical feedback.

The 200ms pulse deadline, 250ms stale-command rule and 50ms zero interval are
owned by `app_motor_control` / `app_motor_safety`. Software stop executes on
the next scheduled 10ms control cycle; this component provides no independent
hardware watchdog. An owner delayed beyond 250ms closes the bench session.

Minimal owner sequence: `create → start → apply(gated plan) → stop → destroy`.
Host validation: `host/test-host.ps1`; target validation and first motor wiring
are recorded separately under `research/stage4-motor` and the bench card.
