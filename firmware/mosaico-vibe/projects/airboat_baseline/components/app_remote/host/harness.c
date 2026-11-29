// SPDX-License-Identifier: Apache-2.0
/* PC acceptance fixture: real remote service, HTTP and motor worker, simulated HAL. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "remote_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool offer_fixture(app_remote_handle_t remote)
{
    const char *path = getenv("AIRBOAT_PC_ALBUM_JPEG");
    FILE *file = path ? fopen(path, "rb") : NULL;
    if (!file) return false;
    fseek(file, 0, SEEK_END);
    const long length = ftell(file);
    rewind(file);
    uint8_t *data = length > 0 && (size_t)length <= REMOTE_PHOTO_LIMIT ? malloc((size_t)length) : NULL;
    bool moved = data && fread(data, 1, (size_t)length, file) == (size_t)length &&
        app_remote_offer_photo(remote, data, (size_t)length);
    fclose(file);
    if (!moved) free(data);
    return moved;
}

struct app_network { SRWLOCK lock; app_network_snapshot_t snapshot; };
app_network_result_t app_network_read(app_network_handle_t s, app_network_snapshot_t *out)
{
    if (!s || !out) return APP_NETWORK_ARGUMENT;
    AcquireSRWLockExclusive(&s->lock);
    app_network_link_snapshot_t *p = &s->snapshot.link;
    const uint32_t now = (uint32_t)GetTickCount64();
    if (!p->sequence || (uint32_t)(now - p->read_ms) >= APP_NETWORK_LINK_INTERVAL_MS) {
        ++p->sequence; p->read_ms = now; p->generation = s->snapshot.generation;
        p->valid = s->snapshot.online && !s->snapshot.setup_open;
        p->error = p->valid ? 0 : -1;
    }
    *out=s->snapshot;
    ReleaseSRWLockExclusive(&s->lock);
    return APP_NETWORK_OK;
}
static void report(app_remote_handle_t remote, app_motor_control_handle_t motor)
{
    app_remote_snapshot_t r;
    app_motor_control_manual_snapshot_t m;
    app_motor_safety_snapshot_t safety;
    (void)app_remote_read(remote,&r);
    (void)app_motor_control_read_manual(motor,&m);
    (void)app_motor_control_read(motor,&safety);
    /* The pairing code is read only by the local test controller, never a network endpoint. */
    printf("{\"open\":%d,\"serving\":%d,\"paired\":%d,\"ready\":%d,\"pending\":%d,"
        "\"error\":%ld,\"code\":\"%s\",\"enabled\":%d,\"epoch\":%lu,\"source\":%d,"
        "\"estop\":%d,\"mode\":%d,\"motors\":[%d,%d,%d]}\n",
        r.open,r.serving,r.paired,r.ready,r.pending,(long)r.error,r.code,m.enabled,
        (unsigned long)m.epoch,m.source,safety.emergency_stop_latched,m.mode,
        (int)m.applied_motor[0].input_a_permille-(int)m.applied_motor[0].input_b_permille,
        (int)m.applied_motor[1].input_a_permille-(int)m.applied_motor[1].input_b_permille,
        (int)m.applied_motor[2].input_a_permille-(int)m.applied_motor[2].input_b_permille);
    fflush(stdout);
}
int main(void)
{
    struct app_network network = {.snapshot={.online=true,.state=APP_NETWORK_ONLINE,.simulated=true}};
    InitializeSRWLock(&network.lock); strcpy(network.snapshot.ip,"127.0.0.1");
    network.snapshot.generation = 1;
    network.snapshot.link.rssi_dbm = -50; network.snapshot.link.channel = 6;
    memcpy(network.snapshot.link.bssid, "\x02\x03\x04\x05\x06\x07", 6);
    app_motor_control_handle_t motor=NULL;
    app_remote_handle_t remote=NULL;
    if (app_motor_control_create(&motor)!=APP_MOTOR_CONTROL_OK ||
        app_remote_create(motor,&network,&remote)!=APP_REMOTE_OK) return 2;
    Sleep(60);
    char command[64];
    char feedback[384]; /* Host process main stack, not a firmware task stack. */
    report(remote,motor);
    while (fgets(command,sizeof(command),stdin)) {
        if (!strncmp(command,"quit",4)) break;
        if (!strncmp(command,"signal ",7)) {
            const int rssi = atoi(command + 7);
            if (rssi <= -1 && rssi >= -127) {
                AcquireSRWLockExclusive(&network.lock);
                network.snapshot.link.rssi_dbm = (int8_t)rssi;
                ReleaseSRWLockExclusive(&network.lock);
            }
        }
        if (!strncmp(command,"activity-",9)) {
            const app_activity_action_t action = !strncmp(command,"activity-start",14) ? APP_ACTIVITY_START :
                !strncmp(command,"activity-finish",15) ? APP_ACTIVITY_FINISH : APP_ACTIVITY_NOTE;
            const char *note = !strncmp(command,"activity-note2",14) ? "看到一朵小花" : "公园 \"绿树\" <script>window.pwned=1</script>";
            const bool ok = app_remote_apply_activity(remote, action, 42U, note, feedback, sizeof(feedback));
            printf("{\"activity\":%d}\n", ok);fflush(stdout);continue;
        }
        if (!strncmp(command,"photo",5)) {
            printf("{\"photo\":%d}\n", offer_fixture(remote));fflush(stdout);continue;
        }
        if (!strncmp(command,"open",4)) (void)app_remote_set_open(remote,true);
        else if (!strncmp(command,"close",5)) (void)app_remote_set_open(remote,false);
        else if (!strncmp(command,"estop",5)) (void)app_motor_control_post(motor,APP_MOTOR_CONTROL_ACTION_ESTOP);
        else if (!strncmp(command,"disarm",6)) (void)app_motor_control_post(motor,APP_MOTOR_CONTROL_ACTION_DISARM);
        else if (!strncmp(command,"bench",5)) (void)app_motor_control_post(motor,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE);
        else if (!strncmp(command,"setup",5) || !strncmp(command,"offline",7) || !strncmp(command,"online",6)) {
            AcquireSRWLockExclusive(&network.lock);
            network.snapshot.setup_open=!strncmp(command,"setup",5);
            network.snapshot.online=strncmp(command,"offline",7)!=0;
            if (network.snapshot.online) ++network.snapshot.generation;
            ReleaseSRWLockExclusive(&network.lock);
        }
        Sleep(60); report(remote,motor);
    }
    if (app_remote_destroy(&remote)!=APP_REMOTE_OK) return 3;
    if (app_motor_control_destroy(&motor)!=APP_MOTOR_CONTROL_OK) return 4;
    return 0;
}
