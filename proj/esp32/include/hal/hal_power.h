#ifndef ROSE_HAL_POWER_H
#define ROSE_HAL_POWER_H

#include <stdbool.h>
#include <stdint.h>

#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

bool rose_power_init(void);
uint8_t rose_power_get_percent(void);
uint16_t rose_power_get_mv(void);
bool rose_power_is_charging(void);
bool rose_power_is_usb_connected(void);

#ifdef __cplusplus
}
#endif

#endif // ROSE_HAL_POWER_H
