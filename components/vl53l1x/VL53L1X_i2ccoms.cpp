#include "VL53L1X_i2ccoms.h"
#include "vl53l1_error_codes.h"

// ESPHome I2C bus implementation of the VL53L1X_ULD platform layer (replaces Arduino Wire).
// The ULD API passes 8-bit addresses (default 0x52); the ESPHome bus expects 7-bit ones.
// Register addresses are 16 bit, big endian. The ULD API transfers at most 17 bytes at once.

static constexpr size_t REGISTER_SIZE = 2;
static constexpr size_t MAX_DATA_SIZE = 64;

static esphome::i2c::I2CBus *i2c_bus = nullptr;

void i2c_set_bus(esphome::i2c::I2CBus *bus) { i2c_bus = bus; }

static inline uint8_t to_7bit(uint8_t deviceAddress) { return (deviceAddress >> 1) & 0x7F; }

int8_t i2c_write_multi(uint8_t deviceAddress, uint16_t registerAddress, uint8_t *pdata, uint32_t count) {
  if (i2c_bus == nullptr || count > MAX_DATA_SIZE) {
    return VL53L1_ERROR_CONTROL_INTERFACE;
  }
  uint8_t buffer[REGISTER_SIZE + MAX_DATA_SIZE];
  buffer[0] = registerAddress >> 8;
  buffer[1] = registerAddress & 0xFF;
  if (count > 0) {
    memcpy(buffer + REGISTER_SIZE, pdata, count);
  }
  auto err = i2c_bus->write_readv(to_7bit(deviceAddress), buffer, REGISTER_SIZE + count, nullptr, 0);
  return err == esphome::i2c::ERROR_OK ? VL53L1_ERROR_NONE : VL53L1_ERROR_CONTROL_INTERFACE;
}

int8_t i2c_read_multi(uint8_t deviceAddress, uint16_t registerAddress, uint8_t *pdata, uint32_t count) {
  if (i2c_bus == nullptr) {
    return VL53L1_ERROR_CONTROL_INTERFACE;
  }
  uint8_t reg[REGISTER_SIZE] = {static_cast<uint8_t>(registerAddress >> 8),
                                static_cast<uint8_t>(registerAddress & 0xFF)};
  auto err = i2c_bus->write_readv(to_7bit(deviceAddress), reg, REGISTER_SIZE, pdata, count);
  return err == esphome::i2c::ERROR_OK ? VL53L1_ERROR_NONE : VL53L1_ERROR_CONTROL_INTERFACE;
}

int8_t i2c_write_byte(uint8_t deviceAddress, uint16_t registerAddress, uint8_t data) {
  return i2c_write_multi(deviceAddress, registerAddress, &data, 1);
}

int8_t i2c_write_word(uint8_t deviceAddress, uint16_t registerAddress, uint16_t data) {
  uint8_t buff[2] = {static_cast<uint8_t>(data >> 8), static_cast<uint8_t>(data & 0xFF)};
  return i2c_write_multi(deviceAddress, registerAddress, buff, 2);
}

int8_t i2c_write_Dword(uint8_t deviceAddress, uint16_t registerAddress, uint32_t data) {
  uint8_t buff[4] = {static_cast<uint8_t>(data >> 24), static_cast<uint8_t>(data >> 16),
                     static_cast<uint8_t>(data >> 8), static_cast<uint8_t>(data & 0xFF)};
  return i2c_write_multi(deviceAddress, registerAddress, buff, 4);
}

int8_t i2c_read_byte(uint8_t deviceAddress, uint16_t registerAddress, uint8_t *data) {
  return i2c_read_multi(deviceAddress, registerAddress, data, 1);
}

int8_t i2c_read_word(uint8_t deviceAddress, uint16_t registerAddress, uint16_t *data) {
  uint8_t buff[2] = {0, 0};
  int8_t r = i2c_read_multi(deviceAddress, registerAddress, buff, 2);
  *data = (static_cast<uint16_t>(buff[0]) << 8) | buff[1];
  return r;
}

int8_t i2c_read_Dword(uint8_t deviceAddress, uint16_t registerAddress, uint32_t *data) {
  uint8_t buff[4] = {0, 0, 0, 0};
  int8_t r = i2c_read_multi(deviceAddress, registerAddress, buff, 4);
  *data = (static_cast<uint32_t>(buff[0]) << 24) | (static_cast<uint32_t>(buff[1]) << 16) |
          (static_cast<uint32_t>(buff[2]) << 8) | buff[3];
  return r;
}
