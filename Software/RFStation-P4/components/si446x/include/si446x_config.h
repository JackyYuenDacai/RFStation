/*
 * Si4463 Radio Library for ESP-IDF
 * Ported from AVR/Arduino library by Zak Kemble
 * Original: http://blog.zakkemble.co.uk/si4463-radio-library-avr-arduino/
 * Original License: GNU GPL v3
 */

#ifndef SI446X_CONFIG_H_
#define SI446X_CONFIG_H_

#include <stddef.h>
#include <stdint.h>
#include "driver/spi_master.h"
#include "driver/gpio.h"

/* Forward declaration — allows callbacks to reference the handle type */
struct si446x_dev_s;
typedef struct si446x_dev_s *si446x_handle_t;

/**
 * @brief Si446x hardware configuration
 */
typedef struct {
    spi_host_device_t spi_host;     ///< SPI host (SPI2_HOST or SPI3_HOST)
    int pin_mosi;                   ///< MOSI GPIO pin
    int pin_miso;                   ///< MISO GPIO pin
    int pin_sclk;                   ///< SCLK GPIO pin
    int pin_cs;                     ///< CS GPIO pin
    int pin_sdn;                    ///< SDN (Shutdown) GPIO pin, -1 if not used
    int pin_irq;                    ///< IRQ (NIRQ) GPIO pin, -1 if not used
    int spi_clock_speed_hz;         ///< SPI clock speed in Hz (max 10 MHz)

    /* Callbacks — all optional; set to NULL to disable */
    void (*cb_rxcomplete)(si446x_handle_t dev, uint8_t length, int16_t rssi, void *user_data);
    void (*cb_rxinvalid )(si446x_handle_t dev, int16_t rssi,             void *user_data);
    void (*cb_sent      )(si446x_handle_t dev,                           void *user_data);
    void (*cb_rxbegin   )(si446x_handle_t dev, int16_t rssi,             void *user_data);
    void (*cb_wut       )(si446x_handle_t dev,                           void *user_data);
    void (*cb_lowbatt   )(si446x_handle_t dev,                           void *user_data);
    void (*cb_cmdtimeout)(si446x_handle_t dev,                           void *user_data);

    void *user_data;                ///< Passed as-is to every callback

    /**
     * @brief Pointer to WDS-generated radio config array (RADIO_CONFIGURATION_DATA_ARRAY).
     * Set to NULL to use the default config compiled into the library (radio_config.h).
     */
    const uint8_t *rf_config;
    size_t rf_config_size;          ///< Required for custom profiles, including the zero terminator
} si446x_config_t;

// If other tasks communicate with SPI devices while inside an interrupt then set this to 1
#define SI446X_INT_SPI_COMMS    0

// ADC Conversion time (1-15, 10-12 recommended)
#define SI446X_ADC_SPEED        10

// Mode to enter when radio is idle
#define SI446X_IDLE_MODE        SI446X_STATE_READY

// Enable interrupt-driven operation (1 = use IRQ pin, 0 = polling)
#define SI446X_INTERRUPTS       0

// Enable address matching (experimental, not recommended)
#define SI446X_ENABLE_ADDRMATCHING  0

#endif /* SI446X_CONFIG_H_ */
