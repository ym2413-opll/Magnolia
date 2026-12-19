#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include "Arduino.h"
#include "display.h"
#include "hal/hal_color.h"
#include "hal/hal_input.h"
#include "hal/hal_power.h"
#include "sim_state.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

static void firmware_entry(void) {
    setup();
    while (sim_state().running.load(std::memory_order_relaxed)) {
        loop();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        return 1;
    }

    SDL_Window *window = SDL_CreateWindow(
        "Magnolia Rose Simulator (ESP32-S3)",
        1080,
        680,
        SDL_WINDOW_RESIZABLE
    );
    if (!window) {
        SDL_Quit();
        return 1;
    }

    SDL_Renderer *renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);

    SDL_Texture *lcd_texture = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STREAMING,
        ROSE_DISPLAY_WIDTH,
        ROSE_DISPLAY_HEIGHT
    );
    if (!lcd_texture) {
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_SetTextureScaleMode(lcd_texture, SDL_SCALEMODE_NEAREST);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();

    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    std::vector<uint32_t> rgba_stage(ROSE_DISPLAY_FB_PIXELS, 0xFF000000U);
    int lcd_scale = 2;
    bool show_last_rect = false;

    std::thread fw_thread(firmware_entry);
    fw_thread.detach();

    while (sim_state().running.load(std::memory_order_relaxed)) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                sim_state().running.store(false, std::memory_order_relaxed);
            } else if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
                bool down = (event.type == SDL_EVENT_KEY_DOWN);
                if (event.key.key == SDLK_1) sim_state().key_btn[0].store(down, std::memory_order_relaxed);
                if (event.key.key == SDLK_2) sim_state().key_btn[1].store(down, std::memory_order_relaxed);
                if (event.key.key == SDLK_3) sim_state().key_btn[2].store(down, std::memory_order_relaxed);
            }
        }

        if (sim_display_copy_rgba(rgba_stage.data())) {
            SDL_UpdateTexture(lcd_texture, nullptr, rgba_stage.data(), ROSE_DISPLAY_WIDTH * 4);
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        // 1. ST7789 LCD Window
        ImGui::SetNextWindowPos(ImVec2(16, 16), ImGuiCond_FirstUseEver);
        ImGui::Begin("ST7789 LCD (240x240)", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        {
            if (ImGui::RadioButton("1x", lcd_scale == 1)) lcd_scale = 1;
            ImGui::SameLine();
            if (ImGui::RadioButton("2x", lcd_scale == 2)) lcd_scale = 2;
            ImGui::SameLine();
            if (ImGui::RadioButton("3x", lcd_scale == 3)) lcd_scale = 3;
            ImGui::SameLine();
            ImGui::Checkbox("Flush rect", &show_last_rect);

            bool spi_delay = sim_state().sim_spi_delay.load(std::memory_order_relaxed);
            if (ImGui::Checkbox("SPI 40MHz delay", &spi_delay)) {
                sim_state().sim_spi_delay.store(spi_delay, std::memory_order_relaxed);
            }
            ImGui::SameLine();
            double last_ms = (double)sim_state().last_flush_us.load(std::memory_order_relaxed) / 1000.0;
            ImGui::Text("| UI %.1f FPS | Flushes: %llu (%.2f ms)",
                        ImGui::GetIO().Framerate,
                        (unsigned long long)sim_state().flush_count.load(std::memory_order_relaxed),
                        last_ms);

            ImVec2 img_pos = ImGui::GetCursorScreenPos();
            ImVec2 img_size((float)(ROSE_DISPLAY_WIDTH * lcd_scale),
                            (float)(ROSE_DISPLAY_HEIGHT * lcd_scale));
            ImGui::Image((ImTextureID)(intptr_t)lcd_texture, img_size);

            if (show_last_rect) {
                rose_display_rect_t r;
                {
                    std::lock_guard<std::mutex> rlock(sim_state().rect_mtx);
                    r = sim_state().last_rect;
                }
                ImVec2 p0(img_pos.x + r.x * lcd_scale, img_pos.y + r.y * lcd_scale);
                ImVec2 p1(p0.x + r.w * lcd_scale, p0.y + r.h * lcd_scale);
                ImGui::GetWindowDrawList()->AddRect(p0, p1, IM_COL32(0, 255, 0, 255), 0.0f, 0, 2.0f);
            }
        }
        ImGui::End();

        // 2. Buttons Window
        ImGui::SetNextWindowPos(ImVec2(530, 16), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(520, 110), ImGuiCond_FirstUseEver);
        ImGui::Begin("Buttons (IO12 / IO13 / IO14)");
        {
            const char *labels[3] = { "[1] Measure (IO12)", "[2] Aux 1 (IO13)", "[3] Aux 2 (IO14)" };
            for (int i = 0; i < 3; i++) {
                if (i > 0) ImGui::SameLine();
                ImGui::Button(labels[i], ImVec2(155, 36));
                sim_state().ui_btn[i].store(ImGui::IsItemActive(), std::memory_order_relaxed);
            }
            ImGui::Text("State: M=%d  A1=%d  A2=%d",
                        rose_input_is_pressed(ROSE_BTN_MEASURE) ? 1 : 0,
                        rose_input_is_pressed(ROSE_BTN_AUX1) ? 1 : 0,
                        rose_input_is_pressed(ROSE_BTN_AUX2) ? 1 : 0);
        }
        ImGui::End();

        // 3. TCS34725 Color Sensor Window
        ImGui::SetNextWindowPos(ImVec2(530, 136), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(520, 185), ImGuiCond_FirstUseEver);
        ImGui::Begin("TCS34725 Color Sensor (0x29)");
        {
            {
                std::lock_guard<std::mutex> lock(sim_state().color_mtx);
                ImGui::ColorEdit3("Target Color", sim_state().color_rgb);
                ImGui::Checkbox("Sample camera center pixel", &sim_state().color_sample_camera);
            }
            rose_color_raw_t raw{};
            rose_color_read_raw(&raw);
            ImGui::Text("Raw 16-bit: R=%u  G=%u  B=%u  C=%u", raw.r, raw.g, raw.b, raw.c);

            rose_color_rgb8_t rgb8{};
            rose_color_read_rgb8(&rgb8);
            ImGui::Text("Calibrated RGB8: R=%u  G=%u  B=%u", rgb8.r, rgb8.g, rgb8.b);

            rose_color_raw_t dark_ref{};
            if (rose_color_get_dark_ref(&dark_ref)) {
                ImGui::Text("Dark Ref : R=%u  G=%u  B=%u  C=%u",
                            dark_ref.r, dark_ref.g, dark_ref.b, dark_ref.c);
            } else {
                ImGui::TextUnformatted("Dark Ref : (not set)");
            }

            rose_color_raw_t white_ref{};
            if (rose_color_get_white_ref(&white_ref)) {
                ImGui::Text("White Ref: R=%u  G=%u  B=%u  C=%u",
                            white_ref.r, white_ref.g, white_ref.b, white_ref.c);
            } else {
                ImGui::TextUnformatted("White Ref: (not set)");
            }

            if (ImGui::Button("Calibrate Dark")) {
                rose_color_calibrate_dark(1);
            }
            ImGui::SameLine();
            if (ImGui::Button("Calibrate White")) {
                rose_color_calibrate_white(1);
            }
            ImGui::SameLine();
            if (ImGui::Button("Reset Cal")) {
                rose_color_reset_calibration();
            }
        }
        ImGui::End();

        // 4. Camera & Power Window
        ImGui::SetNextWindowPos(ImVec2(530, 330), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(520, 155), ImGuiCond_FirstUseEver);
        ImGui::Begin("Camera & Power");
        {
            const char *cam_sources[] = { "Color Bars", "Animated Gradient", "camtest Stream", "Solid (Color Sensor)" };
            int cam_src = sim_state().camera_source.load(std::memory_order_relaxed);
            if (ImGui::Combo("Camera Source", &cam_src, cam_sources, 4)) {
                sim_state().camera_source.store(cam_src, std::memory_order_relaxed);
            }
            ImGui::Text("Camera Frame Index: %d", sim_state().camera_frame_idx.load(std::memory_order_relaxed));

            ImGui::Separator();
            int pct = sim_state().battery_pct.load(std::memory_order_relaxed);
            if (ImGui::SliderInt("Battery %", &pct, 0, 100)) {
                sim_state().battery_pct.store(pct, std::memory_order_relaxed);
            }
            bool usb = sim_state().usb_connected.load(std::memory_order_relaxed);
            if (ImGui::Checkbox("USB Connected", &usb)) {
                sim_state().usb_connected.store(usb, std::memory_order_relaxed);
            }
            ImGui::SameLine();
            bool chg = sim_state().charging.load(std::memory_order_relaxed);
            if (ImGui::Checkbox("Charging", &chg)) {
                sim_state().charging.store(chg, std::memory_order_relaxed);
            }
            ImGui::SameLine();
            ImGui::Text("(%u mV)", rose_power_get_mv());
        }
        ImGui::End();

        // 5. Serial Monitor Window
        ImGui::SetNextWindowPos(ImVec2(530, 455), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(520, 205), ImGuiCond_FirstUseEver);
        ImGui::Begin("Serial Monitor");
        {
            if (ImGui::Button("Clear")) {
                std::lock_guard<std::mutex> lock(sim_state().log_mtx);
                sim_state().log_lines.clear();
            }
            ImGui::BeginChild("LogScroll", ImVec2(0, 0), ImGuiChildFlags_Borders);
            {
                std::lock_guard<std::mutex> lock(sim_state().log_mtx);
                for (const auto &line : sim_state().log_lines) {
                    ImGui::TextUnformatted(line.c_str());
                }
                if (sim_state().log_scroll_bottom) {
                    ImGui::SetScrollHereY(1.0f);
                    sim_state().log_scroll_bottom = false;
                }
            }
            ImGui::EndChild();
        }
        ImGui::End();

        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 24, 24, 28, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyTexture(lcd_texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();

    std::_Exit(0);
}
