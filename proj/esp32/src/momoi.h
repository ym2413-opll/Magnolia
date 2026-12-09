//
// Created by AlphaGot on 26. 12. 9.
//

#ifndef ESP32_MOMOI_H
#define ESP32_MOMOI_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    unsigned int 	 width;
    unsigned int 	 height;
    unsigned int 	 bytes_per_pixel; /* 2:RGB16, 3:RGB, 4:RGBA */
    char         	*comment;
    unsigned char	 pixel_data[234 * 204 * 2 + 1];
} momoi_t;

extern const momoi_t momoi;

#ifdef __cplusplus
}
#endif

#endif //ESP32_MOMOI_H
