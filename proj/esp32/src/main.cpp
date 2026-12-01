#include <Arduino.h>
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

#define PIN_SCK   17
#define PIN_MOSI  15
#define PIN_CS    10
#define PIN_DC    7
#define PIN_RST   18

#define LCD_W     240
#define LCD_H     240

#define CHUNK_LINES  60
#define CHUNK_PIXELS (LCD_W * CHUNK_LINES)
#define CHUNK_BYTES  (CHUNK_PIXELS * sizeof(uint16_t))

static spi_device_handle_t spi_lcd;
static uint16_t *dma_buf[2];
static spi_transaction_t trans_pool[2];

static inline void st7789_cmd(uint8_t cmd) {
    gpio_set_level((gpio_num_t)PIN_DC, 0);
    spi_transaction_t t = {};
    t.length = 8;
    t.tx_buffer = &cmd;
    spi_device_polling_transmit(spi_lcd, &t);
}

static inline void st7789_data(const uint8_t *data, size_t len) {
    if (len == 0) return;
    gpio_set_level((gpio_num_t)PIN_DC, 1);
    spi_transaction_t t = {};
    t.length = len * 8;
    t.tx_buffer = data;
    spi_device_polling_transmit(spi_lcd, &t);
}

static void st7789_init_fast(void) {
    gpio_config_t io_conf = {};
    io_conf.pin_bit_mask = (1ULL << PIN_DC) | (1ULL << PIN_RST);
    io_conf.mode = GPIO_MODE_OUTPUT;
    gpio_config(&io_conf);

    gpio_set_drive_capability((gpio_num_t)PIN_SCK, GPIO_DRIVE_CAP_3);
    gpio_set_drive_capability((gpio_num_t)PIN_MOSI, GPIO_DRIVE_CAP_3);

    spi_bus_config_t buscfg = {};
    buscfg.mosi_io_num = PIN_MOSI;
    buscfg.miso_io_num = -1;
    buscfg.sclk_io_num = PIN_SCK;
    buscfg.quadwp_io_num = -1;
    buscfg.quadhd_io_num = -1;
    buscfg.max_transfer_sz = CHUNK_BYTES + 8;
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t devcfg = {};
    devcfg.clock_speed_hz = 40 * 1000 * 1000;
    devcfg.mode = 0;
    devcfg.spics_io_num = PIN_CS;
    devcfg.queue_size = 2; // 핑퐁 더블 버퍼링을 위해 큐 크기 2 설정
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &devcfg, &spi_lcd));

    for (int i = 0; i < 2; i++) {
        dma_buf[i] = (uint16_t *)heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_32BIT);
        assert(dma_buf[i] != NULL);
    }

    gpio_set_level((gpio_num_t)PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level((gpio_num_t)PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));

    st7789_cmd(0x11); // SLPOUT
    vTaskDelay(pdMS_TO_TICKS(120));

    uint8_t colmod = 0x55; // 16-bit RGB565
    st7789_cmd(0x3A);
    st7789_data(&colmod, 1);

    uint8_t madctl = 0x00;
    st7789_cmd(0x36);
    st7789_data(&madctl, 1);

    st7789_cmd(0x21); // INVON
    st7789_cmd(0x29); // DISPON
}

// 240x240 전체 화면을 핑퐁 DMA로 초고속 렌더링
static void st7789_render_frame_dma(uint8_t frame_tick) {
    uint8_t caset[4] = { 0x00, 0x00, (LCD_W - 1) >> 8, (LCD_W - 1) & 0xFF };
    uint8_t raset[4] = { 0x00, 0x00, (LCD_H - 1) >> 8, (LCD_H - 1) & 0xFF };

    st7789_cmd(0x2A);
    st7789_data(caset, 4);
    st7789_cmd(0x2B);
    st7789_data(raset, 4);
    st7789_cmd(0x2C); // RAMWR 시작

    gpio_set_level((gpio_num_t)PIN_DC, 1);

    int buf_idx = 0;
    bool pending = false;

    uint8_t r5 = (frame_tick >> 3) & 0x1F;
    uint8_t g6 = (frame_tick >> 2) & 0x3F;
    uint8_t b5 = ((frame_tick * 3) >> 3) & 0x1F;
    uint16_t rgb565 = (r5 << 11) | (g6 << 5) | b5;
    uint16_t color_be = __builtin_bswap16(rgb565);
    uint32_t color32 = ((uint32_t)color_be << 16) | color_be;

    for (int y_start = 0; y_start < LCD_H; y_start += CHUNK_LINES) {
        uint32_t *dst32 = (uint32_t *)dma_buf[buf_idx];

        // 16-bit 픽셀 2개씩 묶어 32-bit 워드 단위로 초고속 채우기 (7,200회 반복)
        for (int i = 0; i < (CHUNK_BYTES / 4); i++) {
            dst32[i] = color32;
        }

        if (pending) {
            spi_transaction_t *rtrans;
            spi_device_get_trans_result(spi_lcd, &rtrans, portMAX_DELAY);
        }

        memset(&trans_pool[buf_idx], 0, sizeof(spi_transaction_t));
        trans_pool[buf_idx].length = CHUNK_BYTES * 8;
        trans_pool[buf_idx].tx_buffer = dma_buf[buf_idx];
        spi_device_queue_trans(spi_lcd, &trans_pool[buf_idx], portMAX_DELAY);

        pending = true;
        buf_idx ^= 1; // 0 <-> 1 핑퐁 전환
    }

    if (pending) {
        spi_transaction_t *rtrans;
        spi_device_get_trans_result(spi_lcd, &rtrans, portMAX_DELAY);
    }
}

void setup() {
    Serial.begin(115200);
    st7789_init_fast();
    Serial.println("ST7789 40MHz DMA Ping-Pong Engine Started!");
}

void loop() {
    static uint32_t frame_count = 0;
    static int64_t last_time = 0;
    static uint8_t tick = 0;

    if (last_time == 0) {
        last_time = esp_timer_get_time();
    }

    st7789_render_frame_dma(tick++);
    frame_count++;

    // 1초마다 실제 측정된 FPS를 시리얼 모니터에 출력
    int64_t now = esp_timer_get_time();
    if (now - last_time >= 1000000) {
        float fps = (float)frame_count * 1000000.0f / (float)(now - last_time);
        Serial.printf("Actual Render Speed: %.2f FPS\n", fps);
        frame_count = 0;
        last_time = now;
    }
}