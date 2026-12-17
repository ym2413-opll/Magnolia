#ifndef SIM_FREERTOS_H
#define SIM_FREERTOS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned int UBaseType_t;
typedef void *TaskHandle_t;

#define pdFALSE        ((BaseType_t)0)
#define pdTRUE         ((BaseType_t)1)
#define pdPASS         pdTRUE
#define pdFAIL         pdFALSE
#define portMAX_DELAY  ((TickType_t)0xFFFFFFFFUL)
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define tskNO_AFFINITY ((BaseType_t)0x7FFFFFFF)

#ifdef __cplusplus
}
#endif

#endif // SIM_FREERTOS_H
