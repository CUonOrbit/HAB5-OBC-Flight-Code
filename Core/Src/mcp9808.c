/*
 * mcp9808.c - MCP9808 digital temperature sensor (I2C)
 *
 * Register map, bus helpers, and function bodies for mcp9808.h.
 */

#include <math.h>
#include "mcp9808.h"

/* Registers (all 16-bit, MSB first, except RESOLUTION which is 8-bit) */
#define MCP9808_REG_CONFIG          0x01
#define MCP9808_REG_TEMP            0x05   /* ambient temperature */
#define MCP9808_REG_MANUF_ID        0x06
#define MCP9808_REG_DEVICE_ID       0x07   /* upper byte = device ID, lower = revision */
#define MCP9808_REG_RESOLUTION      0x08

#define MCP9808_MANUF_ID_EXPECTED   0x0054
#define MCP9808_DEVICE_ID_EXPECTED  0x04

/* Resolution settings (reg 0x08) */
#define MCP9808_RES_0_5C            0x00   /* 30 ms conversion  */
#define MCP9808_RES_0_25C           0x01   /* 65 ms conversion  */
#define MCP9808_RES_0_125C          0x02   /* 130 ms conversion */
#define MCP9808_RES_0_0625C         0x03   /* 250 ms conversion (power-up default) */

#define MCP9808_TEMP_LSB_C          0.0625f   /* degrees C per count */

#define MCP9808_I2C_TIMEOUT_MS      20     /* keep short - blocks all other tasks while waiting */

/* ---- Private bus helpers ---- */

static HAL_StatusTypeDef ReadRegisters(MCP9808_HandleTypeDef *dev, uint8_t reg, uint8_t *buf, uint16_t len)
{
    return HAL_I2C_Mem_Read(dev->hi2c, dev->addr, reg, I2C_MEMADD_SIZE_8BIT,
                            buf, len, MCP9808_I2C_TIMEOUT_MS);
}

static HAL_StatusTypeDef WriteRegister(MCP9808_HandleTypeDef *dev, uint8_t reg, uint8_t value)
{
    return HAL_I2C_Mem_Write(dev->hi2c, dev->addr, reg, I2C_MEMADD_SIZE_8BIT,
                             &value, 1, MCP9808_I2C_TIMEOUT_MS);
}

static HAL_StatusTypeDef ReadRegister16(MCP9808_HandleTypeDef *dev, uint8_t reg, uint16_t *value)
{
    uint8_t buf[2];
    HAL_StatusTypeDef status = ReadRegisters(dev, reg, buf, 2);
    if (status != HAL_OK)
    {
        return status;
    }
    *value = ((uint16_t)buf[0] << 8) | buf[1];   /* MSB first */
    return HAL_OK;
}

/* ---- Public API ---- */

HAL_StatusTypeDef MCP9808_Init(MCP9808_HandleTypeDef *dev, I2C_HandleTypeDef *hi2c, uint16_t addr)
{
    dev->hi2c   = hi2c;
    dev->addr   = addr;
    dev->temp_c = NAN;   /* "no data" until the first good read */

    /* Confirm the chip is there and is an MCP9808 - catches wiring/address mistakes early */
    uint16_t manuf_id = 0;
    if (ReadRegister16(dev, MCP9808_REG_MANUF_ID, &manuf_id) != HAL_OK)
    {
        return HAL_ERROR;
    }
    if (manuf_id != MCP9808_MANUF_ID_EXPECTED)
    {
        return HAL_ERROR;
    }

    uint16_t device_id = 0;
    if (ReadRegister16(dev, MCP9808_REG_DEVICE_ID, &device_id) != HAL_OK)
    {
        return HAL_ERROR;
    }
    if ((device_id >> 8) != MCP9808_DEVICE_ID_EXPECTED)
    {
        return HAL_ERROR;
    }

    /* Set resolution explicitly rather than relying on the power-up default */
    if (WriteRegister(dev, MCP9808_REG_RESOLUTION, MCP9808_RES_0_0625C) != HAL_OK)
    {
        return HAL_ERROR;
    }

    return HAL_OK;
}

HAL_StatusTypeDef MCP9808_Update(MCP9808_HandleTypeDef *dev)
{
    /* No timing check here - the scheduler task controls the rate */
    uint16_t raw;
    HAL_StatusTypeDef status = ReadRegister16(dev, MCP9808_REG_TEMP, &raw);
    if (status != HAL_OK)
    {
        return status;   /* keep the last good value */
    }

    /* Bits 15-13: alert flags, bit 12: sign, bits 11-0: temperature in 1/16 C.
       Drop the flags and sign-extend the 13-bit two's complement value. */
    raw &= 0x1FFF;
    int16_t val = (raw & 0x1000) ? (int16_t)(raw | 0xE000) : (int16_t)raw;

    dev->temp_c = val * MCP9808_TEMP_LSB_C;

    return HAL_OK;
}

float MCP9808_GetTempC(MCP9808_HandleTypeDef *dev)
{
    return dev->temp_c;
}
