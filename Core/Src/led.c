#include "led.h"

typedef struct {
    GPIO_TypeDef *port;
    uint16_t pin;
    uint32_t last_toggle;
    uint32_t on_ms;     /* time on per cycle;  0 with off_ms 0 = not blinking */
    uint32_t off_ms;    /* time off per cycle */
    uint8_t  is_on;
} LED_State;

// {port, pin, last_toggle, on_ms, off_ms, is_on}
static LED_State leds[LED_COUNT] = {
    {GPIOA, 11, 0, 0, 0, 0}, // LED0
    {GPIOA, 12, 0, 0, 0, 0}, // LED1
    {GPIOA, 15, 0, 0, 0, 0}, // LED2
    {GPIOA,  8, 0, 0, 0, 0}, // LED3
    {GPIOB,  1, 0, 0, 0, 0}, // LED4
    {GPIOB,  2, 0, 0, 0, 0}, // LED5
    {GPIOB,  8, 0, 0, 0, 0}, // LED6
    {GPIOB,  9, 0, 0, 0, 0}, // LED7
    {GPIOA,  2, 0, 0, 0, 0}  // LED8 - external status LED
};

static LED_State *LED_Find(uint16_t led_number){
    if (led_number >= LED_COUNT)
        return NULL;

    return &leds[led_number];
}

static void LED_Write(LED_State *led, uint8_t on) {
    led->is_on = on;
    HAL_GPIO_WritePin(led->port, (uint16_t)(1U << led->pin), on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

void LED_On(uint16_t led_number) {
    LED_State *led = LED_Find(led_number);

    if (led == NULL)
        return;

    led->on_ms = led->off_ms = 0;
    LED_Write(led, 1);
}

void LED_Off(uint16_t led_number) {
    LED_State *led = LED_Find(led_number);

    if (led == NULL)
        return;

    led->on_ms = led->off_ms = 0;
    LED_Write(led, 0);
}

void LED_Pulse(uint16_t led_number, uint32_t on_ms, uint32_t off_ms) {
    LED_State *led = LED_Find(led_number);

    if (led == NULL || on_ms == 0 || off_ms == 0)
        return;

    /* Not blinking yet: start with the LED on. Already blinking: just change
       the timing and carry on from where it is. */
    if (led->on_ms == 0) {
        led->last_toggle = HAL_GetTick();
        LED_Write(led, 1);
    }

    led->on_ms  = on_ms;
    led->off_ms = off_ms;
}

void LED_Blink(uint16_t led_number, uint32_t interval_ms) {
    LED_Pulse(led_number, interval_ms, interval_ms);
}

void LED_Update(void) {
    uint32_t current_tick = HAL_GetTick();
    for (int i = 0; i < LED_COUNT; i++) {
        LED_State *led = &leds[i];
        if (led->on_ms == 0)
            continue;

        uint32_t wait = led->is_on ? led->on_ms : led->off_ms;
        if ((uint32_t)(current_tick - led->last_toggle) >= wait) {
            LED_Write(led, !led->is_on);
            led->last_toggle = current_tick;
        }
    }
}

#define LED_PROGRESS_BLINK_MS 250u

void LED_ShowProgress(uint32_t done, uint32_t total, uint8_t count) {
    if (count == 0)
        return;
    if (count > LED_COUNT)
        count = LED_COUNT;

    /* 1 LED at the start, all `count` at the end. */
    uint32_t lit = (total == 0 || done >= total)
                 ? count
                 : 1u + (uint32_t)((uint64_t)done * (count - 1u) / total);

    /* Blink phase from the clock, so the lit LEDs flash together however
       often this is called. */
    uint8_t phase_on = ((HAL_GetTick() / LED_PROGRESS_BLINK_MS) & 1u) == 0;

    for (uint8_t i = 0; i < count; i++) {
        if (i < lit && phase_on)
            LED_On(i);
        else
            LED_Off(i);
    }
}

__attribute__((weak)) void LED_KeepAlive(void) {
    /* Override in main.c to refresh the watchdog. */
}

void LED_LampTest(uint32_t duration_ms, uint32_t toggle_ms) {
    uint32_t t0 = HAL_GetTick();
    uint8_t on = 0;

    while ((uint32_t)(HAL_GetTick() - t0) < duration_ms) {
        on = !on;
        for (int i = 0; i < LED_COUNT; i++) {
            leds[i].on_ms = leds[i].off_ms = 0;   /* stop any blinking */
            LED_Write(&leds[i], on);
        }
        HAL_Delay(toggle_ms);
        LED_KeepAlive();
    }

    for (int i = 0; i < LED_COUNT; i++) {
        LED_Write(&leds[i], 0);
    }
}
