/*
 * health.h - Per-module health status, status LEDs and automatic recovery
 *
 * Every hardware module (flash, SD card, each sensor) gets one health entry:
 *
 *   HEALTH_UNKNOWN  not started yet (no driver registered)
 *   HEALTH_OK       initialised and its last operations worked
 *   HEALTH_ERROR    failed to initialise, or failed during the run
 *
 * LEDs (every blink is a HEALTH_PULSE_ON_MS flash, then off for a while):
 *   - Module LED: off while the module is OK or not started; while it's in
 *     ERROR it flashes, then stays off HEALTH_ERROR_OFF_MS (2 s).
 *   - System status LED (HEALTH_SetStatusLed): flashes with
 *     HEALTH_NOMINAL_OFF_MS (5 s) off while no module is in ERROR, and with
 *     HEALTH_ERROR_OFF_MS (2 s) off while any module is.
 *
 * A module goes into ERROR when:
 *   - its init function fails at boot (HEALTH_AddModule), or
 *   - its task reports max_failures failures in a row (HEALTH_Report).
 * While in ERROR, HEALTH_Update() calls the module's init function again
 * every retry_ms until it succeeds, then the module goes back to OK.
 *
 * Usage (main.c):
 *   1. Write an init function for the module that returns HAL_OK / HAL_ERROR.
 *      It is used both at boot and for every recovery attempt, so it must be
 *      safe to call more than once.
 *   2. At boot: HEALTH_AddModule(HEALTH_FOO, "foo", HEALTH_NO_LED, 3, 2000, Start_FOO);
 *   3. In the module's task:
 *        if (!HEALTH_IsOk(HEALTH_FOO)) return;      // skip while broken
 *        HEALTH_Report(HEALTH_FOO, FOO_Update(&foo));
 *   4. Schedule HEALTH_Update() (HEALTH_TASK_PERIOD_MS) and LED_Update().
 *
 * Only one recovery attempt is made per HEALTH_Update() call, so a slow
 * re-init (e.g. the SD card) can't stack up with others and starve the
 * scheduler or trip the watchdog. HEALTH_KeepAlive() is called just before
 * each attempt; main.c overrides it to refresh the IWDG.
 */

#ifndef HEALTH_H
#define HEALTH_H

#include "main.h"

/* To add a module: add an entry before HEALTH_MODULE_COUNT. */
typedef enum {
    HEALTH_MICROSD = 0,
    HEALTH_FLASH,          /* W25Q128 + NVSTORE + FLASHLOG */
    HEALTH_MS5611,         /* barometer */
    HEALTH_IMU,
    HEALTH_MCP9808,        /* digital temperature */
    HEALTH_LMT84,          /* analog temperature */
    HEALTH_NTC,            /* 10k NTC thermistor */
    HEALTH_INA228,         /* power monitor */
    HEALTH_FOO,            /* TEMPLATE: every new component gets an entry here */
    HEALTH_MODULE_COUNT
} HEALTH_ModuleId;

typedef enum {
    HEALTH_UNKNOWN = 0,
    HEALTH_OK,
    HEALTH_ERROR
} HEALTH_State;

/* (Re)initialises a module. Returns HAL_OK when it's working. */
typedef HAL_StatusTypeDef (*HEALTH_InitFn)(void);

#define HEALTH_NO_LED          0xFFu   /* module has no status LED */
#define HEALTH_PULSE_ON_MS     250u    /* every status blink is a short flash... */
#define HEALTH_ERROR_OFF_MS    2000u   /* ...then off this long when in ERROR */
#define HEALTH_NOMINAL_OFF_MS  5000u   /* ...or this long: status LED, all nominal */
#define HEALTH_TASK_PERIOD_MS  100u    /* how often to schedule HEALTH_Update() */

/* Set the system status LED, which shows whether any module is in ERROR
   (HEALTH_NO_LED = none). Call once at boot, before HEALTH_AddModule. */
void HEALTH_SetStatusLed(uint8_t led);

/*
 * HEALTH_AddModule - register a module and run its init function once.
 *   id           : which module
 *   name         : for printf
 *   led          : LED number (led.h), or HEALTH_NO_LED
 *   max_failures : failures in a row reported by HEALTH_Report() before the
 *                  module is put into ERROR (1 = the first failure)
 *   retry_ms     : time between recovery attempts while in ERROR
 *   init         : init function, also used for recovery
 * Returns the result of the init function. The module ends up OK or ERROR.
 */
HAL_StatusTypeDef HEALTH_AddModule(HEALTH_ModuleId id, const char *name, uint8_t led,
                                   uint8_t max_failures, uint32_t retry_ms, HEALTH_InitFn init);

/*
 * HEALTH_Report - report the result of one operation (an Update, a write...).
 * HAL_OK clears the failure counter. Ignored unless the module is OK.
 */
void HEALTH_Report(HEALTH_ModuleId id, HAL_StatusTypeDef result);

/* Force a module into ERROR now (starts recovery), e.g. on a fatal fault. */
void HEALTH_SetError(HEALTH_ModuleId id);

/* Scheduler task: retries the init of a module in ERROR when its retry_ms is up. */
void HEALTH_Update(void);

/* Called just before each recovery attempt. Weak, empty by default; main.c
   overrides it to refresh the watchdog. */
void HEALTH_KeepAlive(void);

/* Getters */
HEALTH_State HEALTH_GetState(HEALTH_ModuleId id);
uint8_t      HEALTH_IsOk(HEALTH_ModuleId id);
uint32_t     HEALTH_GetErrorCount(HEALTH_ModuleId id);   /* times it went into ERROR */

#endif /* HEALTH_H */
