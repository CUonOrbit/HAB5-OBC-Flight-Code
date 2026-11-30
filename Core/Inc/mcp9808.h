/*
 * mcp9808.h - MCP9808 digital temperature sensor (I2C)
 */

#ifndef MCP9808_H
#define MCP9808_H

#include "main.h"

/* Default address with A0-A2 tied low (0x18), shifted for HAL.
   Pass this (or another 0x18-0x1F address << 1) to MCP9808_Init(). */
#define MCP9808_I2C_ADDR        (0x18 << 1)

typedef struct {
    /* --- Bus info: set once in MCP9808_Init(), never changes --- */
    I2C_HandleTypeDef *hi2c;      /* which I2C peripheral the sensor is on, e.g. &hi2c1 */
    uint16_t           addr;      /* 7-bit address shifted left by 1, e.g. (0x18 << 1) */

    /* --- Cached results: written by MCP9808_Update(), read by the getters --- */
    float temp_c;                 /* ambient temperature in degrees C (NAN until first good read) */
} MCP9808_HandleTypeDef;

/*
 * MCP9808_Init - set up the handle and configure the sensor.
 *   dev  : handle to fill in (declared in main.c)
 *   hi2c : I2C peripheral the sensor is wired to (e.g. &hi2c1)
 *   addr : shifted I2C address (e.g. MCP9808_I2C_ADDR)
 * Checks the manufacturer and device IDs, then sets 0.0625 C resolution.
 * Returns HAL_OK on success, HAL_ERROR otherwise (usually wiring/address).
 */
HAL_StatusTypeDef MCP9808_Init(MCP9808_HandleTypeDef *dev, I2C_HandleTypeDef *hi2c, uint16_t addr);

/*
 * MCP9808_Update - do ONE bus read and refresh the cached temperature.
 * At 0.0625 C resolution a conversion takes ~250 ms, so polling faster
 * than ~4 Hz just returns the same value.
 * On failure the cached value is left at the last good reading.
 */
HAL_StatusTypeDef MCP9808_Update(MCP9808_HandleTypeDef *dev);

float MCP9808_GetTempC(MCP9808_HandleTypeDef *dev);

#endif /* MCP9808_H */
