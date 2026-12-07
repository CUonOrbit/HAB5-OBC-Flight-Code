#include "health.h"
#include "led.h"
#include <stdio.h>

typedef struct {
    const char    *name;
    HEALTH_InitFn  init;
    uint8_t        led;
    uint8_t        max_failures;
    uint32_t       retry_ms;

    HEALTH_State   state;
    uint8_t        fail_count;       /* failures in a row while OK */
    uint32_t       last_attempt;     /* tick of the last (re)init attempt */
    uint32_t       attempts;         /* recovery attempts since entering ERROR */
    uint32_t       error_count;      /* times entered ERROR since boot */
} HEALTH_Module;

static HEALTH_Module modules[HEALTH_MODULE_COUNT];
static uint8_t status_led = HEALTH_NO_LED;

static HEALTH_Module *Find(HEALTH_ModuleId id)
{
    if ((unsigned)id >= HEALTH_MODULE_COUNT)
        return NULL;
    return &modules[id];
}

/*
 * Set every status LED from the current states (see health.h). Called after
 * every state change only, so a blinking LED isn't restarted on each pass.
 * LED_Pulse/LED_Off ignore HEALTH_NO_LED (out of range for led.c).
 */
static void ApplyLeds(void)
{
    uint8_t any_error = 0;

    for (unsigned i = 0; i < HEALTH_MODULE_COUNT; i++)
    {
        HEALTH_Module *m = &modules[i];
        if (m->state == HEALTH_ERROR)
            any_error = 1;

        if (m->init == NULL || m->led == HEALTH_NO_LED || m->led == status_led)
            continue;   /* not registered / no LED / status LED wins */

        if (m->state == HEALTH_ERROR)
            LED_Pulse(m->led, HEALTH_PULSE_ON_MS, HEALTH_ERROR_OFF_MS);
        else
            LED_Off(m->led);
    }

    LED_Pulse(status_led, HEALTH_PULSE_ON_MS,
              any_error ? HEALTH_ERROR_OFF_MS : HEALTH_NOMINAL_OFF_MS);
}

static void SetOk(HEALTH_Module *m)
{
    m->state      = HEALTH_OK;
    m->fail_count = 0;
    ApplyLeds();
}

static void SetError(HEALTH_Module *m)
{
    m->state        = HEALTH_ERROR;
    m->fail_count   = 0;
    m->attempts     = 0;
    m->last_attempt = HAL_GetTick();
    m->error_count++;
    ApplyLeds();
}

void HEALTH_SetStatusLed(uint8_t led)
{
    LED_Off(status_led);
    status_led = led;
    ApplyLeds();
}

__attribute__((weak)) void HEALTH_KeepAlive(void)
{
}

HAL_StatusTypeDef HEALTH_AddModule(HEALTH_ModuleId id, const char *name, uint8_t led,
                                   uint8_t max_failures, uint32_t retry_ms, HEALTH_InitFn init)
{
    HEALTH_Module *m = Find(id);
    if (m == NULL || init == NULL)
        return HAL_ERROR;

    m->name         = name;
    m->init         = init;
    m->led          = led;
    m->max_failures = (max_failures == 0) ? 1 : max_failures;
    m->retry_ms     = retry_ms;
    m->error_count  = 0;

    HAL_StatusTypeDef status = init();
    if (status == HAL_OK)
    {
        SetOk(m);
        printf("HEALTH %s: OK\r\n", m->name);
    }
    else
    {
        SetError(m);
        printf("HEALTH %s: init failed - retrying every %lu ms\r\n",
               m->name, (unsigned long)m->retry_ms);
    }
    return status;
}

void HEALTH_Report(HEALTH_ModuleId id, HAL_StatusTypeDef result)
{
    HEALTH_Module *m = Find(id);
    if (m == NULL || m->state != HEALTH_OK)
        return;

    if (result == HAL_OK)
    {
        m->fail_count = 0;
        return;
    }

    m->fail_count++;
    if (m->fail_count >= m->max_failures)
    {
        SetError(m);
        printf("HEALTH %s: ERROR after %u failure(s) in a row - attempting re-init\r\n",
               m->name, (unsigned)m->max_failures);
    }
}

void HEALTH_SetError(HEALTH_ModuleId id)
{
    HEALTH_Module *m = Find(id);
    if (m == NULL || m->init == NULL || m->state == HEALTH_ERROR)
        return;

    SetError(m);
    printf("HEALTH %s: ERROR - attempting re-init\r\n", m->name);
}

void HEALTH_Update(void)
{
    static unsigned next = 0;   /* round robin, so one module can't hog the retries */
    uint32_t now = HAL_GetTick();

    for (unsigned i = 0; i < HEALTH_MODULE_COUNT; i++)
    {
        unsigned idx = (next + i) % HEALTH_MODULE_COUNT;
        HEALTH_Module *m = &modules[idx];

        if (m->state != HEALTH_ERROR || (now - m->last_attempt) < m->retry_ms)
            continue;

        next = idx + 1;
        m->attempts++;

        HEALTH_KeepAlive();
        HAL_StatusTypeDef status = m->init();
        m->last_attempt = HAL_GetTick();   /* after: a slow init doesn't eat into the wait */

        if (status == HAL_OK)
        {
            SetOk(m);
            printf("HEALTH %s: recovered after %lu attempt(s)\r\n",
                   m->name, (unsigned long)m->attempts);
        }
        else
        {
            printf("HEALTH %s: re-init attempt %lu failed\r\n",
                   m->name, (unsigned long)m->attempts);
        }
        return;   /* at most one attempt per call */
    }
}

HEALTH_State HEALTH_GetState(HEALTH_ModuleId id)
{
    HEALTH_Module *m = Find(id);
    return (m == NULL) ? HEALTH_UNKNOWN : m->state;
}

uint8_t HEALTH_IsOk(HEALTH_ModuleId id)
{
    return HEALTH_GetState(id) == HEALTH_OK;
}

uint32_t HEALTH_GetErrorCount(HEALTH_ModuleId id)
{
    HEALTH_Module *m = Find(id);
    return (m == NULL) ? 0 : m->error_count;
}
