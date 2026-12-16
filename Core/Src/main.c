/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "fatfs.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <math.h>
#include "mcp9808.h"
#include "led.h"
#include "logbuffer.h"
#include "foo.h" //TEMPLATE: need to import our template foo component header file
#include "scheduler.h"
#include "ms5611.h"
#include "w25q128.h"
#include "nvstore.h"
#include "flashlog.h"
#include "microsd.h"
#include "health.h"

#include <string.h>
#include <stdarg.h>

extern void initialise_monitor_handles(void);
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* Set to 1 to run the flash erase/write/read-back test at startup.
   It ERASES the last 4 KiB sector of the flash, so leave it 0 once
   that sector holds data you care about. */
#define FLASH_RUN_SELF_TEST 0

/* Set to 1 to print every log stored in the flash to the console (CSV) at
   boot. Ground use: recovering data after a flight. MUST be 0 for flight. */
#define FLASHLOG_DUMP_ON_BOOT 0

/* Set to 1 to wipe the flash at boot: resets every NV variable (boot count,
   battery usage, log address) and erases the whole log region (~40 s+).
   Runs after the dump if both are 1. MUST be 0 for flight, otherwise a
   reset mid-flight would wipe the logs already stored. */
#define FLASHLOG_RESET_ON_BOOT 0

/* TEMPLATE: the foo component is an example only (there's no real device),
   so it isn't started. Set to 1 to run it; it will then fail init and show
   as an error on the status LED. */
#define FOO_TEMPLATE_ENABLED 0

/* New-flight boot (NV_NEW_FLIGHT set): every LED blinks for this long,
   toggling every NEW_FLIGHT_LAMP_TOGGLE_MS, before the flash is wiped. */
#define NEW_FLIGHT_LAMP_TEST_MS   3000u
#define NEW_FLIGHT_LAMP_TOGGLE_MS 100u
/* During the wipe LEDs 0..7 are a progress bar: LED 0 blinking at the start,
   all 8 blinking when done (held for NEW_FLIGHT_DONE_HOLD_MS, then cleared). */
#define NEW_FLIGHT_PROGRESS_LEDS  8u
#define NEW_FLIGHT_DONE_HOLD_MS   2000u

/* Status LEDs (see health.h). Each blink is a 250 ms flash.
   Module LED: off while OK; flashes every 2 s while the module is in ERROR
   (re-init being retried).
   System status LED: flashes every 5 s while every module is nominal, every
   2 s while any module is in ERROR. */
#define LED_HEALTH_STATUS   8   /* external status LED, PA2 */
#define LED_HEALTH_MICROSD  0
#define LED_HEALTH_FLASH    1   /* W25Q128 NOR flash (+ NVSTORE, FLASHLOG) */
#define LED_HEALTH_MS5611   2   /* barometer */
#define LED_HEALTH_IMU      3
#define LED_HEALTH_MCP9808  4   /* digital temperature */
#define LED_HEALTH_LMT84    5   /* analog temperature */
#define LED_HEALTH_NTC      6   /* 10k NTC thermistor */
#define LED_HEALTH_INA228   7   /* power monitor */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

IWDG_HandleTypeDef hiwdg;

SPI_HandleTypeDef hspi1;
SPI_HandleTypeDef hspi2;

/* USER CODE BEGIN PV */
MCP9808_HandleTypeDef mcp9808;
MS5611_HandleTypeDef ms5611;   /* barometer: calibration C1-C6, I2C bus, last reading */
FOO_HandleTypeDef foo; //TEMPLATE: we add a PV for foo
W25Q128_HandleTypeDef flash;
NVSTORE_HandleTypeDef nv;   /* non-volatile vars (boot count, battery usage, ...) */
FLASHLOG_HandleTypeDef flashlog;   /* telemetry log in the NOR flash */
LOGBUF_HandleTypeDef logbuf;   /* logs waiting for the next 5 s storage write */
static LOG_Entry last_log;     /* most recent sample, printed by Task_LogPrint */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_IWDG_Init(void);
static void MX_SPI1_Init(void);
static void MX_SPI2_Init(void);
/* USER CODE BEGIN PFP */
static void Task_MCP9808(void);
static void Task_LED(void);
static void Task_FOO(void) __attribute__((unused)); //TEMPLATE: we add a task for the foo componenet to be run in the main loop
static void Task_MS5611(void);
static void Task_LogSample(void);
static void Task_LogFlush(void);
static void Task_LogPrint(void);
static void Task_Health(void);

/* Module init functions: used at boot and for every recovery attempt by the
   health monitor, so each must be safe to call more than once. */
static HAL_StatusTypeDef Start_Flash(void);
static HAL_StatusTypeDef Start_MicroSD(void);
static HAL_StatusTypeDef Start_MCP9808(void);
static HAL_StatusTypeDef Start_MS5611(void);
static HAL_StatusTypeDef Start_FOO(void) __attribute__((unused)); //TEMPLATE: every component gets an init function for the health monitor
static void I2C1_RecoverBus(void);
static void I2C1_Scan(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
void myprintf(const char *fmt, ...) {
  static char buffer[256];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buffer, sizeof(buffer), fmt, args);
  va_end(args);

  printf("%s", buffer);
  fflush(stdout);
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */
  initialise_monitor_handles();
  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_I2C1_Init();
  MX_IWDG_Init();
  MX_SPI1_Init();
  MX_SPI2_Init();
  MX_FATFS_Init();
  /* USER CODE BEGIN 2 */
  Scheduler_Init();

  HEALTH_SetStatusLed(LED_HEALTH_STATUS);

  I2C1_RecoverBus();
  I2C1_Scan();   /* lists every I2C1 address that ACKs (MCP9808 = 0x18, MS5611 = 0x76/0x77) */

  /* Bring up every module through the health monitor (health.h). Each one
     ends up OK (status LED solid) or ERROR (LED blinking, re-init retried
     every retry_ms). Tasks are always scheduled and skip their work while
     their module isn't OK, so a module that recovers just carries on.
     Arguments: id, name, LED, failures in a row before ERROR, retry ms, init. */

  /* W25Q128 NOR flash on SPI2 + NVSTORE + FLASHLOG, as one module.
     Storage modules go into ERROR on the first failed write. */
  if (HEALTH_AddModule(HEALTH_FLASH, "flash", LED_HEALTH_FLASH, 1, 5000, Start_Flash) == HAL_OK)
  {
    /* Boot-only extras: not repeated when the flash is re-initialised. */
#if FLASH_RUN_SELF_TEST
    uint32_t test_sector = W25Q128_GetCapacity(&flash) - W25Q128_SECTOR_SIZE;
    W25Q128_TestResult result = W25Q128_SelfTest(&flash, test_sector);
    printf("W25Q128 self-test @0x%06lX: %s\r\n", (unsigned long)test_sector,
           W25Q128_TestResultToString(result));
#endif
#if FLASHLOG_DUMP_ON_BOOT
    if (FLASHLOG_Dump(&flashlog) != HAL_OK)
    {
      printf("FLASHLOG dump failed\r\n");
    }
#endif
#if FLASHLOG_RESET_ON_BOOT
    if (FLASHLOG_Reset(&flashlog) != HAL_OK)
    {
      printf("FLASHLOG reset failed\r\n");
    }
#endif
  }

  /* microSD on SPI1. Re-init can block a few seconds with a bad card, so
     don't retry it more often than the 5 s log flush. */
  HEALTH_AddModule(HEALTH_MICROSD, "microsd", LED_HEALTH_MICROSD, 1, 5000, Start_MicroSD);

  /* Sensors: 3 failed reads in a row before ERROR, so one glitch on the
     bus doesn't trigger a re-init. */
  HEALTH_AddModule(HEALTH_MCP9808, "mcp9808", LED_HEALTH_MCP9808, 3, 2000, Start_MCP9808);
  HEALTH_AddModule(HEALTH_MS5611,  "ms5611",  LED_HEALTH_MS5611,  3, 2000, Start_MS5611);

  /* TODO: register each sensor here as its driver is added (its LED stays
     off until then):
     HEALTH_AddModule(HEALTH_IMU,    "imu",    LED_HEALTH_IMU,    3, 2000, Start_IMU);
     HEALTH_AddModule(HEALTH_LMT84,  "lmt84",  LED_HEALTH_LMT84,  3, 2000, Start_LMT84);
     HEALTH_AddModule(HEALTH_NTC,    "ntc",    LED_HEALTH_NTC,    3, 2000, Start_NTC);
     HEALTH_AddModule(HEALTH_INA228, "ina228", LED_HEALTH_INA228, 3, 2000, Start_INA228); */

  /* TEMPLATE: register the component with the health monitor.
     HEALTH_FOO      - its entry in the HEALTH_ModuleId enum (health.h)
     HEALTH_NO_LED   - its status LED number, or HEALTH_NO_LED if it has none
     3, 2000         - ERROR after 3 failed updates in a row; retry init every 2 s
     Start_FOO       - init function, called now and for every recovery attempt
     The task is scheduled whether or not init worked (it checks HEALTH_IsOk).
     (Disabled by FOO_TEMPLATE_ENABLED: a real component has no #if.) */
#if FOO_TEMPLATE_ENABLED
  HEALTH_AddModule(HEALTH_FOO, "foo", HEALTH_NO_LED, 3, 2000, Start_FOO);
  Scheduler_AddTask(Task_FOO, 1000, "foo");
#endif

  Scheduler_AddTask(Task_MCP9808, 1000, "mcp9808");

  /* 100 ms: each call alternates a pressure / temperature conversion, so a
     full reading every 200 ms (5 Hz). */
  Scheduler_AddTask(Task_MS5611, 100, "ms5611");

  Scheduler_AddTask(Task_LED, 50, "led"); /* runs LED_Update() for blinking LEDs */
  Scheduler_AddTask(Task_Health, HEALTH_TASK_PERIOD_MS, "health"); /* re-init modules in ERROR */

  /* Logging: snapshot every sensor at 12.5 Hz into the buffer, and write the
     buffer to storage every 5 s. Added after the sensor tasks so that when
     they're due in the same loop pass, the sensors update first and the log
     gets the newest values. */
  LOGBUF_Init(&logbuf);
  Scheduler_AddTask(Task_LogSample, LOG_SAMPLE_PERIOD_MS, "log_sample");
  Scheduler_AddTask(Task_LogFlush,  LOG_FLUSH_PERIOD_MS,  "log_flush");
  Scheduler_AddTask(Task_LogPrint,  2000,                 "log_print");   /* console snapshot */

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    Scheduler_Update();
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    HAL_IWDG_Refresh(&hiwdg);
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI|RCC_OSCILLATORTYPE_LSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.LSIState = RCC_LSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_NONE;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.ClockSpeed = 100000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief IWDG Initialization Function
  * @param None
  * @retval None
  */
static void MX_IWDG_Init(void)
{

  /* USER CODE BEGIN IWDG_Init 0 */

  /* USER CODE END IWDG_Init 0 */

  /* USER CODE BEGIN IWDG_Init 1 */

  /* USER CODE END IWDG_Init 1 */
  hiwdg.Instance = IWDG;
  hiwdg.Init.Prescaler = IWDG_PRESCALER_64;
  hiwdg.Init.Reload = 2499;
  if (HAL_IWDG_Init(&hiwdg) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN IWDG_Init 2 */

  /* USER CODE END IWDG_Init 2 */

}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_256;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * @brief SPI2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI2_Init(void)
{

  /* USER CODE BEGIN SPI2_Init 0 */

  /* USER CODE END SPI2_Init 0 */

  /* USER CODE BEGIN SPI2_Init 1 */

  /* USER CODE END SPI2_Init 1 */
  /* SPI2 parameter configuration*/
  hspi2.Instance = SPI2;
  hspi2.Init.Mode = SPI_MODE_MASTER;
  hspi2.Init.Direction = SPI_DIRECTION_2LINES;
  hspi2.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi2.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi2.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi2.Init.NSS = SPI_NSS_SOFT;
  hspi2.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_2;
  hspi2.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi2.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi2.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi2.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI2_Init 2 */

  /* USER CODE END SPI2_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, LED8_Pin|LED3_Pin|LED0_Pin|LED1_Pin
                          |LED2_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(SPI1_CS_GPIO_Port, SPI1_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, LED4_Pin|LED5_Pin|LED6_Pin|LED7_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pins : LED8_Pin LED3_Pin LED0_Pin LED1_Pin
                           LED2_Pin */
  GPIO_InitStruct.Pin = LED8_Pin|LED3_Pin|LED0_Pin|LED1_Pin
                          |LED2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : SPI1_CS_Pin */
  GPIO_InitStruct.Pin = SPI1_CS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(SPI1_CS_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : LED4_Pin LED5_Pin LED6_Pin LED7_Pin */
  GPIO_InitStruct.Pin = LED4_Pin|LED5_Pin|LED6_Pin|LED7_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : FLASH_CS_Pin */
  GPIO_InitStruct.Pin = FLASH_CS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(FLASH_CS_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
/* Called by FLASHLOG_Reset / FLASHLOG_Dump during their long loops. */
void FLASHLOG_KeepAlive(void)
{
  HAL_IWDG_Refresh(&hiwdg);
}

/* Called by FLASHLOG_Reset after every erase: progress bar on LEDs 0-7. */
void FLASHLOG_ResetProgress(uint32_t done, uint32_t total)
{
  LED_ShowProgress(done, total, NEW_FLIGHT_PROGRESS_LEDS);
}

/* Called by LED_LampTest on every toggle. */
void LED_KeepAlive(void)
{
  HAL_IWDG_Refresh(&hiwdg);
}

/* Called by the health monitor just before each re-init attempt. */
void HEALTH_KeepAlive(void)
{
  HAL_IWDG_Refresh(&hiwdg);
}

/* ---- Module init functions (boot + recovery) ---------------------------- */

/* W25Q128 NOR flash on SPI2. Chip select is PB12, labelled FLASH_CS in the .ioc
   and configured as a plain GPIO output (not hardware NSS); the driver drives it.
   No scheduler task of its own: Task_LogFlush writes the logs to it via flashlog.
   NVSTORE and FLASHLOG depend on it, so all three are one health module.
   Re-running this is safe: NVSTORE reloads the newest saved record and
   FLASHLOG picks up the saved write address. */
static HAL_StatusTypeDef Start_Flash(void)
{
  static uint8_t boot_counted = 0;   /* count the boot once, not on every recovery */
  static uint8_t new_flight_checked = 0;   /* check NV_NEW_FLIGHT once per power-up */

  if (W25Q128_Init(&flash, &hspi2, FLASH_CS_GPIO_Port, FLASH_CS_Pin) != HAL_OK)
  {
    const uint8_t *id = W25Q128_GetJedecId(&flash);
    printf("W25Q128 init failed - JEDEC ID %02X %02X %02X (expected EF 40 18). "
           "FF FF FF / 00 00 00 = check wiring/CS\r\n", id[0], id[1], id[2]);
    return HAL_ERROR;
  }
  printf("W25Q128 OK, %lu bytes\r\n", (unsigned long)W25Q128_GetCapacity(&flash));

  /* Non-volatile variables live in the first 8 KiB of the flash. */
  if (NVSTORE_Init(&nv, &flash) != HAL_OK)
  {
    printf("NVSTORE init failed\r\n");
    return HAL_ERROR;
  }

  /* Telemetry log goes after the nvstore sectors and uses NVSTORE to
     remember where it got to. */
  if (FLASHLOG_Init(&flashlog, &flash, &nv) != HAL_OK)
  {
    printf("FLASHLOG init failed\r\n");
    return HAL_ERROR;
  }

  /* New flight requested (NVSTORE_RequestNewFlight, over UART on the ground)?
     Blink every LED to signal it, then FLASHLOG_Reset(): it zeroes every NV
     variable (boot count, battery usage, log address, NV_NEW_FLIGHT) FIRST,
     then erases the flash log region (~40 s+, feeds the watchdog). The SD
     card is not touched. A reset part-way through never repeats the wipe.
     Only checked on the first successful start: a flash recovery mid-flight
     must never wipe the logs. Done before the boot is counted, so the first
     boot of the new flight is boot 1. */
  if (!new_flight_checked)
  {
    new_flight_checked = 1;
    /* Debug: breakpoint on the next line and type  nv.values[3] = 1  in the
       Debug Console to force a new-flight boot. */
    if (NVSTORE_IsNewFlightRequested(&nv))
    {
      printf("NEW FLIGHT: resetting NV variables and wiping the flash log (SD card untouched)\r\n");
      LED_LampTest(NEW_FLIGHT_LAMP_TEST_MS, NEW_FLIGHT_LAMP_TOGGLE_MS);

      /* LEDs 0-7 show the erase progress (FLASHLOG_ResetProgress below). */
      HAL_StatusTypeDef status = FLASHLOG_Reset(&flashlog);

      /* Done: hold "all blinking" for a moment, then clear the LEDs - the
         health monitor only drives the LEDs of registered modules. */
      uint32_t t0 = HAL_GetTick();
      while (status == HAL_OK && (HAL_GetTick() - t0) < NEW_FLIGHT_DONE_HOLD_MS)
      {
        LED_ShowProgress(1, 1, NEW_FLIGHT_PROGRESS_LEDS);
        HAL_Delay(50);
        HAL_IWDG_Refresh(&hiwdg);
      }
      for (uint16_t i = 0; i < NEW_FLIGHT_PROGRESS_LEDS; i++)
      {
        LED_Off(i);
      }

      if (status != HAL_OK)
      {
        printf("NEW FLIGHT: reset FAILED\r\n");
        return HAL_ERROR;
      }
    }
  }

  if (!boot_counted)
  {
    NVSTORE_Set(&nv, NV_BOOT_COUNT, NVSTORE_Get(&nv, NV_BOOT_COUNT) + 1);
    if (NVSTORE_Save(&nv) != HAL_OK)
    {
      printf("NVSTORE save failed\r\n");
      return HAL_ERROR;
    }
    boot_counted = 1;
  }
  printf("Boot count: %lu  Battery usage: %lu\r\n",
         (unsigned long)NVSTORE_Get(&nv, NV_BOOT_COUNT),
         (unsigned long)NVSTORE_Get(&nv, NV_BATTERY_USAGE));

  printf("FLASHLOG: %lu entries stored, room for %lu more%s\r\n",
         (unsigned long)FLASHLOG_GetEntryCount(&flashlog),
         (unsigned long)FLASHLOG_GetFreeEntries(&flashlog),
         FLASHLOG_IsFull(&flashlog) ? " (FULL)" : "");
  return HAL_OK;
}

/* microSD on SPI1. Mounts the card and opens the CSV log (appends on re-init). */
static HAL_StatusTypeDef Start_MicroSD(void)
{
  return (MICROSD_Init() == FR_OK) ? HAL_OK : HAL_ERROR;
}

static HAL_StatusTypeDef Start_MCP9808(void)
{
  I2C1_RecoverBus();
  if (MCP9808_Init(&mcp9808, &hi2c1, MCP9808_I2C_ADDR) != HAL_OK)
  {
    printf("MCP9808 init failed - check wiring/address\r\n");
    return HAL_ERROR;
  }
  return HAL_OK;
}

/* MS5611 barometer on I2C1. Address is 0b111011C, C = NOT CSB:
   CSB high = 0x76, CSB low = 0x77. Our board ACKs at 0x77 (confirmed by
   the boot "I2C1 scan" line). */
#define MS5611_I2C_ADDR  (0x77 << 1)

static HAL_StatusTypeDef Start_MS5611(void)
{
  I2C1_RecoverBus();

  /* Check for an ACK first so the log says *why* init failed. */
  if (HAL_I2C_IsDeviceReady(&hi2c1, MS5611_I2C_ADDR, 2, 10) != HAL_OK)
  {
    printf("MS5611 init failed - no ACK at 0x%02X (wiring/power/PS pin, or address 0x76 vs 0x77)\r\n",
           MS5611_I2C_ADDR >> 1);
    return HAL_ERROR;
  }
  if (MS5611_Init(&ms5611, &hi2c1, MS5611_I2C_ADDR) != HAL_OK)
  {
    printf("MS5611 init failed - ACKed at 0x%02X but reset/PROM read or PROM CRC failed\r\n",
           MS5611_I2C_ADDR >> 1);
    return HAL_ERROR;
  }
  printf("MS5611 PROM C1-C6: %u %u %u %u %u %u\r\n",
         ms5611.C1, ms5611.C2, ms5611.C3, ms5611.C4, ms5611.C5, ms5611.C6);
  return HAL_OK;
}

/* Print the address of every device that ACKs on I2C1 (debug aid at boot). */
static void I2C1_Scan(void)
{
  uint8_t found = 0;
  printf("I2C1 scan:");
  for (uint16_t addr = 0x08; addr < 0x78; addr++)
  {
    if (HAL_I2C_IsDeviceReady(&hi2c1, addr << 1, 1, 2) == HAL_OK)
    {
      printf(" 0x%02X", addr);
      found++;
    }
  }
  printf(found ? "\r\n" : " no devices found\r\n");
}

/* TEMPLATE: the component's init function for the health monitor.
     &foo     - pointer to the handle that FOO_Init fills in
     &hi2c1   - which I2C bus the sensor is on
     0x68<<1  - sensor's 7-bit I2C address, shifted left 1 because HAL expects that
   I2C components call I2C1_RecoverBus() first in case a device is holding the bus. */
static HAL_StatusTypeDef Start_FOO(void)
{
  I2C1_RecoverBus();
  if (FOO_Init(&foo, &hi2c1, 0x68 << 1) != HAL_OK)
  {
    printf("FOO init failed - check wiring/address\r\n");
    return HAL_ERROR;
  }
  return HAL_OK;
}

/*
 * Free I2C1 if it's stuck. If a sensor resets or glitches mid-transfer it can
 * keep holding SDA low, and the STM32 I2C peripheral can latch its BUSY flag;
 * either way every transfer on the bus then fails. Fix: clock SCL by hand
 * (up to 9 pulses) until the device lets go of SDA, send a STOP, then reset
 * and re-initialise the peripheral. Does nothing if the bus is idle.
 * I2C1: SCL = PB6, SDA = PB7 (see HAL_I2C_MspInit).
 */
static void I2C1_RecoverBus(void)
{
  const uint16_t SCL = GPIO_PIN_6;
  const uint16_t SDA = GPIO_PIN_7;

  if (HAL_GPIO_ReadPin(GPIOB, SDA) == GPIO_PIN_SET &&
      !__HAL_I2C_GET_FLAG(&hi2c1, I2C_FLAG_BUSY))
  {
    return;   /* bus is fine */
  }
  printf("I2C1 bus stuck - recovering\r\n");

  HAL_I2C_DeInit(&hi2c1);   /* releases PB6/PB7 */

  /* Both lines as open-drain outputs, released (high). */
  GPIO_InitTypeDef g = {0};
  g.Pin   = SCL | SDA;
  g.Mode  = GPIO_MODE_OUTPUT_OD;
  g.Pull  = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_WritePin(GPIOB, SCL | SDA, GPIO_PIN_SET);
  HAL_GPIO_Init(GPIOB, &g);
  HAL_Delay(1);

  /* Clock out whatever byte the device thinks it's sending. */
  for (int i = 0; i < 9 && HAL_GPIO_ReadPin(GPIOB, SDA) == GPIO_PIN_RESET; i++)
  {
    HAL_GPIO_WritePin(GPIOB, SCL, GPIO_PIN_RESET);
    HAL_Delay(1);
    HAL_GPIO_WritePin(GPIOB, SCL, GPIO_PIN_SET);
    HAL_Delay(1);
  }

  /* STOP condition: SDA low -> high while SCL is high. */
  HAL_GPIO_WritePin(GPIOB, SCL, GPIO_PIN_RESET);
  HAL_Delay(1);
  HAL_GPIO_WritePin(GPIOB, SDA, GPIO_PIN_RESET);
  HAL_Delay(1);
  HAL_GPIO_WritePin(GPIOB, SCL, GPIO_PIN_SET);
  HAL_Delay(1);
  HAL_GPIO_WritePin(GPIOB, SDA, GPIO_PIN_SET);
  HAL_Delay(1);

  /* Reset the peripheral (clears a latched BUSY flag), then set it up again.
     HAL_I2C_Init -> HAL_I2C_MspInit puts the pins back in I2C mode. */
  __HAL_RCC_I2C1_FORCE_RESET();
  __HAL_RCC_I2C1_RELEASE_RESET();
  MX_I2C1_Init();
}

/* ---- Tasks -------------------------------------------------------------- */

static void Task_Health(void)
{
  HEALTH_Update();
}

static void Task_MCP9808(void)
{
  if (!HEALTH_IsOk(HEALTH_MCP9808))
  {
    return;
  }
  HAL_StatusTypeDef status = MCP9808_Update(&mcp9808);
  HEALTH_Report(HEALTH_MCP9808, status);
  if (status != HAL_OK)
  {
    printf("MCP9808 read failed\r\n");
  }
  /* Readings are printed by Task_LogPrint. */
}

static void Task_LED(void) {
  LED_Update();
}
//TEMPLATE: here, we define what happens during the foo task in the main loop.
//Skip the work while the component is in ERROR, and report every result to
//the health monitor so it can tell when the component has failed.
static void Task_FOO(void)
{
  if (!HEALTH_IsOk(HEALTH_FOO))
  {
    return;
  }
  HAL_StatusTypeDef status = FOO_Update(&foo);
  HEALTH_Report(HEALTH_FOO, status);
  if (status == HAL_OK)
  {
    printf("foo: %.3f\r\n", FOO_GetSomeRandomData(&foo));
  }
}

static void Task_MS5611(void)
{
  if (!HEALTH_IsOk(HEALTH_MS5611))
  {
    return;
  }
  /* Returns HAL_OK while a conversion is still in progress, so only real bus
     or data errors count towards the failure limit. */
  HAL_StatusTypeDef status = MS5611_Update(&ms5611);
  HEALTH_Report(HEALTH_MS5611, status);
  if (status != HAL_OK)
  {
    printf("MS5611 read failed\r\n");
  }
  /* Readings are printed by Task_LogPrint. */
}

/*
 * Build one log from the latest cached value of every sensor.
 * Each sensor's own task updates its handle at that sensor's rate; the
 * getters just return the cached value. So a sensor that hasn't produced a
 * new reading since the last log simply repeats its previous one.
 *
 * TODO: as each sensor driver is added, replace its NAN with its getter.
 * NAN (not 0) means "no data" shows up clearly in post-flight analysis.
 */
static void Task_LogSample(void)
{
  static uint32_t next_log_id = 0;  /* counts every sample, even ones the buffer drops */
  LOG_Entry e;

  e.log_id               = next_log_id++;
  e.timestamp_ms         = HAL_GetTick();

  e.lmt84_temp_c         = NAN;  /* LMT84_GetTempC(&lmt84)          */
  /* A sensor in ERROR logs NAN rather than its last (stale) good value. */
  e.mcp9808_temp_c       = HEALTH_IsOk(HEALTH_MCP9808) ? MCP9808_GetTempC(&mcp9808) : NAN;
  e.ntc_temp_c           = NAN;  /* NTC_GetTempC(&ntc)              */

  e.ms5611_pressure_mbar = HEALTH_IsOk(HEALTH_MS5611) ? MS5611_GetPressureMbar(&ms5611) : NAN;
  e.ms5611_temp_c        = HEALTH_IsOk(HEALTH_MS5611) ? MS5611_GetTempC(&ms5611)        : NAN;

  e.ina228_bus_v         = NAN;  /* INA228_GetBusVoltage(&ina228)   */
  e.ina228_current_ma    = NAN;  /* INA228_GetCurrentmA(&ina228)    */
  e.ina228_power_mw      = NAN;  /* INA228_GetPowermW(&ina228)      */

  for (int i = 0; i < 3; i++)
  {
    e.imu_accel_g[i]     = NAN;  /* IMU_GetAccelG(&imu, i)          */
    e.imu_gyro_dps[i]    = NAN;  /* IMU_GetGyroDps(&imu, i)         */
  }

  LOGBUF_Add(&logbuf, &e);       /* if full, it's dropped and counted */
  last_log = e;                  /* kept for Task_LogPrint */
}

/*
 * Print the most recent log to the console, one labelled line per group.
 * Every sensor runs at its own rate, so this shows one consistent snapshot
 * instead of each sensor printing on its own schedule. nan = no data
 * (sensor not fitted yet, or in ERROR).
 */
static void Task_LogPrint(void)
{
  const LOG_Entry *e = &last_log;

  printf("---- log #%lu  t=%lu ms ----\r\n",
         (unsigned long)e->log_id, (unsigned long)e->timestamp_ms);
  printf("  Temp     MCP9808: %.2f C   LMT84: %.2f C   NTC: %.2f C\r\n",
         e->mcp9808_temp_c, e->lmt84_temp_c, e->ntc_temp_c);
  printf("  MS5611   Pressure: %.2f mbar   Temp: %.2f C\r\n",
         e->ms5611_pressure_mbar, e->ms5611_temp_c);
  printf("  INA228   Bus: %.3f V   Current: %.2f mA   Power: %.2f mW\r\n",
         e->ina228_bus_v, e->ina228_current_ma, e->ina228_power_mw);
  printf("  IMU      Accel: %.3f %.3f %.3f g   Gyro: %.2f %.2f %.2f dps\r\n",
         e->imu_accel_g[0], e->imu_accel_g[1], e->imu_accel_g[2],
         e->imu_gyro_dps[0], e->imu_gyro_dps[1], e->imu_gyro_dps[2]);
}

/*
 * Hand the whole buffer to each storage device, then empty it.
 * Expect ~62-63 logs per flush (5000 ms / 80 ms).
 */
static void Task_LogFlush(void)
{
  printf("Log flush: %u logs, %lu dropped total\r\n",
         (unsigned)LOGBUF_GetCount(&logbuf), (unsigned long)LOGBUF_GetDropped(&logbuf));

  /* Flash first: it's quick and doesn't depend on the SD card being healthy.
     A full log region isn't a hardware fault, so it doesn't count as a failure. */
  if (HEALTH_IsOk(HEALTH_FLASH) && !FLASHLOG_IsFull(&flashlog))
  {
    HAL_StatusTypeDef status = FLASHLOG_WriteLogs(&flashlog, &logbuf);
    if (FLASHLOG_IsFull(&flashlog))
    {
      printf("FLASHLOG full - later logs go to the SD card only\r\n");
      status = HAL_OK;
    }
    else if (status != HAL_OK)
    {
      printf("FLASHLOG write failed\r\n");
    }
    HEALTH_Report(HEALTH_FLASH, status);
  }

  if (HEALTH_IsOk(HEALTH_MICROSD))
  {
    FRESULT res = MICROSD_WriteTo(&logbuf);
    if (res == FR_OK)
    {
      res = MICROSD_Sync();
    }
    HEALTH_Report(HEALTH_MICROSD, (res == FR_OK) ? HAL_OK : HAL_ERROR);
  }

  LOGBUF_Clear(&logbuf);
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */