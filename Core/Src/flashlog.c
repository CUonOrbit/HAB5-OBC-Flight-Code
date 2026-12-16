/*
 * flashlog.c - Append the RAM log buffer to the W25Q128 NOR flash
 *
 * See flashlog.h for the layout and the power-loss reasoning.
 */

#include "flashlog.h"
#include <stdio.h>

#define ENTRY_SIZE   ((uint32_t)sizeof(LOG_Entry))

/* A sector must hold a whole number of entries, so an entry never straddles
   an erase boundary. */
_Static_assert(W25Q128_SECTOR_SIZE % sizeof(LOG_Entry) == 0,
               "LOG_Entry size must divide the 4 KiB sector size");

/* Is addr a sane saved write address for this region? */
static uint8_t AddrIsValid(const FLASHLOG_HandleTypeDef *log, uint32_t addr)
{
    return addr >= log->start_addr &&
           addr <= log->end_addr &&
           ((addr - log->start_addr) % ENTRY_SIZE) == 0;
}

HAL_StatusTypeDef FLASHLOG_Init(FLASHLOG_HandleTypeDef *log, W25Q128_HandleTypeDef *flash,
                                NVSTORE_HandleTypeDef *nv)
{
    if (log == NULL || flash == NULL || nv == NULL)
    {
        return HAL_ERROR;
    }

    log->flash      = flash;
    log->nv         = nv;
    log->start_addr = FLASHLOG_START_ADDR;
    log->end_addr   = W25Q128_GetCapacity(flash) - W25Q128_SECTOR_SIZE;   /* last sector = self-test */
    log->ready      = 0;
    log->full       = 0;

    /* 0 means "never logged" (fresh NVSTORE or after NVSTORE_ResetAll). */
    uint32_t saved = NVSTORE_Get(nv, NV_FLASHLOG_ADDR);
    if (saved == 0)
    {
        saved = log->start_addr;
    }
    else if (!AddrIsValid(log, saved))
    {
        printf("FLASHLOG: saved address 0x%06lX invalid, starting from 0x%06lX\r\n",
               (unsigned long)saved, (unsigned long)log->start_addr);
        saved = log->start_addr;
    }

    log->write_addr = saved;
    log->full       = (saved >= log->end_addr);
    log->ready      = 1;
    return HAL_OK;
}

HAL_StatusTypeDef FLASHLOG_WriteLogs(FLASHLOG_HandleTypeDef *log, const LOGBUF_HandleTypeDef *buf)
{
    if (log == NULL || !log->ready || buf == NULL)
    {
        return HAL_ERROR;
    }
    if (buf->count == 0)
    {
        return HAL_OK;
    }
    if (log->full)
    {
        return HAL_ERROR;
    }

    /* Clip to what's left. Both ends are entry-aligned, so this stays whole entries. */
    uint32_t wanted = (uint32_t)buf->count * ENTRY_SIZE;
    uint32_t space  = log->end_addr - log->write_addr;
    uint32_t len    = (wanted <= space) ? wanted : space;

    uint32_t start = log->write_addr;
    uint32_t end   = start + len;

    /* 1. Erase every sector that begins inside [start, end). The sector that
          `start` is in (if start isn't sector-aligned) was already erased when
          its first entry was written. */
    uint32_t sector = (start + W25Q128_SECTOR_SIZE - 1u) & ~(W25Q128_SECTOR_SIZE - 1u);
    for (; sector < end; sector += W25Q128_SECTOR_SIZE)
    {
        if (W25Q128_EraseSector(log->flash, sector) != HAL_OK)
        {
            return HAL_ERROR;   /* nothing claimed yet - next flush retries here */
        }
    }

    /* 2. Claim the space before writing. If we can't save, don't write:
          after a reset we'd come back to `start` and program over this data. */
    NVSTORE_Set(log->nv, NV_FLASHLOG_ADDR, end);
    if (NVSTORE_Save(log->nv) != HAL_OK)
    {
        NVSTORE_Set(log->nv, NV_FLASHLOG_ADDR, start);
        return HAL_ERROR;
    }
    log->write_addr = end;
    if (end >= log->end_addr)
    {
        log->full = 1;
    }

    /* 3. Program the entries. entries[] is contiguous and has no padding
          (checked in logbuffer.h), so it can go straight to the flash. */
    if (W25Q128_Write(log->flash, start, (const uint8_t *)buf->entries, len) != HAL_OK)
    {
        return HAL_ERROR;
    }

    return (len == wanted) ? HAL_OK : HAL_ERROR;   /* HAL_ERROR = some didn't fit */
}

__attribute__((weak)) void FLASHLOG_KeepAlive(void)
{
    /* Override in main.c to refresh the watchdog. */
}

__attribute__((weak)) void FLASHLOG_ResetProgress(uint32_t done, uint32_t total)
{
    (void)done;
    (void)total;
    /* Override in main.c to show erase progress (e.g. on the LEDs). */
}

HAL_StatusTypeDef FLASHLOG_Reset(FLASHLOG_HandleTypeDef *log)
{
    if (log == NULL || !log->ready)
    {
        return HAL_ERROR;
    }

    /* 1. Variables first. NV_FLASHLOG_ADDR = 0 means "start of region", so
          if power is lost during the erase below, the next boot still starts
          logging from the beginning (and WriteLogs erases as it goes). */
    if (NVSTORE_ResetAll(log->nv) != HAL_OK)
    {
        return HAL_ERROR;
    }
    log->write_addr = log->start_addr;
    log->full       = 0;

    /* 2. Erase the region: 64 KiB blocks where a whole block fits, 4 KiB
          sectors for the unaligned start and end. */
    printf("FLASHLOG: erasing 0x%06lX - 0x%06lX...\r\n",
           (unsigned long)log->start_addr, (unsigned long)log->end_addr);

    uint32_t t0    = HAL_GetTick();
    uint32_t addr  = log->start_addr;
    uint32_t total = log->end_addr - log->start_addr;
    FLASHLOG_ResetProgress(0, total);
    while (addr < log->end_addr)
    {
        HAL_StatusTypeDef st;
        uint32_t step;
        if ((addr % W25Q128_BLOCK64_SIZE) == 0 && (log->end_addr - addr) >= W25Q128_BLOCK64_SIZE)
        {
            st   = W25Q128_EraseBlock64(log->flash, addr);
            step = W25Q128_BLOCK64_SIZE;
        }
        else
        {
            st   = W25Q128_EraseSector(log->flash, addr);
            step = W25Q128_SECTOR_SIZE;
        }
        FLASHLOG_KeepAlive();   /* one block erase is <= 2 s, inside the 5 s watchdog */

        if (st != HAL_OK)
        {
            printf("FLASHLOG: erase failed at 0x%06lX\r\n", (unsigned long)addr);
            return HAL_ERROR;
        }
        addr += step;
        FLASHLOG_ResetProgress(addr - log->start_addr, total);

        /* Progress every 1 MiB (~16 lines total) so it doesn't look hung. */
        if ((addr % (1024u * 1024u)) == 0)
        {
            uint32_t done  = addr - log->start_addr;
            printf("FLASHLOG: erased %lu / %lu KiB (%lu%%), %lu s elapsed\r\n",
                   (unsigned long)(done / 1024u), (unsigned long)(total / 1024u),
                   (unsigned long)((uint64_t)done * 100u / total),
                   (unsigned long)((HAL_GetTick() - t0) / 1000u));
        }
    }

    printf("FLASHLOG: reset done in %lu s\r\n", (unsigned long)((HAL_GetTick() - t0) / 1000u));
    return HAL_OK;
}

uint8_t FLASHLOG_IsBlank(const LOG_Entry *entry)
{
    const uint32_t *w = (const uint32_t *)entry;
    for (uint32_t i = 0; i < ENTRY_SIZE / sizeof(uint32_t); i++)
    {
        if (w[i] != 0xFFFFFFFFu)
        {
            return 0;
        }
    }
    return 1;
}

HAL_StatusTypeDef FLASHLOG_ReadEntry(FLASHLOG_HandleTypeDef *log, uint32_t index, LOG_Entry *out)
{
    if (log == NULL || !log->ready || out == NULL || index >= FLASHLOG_GetEntryCount(log))
    {
        return HAL_ERROR;
    }
    return W25Q128_Read(log->flash, log->start_addr + index * ENTRY_SIZE, (uint8_t *)out, ENTRY_SIZE);
}

HAL_StatusTypeDef FLASHLOG_Dump(FLASHLOG_HandleTypeDef *log)
{
    if (log == NULL || !log->ready)
    {
        return HAL_ERROR;
    }

    uint32_t total = FLASHLOG_GetEntryCount(log);
    uint32_t blank = 0;

    printf("FLASHLOG DUMP BEGIN (%lu entries)\r\n", (unsigned long)total);
    printf("log_id,timestamp_ms,lmt84_temp_c,mcp9808_temp_c,ntc_temp_c,"
           "ms5611_pressure_mbar,ms5611_temp_c,ina228_bus_v,ina228_current_ma,ina228_power_mw,"
           "imu_accel_g[0],imu_accel_g[1],imu_accel_g[2],imu_gyro_dps[0],imu_gyro_dps[1],imu_gyro_dps[2]\r\n");

    for (uint32_t i = 0; i < total; i++)
    {
        LOG_Entry e;
        if (FLASHLOG_ReadEntry(log, i, &e) != HAL_OK)
        {
            printf("FLASHLOG DUMP ABORTED: read failed at entry %lu\r\n", (unsigned long)i);
            return HAL_ERROR;
        }

        if (FLASHLOG_IsBlank(&e))
        {
            blank++;
        }
        else
        {
            printf("%lu,%lu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\r\n",
                   (unsigned long)e.log_id, (unsigned long)e.timestamp_ms,
                   e.lmt84_temp_c, e.mcp9808_temp_c, e.ntc_temp_c,
                   e.ms5611_pressure_mbar, e.ms5611_temp_c,
                   e.ina228_bus_v, e.ina228_current_ma, e.ina228_power_mw,
                   e.imu_accel_g[0], e.imu_accel_g[1], e.imu_accel_g[2],
                   e.imu_gyro_dps[0], e.imu_gyro_dps[1], e.imu_gyro_dps[2]);
        }

        if ((i & 0x0Fu) == 0)
        {
            FLASHLOG_KeepAlive();   /* semihosting printf is slow - feed often */
        }
    }

    printf("FLASHLOG DUMP END (%lu entries, %lu blank skipped)\r\n",
           (unsigned long)(total - blank), (unsigned long)blank);
    return HAL_OK;
}

uint8_t FLASHLOG_IsReady(const FLASHLOG_HandleTypeDef *log)
{
    return log->ready;
}

uint8_t FLASHLOG_IsFull(const FLASHLOG_HandleTypeDef *log)
{
    return log->full;
}

uint32_t FLASHLOG_GetEntryCount(const FLASHLOG_HandleTypeDef *log)
{
    return (log->write_addr - log->start_addr) / ENTRY_SIZE;
}

uint32_t FLASHLOG_GetFreeEntries(const FLASHLOG_HandleTypeDef *log)
{
    return (log->end_addr - log->write_addr) / ENTRY_SIZE;
}
