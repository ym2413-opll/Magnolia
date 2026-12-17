#ifndef ROSE_HAL_OS_H
#define ROSE_HAL_OS_H

#include <stdint.h>

#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

int64_t rose_time_us(void);
void rose_delay_ms(uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif // ROSE_HAL_OS_H
