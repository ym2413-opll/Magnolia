//
// Created by AlphaGot on 26. 12. 9.
//

#ifndef ROSE_BASE_H
#define ROSE_BASE_H

#ifdef __cplusplus
#define rose_vec2i(x, y) (rose_vec2i_t{ (x), (y) })
#define rose_vec2f(x, y) (rose_vec2f_t{ (x), (y) })
#else
#define rose_vec2i(x, y) ((rose_vec2i_t){ (x), (y) })
#define rose_vec2f(x, y) ((rose_vec2f_t){ (x), (y) })
#endif

typedef struct
{
    int x; int y;
} rose_vec2i_t;

typedef struct
{
    float x; float y;
} rose_vec2f_t;

#define ROSE_PIVOT_TOP_LEFT      rose_vec2f(0.0f, 0.0f)
#define ROSE_PIVOT_TOP_CENTER    rose_vec2f(0.5f, 0.0f)
#define ROSE_PIVOT_TOP_RIGHT     rose_vec2f(1.0f, 0.0f)
#define ROSE_PIVOT_CENTER_LEFT   rose_vec2f(0.0f, 0.5f)
#define ROSE_PIVOT_CENTER        rose_vec2f(0.5f, 0.5f)
#define ROSE_PIVOT_CENTER_RIGHT  rose_vec2f(1.0f, 0.5f)
#define ROSE_PIVOT_BOTTOM_LEFT   rose_vec2f(0.0f, 1.0f)
#define ROSE_PIVOT_BOTTOM_CENTER rose_vec2f(0.5f, 1.0f)
#define ROSE_PIVOT_BOTTOM_RIGHT  rose_vec2f(1.0f, 1.0f)

static inline int rose_roundf_to_int(float v) {
    return (int)(v + (v >= 0.0f ? 0.5f : -0.5f));
}

static inline rose_vec2i_t rose_apply_pivot(rose_vec2i_t pos, rose_vec2i_t size, rose_vec2f_t pivot) {
    return rose_vec2i(
        pos.x - rose_roundf_to_int((float)size.x * pivot.x),
        pos.y - rose_roundf_to_int((float)size.y * pivot.y)
    );
}

#endif // ROSE_BASE_H
