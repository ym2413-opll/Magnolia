#include "hal/hal_color.h"

#include "driver/i2c_master.h"

#define TCS34725_ADDR        0x29
#define TCS34725_PIN_SDA     9
#define TCS34725_PIN_SCL     11
#define TCS34725_CMD_BIT     0x80
#define TCS34725_REG_ENABLE  0x00
#define TCS34725_REG_ATIME   0x01
#define TCS34725_REG_CONTROL 0x0F
#define TCS34725_REG_CDATAL  0x14

static i2c_master_bus_handle_t i2c_bus = NULL;
static i2c_master_dev_handle_t tcs_dev = NULL;

static bool tcs_write_u8(uint8_t reg, uint8_t val) {
    uint8_t buf[2] = { (uint8_t)(TCS34725_CMD_BIT | reg), val };
    return i2c_master_transmit(tcs_dev, buf, sizeof(buf), 100) == ESP_OK;
}

bool rose_color_init(void) {
    if (tcs_dev != NULL) {
        return true;
    }

    i2c_master_bus_config_t bus_cfg = {0};
    bus_cfg.i2c_port = I2C_NUM_0;
    bus_cfg.sda_io_num = (gpio_num_t)TCS34725_PIN_SDA;
    bus_cfg.scl_io_num = (gpio_num_t)TCS34725_PIN_SCL;
    bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_cfg.glitch_ignore_cnt = 7;
    bus_cfg.flags.enable_internal_pullup = true;

    if (i2c_new_master_bus(&bus_cfg, &i2c_bus) != ESP_OK) {
        return false;
    }

    i2c_device_config_t dev_cfg = {0};
    dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_cfg.device_address = TCS34725_ADDR;
    dev_cfg.scl_speed_hz = 100000;

    if (i2c_master_bus_add_device(i2c_bus, &dev_cfg, &tcs_dev) != ESP_OK) {
        return false;
    }

    if (!tcs_write_u8(TCS34725_REG_ENABLE, 0x03)) return false;  /* PON + AEN */
    if (!tcs_write_u8(TCS34725_REG_ATIME, 0xEB)) return false;   /* ~50ms integration */
    if (!tcs_write_u8(TCS34725_REG_CONTROL, 0x01)) return false; /* 4x gain */
    return true;
}

bool rose_color_read_raw(rose_color_raw_t *out) {
    if (out == NULL || tcs_dev == NULL) {
        return false;
    }
    uint8_t cmd = (uint8_t)(TCS34725_CMD_BIT | 0x20 | TCS34725_REG_CDATAL); /* auto-increment */
    uint8_t raw[8] = {0};
    if (i2c_master_transmit_receive(tcs_dev, &cmd, 1, raw, sizeof(raw), 100) != ESP_OK) {
        return false;
    }
    out->c = (uint16_t)(raw[0] | ((uint16_t)raw[1] << 8));
    out->r = (uint16_t)(raw[2] | ((uint16_t)raw[3] << 8));
    out->g = (uint16_t)(raw[4] | ((uint16_t)raw[5] << 8));
    out->b = (uint16_t)(raw[6] | ((uint16_t)raw[7] << 8));
    return true;
}

bool rose_color_read_rgb8(rose_color_rgb8_t *out) {
    rose_color_raw_t raw;
    if (out == NULL || !rose_color_read_raw(&raw)) {
        return false;
    }
    if (raw.c == 0) {
        out->r = 0;
        out->g = 0;
        out->b = 0;
        return true;
    }
    uint32_t r = ((uint32_t)raw.r * 255U) / raw.c;
    uint32_t g = ((uint32_t)raw.g * 255U) / raw.c;
    uint32_t b = ((uint32_t)raw.b * 255U) / raw.c;
    out->r = (uint8_t)(r > 255U ? 255U : r);
    out->g = (uint8_t)(g > 255U ? 255U : g);
    out->b = (uint8_t)(b > 255U ? 255U : b);
    return true;
}
