#include "microsd.h"
#include "ff.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

#define ARR_LEN(arr) (sizeof(arr)) / sizeof((arr[0]))

static FATFS FatFs; //Fatfs handle
static FIL fil; 		//File handle
static FRESULT fres; //Result after operationss

FRESULT MICROSD_Init(void){
  static uint8_t first_call = 1;
  BYTE open_mode = FA_WRITE | FA_CREATE_ALWAYS;   /* first call: new file */

  if(!first_call){
    /* Recovery: drop whatever is left of the old mount (may fail if the card
       is gone - that's fine), then re-mount and append to the existing file. */
    f_close(&fil);
    f_mount(NULL, "", 0);
    memset(&fil, 0, sizeof(fil));
    open_mode = FA_WRITE | FA_OPEN_APPEND;
  }
  first_call = 0;

  fres = f_mount(&FatFs, "",  1);   /* 1 = mount now, re-initialises the card */
  if(fres != FR_OK){
    myprintf("f_mount error (%i)\r\n", fres);
    return fres;
  }

  fres = f_open(&fil, "HAB5DATA.csv", open_mode);
  if(fres != FR_OK){
    myprintf("f_open error (%i)\r\n", fres);
    f_mount(NULL, "", 0);
    memset(&fil, 0, sizeof(fil));
    return fres;
  }

  if(f_size(&fil) > 0){
    return FR_OK;   /* appending to a file that already has its header */
  }

  UINT bw;
  const char *header = 
    "log_id,"
    "timestamp_ms,"
    "lmt84_temp_c,"
    "mcp9808_temp_c,"
    "ntc_temp_c,"
    "ms5611_pressure_mbar,"
    "ms5611_temp_c,"
    "ina228_bus_v,"
    "ina228_current_ma,"
    "ina228_power_mw,"
    "imu_accel_g[0],"
    "imu_accel_g[1],"
    "imu_accel_g[2],"
    "imu_gyro_dps[0],"
    "imu_gyro_dps[1],"
    "imu_gyro_dps[2]"
    "\r\n";

  fres = f_write(&fil, header, strlen(header), &bw);
  if(fres != FR_OK || bw < strlen(header)){
    myprintf("CSV header write error\r\n");
    f_close(&fil);
    f_mount(NULL, "", 0);
    return fres;
  }
  f_sync(&fil);

  return FR_OK;
}

FRESULT MICROSD_WriteTo(const LOGBUF_HandleTypeDef *buf){
  if(buf == NULL || buf->entries == NULL){
    return FR_INVALID_PARAMETER;
  }
  if(fil.obj.fs == NULL){
    return FR_INVALID_OBJECT;
  }
  if(buf->count == 0){
    return FR_OK;
  }

  char csv_row[256];
  UINT bw;

  for(uint16_t i = 0; i < buf->count; i++){
    int len = snprintf(csv_row, sizeof(csv_row), 
      "%lu,%lu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\r\n", 
      buf->entries[i].log_id,
      buf->entries[i].timestamp_ms, 
      buf->entries[i].lmt84_temp_c, 
      buf->entries[i].mcp9808_temp_c, 
      buf->entries[i].ntc_temp_c, 
      buf->entries[i].ms5611_pressure_mbar,
      buf->entries[i].ms5611_temp_c, 
      buf->entries[i].ina228_bus_v, 
      buf->entries[i].ina228_current_ma, 
      buf->entries[i].ina228_power_mw, 
      buf->entries[i].imu_accel_g[0],
      buf->entries[i].imu_accel_g[1], 
      buf->entries[i].imu_accel_g[2], 
      buf->entries[i].imu_gyro_dps[0], 
      buf->entries[i].imu_gyro_dps[1], 
      buf->entries[i].imu_gyro_dps[2] 
    );

    if(len < 0 || (size_t)len >= sizeof(csv_row)){
      return FR_INT_ERR;
    }
    
    fres = f_write(&fil, csv_row, (UINT)len, &bw);
    if(fres != FR_OK){
      myprintf("f_write error (%i)\r\n", fres);
      return fres;
    }
  }
  return FR_OK;
}

FRESULT MICROSD_Sync(void){
  if (fil.obj.fs == NULL) {
    return FR_INVALID_OBJECT;
  }

  fres = f_sync(&fil);

  if(fres == FR_DISK_ERR || fres == FR_TIMEOUT){
    fres = f_sync(&fil);
  }

  if(fres != FR_OK){
    myprintf("f_sync error (%i)\r\n", fres);
  }

  return fres;
}

FRESULT MICROSD_Unmount(void){
  fres = f_close(&fil);
  fres = f_mount(NULL, "", 0);
  return fres;
}