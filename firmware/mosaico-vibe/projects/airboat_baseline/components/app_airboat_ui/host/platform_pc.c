// SPDX-License-Identifier: Apache-2.0

#include <stdio.h>
#include <string.h>

#include "app_airboat_ui.h"
#include "app_peripherals.h"
#include "gsp_sim_bridge.h"

/* Host diagnostics run on the same GSP owner, after normal application ticks. */
static struct {
    app_airboat_ui_handle_t controller;
    app_motor_control_handle_t control;
    app_remote_handle_t remote;
    app_audio_handle_t audio;
    app_network_handle_t network;
    app_xiaozhi_handle_t session;
    app_settings_handle_t settings;
    app_imu_handle_t imu;
    app_peripherals_handle_t peripherals;
    app_airboat_ui_snapshot_t current;
    app_airboat_ui_snapshot_t previous;
    void *observer_timer;
    bool observed;
} host;

static bool read_motion_imu(void *context, app_imu_snapshot_t *out)
{
    return app_imu_read((app_imu_handle_t)context,out)==ESP_OK;
}

static bool read_motion_environment(void *context,app_motor_environment_t *out)
{
    (void)context;
    app_peripherals_snapshot_t board={0};
    *out=(app_motor_environment_t){0};
    if (!host.peripherals) return true;
    if (app_peripherals_read(host.peripherals,&board)!=ESP_OK) return false;
    out->head_blocked=board.head_manual || board.head_pending || board.servo==APP_SERVO_RUNNING ||
        (board.pca==APP_PERIPHERAL_READY && !board.pca_outputs_off);
    app_settings_motion_t head_profile;
    if (board.head_follow && board.head_settled && board.servo==APP_SERVO_HOLDING &&
        app_settings_read_motion(host.settings,&head_profile)==APP_SETTINGS_OK &&
        head_profile.profile.follow_camera && head_profile.profile.follow_head) {
        out->head_blocked=false;
        out->head_pitch_deg=(float)board.head_target_deg*
            (head_profile.profile.follow_head==1?1.0f:-1.0f)*
            (head_profile.profile.follow_camera==1?1.0f:-1.0f);
    }
    out->altitude_sensor_ready=board.active && board.bmp_chip_id==0x50U;
    out->altitude_valid=board.valid && board.altitude_valid;
    out->sampled_us=board.sampled_us;
    out->altitude_cm=board.altitude_cm;
    out->vertical_speed_cm_s=board.vertical_speed_cm_s;
    return true;
}

static void print_json_text(const char *text)
{
    fputc('"',stderr);
    for (const unsigned char *p=(const unsigned char *)text; *p; ++p) {
        if (*p=='"' || *p=='\\') fputc('\\',stderr);
        if (*p<32U) fprintf(stderr,"\\u%04x",(unsigned)*p); else fputc(*p,stderr);
    }
    fputc('"',stderr);
}

static void observe_ui(esp_gsp_handle_t ui, void *context)
{
    (void)ui;
    (void)context;
    if (app_airboat_ui_read(host.controller, &host.current) != ESP_GSP_OK) return;
    const app_airboat_ui_snapshot_t *now = &host.current;
    const app_airboat_ui_snapshot_t *old = &host.previous;
    if (!host.observed || memcmp(&now->peripherals, &old->peripherals, sizeof(now->peripherals)) != 0) {
        const app_peripherals_snapshot_t *p = &now->peripherals;
        fprintf(stderr, "airboat_peripherals: {\"active\":%d,\"valid\":%d,\"pca\":%u,\"bmp\":%u,\"off\":%d,\"servo\":%u,\"samples\":%lu,\"simulated\":%d,\"body\":%u,\"body_valid\":%d,\"body_samples\":%lu}\n",
            p->active, p->valid, (unsigned)p->pca, (unsigned)p->bmp,
            p->pca_outputs_off, (unsigned)p->servo, (unsigned long)p->samples, p->simulated,
            (unsigned)p->body_imu.state, p->body_imu.valid, (unsigned long)p->body_imu.samples);
    }
    if (host.observed && now->page == old->page && now->transitioning == old->transitioning && now->follow_page == old->follow_page &&
        now->target.state == old->target.state && now->target.selected_index == old->target.selected_index &&
        now->target.box_count == old->target.box_count && now->safety.armed == old->safety.armed &&
        now->safety.emergency_stop_latched == old->safety.emergency_stop_latched &&
        memcmp(&now->motor_bench,&old->motor_bench,sizeof(now->motor_bench))==0 &&
        memcmp(&now->manual,&old->manual,sizeof(now->manual))==0 &&
        now->motion.prepared==old->motion.prepared &&
        now->motion.arbitration.state==old->motion.arbitration.state &&
        memcmp(&now->remote,&old->remote,sizeof(now->remote))==0 &&
        memcmp(&now->peripherals,&old->peripherals,sizeof(now->peripherals))==0 &&
        now->last_error == old->last_error && now->face.generation == old->face.generation &&
        now->face.frame == old->face.frame && now->face.listen_frame == old->face.listen_frame &&
        now->face.playing == old->face.playing && now->face.active == old->face.active &&
        now->audio_page == old->audio_page && now->audio.state == old->audio.state &&
        now->audio.generation == old->audio.generation && now->audio.progress_ms == old->audio.progress_ms &&
        now->audio.ready == old->audio.ready && now->audio.pending == old->audio.pending &&
        now->connection_page == old->connection_page && now->network.state == old->network.state &&
        now->session.state == old->session.state && now->session.link_checks == old->session.link_checks &&
        now->session.voice_state == old->session.voice_state && now->session.completed_turns == old->session.completed_turns &&
        now->session.photo_state == old->session.photo_state &&
        now->session.photo_seconds == old->session.photo_seconds &&
        now->presence == old->presence && now->person_entries == old->person_entries &&
        now->person_frames == old->person_frames && now->background_camera == old->background_camera &&
        now->settings_page == old->settings_page && memcmp(&now->settings,&old->settings,sizeof(now->settings))==0 &&
        now->wake.state == old->wake.state && now->wake.generation == old->wake.generation &&
        now->wake_starts == old->wake_starts &&
        now->subtitles_visible==old->subtitles_visible && now->subtitle_page==old->subtitle_page &&
        strcmp(now->subtitle_line[0],old->subtitle_line[0])==0 && strcmp(now->subtitle_line[1],old->subtitle_line[1])==0 &&
        strcmp(now->subtitle_emotion,old->subtitle_emotion)==0 &&
        now->response.revision==old->response.revision &&
        now->response.face_cue==old->response.face_cue && now->posture_ready==old->posture_ready &&
        now->posture_armed==old->posture_armed &&
        memcmp(&now->experience,&old->experience,sizeof(now->experience))==0) return;
    fprintf(stderr,"airboat_choreography: {\"state\":%u,\"action\":%u,\"stage\":%u,\"active\":%d,\"yaw\":%.2f,\"height\":%.2f}\n",
        now->choreography_state,now->choreography_action,now->choreography_stage,
        now->choreography_active,(double)now->choreography_yaw,(double)now->choreography_height);
    fprintf(stderr,"airboat_motion: {\"prepared\":%d,\"epoch\":%lu,\"state\":%u,\"calibrated\":%d,\"pose_valid\":%d,\"yaw\":%.2f,\"correction\":%.2f,\"sample_us\":%llu,\"issued_us\":%llu,\"expires_us\":%llu,\"source_sequence\":%llu,\"stop_reason\":%u,\"heartbeat_age_us\":%lu}\n",
        now->motion.prepared,(unsigned long)now->motion.epoch,(unsigned)now->motion.arbitration.state,
        now->motion.profile.calibrated,now->motion.attitude.valid,(double)now->motion.attitude.yaw_deg,
        (double)now->motion.correction.yaw_permille,
        (unsigned long long)now->motion.attitude.timestamp_us,
        (unsigned long long)now->motion.arbitration.target.issued_us,
        (unsigned long long)now->motion.arbitration.target.expires_us,
        (unsigned long long)now->motion.arbitration.source_sequence,
        (unsigned)now->motion.stop_reason,(unsigned long)now->motion.stop_heartbeat_age_us);
    bool zero = true;
    for (unsigned i = 0U; i < 3U; ++i) {
        zero = zero && now->safety.motor[i].input_a_permille == 0U &&
               now->safety.motor[i].input_b_permille == 0U;
    }
    fprintf(stderr, "airboat_navigation: {\"page\":%u,\"target\":%u,\"transitioning\":%d}\n",
        now->page, now->page_target, now->transitioning);
    fprintf(stderr, "airboat_observation: {\"page\":%u,\"follow\":%d,\"target\":%d,"
                    "\"selected\":%d,\"boxes\":%u,\"sequence\":%u,\"armed\":%d,"
                    "\"estop\":%d,\"outputs_zero\":%d,\"error\":%d,"
                    "\"emote\":\"%s\",\"frame\":%u,\"listen_frame\":%u,\"playing\":%d,"
                    "\"face_active\":%d,\"listening\":%d,\"generation\":%u,"
                    "\"decoded\":%u,\"completed\":%u,\"cancelled\":%u,\"face_failed\":%d,"
                    "\"audio_page\":%d,\"audio_state\":%d,\"audio_error\":%d,\"audio_ready\":%d,"
                    "\"audio_pending\":%d,\"audio_progress\":%u,\"audio_samples\":%u,\"audio_generation\":%u,"
                    "\"audio_recordings\":%u,\"audio_playbacks\":%u,\"audio_cancellations\":%u,"
                    "\"audio_simulated\":%d,\"opus_playback\":%d,\"opus_packets\":%u,"
                    "\"opus_bytes\":%u,\"opus_decoded\":%u,\"opus_drained\":%d}\n",
            now->page, now->follow_page, now->target.state, now->target.selected_index,
            now->target.box_count, now->target.sequence, now->safety.armed,
            now->safety.emergency_stop_latched, zero, now->last_error,
            now->face.emote, now->face.frame, now->face.listen_frame, now->face.playing,
            now->face.active, now->face.listening, now->face.generation,
            now->face.decoded_frames, now->face.completed, now->face.cancellations, now->face.failed,
            now->audio_page, now->audio.state, now->audio.error, now->audio.ready, now->audio.pending,
            now->audio.progress_ms, now->audio.sample_count, now->audio.generation,
            now->audio.completed_recordings, now->audio.completed_playbacks, now->audio.cancellations,
            now->audio.simulated, now->audio.opus_playback, now->audio.opus_packets,
            now->audio.opus_bytes, now->audio.opus_decoded_packets, now->audio.opus_drained);
    fflush(stderr);
    fprintf(stderr,"airboat_wake: {\"enabled\":%d,\"saved\":%d,\"state\":%u,\"window\":%d,\"generation\":%lu,\"matches\":%lu,\"starts\":%lu,\"simulated\":true}\n",
        now->settings.wake_enabled,now->settings.saved,(unsigned)now->wake.state,now->wake.window,
        (unsigned long)now->wake.generation,(unsigned long)now->wake.detections,(unsigned long)now->wake_starts);
    fprintf(stderr,"airboat_connection: {\"page\":%u,\"connection\":%d,\"net\":%d,\"setup_open\":%d,\"online\":%d,\"session\":%d,\"checks\":%u,\"rate\":%u,\"frame_ms\":%u,\"voice\":%d,\"turns\":%u,\"simulated\":true}\n",
        now->page,now->connection_page,now->network.state,now->network.setup_open,now->network.online,now->session.state,
        now->session.link_checks,now->session.sample_rate,now->session.frame_ms,now->session.voice_state,now->session.completed_turns);
    fprintf(stderr,"airboat_motor_bench: {\"page\":%u,\"enabled\":%d,\"pulse\":%d,\"fault\":%d,\"duty\":%d,\"remaining_ms\":%u,\"completed\":%lu,\"rejected\":%lu,\"a\":%u,\"b\":%u,\"simulated\":%d,\"axis\":%u,\"motors\":[[%u,%u],[%u,%u],[%u,%u]]}\n",
        now->page,now->motor_bench.enabled,now->motor_bench.pulse_active,now->motor_bench.fault,
        now->motor_bench.pulse_permille,now->motor_bench.remaining_ms,
        (unsigned long)now->motor_bench.completed_pulses,(unsigned long)now->motor_bench.rejected_requests,
        now->motor_bench.applied.input_a_permille,now->motor_bench.applied.input_b_permille,now->motor_bench.simulated,now->motor_bench.selected_axis,
        now->motor_bench.applied_motor[0].input_a_permille,now->motor_bench.applied_motor[0].input_b_permille,
        now->motor_bench.applied_motor[1].input_a_permille,now->motor_bench.applied_motor[1].input_b_permille,
        now->motor_bench.applied_motor[2].input_a_permille,now->motor_bench.applied_motor[2].input_b_permille);
    fprintf(stderr,"airboat_manual: {\"page\":%u,\"mode\":%u,\"enabled\":%d,\"moving\":%d,\"fault\":%d,\"timeout\":%d,\"epoch\":%lu,\"sequence\":%lu,\"age_ms\":%u,\"motors\":[[%u,%u],[%u,%u],[%u,%u]]}\n",
        now->page,(unsigned)now->manual.mode,now->manual.enabled,now->manual.moving,now->manual.fault,
        now->manual.timed_out,(unsigned long)now->manual.epoch,(unsigned long)now->manual.sequence,now->manual.age_ms,
        now->manual.applied_motor[0].input_a_permille,now->manual.applied_motor[0].input_b_permille,
        now->manual.applied_motor[1].input_a_permille,now->manual.applied_motor[1].input_b_permille,
        now->manual.applied_motor[2].input_a_permille,now->manual.applied_motor[2].input_b_permille);
    host.previous = host.current;
    fprintf(stderr,"airboat_experience: {\"phase\":%u,\"epoch\":%lu,\"revision\":%lu,\"remaining_ms\":%lu,\"turn\":%lu,\"simulated\":true}\n",
        (unsigned)now->experience.phase,(unsigned long)now->experience.epoch,
        (unsigned long)now->experience.revision,(unsigned long)now->experience.remaining_ms,
        (unsigned long)now->experience.voice_generation);
    fprintf(stderr,"airboat_photo: {\"state\":%u,\"seconds\":%u,\"generation\":%lu,\"voice_generation\":%lu,\"simulated\":true}\n",
        (unsigned)now->session.photo_state,(unsigned)now->session.photo_seconds,(unsigned long)now->session.photo_generation,
        (unsigned long)now->session.voice_generation);
    fprintf(stderr,"airboat_presence: {\"state\":%u,\"entries\":%lu,\"frames\":%lu,\"camera\":%d,\"simulated\":true}\n",
        now->presence,(unsigned long)now->person_entries,(unsigned long)now->person_frames,now->background_camera);
    fprintf(stderr,"airboat_idle_play: {\"count\":%lu,\"remaining_ms\":%lu}\n",
        (unsigned long)now->idle_play_count,(unsigned long)now->idle_play_remaining_ms);
    fprintf(stderr,"airboat_dialogue: {\"visible\":%d,\"page\":%u,\"pages\":%u,\"played_samples\":%lu,\"line0\":",
        now->subtitles_visible,now->subtitle_page,now->subtitle_pages,(unsigned long)now->session.played_samples);
    print_json_text(now->subtitle_line[0]); fprintf(stderr,",\"line1\":"); print_json_text(now->subtitle_line[1]);
    fprintf(stderr,",\"emotion\":"); print_json_text(now->subtitle_emotion); fprintf(stderr,"}\n");
    fprintf(stderr,"airboat_response: {\"contract\":%lu,\"revision\":%lu,\"recipe\":\"%s\",\"priority\":%u,\"gesture\":\"%s\",\"emote\":\"%s\",\"face_emote\":\"%s\",\"face_cue\":%u,\"body_enabled\":%d,\"listening\":%d,\"visible\":%d,\"voice_generation\":%lu,\"timeline_revision\":%lu,\"elapsed_ms\":%lu,\"simulated\":true}\n",
        (unsigned long)now->response.contract_version,(unsigned long)now->response.revision,
        app_response_recipe_name(now->response.recipe),(unsigned)now->response.priority,
        app_response_gesture_name(now->response.gesture),
        now->response.emote,now->response.face_emote,now->response.face_cue,now->response.body_enabled,
        now->response.listening,now->response.visible,
        (unsigned long)now->response.voice_generation,(unsigned long)now->response.expression.revision,
        (unsigned long)now->response.expression.elapsed_ms);
    fprintf(stderr,"airboat_settings: {\"page\":%u,\"settings\":%d,\"volume\":%u,\"brightness\":%u,\"applied_volume\":%u,\"applied_brightness\":%u,\"pending\":%d,\"saved\":%d,\"error\":%d,\"simulated\":true}\n",
        now->page,now->settings_page,now->settings.volume_percent,now->settings.brightness_percent,
        now->settings.applied_volume,now->settings.applied_brightness,now->settings.pending,
        now->settings.saved,now->settings.error);
    fprintf(stderr,"airboat_posture: {\"ready\":%d,\"armed\":%d,\"tilt_events\":%lu,\"idle_events\":%lu,\"simulated\":true}\n",
        now->posture_ready,now->posture_armed,(unsigned long)now->tilt_responses,(unsigned long)now->idle_responses);
    fflush(stderr);
    const app_remote_snapshot_t *r = &host.current.remote;
    fprintf(stderr, "airboat_remote: {\"open\":%d,\"serving\":%d,\"paired\":%d,\"ready\":%d,\"pending\":%d,\"error\":%ld,\"epoch\":%lu,\"sequence\":%lu,\"accepted\":%lu,\"rejected\":%lu,\"code\":\"%s\"}\n",
        r->open,r->serving,r->paired,r->ready,r->pending,(long)r->error,
        (unsigned long)r->epoch,(unsigned long)r->sequence,(unsigned long)r->accepted,(unsigned long)r->rejected,r->code);
    fflush(stderr);
    host.observed = true;
}

esp_gsp_err_t gsp_bridge_app_init(esp_gsp_handle_t ui)
{
    memset(&host, 0, sizeof(host));
    if (app_motor_control_create(&host.control) != APP_MOTOR_CONTROL_OK) {
        return ESP_GSP_ERR_NO_MEM;
    }
    if (app_audio_create(&host.audio) != APP_AUDIO_OK) {
        (void)app_motor_control_destroy(&host.control);
        return ESP_GSP_ERR_NO_MEM;
    }
    if (app_network_create(&host.network)!=APP_NETWORK_OK ||
        app_xiaozhi_create_with_audio(host.network,host.audio,&host.session)!=APP_XIAOZHI_OK) {
        (void)app_network_destroy(&host.network);
        (void)app_audio_destroy(&host.audio);
        (void)app_motor_control_destroy(&host.control);
        return ESP_GSP_ERR_NO_MEM;
    }
    if (app_settings_create(host.audio,&host.settings)!=APP_SETTINGS_OK) return ESP_GSP_ERR_NO_MEM;
    if (app_imu_start(&host.imu) != ESP_OK) return ESP_GSP_ERR_NO_MEM;
    const app_motor_motion_sensor_t sensor={.read=read_motion_imu,.context=host.imu,
        .read_environment=read_motion_environment};
    if (app_motor_motion_bind_sensor(host.control,&sensor)!=APP_MOTOR_CONTROL_OK) return ESP_GSP_ERR_INVALID_STATE;
    if (app_remote_create(host.control, host.network, &host.remote) != APP_REMOTE_OK) return ESP_GSP_ERR_NO_MEM;
    (void)app_peripherals_start(&host.peripherals);
    app_peripherals_bind_motor(host.peripherals,host.control);
    app_peripherals_request(host.peripherals,true);
    const esp_gsp_err_t err = app_airboat_ui_create_hardware(ui,host.control,host.audio,host.network,
        host.session,host.settings,host.imu,host.remote,host.peripherals,&host.controller);
    if (err != ESP_GSP_OK && !host.controller) {
        if (app_remote_destroy(&host.remote) != APP_REMOTE_OK) return err;
        if (app_motor_control_destroy(&host.control)!=APP_MOTOR_CONTROL_OK) return err;
        (void)app_imu_stop(host.imu, 0U);
        host.imu = NULL;
        (void)app_settings_destroy(&host.settings);
        (void)app_xiaozhi_destroy(&host.session);
        (void)app_network_destroy(&host.network);
        (void)app_audio_destroy(&host.audio);
        (void)app_motor_control_destroy(&host.control);
    }
    if (err != ESP_GSP_OK) return err;
    host.observer_timer = esp_gsp_timer_create(ui, 50U, observe_ui, NULL);
    if (host.observer_timer == NULL) return ESP_GSP_ERR_NO_MEM;
    return err;
}

void gsp_bridge_app_deinit(esp_gsp_handle_t ui)
{
    if (host.observer_timer != NULL) (void)esp_gsp_timer_delete(ui, host.observer_timer);
    if (app_airboat_ui_read(host.controller, &host.current) == ESP_GSP_OK) {
        fprintf(stderr, "airboat_ui: armed=%d estop=%d fresh=%d\n",
                host.current.safety.armed,
                host.current.safety.emergency_stop_latched,
                host.current.safety.command_fresh);
    }
    const esp_gsp_err_t err = app_airboat_ui_destroy(&host.controller);
    if (err != ESP_GSP_OK) {
        fprintf(stderr, "airboat_ui: cleanup failed (%d)\n", err);
        return;
    }
    if (app_remote_destroy(&host.remote) != APP_REMOTE_OK) return;
    if (app_motor_control_destroy(&host.control)!=APP_MOTOR_CONTROL_OK) return;
    (void)app_imu_stop(host.imu, 0U);
    host.imu = NULL;
    if (app_xiaozhi_destroy(&host.session) != APP_XIAOZHI_OK) {
        fprintf(stderr, "airboat_ui: session task did not stop cleanly\n");
        return;
    }
    if (app_settings_destroy(&host.settings)!=APP_SETTINGS_OK) {
        fprintf(stderr,"airboat_ui: settings owner did not stop cleanly\n");
        return;
    }
    if (app_audio_destroy(&host.audio) != APP_AUDIO_OK) {
        fprintf(stderr, "airboat_ui: audio task did not stop cleanly\n");
    }
    (void)app_network_destroy(&host.network);
    if (app_motor_control_destroy(&host.control) != APP_MOTOR_CONTROL_OK) {
        fprintf(stderr, "airboat_ui: control task did not stop cleanly\n");
    }
}
