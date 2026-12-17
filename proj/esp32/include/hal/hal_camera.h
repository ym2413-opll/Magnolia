#ifndef ROSE_HAL_CAMERA_H
#define ROSE_HAL_CAMERA_H

#include <stdbool.h>
#include <stdint.h>

#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    rose_vec2i_t size;
    const uint16_t *rgb565; /* Big-Endian RGB565 */
} rose_camera_frame_t;

bool rose_camera_init(void);
bool rose_camera_grab(rose_camera_frame_t *out);
void rose_camera_release(rose_camera_frame_t *frame);

#ifdef __cplusplus
}
#endif

#endif // ROSE_HAL_CAMERA_H
