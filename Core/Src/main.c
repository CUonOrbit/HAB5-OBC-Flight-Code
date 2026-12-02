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
#include "bmp280.h"
#include "mcp9808.h"
#include "led.h"
#include "logbuffer.h"
#include "foo.h" //TEMPLATE: need to import our template foo component header file
#include "scheduler.h"
#include "w25q128.h"
#include "nvstore.h"
#include "flashlog.h"
#include "microsd.h"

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
#define FLASHLOG_DUMP_ON_BOOT 1

/* Set to 1 to wipe the flash at boot: resets every NV variable (boot count,
   battery usage, log address) and erases the whole log region (~40 s+).
   Runs after the dump if both are 1. MUST be 0 for flight, otherwise a
   reset mid-flight would wipe the logs already stored. */
#define FLASHLOG_RESET_ON_BOOT 0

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
BMP280_HandleTypeDef baro;
MCP9808_HandleTypeDef mcp9808;
FOO_HandleTypeDef foo; //TEMPLATE: we add a PV for foo
W25Q128_HandleTypeDef flash;
NVSTORE_HandleTypeDef nv;   /* non-volatile vars (boot count, battery usage, ...) */
FLASHLOG_HandleTypeDef flashlog;   /* telemetry log in the NOR flash */
LOGBUF_HandleTypeDef logbuf;   /* logs waiting for the next 5 s storage write */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_IWDG_Init(void);
static void MX_SPI1_Init(void);
static void MX_SPI2_Init(void);
/* USER CODE BEGIN PFP */
static void Task_BMP280(void);
static void Task_MCP9808(void);
static void Task_LED(void);
static void Task_FOO(void); //TEMPLATE: we add a task for the foo componenet to be run in the main loop
static void Task_LogSample(void);
static void Task_LogFlush(void);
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

  /* W25Q128 NOR flash on SPI2. Chip select is PB12, labelled FLASH_CS in the .ioc
     and configured as a plain GPIO output (not hardware NSS); the driver drives it.
     No scheduler task of its own: Task_LogFlush writes the logs to it via flashlog. */
  if (W25Q128_Init(&flash, &hspi2, FLASH_CS_GPIO_Port, FLASH_CS_Pin) == HAL_OK)
  {
    printf("W25Q128 OK, %lu bytes\r\n", (unsigned long)W25Q128_GetCapacity(&flash));
#if FLASH_RUN_SELF_TEST
    uint32_t test_sector = W25Q128_GetCapacity(&flash) - W25Q128_SECTOR_SIZE;
    W25Q128_TestResult result = W25Q128_SelfTest(&flash, test_sector);
    printf("W25Q128 self-test @0x%06lX: %s\r\n", (unsigned long)test_sector,
           W25Q128_TestResultToString(result));
#endif

    /* Non-volatile variables live in the first 8 KiB of the flash.
       Count this boot and save it straight away. */
    if (NVSTORE_Init(&nv, &flash) == HAL_OK)
    {
      NVSTORE_Set(&nv, NV_BOOT_COUNT, NVSTORE_Get(&nv, NV_BOOT_COUNT) + 1);
      if (NVSTORE_Save(&nv) != HAL_OK)
      {
        printf("NVSTORE save failed\r\n");
      }
      printf("Boot count: %lu  Battery usage: %lu\r\n",
             (unsigned long)NVSTORE_Get(&nv, NV_BOOT_COUNT),
             (unsigned long)NVSTORE_Get(&nv, NV_BATTERY_USAGE));

      /* Telemetry log goes after the nvstore sectors. It needs NVSTORE to remember
         where it got to, so it's only enabled when NVSTORE is working. */
      if (FLASHLOG_Init(&flashlog, &flash, &nv) == HAL_OK)
      {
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
        printf("FLASHLOG: %lu entries stored, room for %lu more%s\r\n",
               (unsigned long)FLASHLOG_GetEntryCount(&flashlog),
               (unsigned long)FLASHLOG_GetFreeEntries(&flashlog),
               FLASHLOG_IsFull(&flashlog) ? " (FULL)" : "");
      }
    }
    else
    {
      printf("NVSTORE init failed\r\n");
    }
  }
  else
  {
    const uint8_t *id = W25Q128_GetJedecId(&flash);
    printf("W25Q128 init failed - JEDEC ID %02X %02X %02X (expected EF 40 18). "
           "FF FF FF / 00 00 00 = check wiring/CS\r\n", id[0], id[1], id[2]);
  }

  /* microSD on SPI1. Mounts the card and opens the CSV log. */
  MICROSD_Init();

  // Initialize the BMP280 barometer.
  if (BMP280_Init(&baro, &hi2c1, 1000) == HAL_OK)
  {
    Scheduler_AddTask(Task_BMP280, 1000, "bmp280");
  }
  else
  {
    printf("BMP280 init failed - check wiring/address (0x76 vs 0x77)\r\n");
  }

  if (MCP9808_Init(&mcp9808, &hi2c1, MCP9808_I2C_ADDR) == HAL_OK)
  {
    Scheduler_AddTask(Task_MCP9808, 1000, "mcp9808");
  }
  else
  {
    printf("MCP9808 init failed - check wiring/address\r\n");
  }

   /* TEMPLATE: initialize the component.
     &foo     - pointer to the handle that FOO_Init fills in
     &hi2c1   - which I2C bus the sensor is on
     0x68<<1  - sensor's 7-bit I2C address, shifted left 1 because HAL expects that
     Only schedule the task if init succeeded. */
  if (FOO_Init(&foo, &hi2c1, 0x68 << 1) == HAL_OK)
  {
    Scheduler_AddTask(Task_FOO, 1000, "foo");
  }
  else
  {
    printf("FOO init failed - check wiring/address\r\n");
  }

  Scheduler_AddTask(Task_LED, 50, "led"); /* runs LED_Update() for blinking LEDs */

  /* LED test code */
  LED_Blink(0, 100);  /* LED0 blinks every 100 ms  */
  LED_Blink(1, 500);  /* LED1 blinks every 500 ms  */
  LED_Blink(2, 1000); /* LED2 blinks every 1000 ms */
  LED_Blink(3, 333);  /* LED3 blinks every 333 ms  */
  LED_On(4);          /* LED4 stays on             */

  /* Logging: snapshot every sensor at 12.5 Hz into the buffer, and write the
     buffer to storage every 5 s. Added after the sensor tasks so that when
     they're due in the same loop pass, the sensors update first and the log
     gets the newest values. */
  LOGBUF_Init(&logbuf);
  Scheduler_AddTask(Task_LogSample, LOG_SAMPLE_PERIOD_MS, "log_sample");
  Scheduler_AddTask(Task_LogFlush,  LOG_FLUSH_PERIOD_MS,  "log_flush");

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    Scheduler_Update();
    //printf("Temp: %.2f C  Pressure: %.1f Pa\r\n", BMP280_GetTempC(&baro), BMP280_GetPressurePa(&baro));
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
  HAL_GPIO_WritePin(SPI1_CS_GPIO_Port, SPI1_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, LED4_Pin|LED5_Pin|LED6_Pin|LED7_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, LED3_Pin|LED0_Pin|LED1_Pin|LED2_Pin, GPIO_PIN_RESET);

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

  /*Configure GPIO pins : LED3_Pin LED0_Pin LED1_Pin LED2_Pin */
  GPIO_InitStruct.Pin = LED3_Pin|LED0_Pin|LED1_Pin|LED2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
/* Called by FLASHLOG_Reset / FLASHLOG_Dump during their long loops. */
void FLASHLOG_KeepAlive(void)
{
  HAL_IWDG_Refresh(&hiwdg);
}

static void Task_BMP280(void)
{
    BMP280_Update(&baro);
    printf("Temp: %.2f C  Pressure: %.1f Pa\r\n", BMP280_GetTempC(&baro), BMP280_GetPressurePa(&baro));
}

static void Task_MCP9808(void)
{
    if (MCP9808_Update(&mcp9808) == HAL_OK)
    {
        printf("MCP9808 Temp: %.2f C\r\n", MCP9808_GetTempC(&mcp9808));
    }
    else
    {
        printf("MCP9808 read failed\r\n");
    }
}

static void Task_LED(void) {
  LED_Update();
}
//TEMPLATE: here, we define what happens during the foo task in the main loop. 
static void Task_FOO(void)        
{
  FOO_Update(&foo);
  printf("foo: %.3f\r\n", FOO_GetSomeRandomData(&foo));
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
  e.mcp9808_temp_c       = MCP9808_GetTempC(&mcp9808);
  e.ntc_temp_c           = NAN;  /* NTC_GetTempC(&ntc)              */

  e.ms5611_pressure_mbar = NAN;  /* MS5611_GetPressureMbar(&ms5611) */
  e.ms5611_temp_c        = NAN;  /* MS5611_GetTempC(&ms5611)        */

  e.ina228_bus_v         = NAN;  /* INA228_GetBusVoltage(&ina228)   */
  e.ina228_current_ma    = NAN;  /* INA228_GetCurrentmA(&ina228)    */
  e.ina228_power_mw      = NAN;  /* INA228_GetPowermW(&ina228)      */

  for (int i = 0; i < 3; i++)
  {
    e.imu_accel_g[i]     = NAN;  /* IMU_GetAccelG(&imu, i)          */
    e.imu_gyro_dps[i]    = NAN;  /* IMU_GetGyroDps(&imu, i)         */
  }

  LOGBUF_Add(&logbuf, &e);       /* if full, it's dropped and counted */
}

/*
 * Hand the whole buffer to each storage device, then empty it.
 * Expect ~62-63 logs per flush (5000 ms / 80 ms).
 */
static void Task_LogFlush(void)
{
  printf("Log flush: %u logs, %lu dropped total\r\n",
         (unsigned)LOGBUF_GetCount(&logbuf), (unsigned long)LOGBUF_GetDropped(&logbuf));

  /* Flash first: it's quick and doesn't depend on the SD card being healthy. */
  if (FLASHLOG_IsReady(&flashlog) && FLASHLOG_WriteLogs(&flashlog, &logbuf) != HAL_OK)
  {
    printf("FLASHLOG write failed%s\r\n", FLASHLOG_IsFull(&flashlog) ? " - flash log full" : "");
  }

  MICROSD_WriteTo(&logbuf);
  MICROSD_Sync();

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
