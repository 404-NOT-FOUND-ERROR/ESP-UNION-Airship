#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <windows.h>
typedef unsigned TickType_t;
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef SRWLOCK portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED SRWLOCK_INIT
#define portENTER_CRITICAL(p) AcquireSRWLockExclusive(p)
#define portEXIT_CRITICAL(p) ReleaseSRWLockExclusive(p)
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY INFINITE
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
