#ifndef CAMTEST_H
#define CAMTEST_H

#include <stdint.h>
#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef RGB565_STREAM_T_DEFINED
#define RGB565_STREAM_T_DEFINED
typedef struct {
    const vec2i_t size;
    const uint16_t frame_count;
    const uint16_t fps;
    const uint16_t *frames; /* Continuous RGB565 stream: frame_count * size.x * size.y */
} rgb565_stream_t;
#endif

extern const rgb565_stream_t camtest;

#ifdef __cplusplus
}
#endif

#endif /* CAMTEST_H */
