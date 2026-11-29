# app_companion_state

`app_companion_state` is the experience state owner for AirBoat. It translates
bounded events into a mode, expression, motion permission and action epoch. The
GSP owner loop owns its runtime instance. It does
not know about GPIO, PWM, motor drivers, sensors or FreeRTOS tasks.

`BERTH` and `PREVIEW` always keep `motion_allowed=false`. `TETHERED` is the only
mode that can publish a motion request. E-STOP, DISARM, stale sensors, sensor
recovery, a user stop and a mode change increment `action_epoch`; the timeline
uses that epoch to invalidate an old automatic action.

E-STOP and stale sensor data are separate locks. `CLEAR_ESTOP` clears only the
E-STOP latch; a stale-sensor lock remains until `SENSOR_RECOVERED`. Both
recovery events return the experience to `BERTH`, so motion requires a new
explicit `ENTER_TETHERED` event. `DISARM` also returns to `BERTH`.

The state object is value-owned by the caller. Call `init` once, dispatch input
events from the GSP owner loop, call `tick` with the same monotonic millisecond
clock, then read a snapshot for the display and action planner.

The component is implemented, host-tested and used by the runtime UI since the
1.3.x integration. The accepted 1.11.0 device baseline includes it. The 1.12.0
candidate passes its copied snapshot to `app_response`, which owns response
arbitration and the expression timeline. Installation and physical acceptance
are recorded separately in the project pipeline.
