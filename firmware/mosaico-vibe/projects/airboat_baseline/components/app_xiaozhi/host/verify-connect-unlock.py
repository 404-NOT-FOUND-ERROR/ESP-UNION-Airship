"""Compile the real INIT switch block against deterministic stop/TLS fixtures."""
import importlib.util
import json
import os
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
APP = HERE.parents[2]
WS = APP.parents[1]
OUT = WS / '.tools/airboat-host-test/connect-unlock'
OUT.mkdir(parents=True, exist_ok=True)
spec = importlib.util.spec_from_file_location('patcher', APP / 'tools/patch_websocket_connect.py')
patcher = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patcher)
source = (APP / 'managed_components/espressif__esp_websocket_client/esp_websocket_client.c').read_bytes()

PREFIX = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#define WS_TRANSPORT_REDIRECT_HEADER_SUPPORT 0
#define ESP_LOGD(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_OK 0
#define ESP_FAIL -1
#define portMAX_DELAY -1
#define REQUESTED_STOP_BIT 1
#define WEBSOCKET_ERROR_TYPE_NONE 0
#define WEBSOCKET_ERROR_TYPE_TCP_TRANSPORT 1
#define WS_TRANSPORT_OPCODES_NONE 0
enum { WEBSOCKET_STATE_INIT, WEBSOCKET_STATE_CONNECTED };
enum { WEBSOCKET_EVENT_BEFORE_CONNECT, WEBSOCKET_EVENT_CONNECTED };
typedef struct {int last_error,esp_tls_error_code,esp_tls_flags;} *esp_tls_error_handle_t;
typedef int esp_err_t;
typedef struct {
 bool run,wait_for_pong_resp,last_fin;
 int state,transport,lock_depth,status,connected,aborts,errors;
 int payload_len,payload_offset,last_opcode,event_handle;
 int *lock,*status_bits;
 struct {int esp_ws_handshake_status_code,error_type;} error_handle;
 struct {char *host,*scheme;int port,network_timeout_ms;} *config;
} fixture_t;
static fixture_t *active;
static int result_code,stop_during_tls,lock_during_tls;
static void xSemaphoreGiveRecursive(int *lock){assert(*lock==1);--*lock;}
static void xSemaphoreTakeRecursive(int *lock,int timeout){(void)timeout;assert(*lock==0);++*lock;}
static int xEventGroupGetBits(int *bits){return *bits;}
static int esp_transport_connect(int transport,const char *host,int port,int timeout){
 (void)transport;(void)host;(void)port;(void)timeout;
 lock_during_tls=active->lock_depth;
 if(stop_during_tls){active->run=false;active->status|=REQUESTED_STOP_BIT;}
 return result_code;
}
static void esp_websocket_client_dispatch_event(fixture_t *c,int event,void *data,int len){
 (void)data;(void)len;if(event==WEBSOCKET_EVENT_CONNECTED)++c->connected;
}
static esp_tls_error_handle_t esp_transport_get_error_handle(int t){(void)t;return NULL;}
static int esp_transport_ws_get_upgrade_request_status(int t){(void)t;return 0;}
static const char *esp_err_to_name(int e){(void)e;return "error";}
static void esp_websocket_client_error(fixture_t *c,const char *fmt,...){(void)fmt;++c->errors;}
static void esp_websocket_client_abort_connection(fixture_t *c,int e){(void)e;++c->aborts;}
static int esp_transport_poll_read(int t,int timeout){(void)t;(void)timeout;return 0;}
static int esp_websocket_client_recv(fixture_t *c){(void)c;return 0;}
static void esp_event_loop_run(int h,int t){(void)h;(void)t;}
static void one_step(fixture_t *client){switch(client->state){
'''
SUFFIX = r'''
default: assert(false);}}
int main(void){
 for(int scenario=0;scenario<4;++scenario){
  fixture_t f={.run=true,.state=WEBSOCKET_STATE_INIT,.transport=1,.lock_depth=1};
  typeof(*f.config) cfg={.host="fixture",.scheme="wss",.port=443,.network_timeout_ms=10000};
  f.config=&cfg;f.lock=&f.lock_depth;f.status_bits=&f.status;active=&f;
  result_code=(scenario&1)?-1:0;stop_during_tls=scenario>=2;
  one_step(&f);
  if(lock_during_tls!=0){puts("BASELINE holds client mutex across TLS");return 23;}
  assert(f.lock_depth==1);
  if(stop_during_tls){assert(!f.run&&f.connected==0&&f.aborts==0&&f.errors==0);}
  else if(result_code<0){assert(f.connected==0&&f.aborts==1&&f.errors==1);}
  else{assert(f.connected==1&&f.state==WEBSOCKET_STATE_CONNECTED);}
 }
 puts("PASS success, TLS failure, stop during success, stop during failure");return 0;
}
'''

os.environ['ZIG_LOCAL_CACHE_DIR'] = str(WS / '.tools/airboat-zig-cache/local')
os.environ['ZIG_GLOBAL_CACHE_DIR'] = str(WS / '.tools/airboat-zig-cache/global')
results = []
for name, text, expected in [('baseline', source.decode(), 23), ('patched', patcher.patched(source), 0)]:
    start = text.index('        case WEBSOCKET_STATE_INIT:', text.index('static void esp_websocket_client_task'))
    end = text.index('        case WEBSOCKET_STATE_CONNECTED:', start)
    cfile = OUT / f'{name}.c'
    cfile.write_text(PREFIX + text[start:end] + SUFFIX)
    binary = OUT / f'{name}.exe'
    subprocess.run([str(WS / '.tools/host-compiler/ziglang/zig.exe'), 'cc', '-std=gnu11',
                    '-O1', '-UNDEBUG', str(cfile), '-o', str(binary)], check=True, capture_output=True)
    run = subprocess.run([str(binary)], capture_output=True, text=True)
    assert run.returncode == expected, (name, run.returncode, run.stderr)
    results.append(dict(variant=name, exit=run.returncode, expected_exit=expected, output=run.stdout.strip()))
report = dict(passed=True, cases=4, baseline_detected=True, results=results,
              scope='real dependency INIT block, deterministic transport/stop fixtures; scheduling and sound require device')
(OUT / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
print(json.dumps(report, indent=2))
