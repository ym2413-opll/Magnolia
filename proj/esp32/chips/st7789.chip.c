#include "wokwi-api.h"
#include <stdlib.h>
#include <string.h>

#define LCD_W 240
#define LCD_H 240
#define RX_CHUNK_SIZE 240

typedef struct {
  pin_t cs;
  pin_t dc;
  pin_t res;
  uint32_t spi;
  buffer_t fb;

  uint8_t cmd;
  uint8_t arg_buf[4];
  uint8_t arg_idx;

  uint16_t x0, x1, y0, y1;
  uint16_t cur_x, cur_y;
  bool high_byte;
  uint8_t hi_val;

  uint8_t rx_buf[RX_CHUNK_SIZE];
  uint8_t row_rgba[LCD_W * 4];
} chip_state_t;

// 현재 상태(DC 핀 레벨 및 명령어)에 맞춰 다음 SPI 수신 청크 크기를 결정
static inline void schedule_next_spi(chip_state_t *chip) {
  if (pin_read(chip->cs) != LOW) return;

  uint32_t next_len = 1;
  if (pin_read(chip->dc) == HIGH && chip->cmd == 0x2C) {
    next_len = RX_CHUNK_SIZE;
  }
  spi_start(chip->spi, chip->rx_buf, next_len);
}

// 수신된 픽셀 바이트 스트림을 행 단위 RGBA 버퍼로 변환 후 프레임버퍼에 일괄 기록
static void process_pixel_stream(chip_state_t *chip, const uint8_t *data, uint32_t count) {
  uint32_t idx = 0;

  while (idx < count) {
    // 1. 이전 청크에서 상위 1바이트만 받아둔 상태 처리
    if (!chip->high_byte) {
      uint16_t rgb565 = ((uint16_t)chip->hi_val << 8) | data[idx++];
      chip->high_byte = true;

      if (chip->cur_x < LCD_W && chip->cur_y < LCD_H) {
        uint8_t rgba[4] = {
          (uint8_t)(((rgb565 >> 11) & 0x1F) * 255 / 31),
          (uint8_t)(((rgb565 >> 5)  & 0x3F) * 255 / 63),
          (uint8_t)((rgb565 & 0x1F) * 255 / 31),
          255
        };
        uint32_t offset = (chip->cur_y * LCD_W + chip->cur_x) * 4;
        buffer_write(chip->fb, offset, rgba, 4);
      }

      chip->cur_x++;
      if (chip->cur_x > chip->x1) {
        chip->cur_x = chip->x0;
        chip->cur_y++;
        if (chip->cur_y > chip->y1) chip->cur_y = chip->y0;
      }
      continue;
    }

    // 2. 현재 행(cur_y)에서 남은 픽셀 수와 수신 버퍼에서 처리 가능한 픽셀 수 계산
    if (chip->cur_x > chip->x1) {
      chip->cur_x = chip->x0;
      chip->cur_y++;
      if (chip->cur_y > chip->y1) chip->cur_y = chip->y0;
    }

    uint32_t rem_bytes = count - idx;
    uint32_t rem_pairs = rem_bytes >> 1;
    if (rem_pairs == 0) {
      // 마지막 홀수 바이트(상위 바이트)만 남은 경우 보존
      chip->hi_val = data[idx++];
      chip->high_byte = false;
      break;
    }

    uint32_t row_span = (chip->x1 >= chip->cur_x) ? (chip->x1 - chip->cur_x + 1) : 1;
    uint32_t batch_px = (rem_pairs < row_span) ? rem_pairs : row_span;

    uint16_t start_x = chip->cur_x;
    uint16_t draw_px = 0;

    for (uint32_t p = 0; p < batch_px; p++) {
      uint8_t hi = data[idx++];
      uint8_t lo = data[idx++];
      if (chip->cur_y < LCD_H && (start_x + p) < LCD_W) {
        uint16_t rgb565 = ((uint16_t)hi << 8) | lo;
        uint32_t roff = p * 4;
        chip->row_rgba[roff + 0] = (uint8_t)(((rgb565 >> 11) & 0x1F) * 255 / 31);
        chip->row_rgba[roff + 1] = (uint8_t)(((rgb565 >> 5)  & 0x3F) * 255 / 63);
        chip->row_rgba[roff + 2] = (uint8_t)((rgb565 & 0x1F) * 255 / 31);
        chip->row_rgba[roff + 3] = 255;
        draw_px++;
      }
    }

    if (draw_px > 0) {
      uint32_t fb_offset = (chip->cur_y * LCD_W + start_x) * 4;
      buffer_write(chip->fb, fb_offset, chip->row_rgba, draw_px * 4);
    }

    chip->cur_x += batch_px;
    if (chip->cur_x > chip->x1) {
      chip->cur_x = chip->x0;
      chip->cur_y++;
      if (chip->cur_y > chip->y1) chip->cur_y = chip->y0;
    }
  }
}

static void on_spi_done(void *user_data, uint8_t *buffer, uint32_t count) {
  chip_state_t *chip = (chip_state_t *)user_data;

  if (count > 0) {
    if (pin_read(chip->dc) == LOW) {
      chip->cmd = buffer[0];
      chip->arg_idx = 0;
      chip->high_byte = true;
    } else {
      if (chip->cmd == 0x2A) {
        for (uint32_t i = 0; i < count && chip->arg_idx < 4; i++) {
          chip->arg_buf[chip->arg_idx++] = buffer[i];
        }
        if (chip->arg_idx == 4) {
          chip->x0 = ((uint16_t)chip->arg_buf[0] << 8) | chip->arg_buf[1];
          chip->x1 = ((uint16_t)chip->arg_buf[2] << 8) | chip->arg_buf[3];
          chip->cur_x = chip->x0;
        }
      } else if (chip->cmd == 0x2B) {
        for (uint32_t i = 0; i < count && chip->arg_idx < 4; i++) {
          chip->arg_buf[chip->arg_idx++] = buffer[i];
        }
        if (chip->arg_idx == 4) {
          chip->y0 = ((uint16_t)chip->arg_buf[0] << 8) | chip->arg_buf[1];
          chip->y1 = ((uint16_t)chip->arg_buf[2] << 8) | chip->arg_buf[3];
          chip->cur_y = chip->y0;
        }
      } else if (chip->cmd == 0x2C) {
        process_pixel_stream(chip, buffer, count);
      }
    }
  }

  schedule_next_spi(chip);
}

static void on_cs_change(void *user_data, pin_t pin, uint32_t value) {
  chip_state_t *chip = (chip_state_t *)user_data;
  if (value == LOW) {
    schedule_next_spi(chip);
  } else {
    // CS가 HIGH로 올라가면 진행 중이던 부분 청크를 플러시하기 위해 spi_stop 호출
    spi_stop(chip->spi);
  }
}

static void on_dc_change(void *user_data, pin_t pin, uint32_t value) {
  chip_state_t *chip = (chip_state_t *)user_data;
  if (pin_read(chip->cs) == LOW) {
    // DC 레벨 전환 시(명령어 <-> 데이터) 진행 중이던 SPI 수신 버퍼를 즉시 정지 후 재스케줄링
    spi_stop(chip->spi);
    schedule_next_spi(chip);
  }
}

void chip_init(void) {
  chip_state_t *chip = calloc(1, sizeof(chip_state_t));
  chip->cs  = pin_init("CS", INPUT_PULLUP);
  chip->dc  = pin_init("DC", INPUT);
  chip->res = pin_init("RST", INPUT_PULLUP);

  uint32_t w, h;
  chip->fb = framebuffer_init(&w, &h);

  const pin_watch_config_t cs_watch = {
    .edge = BOTH,
    .pin_change = on_cs_change,
    .user_data = chip,
  };
  pin_watch(chip->cs, &cs_watch);

  const pin_watch_config_t dc_watch = {
    .edge = BOTH,
    .pin_change = on_dc_change,
    .user_data = chip,
  };
  pin_watch(chip->dc, &dc_watch);

  const spi_config_t spi_cfg = {
    .sck = pin_init("SCK", INPUT),
    .mosi = pin_init("MOSI", INPUT),
    .miso = NO_PIN,
    .mode = 0,
    .done = on_spi_done,
    .user_data = chip,
  };
  chip->spi = spi_init(&spi_cfg);
}