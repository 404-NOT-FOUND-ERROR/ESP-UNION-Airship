/* Exercise the actual IDF owner/observer with a deliberately blocked log sink.
 * Windows scheduling is not an ESP priority-inheritance simulation. */
#include "app_motor_control.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static HANDLE log_entered, log_release;
static volatile LONG active_tasks;
static bool fail_observer;
static _Thread_local bool is_observer;
typedef struct { void (*fn)(void *); void *arg; bool observer; } thread_start_t;

static DWORD WINAPI run_task(void *argument)
{
    thread_start_t start = *(thread_start_t *)argument;
    free(argument);
    is_observer = start.observer;
    start.fn(start.arg);
    abort();
}

BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack,
                      void *arg, UBaseType_t priority, TaskHandle_t *out)
{
    (void)stack;
    bool observer = strcmp(name, "airboat_diag") == 0;
    assert(priority == (observer ? 1U : 8U));
    if (observer && fail_observer) return 0;
    thread_start_t *start = malloc(sizeof(*start));
    assert(start);
    *start = (thread_start_t){fn, arg, observer};
    InterlockedIncrement(&active_tasks);
    HANDLE thread = CreateThread(NULL, 0, run_task, start, 0, NULL);
    assert(thread);
    if (out) *out = (void *)1;
    CloseHandle(thread);
    return pdPASS;
}

void vTaskDelay(TickType_t ticks) { Sleep(ticks); }
TickType_t xTaskGetTickCount(void) { return (TickType_t)GetTickCount64(); }
int64_t esp_timer_get_time(void) { return (int64_t)GetTickCount64() * 1000; }
void vTaskDelayUntil(TickType_t *last, TickType_t period)
{
    *last += period;
    const int32_t remaining = (int32_t)(*last - xTaskGetTickCount());
    if (remaining > 0) Sleep((DWORD)remaining);
}
void vTaskDelete(TaskHandle_t task)
{
    assert(task == NULL);
    InterlockedDecrement(&active_tasks);
    ExitThread(0);
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return CreateSemaphore(NULL, 1, 1, NULL); }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return CreateSemaphore(NULL, 0, 1, NULL); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks)
{ return WaitForSingleObject(s, ticks) == WAIT_OBJECT_0; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { return ReleaseSemaphore(s, 1, NULL); }
void vSemaphoreDelete(SemaphoreHandle_t s) { CloseHandle(s); }

void observer_test_log(const char *tag, const char *format, ...)
{
    (void)tag;
    if (!is_observer) {
        /* Only create() on the main thread may announce an optional failure. */
        assert(fail_observer && strstr(format, "observer unavailable"));
        return;
    }
    SetEvent(log_entered);
    assert(WaitForSingleObject(log_release, 10000) == WAIT_OBJECT_0);
}

static void exercise_control(app_motor_control_handle_t motor)
{
    app_motor_control_bench_snapshot_t bench;
    assert(app_motor_control_post(motor, APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE) == APP_MOTOR_CONTROL_OK);
    for (unsigned i = 0; i < 100; ++i) {
        Sleep(5);
        assert(app_motor_control_read_bench(motor, &bench) == APP_MOTOR_CONTROL_OK);
        if (bench.enabled) break;
    }
    assert(bench.enabled);
    assert(app_motor_control_bench_pulse(motor, 300) == APP_MOTOR_CONTROL_OK);
    Sleep(50);
    assert(app_motor_control_read_bench(motor, &bench) == APP_MOTOR_CONTROL_OK);
    assert(bench.pulse_active);
    Sleep(240);
    assert(app_motor_control_read_bench(motor, &bench) == APP_MOTOR_CONTROL_OK);
    assert(!bench.pulse_active && bench.completed_pulses == 1);
    assert(bench.applied_motor[0].input_a_permille == 0);
    assert(bench.applied_motor[0].input_b_permille == 0);
    assert(app_motor_control_post(motor, APP_MOTOR_CONTROL_ACTION_ESTOP) == APP_MOTOR_CONTROL_OK);
    Sleep(40);
    assert(app_motor_control_read_bench(motor, &bench) == APP_MOTOR_CONTROL_OK);
    assert(!bench.enabled && !bench.pulse_active);
}

int main(void)
{
    log_entered = CreateEvent(NULL, TRUE, FALSE, NULL);
    log_release = CreateEvent(NULL, TRUE, FALSE, NULL);
    app_motor_control_handle_t motor = NULL;
    assert(app_motor_control_create(&motor) == APP_MOTOR_CONTROL_OK);
    assert(WaitForSingleObject(log_entered, 2000) == WAIT_OBJECT_0);
    exercise_control(motor);
    assert(app_motor_control_destroy(&motor) == APP_MOTOR_CONTROL_TIMEOUT);
    assert(motor != NULL);
    SetEvent(log_release);
    assert(app_motor_control_destroy(&motor) == APP_MOTOR_CONTROL_OK && motor == NULL);
    puts("observer: blocked log did not block preparation, pulse expiry or E-STOP; destroy timeout/retry passed");
    fail_observer = true;
    assert(app_motor_control_create(&motor) == APP_MOTOR_CONTROL_OK);
    exercise_control(motor);
    assert(app_motor_control_destroy(&motor) == APP_MOTOR_CONTROL_OK && motor == NULL);
    for (unsigned i = 0; i < 100 && active_tasks; ++i) Sleep(5);
    assert(active_tasks == 0);
    puts("observer: optional task creation failure preserved control; all workers exited");
    CloseHandle(log_entered);
    CloseHandle(log_release);
}
