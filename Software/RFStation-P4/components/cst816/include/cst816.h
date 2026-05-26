/*
 * CST816 Capacitive Touch Controller Driver for ESP-IDF
 * Uses hardware I2C driver
 */

#ifndef CST816_H_
#define CST816_H_

#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"

#define CST816_I2C_ADDR     0x15    ///< 7-bit I2C address

/* Registers */
#define CST816_REG_GESTURE      0x01
#define CST816_REG_FINGER_NUM   0x02
#define CST816_REG_XPOS_H       0x03
#define CST816_REG_XPOS_L       0x04
#define CST816_REG_YPOS_H       0x05
#define CST816_REG_YPOS_L       0x06
#define CST816_REG_CHIP_ID      0xA7
#define CST816_REG_FW_VER       0xA9
#define CST816_REG_AUTO_SLEEP   0xFE

/* Gesture IDs */
typedef enum {
    CST816_GESTURE_NONE        = 0x00,
    CST816_GESTURE_SLIDE_UP    = 0x01,
    CST816_GESTURE_SLIDE_DOWN  = 0x02,
    CST816_GESTURE_SLIDE_LEFT  = 0x03,
    CST816_GESTURE_SLIDE_RIGHT = 0x04,
    CST816_GESTURE_SINGLE_CLICK = 0x05,
    CST816_GESTURE_DOUBLE_CLICK = 0x0B,
    CST816_GESTURE_LONG_PRESS  = 0x0C,
} cst816_gesture_t;

/**
 * @brief Touch data structure
 */
typedef struct {
    bool touched;               ///< true if touch detected
    uint16_t x;                 ///< X coordinate
    uint16_t y;                 ///< Y coordinate
    cst816_gesture_t gesture;   ///< Gesture ID
} cst816_touch_t;

/**
 * @brief Hardware configuration
 */
typedef struct {
    i2c_port_num_t i2c_port;   ///< I2C port number (I2C_NUM_0 or I2C_NUM_1)
    int pin_sda;                ///< SDA GPIO
    int pin_scl;                ///< SCL GPIO
    int pin_rst;                ///< Reset GPIO (-1 if not connected)
    int pin_int;                ///< Interrupt GPIO (-1 if not connected)
    uint32_t i2c_speed_hz;      ///< I2C clock speed (default 400000)
} cst816_config_t;

/**
 * @brief CST816 device handle
 */
typedef struct {
    i2c_master_bus_handle_t bus_handle;
    i2c_master_dev_handle_t dev_handle;
    int pin_rst;
    int pin_int;
    bool bus_created;           ///< true if we created the I2C bus (need to free)
} cst816_handle_t;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the CST816 touch controller
 *
 * @param handle    Pointer to handle (will be filled)
 * @param config    Hardware configuration
 * @return ESP_OK on success
 */
esp_err_t cst816_init(cst816_handle_t *handle, const cst816_config_t *config);

/**
 * @brief Read touch data
 *
 * @param handle    Device handle
 * @param touch     Pointer to touch data (will be filled)
 * @return ESP_OK on success
 */
esp_err_t cst816_read(cst816_handle_t *handle, cst816_touch_t *touch);

/**
 * @brief Read chip ID
 *
 * @param handle    Device handle
 * @param chip_id   Pointer to chip ID (will be filled)
 * @return ESP_OK on success
 */
esp_err_t cst816_get_chip_id(cst816_handle_t *handle, uint8_t *chip_id);

/**
 * @brief Read firmware version
 *
 * @param handle    Device handle
 * @param fw_ver    Pointer to firmware version (will be filled)
 * @return ESP_OK on success
 */
esp_err_t cst816_get_fw_version(cst816_handle_t *handle, uint8_t *fw_ver);

#ifdef __cplusplus
}
#endif

#endif /* CST816_H_ */
