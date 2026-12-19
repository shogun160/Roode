/**
 * @file  VL53L1X_i2ccoms.h
 * @brief I2C implementation of the VL53L1X_ULD platform layer on top of the ESPHome I2C bus.
 *
 * Replaces the Arduino Wire implementation of VL53L1X_ULD 1.2.3 (BSD 3-Clause, rneurink, see
 * LICENSE_VL53L1X_ULD), so the driver works with any ESPHome framework (Arduino and ESP-IDF) and
 * reports real bus errors instead of always returning success.
 */

#ifndef _VL53L1X_I2CCOMS_H_
#define _VL53L1X_I2CCOMS_H_

#include "vl53l1_types.h"
#include "esphome/components/i2c/i2c_bus.h"

/** @brief Sets the ESPHome I2C bus used for all transfers. Must be called before the first transfer. */
void i2c_set_bus(esphome::i2c::I2CBus *bus);

#ifdef __cplusplus
extern "C" {
#endif

int8_t i2c_write_multi(uint8_t deviceAddress, uint16_t registerAddress, uint8_t *pdata, uint32_t count);
int8_t i2c_read_multi(uint8_t deviceAddress, uint16_t registerAddress, uint8_t *pdata, uint32_t count);
int8_t i2c_write_byte(uint8_t deviceAddress, uint16_t registerAddress, uint8_t data);
int8_t i2c_write_word(uint8_t deviceAddress, uint16_t registerAddress, uint16_t data);
int8_t i2c_write_Dword(uint8_t deviceAddress, uint16_t registerAddress, uint32_t data);
int8_t i2c_read_byte(uint8_t deviceAddress, uint16_t registerAddress, uint8_t *pdata);
int8_t i2c_read_word(uint8_t deviceAddress, uint16_t registerAddress, uint16_t *pdata);
int8_t i2c_read_Dword(uint8_t deviceAddress, uint16_t registerAddress, uint32_t *pdata);

#ifdef __cplusplus
}
#endif

#endif
