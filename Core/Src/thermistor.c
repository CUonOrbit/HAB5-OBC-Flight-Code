#include "thermistor.h"
#include "stm32f4xx_hal_adc.h"
#include <stdio.h>
#include <math.h>

//must be floats, otherwise division will truncate
#define THERMISTOR_BETA 3950.0f //(K) default value
#define THERMISTOR_A 6.7f //TODO: find actual ABC for better accuracy
#define THERMISTOR_B 7.6f 
#define THERMISTOR_C 420.69f 

/* ---- Public API ---- */

HAL_StatusTypeDef THERMISTOR_Init(THERMISTOR_HandleTypeDef *dev, ADC_HandleTypeDef *hadc, uint32_t adc_channel, uint16_t PULL_UP_R, float VOLTAGE)
{
    //ensure ptrs are valid
    if (dev == NULL || hadc == NULL)
    {
        return HAL_ERROR;
    }
    dev->hadc                    = hadc;                 // which adc bus this sensor is on (e.g. &hadc1), passed in from main.c.
    dev->adc_channel             = adc_channel;          //which channel is mapped to the pin PA1 (double check pin no.)
    dev->PULL_UP_R               = PULL_UP_R;   //(ohms) //value of other resistor in divider, currently is 47kohm
    dev->VOLTAGE                 = VOLTAGE; //(volts)    //value of voltage applied to one end of divider, currently 3V3
    

    return HAL_OK;
}

HAL_StatusTypeDef THERMISTOR_Update(THERMISTOR_HandleTypeDef *dev)
{
    /* No timing check here - the scheduler task controls the rate */
    

    
    HAL_ADC_Start(dev->hadc);
    if (HAL_ADC_PollForConversion(dev->hadc, 10) == HAL_OK){
        //reading good

        //assuming 12bits
        int raw_adc_data = HAL_ADC_GetValue(dev->hadc);

        float voltage = raw_adc_data * 3.3 / (pow(2, 12) - 1); //3.3Vref, 12 bit width
        float resistance_therm = dev->PULL_UP_R * ((dev->VOLTAGE / voltage)   -  1);

        //beta equation
        dev->temperatureK = 1.0f /( 1/298.15  + 1/THERMISTOR_BETA * logf(resistance_therm/10000.0f)); 

        //steinhart equation
        //dev ->temperatureK = 1/ (THERMISTOR_A + THERMISTOR_B * log(resistance_therm) + THERMISTOR_C * pow(log(resistance_therm), 3));

        printf("Raw ADC Data: %d\n", raw_adc_data);
        printf("Voltage Read: %f\n", voltage);
        printf("Thermistor Resistance: %f\n", resistance_therm);
        printf("Temp (C): %f\n", dev->temperatureK - 273.15);
        
    }
    else{
        //reading bad, print some sort of message I suppose
        printf("Thermistor probe polling failed!\n");
    }

    

    return HAL_OK;
}

float THERMISTOR_GetCelsius(THERMISTOR_HandleTypeDef *dev)
{
    return dev->temperatureK - 273.15;  //fat and lazy method
}

float THERMISTOR_GetKelvin(THERMISTOR_HandleTypeDef *dev){
    return dev->temperatureK;
}