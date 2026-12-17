#include "hal/hal_power.h"

bool rose_power_init(void) {
    return true;
}

uint8_t rose_power_get_percent(void) {
    return 100;
}

uint16_t rose_power_get_mv(void) {
    return 4200;
}

bool rose_power_is_charging(void) {
    return false;
}

bool rose_power_is_usb_connected(void) {
    return true;
}
