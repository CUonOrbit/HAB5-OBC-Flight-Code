
#include "ms5611.h"
#include <math.h>

/* ---- Sensor commands ---- */

#define MS5611_CMD_RESET      0x1E
#define MS5611_CMD_PROM       0xA0
#define MS5611_CMD_D1         0x48
#define MS5611_CMD_D2         0x58
#define MS5611_CMD_ADC        0x00

#define MS5611_TIMEOUT        10
#define MS5611_CONVERSION_MS  11

/* ---- Bus helpers ---- */

static HAL_StatusTypeDef SendCommand(MS5611_HandleTypeDef *dev,
                                     uint8_t command)
{
    return HAL_I2C_Master_Transmit(
        dev->hi2c, dev->addr,
        &command, 1, MS5611_TIMEOUT);
}

static HAL_StatusTypeDef ReceiveCommand(MS5611_HandleTypeDef *dev,
                                        uint8_t *buf,
                                        uint16_t length)
{
    return HAL_I2C_Master_Receive(
        dev->hi2c, dev->addr,
        buf, length, MS5611_TIMEOUT);
}

/* ---- Sensor-specific functions ---- */

static HAL_StatusTypeDef ReadADC(MS5611_HandleTypeDef *dev,
                                uint32_t *value)
{
    uint8_t buf[3];

    HAL_StatusTypeDef status = HAL_I2C_Mem_Read(
        dev->hi2c,
        dev->addr,
        MS5611_CMD_ADC,
        I2C_MEMADD_SIZE_8BIT,
        buf,
        3,
        MS5611_TIMEOUT);

    if (status != HAL_OK)
        return status;

    *value = ((uint32_t)buf[0] << 16) |
             ((uint32_t)buf[1] << 8)  |
             buf[2];

    if (*value == 0 || *value == 0xFFFFFF)
        return HAL_ERROR;

    return HAL_OK;
}

/* ---- PROM validation ---- */

static HAL_StatusTypeDef ValidatePROM(const uint16_t prom_in[8])
{
    uint16_t prom[8];
    uint16_t remainder = 0;
    uint8_t all_zero = 1;
    uint8_t all_ff = 1;

    /* Reject unusable calibration coefficients */

    for (int i = 1; i <= 6; i++)
    {
        if (prom_in[i] != 0)
            all_zero = 0;

        if (prom_in[i] != 0xFFFF)
            all_ff = 0;
    }

    if (all_zero || all_ff)
        return HAL_ERROR;

    /* Copy PROM to preserve original data */

    for (int i = 0; i < 8; i++)
        prom[i] = prom_in[i];

    uint8_t stored_crc = prom[7] & 0x0F;

    prom[7] &= 0xFF00;

    /* Calculate CRC4 */

    for (int i = 0; i < 16; i++)
    {
        if (i % 2 == 0)
            remainder ^= prom[i / 2] >> 8;
        else
            remainder ^= prom[i / 2] & 0xFF;

        for (int bit = 0; bit < 8; bit++)
        {
            if (remainder & 0x8000)
                remainder = (remainder << 1) ^ 0x3000;
            else
                remainder <<= 1;
        }
    }

    uint8_t calculated_crc = (remainder >> 12) & 0x0F;

    return (calculated_crc == stored_crc) ? HAL_OK : HAL_ERROR;
}

/* ---- Calibration data ---- */

static HAL_StatusTypeDef ReadCalibrationData(MS5611_HandleTypeDef *dev)
{
    uint16_t prom[8];
    uint8_t buf[2];
    HAL_StatusTypeDef status;

    for (int i = 0; i < 8; i++)
    {
        status = SendCommand(dev, MS5611_CMD_PROM + 2 * i);

        if (status != HAL_OK)
            return status;

        status = ReceiveCommand(dev, buf, 2);

        if (status != HAL_OK)
            return status;

        prom[i] = ((uint16_t)buf[0] << 8) | buf[1];
    }

    if (ValidatePROM(prom) != HAL_OK)
        return HAL_ERROR;

    dev->C1 = prom[1];
    dev->C2 = prom[2];
    dev->C3 = prom[3];
    dev->C4 = prom[4];
    dev->C5 = prom[5];
    dev->C6 = prom[6];

    return HAL_OK;
}

/* ---- Pressure and temperature compensation ---- */

static HAL_StatusTypeDef CompensateMeasurements(
    MS5611_HandleTypeDef *dev, uint32_t D1, uint32_t D2)
{
    int32_t dT = (int32_t)D2 - ((int32_t)dev->C5 << 8);

    int64_t TEMP = 2000 + (((int64_t)dT * dev->C6) >> 23);

    int64_t OFF = ((int64_t)dev->C2 << 16)
                + (((int64_t)dev->C4 * dT) >> 7);

    int64_t SENS = ((int64_t)dev->C1 << 15)
                 + (((int64_t)dev->C3 * dT) >> 8);

    /* Second-order temperature compensation */

    if (TEMP < 2000)
    {
        int64_t d = TEMP - 2000;

        int64_t T2 = ((int64_t)dT * dT) >> 31;
        int64_t OFF2 = (5 * d * d) >> 1;
        int64_t SENS2 = (5 * d * d) >> 2;

        if (TEMP < -1500)
        {
            int64_t e = TEMP + 1500;

            OFF2 += 7 * e * e;
            SENS2 += (11 * e * e) >> 1;
        }

        TEMP -= T2;
        OFF -= OFF2;
        SENS -= SENS2;
    }

    int64_t P = ((((int64_t)D1 * SENS) >> 21) - OFF) >> 15;

    /* Reject invalid measurements */

    if (P <= 0 || P > 120000 || TEMP < -4000 || TEMP > 8500)
        return HAL_ERROR;

    dev->last_temp_c = TEMP / 100.0f;
    dev->last_pressure_pa = (float)P;

    return HAL_OK;
}

/* ---- Public interface ---- */

HAL_StatusTypeDef MS5611_Init(MS5611_HandleTypeDef *dev,
                             I2C_HandleTypeDef *hi2c,
                             uint16_t addr)
{
    dev->hi2c = hi2c;
    dev->addr = addr;

    dev->state = MS5611_IDLE;
    dev->conversion_start = 0;
    dev->D1 = 0;

    dev->last_temp_c = NAN;
    dev->last_pressure_pa = NAN;

    HAL_StatusTypeDef status = SendCommand(dev, MS5611_CMD_RESET);

    if (status != HAL_OK)
        return status;

    HAL_Delay(10);

    return ReadCalibrationData(dev);
}

/* ---- Non-blocking measurement update ---- */

HAL_StatusTypeDef MS5611_Update(MS5611_HandleTypeDef *dev)
{
    HAL_StatusTypeDef status;
    uint32_t D2;
    uint32_t now = HAL_GetTick();

    if (dev->state != MS5611_IDLE &&
        (now - dev->conversion_start) < MS5611_CONVERSION_MS)
    {
        return HAL_OK;
    }

    switch (dev->state)
    {
        case MS5611_WAIT_D1:

            status = ReadADC(dev, &dev->D1);

            if (status != HAL_OK)
                break;

            status = SendCommand(dev, MS5611_CMD_D2);

            if (status != HAL_OK)
                break;

            dev->state = MS5611_WAIT_D2;
            dev->conversion_start = HAL_GetTick();

            return HAL_OK;

        case MS5611_WAIT_D2:

            status = ReadADC(dev, &D2);

            if (status != HAL_OK)
                break;

            status = CompensateMeasurements(dev, dev->D1, D2);

            if (status != HAL_OK)
                break;

            /* Fall through to start the next D1 conversion */

        case MS5611_IDLE:

            status = SendCommand(dev, MS5611_CMD_D1);

            if (status != HAL_OK)
                break;

            dev->state = MS5611_WAIT_D1;
            dev->conversion_start = HAL_GetTick();

            return HAL_OK;

        default:

            status = HAL_ERROR;
            break;
    }

    /* Reset measurement sequence on failure */

    dev->state = MS5611_IDLE;

    return status;
}

/* ---- Getters ---- */

float MS5611_GetTempC(MS5611_HandleTypeDef *dev)
{
    return dev->last_temp_c;
}

float MS5611_GetPressureMbar(MS5611_HandleTypeDef *dev)
{
    return dev->last_pressure_pa / 100.0f;
}

