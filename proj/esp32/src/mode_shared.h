//
// Created by Aris on 26. 12. 17.
//

#ifndef ROSE_MODE_SHARED_H
#define ROSE_MODE_SHARED_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void (*enter)(void*);
    void (*exit )(void*);
} rose_mode_t;

extern rose_mode_t rose_mode_oobe;
extern rose_mode_t rose_mode_main;
extern rose_mode_t rose_mode_calibrate;

#ifdef __cplusplus
}
#endif

#endif // ROSE_MODE_SHARED_H
