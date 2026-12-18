/*
 * Si4463 Radio Library for ESP-IDF
 * Ported from AVR/Arduino library by Zak Kemble
 * Original: http://blog.zakkemble.co.uk/si4463-radio-library-avr-arduino/
 * Original License: GNU GPL v3
 */

#ifndef SI446X_H_
#define SI446X_H_

#include <stdint.h>
#include "si446x_config.h"

#define SI446X_MAX_PACKET_LEN   63  ///< Each 64-byte FIFO also contains a length byte
#define SI446X_RSSI_INVALID     INT16_MIN
#define SI446X_DEFAULT_SYNC_WORD 0xB42B ///< Property order, high byte first
#define SI446X_MAX_TX_POWER     127 ///< Maximum TX power (+20dBm/100mW)

#define SI446X_WUT_RUN  1 ///< Wake the microcontroller when the WUT expires
#define SI446X_WUT_BATT 2 ///< Take a battery measurement when the WUT expires
#define SI446X_WUT_RX   4 ///< Go into RX mode for LDC time

#define SI446X_GPIO_PULL_EN     0x40
#define SI446X_GPIO_PULL_DIS    0x00
#define SI446X_NIRQ_PULL_EN     0x40
#define SI446X_NIRQ_PULL_DIS    0x00
#define SI446X_SDO_PULL_EN      0x40
#define SI446X_SDO_PULL_DIS     0x00
#define SI446X_PIN_PULL_EN      0x40
#define SI446X_PIN_PULL_DIS     0x00

#define SI446X_GPIO_DRV_HIGH        0x00
#define SI446X_GPIO_DRV_MED_HIGH    0x20
#define SI446X_GPIO_DRV_MED_LOW     0x40
#define SI446X_GPIO_DRV_LOW         0x60

#define SI446X_PROP_GROUP_GLOBAL        0x00
#define SI446X_PROP_GROUP_INT           0x01
#define SI446X_PROP_GROUP_FRR           0x02
#define SI446X_PROP_GROUP_PREAMBLE      0x10
#define SI446X_PROP_GROUP_SYNC          0x11
#define SI446X_PROP_GROUP_PKT           0x12
#define SI446X_PROP_GROUP_MODEM         0x20
#define SI446X_PROP_GROUP_MODEM_CHFLT   0x21
#define SI446X_PROP_GROUP_PA            0x22
#define SI446X_PROP_GROUP_SYNTH         0x23
#define SI446X_PROP_GROUP_MATCH         0x30
#define SI446X_PROP_GROUP_FREQ_CONTROL  0x40
#define SI446X_PROP_GROUP_RX_HOP        0x50
#define SI446X_PROP_GROUP_PTI           0xF0

/**
 * @brief GPIO pin modes
 */
typedef enum {
    SI446X_GPIO_MODE_DONOTHING      = 0x00,
    SI446X_GPIO_MODE_TRISTATE       = 0x01,
    SI446X_GPIO_MODE_DRIVE0         = 0x02,
    SI446X_GPIO_MODE_DRIVE1         = 0x03,
    SI446X_GPIO_MODE_INPUT          = 0x04,
    SI446X_GPIO_MODE_32K_CLK        = 0x05,
    SI446X_GPIO_MODE_BOOT_CLK       = 0x06,
    SI446X_GPIO_MODE_DIV_CLK        = 0x07,
    SI446X_GPIO_MODE_CTS            = 0x08,
    SI446X_GPIO_MODE_INV_CTS        = 0x09,
    SI446X_GPIO_MODE_CMD_OVERLAP    = 0x0A,
    SI446X_GPIO_MODE_SDO            = 0x0B,
    SI446X_GPIO_MODE_POR            = 0x0C,
    SI446X_GPIO_MODE_CAL_WUT        = 0x0D,
    SI446X_GPIO_MODE_WUT            = 0x0E,
    SI446X_GPIO_MODE_EN_PA          = 0x0F,
    SI446X_GPIO_MODE_TX_DATA_CLK    = 0x10,
    SI446X_GPIO_MODE_RX_DATA_CLK    = 0x11,
    SI446X_GPIO_MODE_EN_LNA         = 0x12,
    SI446X_GPIO_MODE_TX_DATA        = 0x13,
    SI446X_GPIO_MODE_RX_DATA        = 0x14,
    SI446X_GPIO_MODE_RX_RAW_DATA    = 0x15,
    SI446X_GPIO_MODE_ANTENNA_1_SW   = 0x16,
    SI446X_GPIO_MODE_ANTENNA_2_SW   = 0x17,
    SI446X_GPIO_MODE_VALID_PREAMBLE = 0x18,
    SI446X_GPIO_MODE_INVALID_PREAMBLE = 0x19,
    SI446X_GPIO_MODE_SYNC_WORD_DETECT = 0x1A,
    SI446X_GPIO_MODE_CCA            = 0x1B,
    SI446X_GPIO_MODE_IN_SLEEP       = 0x1C,
    SI446X_GPIO_MODE_PKT_TRACE      = 0x1D,
    SI446X_GPIO_MODE_TX_RX_DATA_CLK = 0x1F,
    SI446X_GPIO_MODE_TX_STATE       = 0x20,
    SI446X_GPIO_MODE_RX_STATE       = 0x21,
    SI446X_GPIO_MODE_RX_FIFO_FULL   = 0x22,
    SI446X_GPIO_MODE_TX_FIFO_EMPTY  = 0x23,
    SI446X_GPIO_MODE_LOW_BATT       = 0x24,
    SI446X_GPIO_MODE_CCA_LATCH      = 0x25,
    SI446X_GPIO_MODE_HOPPED         = 0x26,
    SI446X_GPIO_MODE_HOP_TABLE_WRAP = 0x27
} si446x_gpio_mode_t;

/**
 * @brief NIRQ pin modes
 */
typedef enum {
    SI446X_NIRQ_MODE_DONOTHING  = 0x00,
    SI446X_NIRQ_MODE_TRISTATE   = 0x01,
    SI446X_NIRQ_MODE_DRIVE0     = 0x02,
    SI446X_NIRQ_MODE_DRIVE1     = 0x03,
    SI446X_NIRQ_MODE_INPUT      = 0x04,
    SI446X_NIRQ_MODE_DIV_CLK    = 0x07,
    SI446X_NIRQ_MODE_CTS        = 0x08,
    SI446X_NIRQ_MODE_SDO        = 0x0B,
    SI446X_NIRQ_MODE_POR        = 0x0C,
    SI446X_NIRQ_MODE_EN_PA      = 0x0F,
    SI446X_NIRQ_MODE_TX_DATA_CLK    = 0x10,
    SI446X_NIRQ_MODE_RX_DATA_CLK    = 0x11,
    SI446X_NIRQ_MODE_EN_LNA         = 0x12,
    SI446X_NIRQ_MODE_TX_DATA        = 0x13,
    SI446X_NIRQ_MODE_RX_DATA        = 0x14,
    SI446X_NIRQ_MODE_RX_RAW_DATA    = 0x15,
    SI446X_NIRQ_MODE_ANTENNA_1_SW   = 0x16,
    SI446X_NIRQ_MODE_ANTENNA_2_SW   = 0x17,
    SI446X_NIRQ_MODE_VALID_PREAMBLE = 0x18,
    SI446X_NIRQ_MODE_INVALID_PREAMBLE = 0x19,
    SI446X_NIRQ_MODE_SYNC_WORD_DETECT = 0x1A,
    SI446X_NIRQ_MODE_CCA        = 0x1B,
    SI446X_NIRQ_MODE_PKT_TRACE  = 0x1D,
    SI446X_NIRQ_MODE_TX_RX_DATA_CLK = 0x1F,
    SI446X_NIRQ_MODE_NIRQ       = 0x27
} si446x_nirq_mode_t;

/**
 * @brief SDO pin modes
 */
typedef enum {
    SI446X_SDO_MODE_DONOTHING   = 0x00,
    SI446X_SDO_MODE_TRISTATE    = 0x01,
    SI446X_SDO_MODE_DRIVE0      = 0x02,
    SI446X_SDO_MODE_DRIVE1      = 0x03,
    SI446X_SDO_MODE_INPUT       = 0x04,
    SI446X_SDO_MODE_32K_CLK     = 0x05,
    SI446X_SDO_MODE_DIV_CLK     = 0x07,
    SI446X_SDO_MODE_CTS         = 0x08,
    SI446X_SDO_MODE_SDO         = 0x0B,
    SI446X_SDO_MODE_POR         = 0x0C,
    SI446X_SDO_MODE_WUT         = 0x0E,
    SI446X_SDO_MODE_EN_PA       = 0x0F,
    SI446X_SDO_MODE_TX_DATA_CLK     = 0x10,
    SI446X_SDO_MODE_RX_DATA_CLK     = 0x11,
    SI446X_SDO_MODE_EN_LNA          = 0x12,
    SI446X_SDO_MODE_TX_DATA         = 0x13,
    SI446X_SDO_MODE_RX_DATA         = 0x14,
    SI446X_SDO_MODE_RX_RAW_DATA     = 0x15,
    SI446X_SDO_MODE_ANTENNA_1_SW    = 0x16,
    SI446X_SDO_MODE_ANTENNA_2_SW    = 0x17,
    SI446X_SDO_MODE_VALID_PREAMBLE  = 0x18,
    SI446X_SDO_MODE_INVALID_PREAMBLE = 0x19,
    SI446X_SDO_MODE_SYNC_WORD_DETECT = 0x1A,
    SI446X_SDO_MODE_CCA         = 0x1B,
} si446x_sdo_mode_t;

/**
 * @brief Chip info structure
 */
typedef struct {
    uint8_t chipRev;
    uint16_t part;
    uint8_t partBuild;
    uint16_t id;
    uint8_t customer;
    uint8_t romId;
    uint8_t revExternal;
    uint8_t revBranch;
    uint8_t revInternal;
    uint16_t patch;
    uint8_t func;
} si446x_info_t;

/**
 * @brief GPIO identifiers
 */
typedef enum {
    SI446X_GPIO0 = 0,
    SI446X_GPIO1 = 1,
    SI446X_GPIO2 = 2,
    SI446X_GPIO3 = 3,
    SI446X_NIRQ  = 4,
    SI446X_SDO   = 5
} si446x_gpio_t;

/**
 * @brief Radio states
 */
typedef enum {
    SI446X_STATE_NOCHANGE   = 0x00,
    SI446X_STATE_SLEEP      = 0x01,
    SI446X_STATE_SPI_ACTIVE = 0x02,
    SI446X_STATE_READY      = 0x03,
    SI446X_STATE_READY2     = 0x04,
    SI446X_STATE_TX_TUNE    = 0x05,
    SI446X_STATE_RX_TUNE    = 0x06,
    SI446X_STATE_TX         = 0x07,
    SI446X_STATE_RX         = 0x08
} si446x_state_t;

#define SI446X_CBS_SENT     (1 << (5 + 8))  ///< Enable/disable packet sent callback
#define SI446X_CBS_RXBEGIN  (1 << 0)        ///< Enable/disable packet receive begin callback

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the Si446x radio
 *
 * @param config Hardware configuration (SPI pins, SDN, IRQ, callbacks, etc.)
 * @return Handle on success, NULL on failure
 */
si446x_handle_t Si446x_init(const si446x_config_t *config);

/**
 * @brief De-initialize and free a device handle after stopping all callers
 */
void Si446x_deinit(si446x_handle_t dev);

/**
 * @brief Get chip info. Returns 1 on success, 0 on error.
 */
uint8_t Si446x_getInfo(si446x_handle_t dev, si446x_info_t *info);

/**
 * @brief Get current RSSI in RX mode, or SI446X_RSSI_INVALID on error.
 */
int16_t Si446x_getRSSI(si446x_handle_t dev);

/**
 * @brief Set transmit power (0-127)
 */
void Si446x_setTxPower(si446x_handle_t dev, uint8_t pwr);

/**
 * @brief Enable or disable callbacks
 */
uint8_t Si446x_setupCallback(si446x_handle_t dev, uint16_t callbacks, uint8_t state);

/**
 * @brief Stop reception and set framing and sync. Call Si446x_RX afterwards.
 * @param fixed_len 0 for a one-byte length prefix, 1..63 for an exact length.
 * @param sync_word Two sync bytes in property order (high byte first).
 * @return 1 on success. Reapply on I/O failure before resuming TX/RX.
 */
uint8_t Si446x_setPacketProfile(si446x_handle_t dev, uint8_t fixed_len, uint16_t sync_word);

// Si4464 datasheet rev 1.4, table 14. Use /16 in the 235–239 MHz overlap.
static inline uint8_t Si446x_frequencyDivider(uint32_t hz)
{
    if (hz >= 119000000 && hz <= 159000000) return 24;
    if (hz >= 177000000 && hz <= 239000000) return 16;
    if (hz >  239000000 && hz <= 319000000) return 12;
    if (hz >= 353000000 && hz <= 479000000) return 8;
    if (hz >= 705000000 && hz <= 960000000) return 4;
    return 0;
}

/**
 * @brief Program an absolute carrier for the station's 30 MHz OOK and 2FSK profiles.
 * Hardware channel offsets are disabled. Pass channel 0 to RX/TX afterwards.
 * Returns 0 on unsupported frequency, busy radio or I/O error.
 */
uint8_t Si446x_setFrequency(si446x_handle_t dev, uint32_t hz);

/**
 * @brief Read payload bytes during cb_rxcomplete. Returns 1 on success, 0 on error.
 */
uint8_t Si446x_read(si446x_handle_t dev, void *buff, uint8_t len);

/**
 * @brief Submit a packet of 1..SI446X_MAX_PACKET_LEN bytes.
 * @return 1 when submitted, 0 on invalid arguments, busy or transport failure.
 * Poll Si446x_SERVICE until cb_sent confirms transmission or an error occurs.
 */
uint8_t Si446x_TX(si446x_handle_t dev, const void *packet, uint8_t len, uint8_t channel, si446x_state_t onTxFinish);

/**
 * @brief Arm reception of one packet. Returns 1 on success, 0 on error or busy.
 */
uint8_t Si446x_RX(si446x_handle_t dev, uint8_t channel);

/**
 * @brief Set low battery voltage alarm threshold (mV)
 */
void Si446x_setLowBatt(si446x_handle_t dev, uint16_t voltage);

/**
 * @brief Configure wake up timer
 */
void Si446x_setupWUT(si446x_handle_t dev, uint8_t r, uint16_t m, uint8_t ldc, uint8_t config);

/**
 * @brief Disable wake up timer
 */
void Si446x_disableWUT(si446x_handle_t dev);

/**
 * @brief Enter sleep mode
 * @return 0 on failure, 1 on success
 */
uint8_t Si446x_sleep(si446x_handle_t dev);

/**
 * @brief Get current radio state, or SI446X_STATE_NOCHANGE on error.
 */
si446x_state_t Si446x_getState(si446x_handle_t dev);

/**
 * @brief Read GPIO ADC value (0-2048, 2048 = 3.6V)
 */
uint16_t Si446x_adc_gpio(si446x_handle_t dev, uint8_t pin);

/**
 * @brief Read supply voltage in mV
 */
uint16_t Si446x_adc_battery(si446x_handle_t dev);

/**
 * @brief Read temperature in Celsius
 */
float Si446x_adc_temperature(si446x_handle_t dev);

/**
 * @brief Configure a GPIO/NIRQ/SDO pin on the Si446x
 */
void Si446x_writeGPIO(si446x_handle_t dev, si446x_gpio_t pin, uint8_t value);

/**
 * @brief Read GPIO states (4 bits, one per GPIO)
 */
uint8_t Si446x_readGPIO(si446x_handle_t dev);

/**
 * @brief Dump properties of a group
 */
uint8_t Si446x_dump(si446x_handle_t dev, void *buff, uint8_t group);

/**
 * @brief Poll from task context. Callbacks run synchronously under a recursive lock.
 * @return 1 on success (including idle or invalid-packet callbacks), 0 on
 * transport, chip or TX completion errors. Re-arm RX after an error.
 */
uint8_t Si446x_SERVICE(si446x_handle_t dev);

#ifdef __cplusplus
}
#endif

#endif /* SI446X_H_ */
