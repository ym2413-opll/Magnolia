#include "wokwi-api.h"

// Color inputs represent relative incident light. This model implements the
// RGBC polling interface; the LED, wait sequencer, and interrupts are omitted.
enum {
  ENABLE = 0x00, ATIME = 0x01, WTIME = 0x03, CONTROL = 0x0f,
  ID = 0x12, STATUS = 0x13, CLEAR_LOW = 0x14, RED_LOW = 0x16,
  GREEN_LOW = 0x18, BLUE_LOW = 0x1a
};

static uint8_t registers[32];
static uint8_t cursor;
static uint8_t latched_high;
static bool high_latched;
static bool expect_command;
static bool increment;
static uint32_t red_attr, green_attr, blue_attr;
static timer_t integration_timer;
static const uint32_t gains[4] = { 1, 4, 16, 60 };

static uint32_t minimum(uint32_t a, uint32_t b) {
  return a < b ? a : b;
}

static void save_channel(uint32_t reg, uint32_t value, uint32_t scale,
                         uint32_t saturation) {
  uint32_t count = minimum(value * scale / 4, saturation);
  registers[reg] = count & 0xff;
  registers[reg + 1] = count >> 8;
}

static void finish_sample(void *user_data) {
  uint32_t cycles = 256 - registers[ATIME];
  uint32_t scale = cycles * gains[registers[CONTROL] & 3];
  uint32_t saturation = minimum(65535, cycles * 1024);
  uint32_t red = minimum(attr_read(red_attr), 255);
  uint32_t green = minimum(attr_read(green_attr), 255);
  uint32_t blue = minimum(attr_read(blue_attr), 255);
  save_channel(CLEAR_LOW, red + green + blue, scale, saturation);
  save_channel(RED_LOW, red, scale, saturation);
  save_channel(GREEN_LOW, green, scale, saturation);
  save_channel(BLUE_LOW, blue, scale, saturation);
  registers[STATUS] = 1;
}

static void restart_integration(void) {
  timer_stop(integration_timer);
  registers[STATUS] = 0;
  if ((registers[ENABLE] & 3) == 3) {
    timer_start(integration_timer, (256 - registers[ATIME]) * 2400, true);
  }
}

static bool connect_bus(void *user_data, uint32_t address, bool read) {
  expect_command = !read;
  return address == 0x29;
}

static bool write_byte(void *user_data, uint8_t value) {
  if (expect_command) {
    if (!(value & 0x80)) return false;
    expect_command = false;
    cursor = value & 0x1f;
    high_latched = false;
    increment = (value & 0x60) == 0x20;
    return true;
  }

  if (cursor < ID) {
    uint32_t previous = registers[cursor];
    registers[cursor] = value;
    if ((cursor == ATIME && previous != value) ||
        (cursor == ENABLE && ((previous ^ value) & 3))) {
      restart_integration();
    }
  }
  if (increment) cursor = (cursor + 1) & 0x1f;
  return true;
}

static uint8_t read_byte(void *user_data) {
  uint32_t value = registers[cursor];
  if (cursor >= CLEAR_LOW && cursor <= BLUE_LOW + 1) {
    // Latch each high byte when its low byte is read, including SMBus word reads.
    if ((cursor & 1) == 0) {
      latched_high = registers[cursor + 1];
      high_latched = true;
    } else if (high_latched) {
      value = latched_high;
      high_latched = false;
    }
    cursor = (cursor + 1) & 0x1f;
  } else if (increment) {
    cursor = (cursor + 1) & 0x1f;
  }
  return value;
}

void chip_init(void) {
  registers[ID] = 0x44;
  registers[ATIME] = 0xff;
  registers[WTIME] = 0xff;
  red_attr = attr_init("red", 31);
  green_attr = attr_init("green", 30);
  blue_attr = attr_init("blue", 51);
  const timer_config_t timer = { .callback = finish_sample };
  integration_timer = timer_init(&timer);
  const i2c_config_t bus = {
    .address = 0x29,
    .scl = pin_init("SCL", INPUT_PULLUP),
    .sda = pin_init("SDA", INPUT_PULLUP),
    .connect = connect_bus, .read = read_byte, .write = write_byte
  };
  i2c_init(&bus);
}
