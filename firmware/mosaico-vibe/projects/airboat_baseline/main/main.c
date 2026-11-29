// SPDX-License-Identifier: Apache-2.0
#include "app_display.h"
#include "app_airboat_ui.h"
#include "app_imu.h"
#include "app_peripherals.h"
#include "app_motor_motion.h"
#include "app_audio.h"
#include "app_network.h"
#include "app_network_csi.h"
#include "app_xiaozhi.h"
#include "app_settings.h"
#include "app_motor_control.h"
#include "app_remote.h"
#include "app_person_probe.h"
#include "app_vision.h"
#include "app_wake_probe.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "iris_ota_support.h"
#include "iris_screen_mirror.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "ui_bundle.h"

static const char *TAG = "airboat_baseline";

/* The composition root retains owned handles, never controller internals. */
static struct {
    esp_gsp_handle_t ui;
    app_motor_control_handle_t motor_control;
    app_remote_handle_t remote;
    app_airboat_ui_handle_t controller;
    app_imu_handle_t imu;
    app_peripherals_handle_t peripherals;
    app_peripherals_snapshot_t motion_environment;
    app_audio_handle_t audio;
    app_network_handle_t network;
    app_xiaozhi_handle_t session;
    app_settings_handle_t settings;
    gsp_font_catalog_t *font;
#if CONFIG_AIRBOAT_CAMERA_PROBE
    app_vision_handle_t vision;
#endif
} application;

static bool read_motion_imu(void *context, app_imu_snapshot_t *out)
{
    (void)context;
    return app_imu_read(application.imu,out)==ESP_OK;
}

static bool read_motion_environment(void *context,app_motor_environment_t *out)
{
    (void)context;
    app_peripherals_snapshot_t *board=&application.motion_environment;
    *out=(app_motor_environment_t){0};
    if (!application.peripherals) return true;
    if (app_peripherals_read(application.peripherals,board)!=ESP_OK) return false;
    out->head_blocked=board->servo==APP_SERVO_RUNNING || board->head_manual || board->head_pending ||
        (board->pca==APP_PERIPHERAL_READY && !board->pca_outputs_off);
    app_settings_motion_t head_profile;
    if (board->head_follow && board->head_settled && board->servo==APP_SERVO_HOLDING &&
        app_settings_read_motion(application.settings,&head_profile)==APP_SETTINGS_OK &&
        head_profile.profile.follow_camera && head_profile.profile.follow_head) {
        out->head_blocked=false;
        out->head_pitch_deg=(float)board->head_target_deg*
            (head_profile.profile.follow_head==1?1.0f:-1.0f)*
            (head_profile.profile.follow_camera==1?1.0f:-1.0f);
    }
    out->altitude_sensor_ready=board->active && board->bmp_chip_id==0x50U;
    out->sampled_us=board->sampled_us;
    out->altitude_valid=board->valid && board->altitude_valid;
    out->altitude_cm=board->altitude_cm;
    out->vertical_speed_cm_s=board->vertical_speed_cm_s;
    return true;
}

#if CONFIG_ESP_WIFI_CSI_ENABLED
static bool read_csi_evidence(app_network_csi_evidence_t *out)
{
    app_motor_safety_snapshot_t safety;
    app_motor_control_manual_snapshot_t manual;
    app_motor_control_bench_snapshot_t bench;
    app_peripherals_snapshot_t board;
    if (app_motor_control_read(application.motor_control,&safety)!=APP_MOTOR_CONTROL_OK ||
        app_motor_control_read_manual(application.motor_control,&manual)!=APP_MOTOR_CONTROL_OK ||
        app_motor_control_read_bench(application.motor_control,&bench)!=APP_MOTOR_CONTROL_OK) {
        out->propulsion_prepared=true;
        return false;
    }
    out->propulsion_prepared=safety.armed || safety.command_fresh || manual.enabled ||
        manual.moving || bench.enabled || bench.pulse_active;
    for (unsigned i=0;i<3;i++)
        out->propulsion_prepared |= safety.motor[i].input_a_permille || safety.motor[i].input_b_permille ||
            manual.applied_motor[i].input_a_permille || manual.applied_motor[i].input_b_permille ||
            bench.applied_motor[i].input_a_permille || bench.applied_motor[i].input_b_permille;
    if (application.peripherals) {
        out->head_driving=app_peripherals_read(application.peripherals,&board)!=ESP_OK ||
            board.servo==APP_SERVO_RUNNING || board.head_manual || board.head_pending ||
            (board.pca==APP_PERIPHERAL_READY && !board.pca_outputs_off);
    }
    app_imu_snapshot_t imu;
    if (!application.imu || app_imu_read(application.imu,&imu)!=ESP_OK || !imu.valid) return false;
    float a=0.0f, g=0.0f;
    for (unsigned i=0;i<3;i++) {
        a+=imu.accel_g[i]*imu.accel_g[i];
        g+=imu.gyro_dps[i]*imu.gyro_dps[i];
    }
    out->at_us=imu.timestamp_us;
    out->still=a>=0.90f*0.90f && a<=1.10f*1.10f && g<=5.0f*5.0f;
    return true;
}
#endif

void app_main(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    ESP_ERROR_CHECK(nvs_flash_init());
    /* Recovery must remain reachable even when the UI bundle cannot be loaded. */
    iris_ota_support_start();
    const esp_err_t peripheral_err = app_peripherals_start(&application.peripherals);
    if (peripheral_err != ESP_OK)
        ESP_LOGW(TAG, "Peripheral tool unavailable: %s", esp_err_to_name(peripheral_err));

#if CONFIG_AIRBOAT_PERSON_PROBE
    const esp_err_t person_probe_err = app_person_probe_run();
    if (person_probe_err != ESP_OK) {
        ESP_LOGE(TAG, "person probe failed: %s", esp_err_to_name(person_probe_err));
    }
#endif

    esp_gsp_config_t config;
    const esp_err_t err = ui_bundle_open(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GSP UI unavailable (0x%x); Recovery RPC remains active", err);
        return;
    }
    const esp_gsp_err_t font_err=app_airboat_ui_configure_font(&config,&application.font);
    if (font_err!=ESP_GSP_OK) {
        ESP_LOGE(TAG,"Dialogue font unavailable (0x%x)",font_err);
        return;
    }
    esp_gsp_esp_lcd_config_t display;
    ESP_ERROR_CHECK(app_display_configure_runtime(&config));
    const esp_err_t display_err = app_display_init(&display);
    if (display_err != ESP_OK) {
        app_airboat_ui_release_font(application.font); application.font=NULL;
        ESP_LOGE(TAG, "Display unavailable (0x%x); Recovery RPC remains active", display_err);
        return;
    }
    ESP_ERROR_CHECK(iris_screen_mirror_init());
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start(&config, &display, &application.ui));
    ESP_ERROR_CHECK(iris_screen_mirror_attach(application.ui));
    const app_motor_control_result_t motor_err =
        app_motor_control_create(&application.motor_control);
    if (motor_err != APP_MOTOR_CONTROL_OK) {
        ESP_LOGE(TAG, "Motor control service unavailable (%d)", motor_err);
        return;
    }
    app_peripherals_bind_motor(application.peripherals,application.motor_control);
    const app_audio_result_t audio_err = app_audio_create(&application.audio);
    if (audio_err != APP_AUDIO_OK) {
        ESP_LOGE(TAG, "Audio owner unavailable (%d)", audio_err);
        (void)app_motor_control_destroy(&application.motor_control);
        return;
    }
    if (app_network_create(&application.network)!=APP_NETWORK_OK) {
        ESP_LOGE(TAG,"Network owner unavailable");
    }
    if (application.network && app_remote_create(application.motor_control, application.network,
        &application.remote) != APP_REMOTE_OK) ESP_LOGE(TAG, "Phone control unavailable");
    const app_xiaozhi_tools_t voice_tools = {
        .photo = app_remote_offer_photo, .activity = app_remote_apply_activity, .context = application.remote,
    };
    if (application.network && app_xiaozhi_create_with_tools(application.network, application.audio,
        application.remote ? &voice_tools : NULL,
        &application.session) != APP_XIAOZHI_OK) ESP_LOGE(TAG, "Xiaozhi owner unavailable");
    if (app_settings_create(application.audio,&application.settings)!=APP_SETTINGS_OK)
        ESP_LOGE(TAG,"Settings owner unavailable");
    const esp_err_t imu_err = app_imu_start(&application.imu);
    if (imu_err != ESP_OK) {
        ESP_LOGE(TAG, "IMU task unavailable: %s", esp_err_to_name(imu_err));
    } else {
        const app_motor_motion_sensor_t sensor={.read=read_motion_imu,
            .read_environment=read_motion_environment};
        if (app_motor_motion_bind_sensor(application.motor_control,&sensor)!=APP_MOTOR_CONTROL_OK)
            ESP_LOGE(TAG,"Motion sensor binding failed");
    }
#if CONFIG_ESP_WIFI_CSI_ENABLED
    app_network_csi_bind(application.network,read_csi_evidence);
#endif
    const esp_gsp_err_t ui_err = app_airboat_ui_create_hardware(
        application.ui, application.motor_control, application.audio,application.network,
        application.session,application.settings,application.imu,application.remote,
        application.peripherals,&application.controller);
    if (ui_err == ESP_GSP_OK && application.peripherals)
        app_peripherals_request(application.peripherals,true);
    if (ui_err != ESP_GSP_OK) {
        if (!application.controller) {
            if (app_xiaozhi_destroy(&application.session) != APP_XIAOZHI_OK) return;
            if (app_remote_destroy(&application.remote) != APP_REMOTE_OK) return;
#if CONFIG_ESP_WIFI_CSI_ENABLED
            app_network_csi_bind(application.network,NULL);
#endif
            if (app_motor_control_destroy(&application.motor_control)!=APP_MOTOR_CONTROL_OK) return;
            (void)app_imu_stop(application.imu, 1000U);
            (void)app_settings_destroy(&application.settings);
            if (!application.session) (void)app_network_destroy(&application.network);
            (void)app_audio_destroy(&application.audio);
            (void)app_motor_control_destroy(&application.motor_control);
        }
        ESP_ERROR_CHECK(ui_err);
    }
#if CONFIG_AIRBOAT_CAMERA_PROBE
    const app_vision_config_t vision_config = {
        .camera_epoch = 1U,
        .frame_limit = APP_VISION_PROBE_FRAME_COUNT,
    };
    const esp_err_t vision_err = app_vision_start(&vision_config, &application.vision);
    if (vision_err != ESP_OK) {
        ESP_LOGE(TAG, "P1 camera probe unavailable: %s", esp_err_to_name(vision_err));
    }
#endif
    /* GSP retains the callback context. Device UI/controller live until reboot;
     * teardown requires quiescing GSP before app_airboat_ui_destroy(). */
    ESP_LOGI(TAG, "AirBoat software baseline ready");
#if CONFIG_AIRBOAT_WAKE_PROBE
    const esp_err_t wake_probe_err = app_wake_probe_run();
    if (wake_probe_err != ESP_OK)
        ESP_LOGE(TAG, "Wake model audit failed: %s", esp_err_to_name(wake_probe_err));
#endif
}
