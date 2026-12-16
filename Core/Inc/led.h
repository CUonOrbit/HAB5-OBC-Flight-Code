
#ifndef LED_H
#define LED_H

#include "main.h"

#define LED_COUNT 9   /* LEDs 0-8 (8 = external status LED) */

// Control an LED by its GPIOB pin number
void LED_On(uint16_t pin);
void LED_Off(uint16_t pin);
void LED_Blink(uint16_t pin, uint32_t interval_ms);   // on interval_ms, off interval_ms
void LED_Pulse(uint16_t pin, uint32_t on_ms, uint32_t off_ms); // on on_ms, then off off_ms, repeat
void LED_Update(void);


void LED_LampTest(uint32_t duration_ms, uint32_t toggle_ms);

void LED_ShowProgress(uint32_t done, uint32_t total, uint8_t count);

/* Weak, empty by default. Override in main.c to refresh the watchdog. */
void LED_KeepAlive(void);

#endif