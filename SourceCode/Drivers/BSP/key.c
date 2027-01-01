#include "key.h"
#include "led.h"
#include "OLED.h"
#include "gpio.h"
#include "FreeRTOS.h"                   // ARM.FreeRTOS::RTOS:Core
#include "task.h"                       // ARM.FreeRTOS::RTOS:Core
int Key_Read(void)
{ 
	if (GPIO_PIN_RESET == HAL_GPIO_ReadPin(KEY0_GPIO_Port, KEY0_Pin))
	{
		vTaskDelay(pdMS_TO_TICKS(20));
		do
        {
            while (GPIO_PIN_RESET == HAL_GPIO_ReadPin(KEY0_GPIO_Port, KEY0_Pin))
                vTaskDelay(pdMS_TO_TICKS(5));
            /* 松开消抖 */
            vTaskDelay(pdMS_TO_TICKS(20));
        } while (GPIO_PIN_RESET == HAL_GPIO_ReadPin(KEY0_GPIO_Port, KEY0_Pin));
		return 0;
	}
	if (GPIO_PIN_RESET == HAL_GPIO_ReadPin(KEY1_GPIO_Port, KEY1_Pin))
	{
		vTaskDelay(pdMS_TO_TICKS(20));
		do
        {
            while (GPIO_PIN_RESET == HAL_GPIO_ReadPin(KEY1_GPIO_Port, KEY1_Pin))
                vTaskDelay(pdMS_TO_TICKS(5));
            /* 松开消抖 */
            vTaskDelay(pdMS_TO_TICKS(20));
        } while (GPIO_PIN_RESET == HAL_GPIO_ReadPin(KEY1_GPIO_Port, KEY1_Pin));
		return 1;
	}
	
	if (GPIO_PIN_RESET == HAL_GPIO_ReadPin(KEY2_GPIO_Port, KEY2_Pin))
	{
		vTaskDelay(pdMS_TO_TICKS(20));
		do
        {
            while (GPIO_PIN_RESET == HAL_GPIO_ReadPin(KEY2_GPIO_Port, KEY2_Pin))
                vTaskDelay(pdMS_TO_TICKS(5));
            /* 松开消抖 */
            vTaskDelay(pdMS_TO_TICKS(20));
        } while (GPIO_PIN_RESET == HAL_GPIO_ReadPin(KEY2_GPIO_Port, KEY2_Pin));
		return 2;
	}
	
	if (GPIO_PIN_SET == HAL_GPIO_ReadPin(WK_UP_GPIO_Port, WK_UP_Pin))
	{
		vTaskDelay(pdMS_TO_TICKS(20));
		do
        {
            while (GPIO_PIN_SET == HAL_GPIO_ReadPin(WK_UP_GPIO_Port, WK_UP_Pin))
                vTaskDelay(pdMS_TO_TICKS(5));
            /* 松开消抖 */
            vTaskDelay(pdMS_TO_TICKS(20));
        } while (GPIO_PIN_SET == HAL_GPIO_ReadPin(WK_UP_GPIO_Port, WK_UP_Pin));
		return 3;
	}
	return -1;
}

void Key_Test(void)
{
    int len;
    int val;
	OLED_Init();

    while (1)
    {
		val = Key_Read();
		if(val != -1)
		{
			OLED_ShowString(0, 16, "Key Num: ",OLED_8X16);
			OLED_ShowNum(10*8,16,val,2,OLED_8X16);
		}
        OLED_Update();
		vTaskDelay(pdMS_TO_TICKS(5));
    }
}

