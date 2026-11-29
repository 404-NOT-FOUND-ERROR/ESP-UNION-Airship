// SPDX-License-Identifier: Apache-2.0
#include "remote_internal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static uint32_t clock_ms, stops;
static app_motor_control_manual_snapshot_t motor;
static app_motor_safety_snapshot_t safety;
static app_motor_control_manual_command_t last_command;
static char response[REMOTE_RESPONSE_BYTES], frame[REMOTE_REQUEST_BYTES];
bool remote_os_random(void *out, size_t bytes) { memset(out,0x2a,bytes); return true; }
uint32_t remote_os_now(void) { return clock_ms; }
app_motor_control_result_t app_motor_control_read_manual(app_motor_control_handle_t h, app_motor_control_manual_snapshot_t *out)
{ (void)h; *out=motor; return APP_MOTOR_CONTROL_OK; }
app_motor_control_result_t app_motor_control_read(app_motor_control_handle_t h, app_motor_safety_snapshot_t *out)
{ (void)h; *out=safety; return APP_MOTOR_CONTROL_OK; }
app_motor_control_result_t app_motor_control_post(app_motor_control_handle_t h, app_motor_control_action_t action)
{ (void)h; if (action==APP_MOTOR_CONTROL_ACTION_DISARM) ++stops; return APP_MOTOR_CONTROL_OK; }
app_motor_control_result_t app_motor_control_manual_submit(app_motor_control_handle_t h, const app_motor_control_manual_command_t *command)
{ (void)h; assert(command->source==APP_MOTOR_CONTROL_SOURCE_PHONE); assert(command->valid_for_ms<=250); last_command=*command; return APP_MOTOR_CONTROL_OK; }
static void init(struct app_remote *s, uint32_t now)
{
    memset(s,0,sizeof(*s)); memset(&motor,0,sizeof(motor)); memset(&safety,0,sizeof(safety));
    clock_ms=now; stops=0; s->connected=true; s->control=(app_motor_control_handle_t)s;
    strcpy(s->boot,"11111111111111111111111111111111");
    assert(remote_core_new_session(s)); s->desired=true; s->view.open=true;
}
static int pair(struct app_remote *s, uint32_t now)
{
    snprintf(frame,sizeof(frame),"pair 22222222222222222222222222222222 %s",s->code);
    return remote_core_request(s,frame,strlen(frame),response,sizeof(response),now);
}
static int request(struct app_remote *s, const char *op, uint32_t seq, const char *axes, uint32_t now)
{
    snprintf(frame,sizeof(frame),"%s %s %s %s %lu %lu %lu%s",op,s->boot,s->token,s->client,
        (unsigned long)seq,(unsigned long)s->motor.epoch,(unsigned long)s->ticket,axes);
    return remote_core_request(s,frame,strlen(frame),response,sizeof(response),now);
}
static int radio_request(struct app_remote *s, const char *op, const char *args)
{
    snprintf(frame,sizeof(frame),"radio-%s %s %s %s%s",op,s->boot,s->token,s->client,args);
    return remote_core_request(s,frame,strlen(frame),response,sizeof(response),clock_ms);
}
int main(void)
{
    struct app_remote s;
    init(&s,0);
    s.workbench.catalog = "sample";
    s.workbench.semantic = "happy";
    s.workbench.active = true;
    strcpy(s.workbench.phase,"speaking");
    strcpy(s.workbench.input,"你好，\"friend\"");
    strcpy(s.workbench.output,"你好，小酥肉\n");
    snprintf(frame,sizeof(frame),"workbench %s %s 22222222222222222222222222222222",s.boot,s.token);
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),0)==403);
    assert(!strstr(response,"friend"));
    assert(pair(&s,0)==200 && !strstr(response,"friend") && strstr(response,"\"workbench\":true"));
    snprintf(frame,sizeof(frame),"workbench %s %s %s",s.boot,s.token,s.client);
    const uint32_t workbench_ticket = s.ticket;
    const uint32_t workbench_sequence = s.sequence;
    const uint32_t workbench_epoch = s.motor.epoch;
    const uint32_t workbench_stops = stops;
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),1)==200);
    assert(strstr(response,"\"semantic\":\"happy\"") && strstr(response,"你好，\\\"friend\\\""));
    assert(strstr(response,"你好，小酥肉\\n") && s.ticket==workbench_ticket);
    assert(s.sequence==workbench_sequence && s.motor.epoch==workbench_epoch && stops==workbench_stops);
    for (size_t i = 0; i < sizeof(s.workbench.input)-1U; ++i) {
        s.workbench.input[i]='"'; s.workbench.output[i]='\\';
    }
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),1)==200);
    assert(strlen(response) < sizeof(response) && strcmp(response+strlen(response)-3U,"\"}}")==0);
    puts("remote: authenticated workbench snapshot, JSON escaping and bounded response passed");
    init(&s,100);remote_core_tick(&s,120099);assert(s.desired);
    remote_core_tick(&s,120100);assert(!s.desired&&s.view.timed_out);puts("remote: exact unpaired 120s expiration passed");
    init(&s,UINT32_MAX-20U);assert(pair(&s,UINT32_MAX-20U)==200);
    s.ready=true;motor.enabled=true;motor.source=APP_MOTOR_CONTROL_SOURCE_PHONE;
    remote_core_tick(&s,4978U);assert(s.desired && s.ready);
    remote_core_tick(&s,4979U);
    assert(s.desired && s.view.paired && !s.ready && !s.has_ticket && stops>1);
    remote_core_tick(&s,3600000U);assert(s.desired && s.view.paired && !s.view.timed_out);
    motor.enabled=false;motor.mode=APP_MOTOR_CONTROL_MODE_OFF;
    snprintf(frame,sizeof(frame),"resume %s %s %s",s.boot,s.token,s.client);
    s.connected=false;
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),3600000U)==503);
    assert(s.view.paired && s.desired && strstr(response,"offline"));s.connected=true;
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),3600001U)==200);
    assert(s.has_ticket && !s.ready && !s.waiting);
    assert(request(&s,"move",1," 100 0 0",3600002U)==409 && !s.ready);
    snprintf(frame,sizeof(frame),"status %s %s %s",s.boot,s.token,s.client);
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),3600002U)==200);
    assert(request(&s,"prepare",2,"",3600003U)==200 && s.waiting);
    const uint32_t resume_ticket=s.ticket;
    snprintf(frame,sizeof(frame),"resume %s %s %s",s.boot,s.token,s.client);
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),3600004U)==200);
    assert(!s.ready && !s.waiting && s.ticket!=resume_ticket);
    snprintf(frame,sizeof(frame),"prepare %s %s %s 3 0 %lu",s.boot,s.token,s.client,(unsigned long)resume_ticket);
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),3600005U)==409);
    snprintf(frame,sizeof(frame),"resume %s %s %s",s.boot,s.token,s.client);
    remote_core_close(&s);assert(remote_core_new_session(&s));s.desired=true;s.view.open=true;
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),3600006U)==403);
    puts("remote: sleep retains pairing across wrap/hour; resume stays stopped, rejects old tickets and revoked credentials passed");
    init(&s,0);assert(pair(&s,0)==200);assert(request(&s,"prepare",1,"",10)==200);assert(s.waiting);
    for(unsigned t=20;t<1010;t+=20) {
        snprintf(frame,sizeof(frame),"status %s %s %s",s.boot,s.token,s.client);
        assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),t)==200);
        assert(s.waiting);
    }
    remote_core_tick(&s,1010);assert(!s.waiting&&!s.ready&&stops>1);
    puts("remote: status ticket rotation cannot extend motor prepare ACK deadline passed");
    init(&s,0);assert(pair(&s,0)==200);
    assert(request(&s,"prepare",1,"",249)==200);motor.enabled=true;motor.source=APP_MOTOR_CONTROL_SOURCE_PHONE;motor.epoch=1;
    remote_core_tick(&s,250);assert(s.ready);
    assert(request(&s,"move",2," 100 -200 300",499)==409);assert(!s.ready);
    puts("remote: ticket exact 250ms expiry invalidates pending motion passed");
    init(&s,0);assert(pair(&s,0)==200);s.sequence=UINT32_MAX;
    assert(request(&s,"stop",1,"",1)==200);assert(s.sequence==1);
    assert(request(&s,"stop",UINT32_MAX,"",2)==409);
    assert(request(&s,"stop",0,"",3)==409);
    assert(remote_core_request(&s,NULL,1,response,sizeof(response),4)==400);
    puts("remote: sequence wrap, zero, replay and null frame parsing passed");
    init(&s,0);safety.emergency_stop_latched=true;remote_core_tick(&s,0);assert(pair(&s,0)==200);
    snprintf(frame,sizeof(frame),"status %s %s %s",s.boot,s.token,s.client);
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),10)==200);
    assert(request(&s,"clear",1,"",11)==200);
    assert(remote_http_origin("192.168.1.2:8080","http://192.168.1.2:8080"));
    assert(!remote_http_origin("192.168.1.2:8080","https://192.168.1.2:8080"));
    assert(!remote_http_origin("192.168.1.2:8080","http://192.168.1.2:8080.evil"));
    puts("remote: latched stop retains fresh clear ticket and exact origin passed");
    init(&s,0); assert(pair(&s,0)==200);
    assert(request(&s,"invite",1,"",20)==200 && s.experience_pending);
    const uint32_t invitation_sequence=s.experience_request.sequence;
    assert(s.experience_request.action==APP_EXPERIENCE_INVITE);
    assert(request(&s,"invite",1,"",21)==409);
    assert(request(&s,"invite",2,"",22)==409);
    s.experience_pending=false; /* UI owner consumed the bounded mailbox. */
    assert(request(&s,"invite-later",2," 10",23)==200 &&
        s.experience_request.action==APP_EXPERIENCE_SCHEDULE && s.experience_request.delay_ms==10000U);
    assert(s.experience_request.sequence>invitation_sequence);
    assert(request(&s,"invite-later",3," 86401",24)==400);
    assert(request(&s,"invite-cancel",3,"",25)==200 &&
        s.experience_request.action==APP_EXPERIENCE_CANCEL);
    assert(!s.motor.enabled && !s.ready && !s.waiting);
    const uint32_t cancelled_sequence=s.experience_request.sequence;
    remote_core_close(&s); assert(!s.experience_pending);
    assert(remote_core_new_session(&s)); s.desired=true; s.view.open=true;
    assert(pair(&s,30)==200); assert(request(&s,"invite",1,"",31)==200);
    assert(s.experience_request.sequence>cancelled_sequence);
    s.experience_pending=false; s.experience.phase=APP_EXPERIENCE_ACTIVE;
    assert(request(&s,"invite",2,"",32)==409);
    assert(request(&s,"invite-cancel",2,"",33)==200);
    s.experience_pending=false; s.experience.phase=APP_EXPERIENCE_IDLE; s.motor.enabled=true;
    assert(request(&s,"invite",3,"",34)==409);
    assert(request(&s,"invite-cancel",3,"",35)==200);
    s.experience_pending=false;
    assert(request(&s,"prepare",4,"",2000)==409 && !s.experience_pending);
    puts("remote: authenticated scene admission, duplicate/pending gate, timer, priority cancel, re-pair and motor separation passed");
    init(&s,0); assert(pair(&s,0)==200);
    assert(remote_journal_apply(&s.journal,APP_ACTIVITY_START,0,1,NULL,response,sizeof(response)));
    const uint32_t old_ticket=s.ticket, old_sequence=s.sequence;
    snprintf(frame,sizeof(frame),"journal-get %s %s %s 1",s.boot,s.token,s.client);
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),100)==200);
    assert(strstr(response,"\"kind\":\"start\"") && s.ticket==old_ticket && s.sequence==old_sequence);
    snprintf(frame,sizeof(frame),"journal-ack %s %s %s 2",s.boot,s.token,s.client);
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),200)==409);
    assert(s.journal.count==1U);
    snprintf(frame,sizeof(frame),"journal-ack %s %s %s 1",s.boot,s.token,s.client);
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),300)==200);
    assert(s.journal.count==0U && s.ticket==old_ticket && s.sequence==old_sequence);
    assert(!s.motor.enabled && !s.ready && !s.waiting);
    puts("remote: ordered journal receipt changes no motor sequence or command ticket");
    init(&s,0); assert(pair(&s,0)==200);
    motor.enabled=true; motor.source=APP_MOTOR_CONTROL_SOURCE_PHONE; motor.epoch=1;
    remote_core_tick(&s,1); s.ready=true;
    assert(request(&s,"move",1," 1000 -1000 1000",2)==200);
    assert(last_command.axis[0]==1000 && last_command.axis[1]==-1000 && last_command.axis[2]==1000);
    assert(request(&s,"move",2," -1000 1000 -1000",3)==200);
    assert(last_command.axis[0]==-1000 && last_command.axis[1]==1000 && last_command.axis[2]==-1000);
    assert(request(&s,"move",3," 1001 0 0",4)==400 && !s.ready);
    assert(request(&s,"move",3," -1001 0 0",4)==400);
    assert(request(&s,"move",3," 00000 0 0",4)==400);
    puts("remote: signed full-scale values reach command; out-of-range and overlong tokens rejected");
    puts("remote protocol: 9 deterministic deadline/parser groups passed");
    init(&s, 0); assert(pair(&s, 0) == 200);
    void *storage = calloc(1, app_radio_probe_storage_bytes());
    assert(storage); s.radio = app_radio_probe_init(storage, app_radio_probe_storage_bytes());
    const uint32_t radio_ticket = s.ticket, radio_sequence = s.sequence, radio_stops = stops;
    assert(radio_request(&s, "status", "") == 200 && strstr(response, "\"available\":true"));
    assert(radio_request(&s, "start", " 1 0 2") == 200);
    assert(radio_request(&s, "start", " 1 0 2") == 200); /* Lost reply replay. */
    assert(radio_request(&s, "start", " 1 1 1") == 409);
    assert(radio_request(&s, "mark", " 2 0 1 500") == 409);
    assert(radio_request(&s, "mark", " 2 1 1 500") == 200);
    app_network_link_snapshot_t link = {.sequence=1,.generation=1,.read_ms=0,
        .rssi_dbm=-50,.channel=6,.valid=true,.bssid={1,2,3,4,5,6}};
    app_radio_probe_ingest(s.radio, &link, 0, true);
    assert(radio_request(&s, "get", " 1 0") == 200 && strstr(response, "010203040506"));
    assert(radio_request(&s, "get", " 1 10") == 409);
    assert(radio_request(&s, "stop", " 3 1") == 200);
    assert(radio_request(&s, "start", " 1 0 2") == 409); /* Delayed old start. */
    assert(s.ticket == radio_ticket && s.sequence == radio_sequence && stops == radio_stops);
    assert(!s.motor.enabled && !s.ready && !s.waiting);
    assert(radio_request(&s, "start", " 4 1 2") == 200);
    assert(radio_request(&s, "mark", " 5 2 1 100001") == 400);
    assert(radio_request(&s, "mark", " 5 2 1 500") == 200);
    s.net.link = (app_network_link_snapshot_t){.sequence=UINT32_MAX,.generation=UINT32_MAX,
        .read_ms=UINT32_MAX,.rssi_dbm=-127,.channel=255,.valid=true,.ftm_responder=true,
        .error=INT32_MIN,.bssid={255,255,255,255,255,255}};
    s.net.generation=UINT32_MAX;
    assert(radio_request(&s,"status","")==200 && strlen(response)<REMOTE_RESPONSE_BYTES);
    for(unsigned i=1;i<=APP_RADIO_PROBE_CAPACITY+5U;++i){
        link.sequence=i;link.read_ms=i*500U;
        app_radio_probe_ingest(s.radio,&link,link.read_ms,true);
    }
    assert(radio_request(&s,"get"," 2 0")==200 && strstr(response,"\"gap\":true") &&
        strstr(response,"\"overwritten\":5") && strlen(response)<REMOTE_RESPONSE_BYTES);
    assert(radio_request(&s,"status"," trailing")==400);
    remote_core_close(&s);
    app_radio_probe_snapshot_t probe;
    app_radio_probe_read(s.radio, &probe);
    assert(probe.recording && probe.label == APP_RADIO_LABEL_UNKNOWN);
    strcpy(s.token, "wrong");
    assert(radio_request(&s, "status", "") == 403 && !strstr(response,"\"radio\""));
    free(storage);
    puts("remote radio: authenticated reads, idempotence, run/sequence fences and zero motor lease changes passed");
    init(&s,100);assert(pair(&s,100)==200);
    s.ready=true;motor.enabled=true;motor.source=APP_MOTOR_CONTROL_SOURCE_PHONE;
    remote_core_tick(&s,101);
    const uint32_t stream_ticket=s.ticket;
    for (uint32_t i=1;i<=3;++i) {
        const uint32_t now=150U+i*30U;
        snprintf(frame,sizeof(frame),"move %s %s %s %lu %lu %lu 0 0 -300",s.boot,s.token,s.client,
            (unsigned long)i,(unsigned long)s.motor.epoch,(unsigned long)stream_ticket);
        assert(remote_core_stream_request(&s,frame,strlen(frame),response,sizeof(response),now)==200);
        assert(last_command.valid_for_ms==250U-(now-100U));
    }
    snprintf(frame,sizeof(frame),"move %s %s %s 4 %lu %lu 0 0 -300",s.boot,s.token,s.client,
        (unsigned long)s.motor.epoch,(unsigned long)stream_ticket);
    assert(remote_core_stream_request(&s,frame,strlen(frame),response,sizeof(response),350)==409);
    assert(!s.ready && !s.has_ticket);
    puts("remote stream: recently issued tickets tolerate in-flight replies; exact original 250ms expiry stops passed");
    init(&s,100);assert(pair(&s,100)==200);s.performance.available=true;
    assert(request(&s,"perform",1," face happy",101)==200);
    assert(s.performance_pending && s.performance_request.action==APP_REMOTE_PERFORM_FACE &&
        !strcmp(s.performance_request.emote,"happy") && !s.ready && !s.waiting);
    assert(request(&s,"perform",2," look",102)==409);
    assert(request(&s,"perform",3," stop",2000)==200);
    assert(s.performance_request.action==APP_REMOTE_PERFORM_STOP);
    remote_core_close(&s);
    assert(s.performance_pending && s.performance_request.action==APP_REMOTE_PERFORM_STOP);
    init(&s,100);assert(pair(&s,100)==200);s.performance.available=true;
    assert(request(&s,"perform",1," prepare",101)==200);
    s.performance_pending=false;s.performance.prepared=true;
    remote_core_suspend(&s);
    assert(!s.performance_pending && s.view.paired);
    s.performance.owned=true;
    remote_core_suspend(&s);
    assert(s.performance_pending && s.performance_request.action==APP_REMOTE_PERFORM_CANCEL);
    assert(s.view.paired);
    for(unsigned action=0;action<2;++action) {
        init(&s,100);assert(pair(&s,100)==200);s.performance.available=true;s.performance.prepared=true;
        assert(request(&s,"perform",1,action?" peek":" bubble",101)==200);
        assert(s.performance_pending && s.performance_request.action==
            (action?APP_REMOTE_PERFORM_PEEK:APP_REMOTE_PERFORM_BUBBLE));
    }
    puts("remote performance: authenticated mailbox, four body actions, busy rejection, stop replacement and close cancellation passed");
    init(&s,100);assert(pair(&s,100)==200);s.performance.available=true;s.performance.prepared=true;
    assert(request(&s,"perform",1," head-left",101)==200);
    assert(s.performance_pending && s.performance_request.action==APP_REMOTE_PERFORM_HEAD_LEFT);
    s.performance_pending=false;
    assert(request(&s,"perform",2," head-center",102)==200);
    assert(s.performance_request.action==APP_REMOTE_PERFORM_HEAD_CENTER);
    s.performance_pending=false;
    assert(request(&s,"perform",3," head-right",103)==200);
    assert(s.performance_request.action==APP_REMOTE_PERFORM_HEAD_RIGHT);
    s.performance.head_available=true;s.performance.head_busy=true;s.performance.head_offset=true;
    s.performance.attitude_valid=true;s.performance.yaw_deg=-12.5f;
    s.performance.altitude_valid=true;s.performance.altitude_cm=8.0f;
    remote_core_status(&s,response,sizeof(response),"",false);
    assert(strstr(response,"\"head_available\":true") && strstr(response,"\"head_busy\":true") &&
        strstr(response,"\"yaw\":-12.5") && strstr(response,"\"height_cm\":8.0"));
    puts("remote head: paired axis commands accepted during an armed action session");
}
