/*
 * flashlog.h - Append the RAM log buffer to the W25Q128 NOR flash
 *
 * Each LOG_Entry is stored as its raw 64 bytes, back to back, in the data
 * region of the flash (see the layout in nvstore.h):
 *   0x002000 .. capacity - 4 KiB   = 4093 sectors, 64 entries per sector,
 *                                    ~262k entries = ~5.8 h at 12.5 Hz
 *
 * Surviving resets: the next free address is kept in NVSTORE
 * (NV_FLASHLOG_ADDR), so after a watchdog reset or brown-out mid-flight
 * logging carries on after the last flush instead of overwriting it.
 *
 * Order of operations in FLASHLOG_WriteLogs(), chosen so a power cut at any
 * point never causes data to be overwritten:
 *   1. Erase any sector the new data starts in (only sectors not used yet).
 *   2. Save the new end address to NVSTORE.
 *   3. Program the entries.
 * A cut during step 3 leaves a gap of blank (0xFF) or partial entries, which
 * the decoder skips. Nothing earlier is ever touched again.
 *
 * When the region is full, new logs are discarded (no wrap-around) so the
 * start of the flight is never lost. Reset for a new flight with
 * FLASHLOG_Reset(): it zeroes every NV variable and erases the log region.
 *
 * Reading back: FLASHLOG_Dump() prints every stored entry to the console as
 * CSV (same columns as the SD card file). FLASHLOG_ReadEntry() reads one entry
 * if you want to send them somewhere else. An all-0xFF entry is blank (a gap
 * left by a power cut) and is skipped.
 *
 * Watchdog: Reset and Dump run for much longer than the 5 s IWDG window, so
 * they call FLASHLOG_KeepAlive() regularly. It does nothing by default;
 * main.c overrides it to refresh the IWDG.
 */

#ifndef FLASHLOG_H
#define FLASHLOG_H

#include "main.h"
#include "w25q128.h"
#include "nvstore.h"
#include "logbuffer.h"

#define FLASHLOG_START_ADDR   NVSTORE_END_ADDR   /* 0x002000, first byte after nvstore */

typedef struct {
    W25Q128_HandleTypeDef *flash;   /* flash chip, already initialised */
    NVSTORE_HandleTypeDef *nv;      /* holds the write address across resets */

    uint32_t start_addr;            /* first byte of the log region */
    uint32_t end_addr;              /* one past the last usable byte */
    uint32_t write_addr;            /* next free byte */
    uint8_t  ready;                 /* 1 once FLASHLOG_Init() succeeded */
    uint8_t  full;                  /* 1 once the region is used up */
} FLASHLOG_HandleTypeDef;

/*
 * FLASHLOG_Init - set up the region and load the saved write address.
 *   log   : handle to fill in (declared in main.c)
 *   flash : W25Q128 handle that passed W25Q128_Init()
 *   nv    : NVSTORE handle that passed NVSTORE_Init()
 * The last flash sector is left out of the region because the W25Q128
 * self-test erases it. Returns HAL_OK, or HAL_ERROR if any pointer is NULL.
 */
HAL_StatusTypeDef FLASHLOG_Init(FLASHLOG_HandleTypeDef *log, W25Q128_HandleTypeDef *flash,
                                NVSTORE_HandleTypeDef *nv);

/*
 * FLASHLOG_WriteLogs - append every entry in buf to the flash.
 * Blocks ~15-50 ms typical per flush (16 page programs, plus one 4 KiB
 * sector erase most flushes). Worst case is under 1 s, well inside the
 * watchdog window.
 * Returns HAL_OK when all entries were stored, HAL_ERROR if not ready, the
 * region is full (any entries that fit are still written), or a flash /
 * NVSTORE operation failed.
 */
HAL_StatusTypeDef FLASHLOG_WriteLogs(FLASHLOG_HandleTypeDef *log, const LOGBUF_HandleTypeDef *buf);

/*
 * FLASHLOG_Reset - wipe everything for a new flight.
 *   1. Every NVSTORE variable goes back to 0 (boot count, battery usage,
 *      log address...), so logging restarts at the start of the region.
 *   2. The whole log region is erased (64 KiB blocks where aligned, 4 KiB
 *      sectors at the edges).
 * GROUND USE ONLY: takes ~40 s typical, several minutes worst case.
 * Feeds the watchdog via FLASHLOG_KeepAlive() after each erase.
 * Safe against power loss: the variables are reset first, and
 * FLASHLOG_WriteLogs() still erases each sector before using it, so an
 * interrupted erase can't corrupt later logs.
 */
HAL_StatusTypeDef FLASHLOG_Reset(FLASHLOG_HandleTypeDef *log);

/*
 * FLASHLOG_Dump - print every stored entry to the console (printf) as CSV:
 * a header line, one line per entry (same format as the SD card file), then a summary line. Blank (all-0xFF)
 * entries are skipped and counted.
 * GROUND USE ONLY: printf goes over semihosting, which is slow (minutes for a
 * full flight). Feeds the watchdog via FLASHLOG_KeepAlive().
 */
HAL_StatusTypeDef FLASHLOG_Dump(FLASHLOG_HandleTypeDef *log);

/*
 * FLASHLOG_ReadEntry - read stored entry number `index` (0 = oldest) into *out.
 * Returns HAL_OK, HAL_ERROR if index >= FLASHLOG_GetEntryCount() or the read
 * failed. The entry may be blank (all 0xFF); check with FLASHLOG_IsBlank().
 */
HAL_StatusTypeDef FLASHLOG_ReadEntry(FLASHLOG_HandleTypeDef *log, uint32_t index, LOG_Entry *out);

/* 1 if the entry is all 0xFF (never written: a gap from a power cut). */
uint8_t FLASHLOG_IsBlank(const LOG_Entry *entry);

/*
 * FLASHLOG_KeepAlive - called during long Reset / Dump operations.
 * Weak, empty by default. Override it in main.c to refresh the watchdog:
 *   void FLASHLOG_KeepAlive(void) { HAL_IWDG_Refresh(&hiwdg); }
 */
void FLASHLOG_KeepAlive(void);

/*
 * FLASHLOG_ResetProgress - called by FLASHLOG_Reset() once before the erase
 * (done = 0) and after every block / sector erase, up to done == total
 * (bytes). Weak, empty by default; main.c overrides it to show the progress
 * on the LEDs.
 */
void FLASHLOG_ResetProgress(uint32_t done, uint32_t total);

/* Getters */
uint8_t  FLASHLOG_IsReady(const FLASHLOG_HandleTypeDef *log);
uint8_t  FLASHLOG_IsFull(const FLASHLOG_HandleTypeDef *log);
uint32_t FLASHLOG_GetEntryCount(const FLASHLOG_HandleTypeDef *log);   /* entries stored, gaps included */
uint32_t FLASHLOG_GetFreeEntries(const FLASHLOG_HandleTypeDef *log);  /* entries that still fit */

#endif /* FLASHLOG_H */
