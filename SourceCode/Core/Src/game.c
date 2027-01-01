#include <stdlib.h>
#include <stdio.h>

#include "cmsis_os.h"
#include "FreeRTOS.h"                   // ARM.FreeRTOS::RTOS:Core
#include "task.h"                       // ARM.FreeRTOS::RTOS:Core
#include "event_groups.h"               // ARM.FreeRTOS::RTOS:Event Groups
#include "semphr.h"                     // ARM.FreeRTOS::RTOS:Core

//#include "draw.h"
//#include "resources.h"

#include "OLED.h"
//#include "driver_ir_receiver.h"
//#include "driver_passive_buzzer.h"
//#include "driver_rotary_encoder.h"
#include "mpu6050.h"
//#include "beep.h"
//#include "driver_dht11.h"

void game_task(void * params)
{
	
}