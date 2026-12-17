#ifndef SIM_STATE_H
#define SIM_STATE_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "display.h"

struct SimState {
    std::atomic<bool> running{true};

    // Buttons (0: Measure, 1: Aux1, 2: Aux2)
    std::atomic<bool> key_btn[3]{false, false, false};
    std::atomic<bool> ui_btn[3]{false, false, false};

    // TCS34725 Color Sensor (0.0 .. 1.0)
    float color_rgb[3]{31.0f / 255.0f, 30.0f / 255.0f, 51.0f / 255.0f};
    bool color_sample_camera{false};
    std::mutex color_mtx;

    // Camera (240x200)
    std::atomic<int> camera_source{0}; // 0=ColorBars, 1=Animated, 2=camtest, 3=Solid
    std::atomic<int> camera_frame_idx{0};

    // Power (DTP103040 / TP4056)
    std::atomic<int> battery_pct{85};
    std::atomic<bool> usb_connected{true};
    std::atomic<bool> charging{true};

    // Display telemetry
    std::atomic<bool> sim_spi_delay{true};
    std::atomic<uint64_t> flush_count{0};
    std::atomic<uint64_t> last_flush_us{0};
    std::mutex rect_mtx;
    rose_display_rect_t last_rect{0, 0, ROSE_DISPLAY_WIDTH, ROSE_DISPLAY_HEIGHT};

    // Serial Monitor log
    std::mutex log_mtx;
    std::vector<std::string> log_lines;
    bool log_scroll_bottom{false};
};

SimState &sim_state(void);
void sim_log_append(const char *text);
bool sim_display_copy_rgba(uint32_t *dst_rgba);

#endif // SIM_STATE_H
