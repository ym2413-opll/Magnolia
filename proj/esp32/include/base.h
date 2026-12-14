//
// Created by AlphaGot on 26. 12. 9.
//

#ifndef ESP32_BASE_H
#define ESP32_BASE_H

#define vec2i(x, y) ((vec2i_t){ (x), (y) })
#define vec2f(x, y) ((vec2f_t){ (x), (y) })

typedef struct
{
    int x; int y;
} vec2i_t;

typedef struct
{
    float x; float y;
} vec2f_t;

#endif //ESP32_BASE_H
