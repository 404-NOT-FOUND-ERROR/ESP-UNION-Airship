# app_display

Adapts the BSP panel and optional touch to GSP's display configuration. It owns
application display policy (RGB565, byte order, rotation, TE and render alignment),
not UI behavior.
The public dependency is ESP-GSP; BSP, display-present, LCD and logging are private
implementation dependencies. There is no dependency on `app_airboat_ui` or `main`.

Call `app_display_configure_runtime(&ui_config)` before GSP startup as well as
`app_display_init(&display_config)`. The render and decode policies are both
priority 6; setting only the LCD platform priority leaves background decoding
at its independent policy default. Motor and IMU tasks use priorities 8 and 7.

The TE presenter uses two full-frame compose buffers and two 32-line PSRAM
draw buffers. Paired tiles enable the public asynchronous copy worker; the
compose pool lets the next render overlap the previous panel transfer.
On S31, the former synchronous single-buffer path spent up to 145 ms in
submission alone around TLS reconnects, in addition to about 60 ms rasterization.
The experimental direct GRAM path stalled before application UI timers started
and was withdrawn. Double buffering alone did not remove the reconnect stalls.
The current path also uses the pinned WebSocket connect-lock correction, the
expression player's coordinate cache, low-priority motor logging and bounded
network snapshot copies. Version 1.31.25 crossed two HTTP registration refreshes
in a 15-minute unprepared window: UI interval 110,179 us and motor loop 46,791 us
maximum. Prepared-session and physical-panel acceptance remain separate.
Final-build timing, screenshots and pending device checks are recorded under
`research/experience/20261120-234500-idle-session-loss/` in the AirBoat workspace.
These changes do not extend the motion heartbeat or rearm an expired session.

```c
esp_gsp_esp_lcd_config_t display;
esp_err_t err = app_display_init(&display);
/* On ESP_OK, pass &display to esp_gsp_esp_lcd_start with the bundle config. */
```

The CO5300 QSPI panel requires both the refresh window's X origin and width to
be multiples of 4 pixels. `app_display_init()` explicitly sets GSP's
`render_alignment.x_pixels = 4` and `render_alignment.width_pixels = 4` on the
device. Keep both values: GSP defaults to no expansion, and the BSP's area rounder
only handles LVGL. Existing generated applications must apply the same change
to their device display configuration; updating the template does not patch them.

Boot brightness is 20%. `app_display_set_brightness(percent)` accepts 5–100 and
calls the existing CO5300 BSP once the display is initialized. `display_io_guard`
installs a boot-lifetime wrapper around the public panel's draw callback before
GSP starts. A static task mutex serializes each whole draw submission with the
brightness command; the SPI per-device bus lock alone does not protect two
tasks accessing the same device or its transaction pool. Queued colour DMA
finishes through the existing ISR; it never takes this mutex. The driver drains
queued transfers before sending a brightness parameter. Brightness lock
acquisition returns timeout after 20 ms and the settings worker retries; draw
uses the driver's existing blocking contract. No priority or motor deadline is
changed. `host/test-host.ps1` exercises concurrent access, failure, timeout and
retry against the actual guard with Windows synchronization fakes.
The independent
settings owner is its runtime caller; pointer callbacks only post settings
requests. It returns the BSP error on failure. UI backgrounds use true black;
brightness is the panel's hardware setting, separate from rendered pixel values.

After changing display initialization, verify partial refresh on the physical
panel: the AirBoat status page, safety-state changes, and the output cards. Check
for shifted pixels, corruption and stale regions. Host simulation and Iris
screenshots cannot establish panel alignment; Iris captures the pixel buffer
before the panel transfer.

AirBoat requests a two-transfer color queue through the BSP. With 8-line,
480-pixel RGB565 chunks and PSRAM direct DMA disabled, outstanding SPI bounce
buffers need at most 15 KiB of internal DMA memory instead of the CO5300
default's 75 KiB. This is application display policy; a zero BSP setting retains
the upstream queue depth. Check camera coexistence, page exit and re-entry on
the physical panel, alongside the driver's allocation and transfer logs.

Call once from boot, before GSP starts; do not call from ISR or concurrently.
Configuration is copied to caller storage only on success. Hardware handles are
borrowed from the singleton BSP and remain alive until reboot. Optional touch
failure yields `ESP_OK` with `display.touch == NULL`; display failure propagates.
The caller owns configuration storage, not hardware handles; do not free those
handles or reinitialize the BSP while GSP uses them. Resolution, pixel clock (Hz),
rotation and TE wiring come from BSP settings. NULL output returns
`ESP_ERR_INVALID_ARG`; missing panel/io returns `ESP_ERR_INVALID_STATE`; other
display initialization errors propagate from the BSP.
Hardware initialization may block using driver timeouts; there is no additional
application deadline. Partial hardware initialization is not rolled back. Keep
Recovery running if UI startup cannot proceed.

Private helpers remain static in the source file. If private headers become
necessary, put them under `private/` and declare only `PRIV_INCLUDE_DIRS`.
