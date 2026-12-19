#include "sim_state.h"

#include "Arduino.h"
#include "display.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hal/hal_camera.h"
#include "hal/hal_color.h"
#include "hal/hal_input.h"
#include "hal/hal_os.h"
#include "hal/hal_power.h"
#include "test/camtest.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

static const auto kBootTime = std::chrono::steady_clock::now();

SimState &sim_state(void) {
    static SimState s;
    return s;
}

void sim_log_append(const char *text) {
    if (!text) return;
    std::lock_guard<std::mutex> lock(sim_state().log_mtx);
    std::string chunk(text);
    size_t start = 0;
    while (start < chunk.size()) {
        size_t nl = chunk.find('\n', start);
        if (nl == std::string::npos) {
            if (sim_state().log_lines.empty()) {
                sim_state().log_lines.push_back(chunk.substr(start));
            } else {
                sim_state().log_lines.back() += chunk.substr(start);
            }
            break;
        }
        std::string part = chunk.substr(start, nl - start);
        if (sim_state().log_lines.empty()) {
            sim_state().log_lines.push_back(part);
        } else {
            sim_state().log_lines.back() += part;
        }
        sim_state().log_lines.emplace_back();
        start = nl + 1;
    }
    if (sim_state().log_lines.size() > 500) {
        sim_state().log_lines.erase(
            sim_state().log_lines.begin(),
            sim_state().log_lines.begin() + (sim_state().log_lines.size() - 500)
        );
    }
    sim_state().log_scroll_bottom = true;
}

/* ---------------- Arduino Serial ---------------- */

SimSerial Serial;

void SimSerial::begin(unsigned long baud) {
    (void)baud;
}

void SimSerial::print(const char *s) {
    if (!s) return;
    std::fputs(s, stdout);
    sim_log_append(s);
}

void SimSerial::println(const char *s) {
    if (s) {
        std::fputs(s, stdout);
        sim_log_append(s);
    }
    std::fputc('\n', stdout);
    sim_log_append("\n");
}

void SimSerial::printf(const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    std::fputs(buf, stdout);
    sim_log_append(buf);
}

/* ---------------- Timing & Arduino ---------------- */

extern "C" {

int64_t esp_timer_get_time(void) {
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration_cast<std::chrono::microseconds>(now - kBootTime).count();
}

void delay(uint32_t ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

void delayMicroseconds(uint32_t us) {
    std::this_thread::sleep_for(std::chrono::microseconds(us));
}

uint32_t millis(void) {
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

uint32_t micros(void) {
    return (uint32_t)esp_timer_get_time();
}

/* ---------------- FreeRTOS Shims ---------------- */

void vTaskDelay(TickType_t ticks) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ticks));
}

TickType_t xTaskGetTickCount(void) {
    return (TickType_t)(esp_timer_get_time() / 1000LL);
}

void vTaskDelayUntil(TickType_t *prev_wake, TickType_t period) {
    if (!prev_wake) return;
    TickType_t target = *prev_wake + period;
    TickType_t now = xTaskGetTickCount();
    int32_t diff = (int32_t)(target - now);
    if (diff > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(diff));
    }
    *prev_wake = target;
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack_bytes,
                       void *arg, UBaseType_t prio, TaskHandle_t *handle) {
    (void)name;
    (void)stack_bytes;
    (void)prio;
    if (!fn) return pdFAIL;
    std::thread t([fn, arg]() { fn(arg); });
    t.detach();
    if (handle) *handle = nullptr;
    return pdPASS;
}

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack_bytes,
                                   void *arg, UBaseType_t prio, TaskHandle_t *handle, BaseType_t core) {
    (void)core;
    return xTaskCreate(fn, name, stack_bytes, arg, prio, handle);
}

void vTaskDelete(TaskHandle_t handle) {
    (void)handle;
}

struct SimMutex {
    bool recursive;
    std::mutex mtx;
    std::recursive_mutex rmtx;
};

SemaphoreHandle_t xSemaphoreCreateMutex(void) {
    auto *m = new SimMutex();
    m->recursive = false;
    return (SemaphoreHandle_t)m;
}

SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) {
    auto *m = new SimMutex();
    m->recursive = true;
    return (SemaphoreHandle_t)m;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, TickType_t timeout) {
    (void)timeout;
    auto *m = (SimMutex *)sem;
    if (!m) return pdFAIL;
    if (m->recursive) m->rmtx.lock();
    else m->mtx.lock();
    return pdPASS;
}

BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t sem, TickType_t timeout) {
    return xSemaphoreTake(sem, timeout);
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t sem) {
    auto *m = (SimMutex *)sem;
    if (!m) return pdFAIL;
    if (m->recursive) m->rmtx.unlock();
    else m->mtx.unlock();
    return pdPASS;
}

BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t sem) {
    return xSemaphoreGive(sem);
}

struct SimQueue {
    size_t capacity;
    size_t item_size;
    std::mutex mtx;
    std::condition_variable cv;
    std::deque<std::vector<uint8_t>> items;
};

QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t item_size) {
    if (length == 0 || item_size == 0) return nullptr;
    auto *q = new SimQueue();
    q->capacity = length;
    q->item_size = item_size;
    return (QueueHandle_t)q;
}

BaseType_t xQueueSend(QueueHandle_t qh, const void *item, TickType_t timeout) {
    auto *q = (SimQueue *)qh;
    if (!q || !item) return pdFAIL;
    std::unique_lock<std::mutex> lock(q->mtx);
    if (q->items.size() >= q->capacity) {
        if (timeout == 0) return pdFAIL;
        auto pred = [q]() { return q->items.size() < q->capacity; };
        if (timeout == portMAX_DELAY) q->cv.wait(lock, pred);
        else if (!q->cv.wait_for(lock, std::chrono::milliseconds(timeout), pred)) return pdFAIL;
    }
    const uint8_t *p = (const uint8_t *)item;
    q->items.emplace_back(p, p + q->item_size);
    q->cv.notify_all();
    return pdPASS;
}

BaseType_t xQueueOverwrite(QueueHandle_t qh, const void *item) {
    auto *q = (SimQueue *)qh;
    if (!q || !item) return pdFAIL;
    std::lock_guard<std::mutex> lock(q->mtx);
    q->items.clear();
    const uint8_t *p = (const uint8_t *)item;
    q->items.emplace_back(p, p + q->item_size);
    q->cv.notify_all();
    return pdPASS;
}

BaseType_t xQueueReceive(QueueHandle_t qh, void *item, TickType_t timeout) {
    auto *q = (SimQueue *)qh;
    if (!q || !item) return pdFAIL;
    std::unique_lock<std::mutex> lock(q->mtx);
    if (q->items.empty()) {
        if (timeout == 0) return pdFAIL;
        auto pred = [q]() { return !q->items.empty(); };
        if (timeout == portMAX_DELAY) q->cv.wait(lock, pred);
        else if (!q->cv.wait_for(lock, std::chrono::milliseconds(timeout), pred)) return pdFAIL;
    }
    std::memcpy(item, q->items.front().data(), q->item_size);
    q->items.pop_front();
    q->cv.notify_all();
    return pdPASS;
}

BaseType_t xQueuePeek(QueueHandle_t qh, void *item, TickType_t timeout) {
    auto *q = (SimQueue *)qh;
    if (!q || !item) return pdFAIL;
    std::unique_lock<std::mutex> lock(q->mtx);
    if (q->items.empty()) {
        if (timeout == 0) return pdFAIL;
        auto pred = [q]() { return !q->items.empty(); };
        if (timeout == portMAX_DELAY) q->cv.wait(lock, pred);
        else if (!q->cv.wait_for(lock, std::chrono::milliseconds(timeout), pred)) return pdFAIL;
    }
    std::memcpy(item, q->items.front().data(), q->item_size);
    return pdPASS;
}

/* ---------------- HAL: OS ---------------- */

int64_t rose_time_us(void) {
    return esp_timer_get_time();
}

void rose_delay_ms(uint32_t ms) {
    delay(ms);
}

/* ---------------- HAL: Input ---------------- */

bool rose_input_init(void) {
    return true;
}

bool rose_input_is_pressed(rose_button_t btn) {
    if (btn < 0 || btn >= ROSE_BTN_COUNT) return false;
    return sim_state().key_btn[btn].load(std::memory_order_relaxed) ||
           sim_state().ui_btn[btn].load(std::memory_order_relaxed);
}

uint8_t rose_input_get_mask(void) {
    uint8_t mask = 0;
    for (int i = 0; i < ROSE_BTN_COUNT; i++) {
        if (rose_input_is_pressed((rose_button_t)i)) {
            mask |= (uint8_t)(1U << i);
        }
    }
    return mask;
}

/* ---------------- HAL: Camera (240x200) ---------------- */

static uint16_t sim_cam_buf[240 * 200];
static uint32_t sim_cam_tick = 0;

static inline uint16_t rgb8_to_565_be(uint8_t r, uint8_t g, uint8_t b) {
    return rose_display_rgb565_be((uint8_t)(r >> 3), (uint8_t)(g >> 2), (uint8_t)(b >> 3));
}

bool rose_camera_init(void) {
    return true;
}

bool rose_camera_grab(rose_camera_frame_t *out) {
    if (!out) return false;

    const int w = 240;
    const int h = 200;
    int src = sim_state().camera_source.load(std::memory_order_relaxed);

    if (src == 2 && camtest.frame_count > 0 && camtest.frames != nullptr) {
        int idx = sim_cam_tick % camtest.frame_count;
        sim_state().camera_frame_idx.store(idx, std::memory_order_relaxed);
        sim_cam_tick++;
        size_t px = (size_t)camtest.size.x * (size_t)camtest.size.y;
        out->size = camtest.size;
        out->rgb565 = camtest.frames + px * (size_t)idx;
        return true;
    }

    if (src == 0) {
        static const uint8_t bars[8][3] = {
            {255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0},
            {255, 0, 255},   {255, 0, 0},   {0, 0, 255},   {0, 0, 0}
        };
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                int bi = (x * 8) / w;
                sim_cam_buf[y * w + x] = rgb8_to_565_be(bars[bi][0], bars[bi][1], bars[bi][2]);
            }
        }
    } else if (src == 1) {
        uint32_t t = sim_cam_tick * 4;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                uint8_t r = (uint8_t)((x + t) & 0xFF);
                uint8_t g = (uint8_t)((y + t) & 0xFF);
                uint8_t b = (uint8_t)(((x ^ y) + t) & 0xFF);
                sim_cam_buf[y * w + x] = rgb8_to_565_be(r, g, b);
            }
        }
    } else {
        float cr, cg, cb;
        {
            std::lock_guard<std::mutex> lock(sim_state().color_mtx);
            cr = sim_state().color_rgb[0];
            cg = sim_state().color_rgb[1];
            cb = sim_state().color_rgb[2];
        }
        uint16_t solid = rgb8_to_565_be((uint8_t)(cr * 255.0f),
                                        (uint8_t)(cg * 255.0f),
                                        (uint8_t)(cb * 255.0f));
        for (int i = 0; i < w * h; i++) {
            sim_cam_buf[i] = solid;
        }
    }

    sim_state().camera_frame_idx.store((int)sim_cam_tick, std::memory_order_relaxed);
    sim_cam_tick++;
    out->size = rose_vec2i(w, h);
    out->rgb565 = sim_cam_buf;
    return true;
}

void rose_camera_release(rose_camera_frame_t *frame) {
    (void)frame;
}

/* ---------------- HAL: Color Sensor (TCS34725) ---------------- */

bool rose_color_init(void) {
    rose_color_load_white_ref();
    return true;
}

static bool sim_color_read_target_rgb8(rose_color_rgb8_t *out) {
    if (!out) return false;
    bool sample_cam = false;
    float r_f = 0.0f, g_f = 0.0f, b_f = 0.0f;
    {
        std::lock_guard<std::mutex> lock(sim_state().color_mtx);
        sample_cam = sim_state().color_sample_camera;
        r_f = sim_state().color_rgb[0];
        g_f = sim_state().color_rgb[1];
        b_f = sim_state().color_rgb[2];
    }

    if (sample_cam) {
        rose_camera_frame_t frame;
        if (rose_camera_grab(&frame) && frame.rgb565 && frame.size.x > 0 && frame.size.y > 0) {
            int cx = frame.size.x / 2;
            int cy = frame.size.y / 2;
            uint16_t be = frame.rgb565[cy * frame.size.x + cx];
            uint16_t le = (uint16_t)((be >> 8) | (be << 8));
            uint8_t r5 = (uint8_t)((le >> 11) & 0x1F);
            uint8_t g6 = (uint8_t)((le >> 5) & 0x3F);
            uint8_t b5 = (uint8_t)(le & 0x1F);
            out->r = (uint8_t)((r5 << 3) | (r5 >> 2));
            out->g = (uint8_t)((g6 << 2) | (g6 >> 4));
            out->b = (uint8_t)((b5 << 3) | (b5 >> 2));
            rose_camera_release(&frame);
            return true;
        }
    }

    out->r = (uint8_t)(r_f * 255.0f + 0.5f);
    out->g = (uint8_t)(g_f * 255.0f + 0.5f);
    out->b = (uint8_t)(b_f * 255.0f + 0.5f);
    return true;
}

bool rose_color_read_raw(rose_color_raw_t *out) {
    rose_color_rgb8_t rgb;
    if (!out || !sim_color_read_target_rgb8(&rgb)) return false;
    out->r = (uint16_t)rgb.r * 257U;
    out->g = (uint16_t)rgb.g * 257U;
    out->b = (uint16_t)rgb.b * 257U;
    out->c = (uint16_t)(((uint32_t)out->r + out->g + out->b) / 3U);
    return true;
}

/* ---------------- HAL: Power ---------------- */

bool rose_power_init(void) {
    return true;
}

uint8_t rose_power_get_percent(void) {
    int pct = sim_state().battery_pct.load(std::memory_order_relaxed);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return (uint8_t)pct;
}

uint16_t rose_power_get_mv(void) {
    uint16_t pct = rose_power_get_percent();
    return (uint16_t)(3000U + (pct * 12U));
}

bool rose_power_is_charging(void) {
    return sim_state().charging.load(std::memory_order_relaxed);
}

bool rose_power_is_usb_connected(void) {
    return sim_state().usb_connected.load(std::memory_order_relaxed);
}

void esp_restart(void) {
    std::fflush(stdout);
    std::fflush(stderr);
#ifdef _WIN32
    wchar_t exe_path[MAX_PATH] = {};
    if (GetModuleFileNameW(NULL, exe_path, MAX_PATH) > 0) {
        std::wstring cmd(GetCommandLineW());
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(exe_path, cmd.data(), NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
    }
#endif
    std::_Exit(0);
}

} // extern "C"
