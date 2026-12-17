#ifndef SIM_ARDUINO_H
#define SIM_ARDUINO_H

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef __cplusplus
class SimSerial {
public:
    void begin(unsigned long baud);
    void print(const char *s);
    void println(const char *s = "");
    void printf(const char *fmt, ...);
};

extern SimSerial Serial;
#endif

#ifdef __cplusplus
extern "C" {
#endif

void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);
uint32_t millis(void);
uint32_t micros(void);

void setup(void);
void loop(void);

#ifdef __cplusplus
}
#endif

#endif // SIM_ARDUINO_H
