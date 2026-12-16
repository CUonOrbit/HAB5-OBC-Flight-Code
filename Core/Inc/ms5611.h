#ifndef MS5611_H
#define MS5611_H

#include "main.h"

typedef enum {
    MS5611_IDLE,
    MS5611_WAIT_D1,
    MS5611_WAIT_D2
} MS5611_State;

typedef struct {
    I2C_HandleTypeDef *hi2c;
    uint16_t addr;

    /* Calibration coefficients */
    uint16_t C1, C2, C3, C4, C5, C6;

    /* Measurement state */
    MS5611_State state;
    uint32_t conversion_start;
    uint32_t D1;

    /* Cached measurements */
    float last_temp_c;
    float last_pressure_pa;

} MS5611_HandleTypeDef;

/* addr: shifted I2C address, e.g. 0x77 << 1 (HAL expects the shifted form) */
HAL_StatusTypeDef MS5611_Init(MS5611_HandleTypeDef *dev,
                             I2C_HandleTypeDef *hi2c,
                             uint16_t addr);

/* Returns HAL_OK on success, or the failing HAL status. On failure the
   cached values are left at the last good reading. */
HAL_StatusTypeDef MS5611_Update(MS5611_HandleTypeDef *dev);

float MS5611_GetTempC(MS5611_HandleTypeDef *dev);
float MS5611_GetPressureMbar(MS5611_HandleTypeDef *dev);

#endif /* MS5611_H */