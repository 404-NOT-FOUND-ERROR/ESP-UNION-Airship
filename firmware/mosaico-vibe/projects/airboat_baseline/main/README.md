# main: device composition root

Initializes platform services, starts Recovery, loads the UI bundle, prepares the
display, starts GSP, creates control/audio/network/Xiaozhi/settings/remote owners,
attaches the application controller, starts the isolated BMI270 sampler and a
read-only flight observer. The observer borrows the sampler and publishes
relative attitude only; it creates no motion targets. It
contains no input handling, animation or drawing rules and exports no headers.

Private dependencies include `app_display`, `app_airboat_ui`, `app_imu`, `app_flight`,
`app_motor_control`, `app_audio`, `app_network`, `app_xiaozhi`, `app_settings`, `app_remote`,
Iris, Recovery, bundle loading,
screen mirroring, NVS and logging. Shared product/platform components retain
their names. Central dependency pins/overrides live in `idf_component.yml`.

ESP-IDF invokes `app_main()` once in task context; it takes no parameters and
returns after startup. Its private composition context retains only owned opaque
handles; UI/controller and sampler context lifetime extend until reboot. Bundle or display
initialization failure leaves Recovery reachable;
IMU task creation errors are logged, and hardware readiness/failure is published
by its worker without aborting the UI. Other unrecoverable initialization errors
use ESP-IDF's error-check policy.
Build/run the project through the workspace launcher described in the root README.

Settings borrow the audio owner; the UI borrows all service handles. Quiesce and
detach the UI first, close session and settings, then release their dependencies.
Normal device service lifetimes extend to reboot. NVS initialization preserves
saved network credentials and the separate `ab_ui/levels` device settings.

Stop the flight observer before stopping IMU; retain dependencies if observer
stop times out. The sole motor owner and its existing command paths keep their
lifetimes. A flight observer startup error is logged without aborting the UI.

The phone service borrows network and motor handles; UI borrows remote. On full
shutdown, quiesce UI first, destroy remote before network/control, and retain its
resources on timeout. Opening the listener requires an explicit UI request; boot
does not advertise control or prepare motor pins. Remote credentials are RAM-only.

The composition root creates the read-only C3 font catalog before display/GSP
initialization. Its bytes remain in application flash, and the context retains
the catalog handle for the GSP lifetime. Display initialization failure releases
the catalog; an explicit full shutdown destroys GSP before the catalog. The
paired linked scene is packaged through system-update.
