#include "Display_SPD2010.h"
#include "PCF85063.h"
#include "QMI8658.h"
#include "SD_MMC.h"
#include "TCA9554PWR.h"
#include "BAT_Driver.h"
#include "PWR_Key.h"
#include "LVGL_Welcome.h"
#include "Tuner/Audio_Analysis.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Note: Wireless removed standard Guitar Tuner version.

void Driver_Loop(void *parameter)
{
    // Wireless_Init(); // Removed
    while(1)
    {
        QMI8658_Loop();
        PCF85063_Loop();
        BAT_Get_Volts();
        PWR_Loop();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    vTaskDelete(NULL);
}
void Driver_Init(void)
{
    PWR_Init();
    BAT_Init();
    I2C_Init();
    EXIO_Init();                    
    Flash_Searching();
    PCF85063_Init();
    QMI8658_Init();
    xTaskCreatePinnedToCore(
        Driver_Loop, 
        "Other Driver task",
        4096, 
        NULL, 
        1, 
        NULL, 
        0);
}
void app_main(void)
{
    Driver_Init();

    SD_Init();
    LCD_Init();
    // Audio_Init(); // Not used for Tuner Input (I2S handled in Tuner_Init)
    
    Tuner_Init(); // Initialize Guitar Tuner (I2S + FFT)
    
    LVGL_Init();   // returns the screen object

    // Launch Tuner UI
    Lvgl_Welcome();
}
