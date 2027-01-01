/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * File Name          : freertos.c
  * Description        : Code for freertos applications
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
#include "FreeRTOS.h"
#include "task.h"
#include "main.h"
#include "cmsis_os.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "app.h"
#include "fatfs.h"
#include "ff.h"
#include "OLED.h"
#include "USART.h"
#include "stdio.h"
#include "sd.h"
#include "mpu6050.h"
#include "sdio_sdcard.h"
#include "key.h"
#include "event_groups.h"               // ARM.FreeRTOS::RTOS:Event Groups
#include "semphr.h"                     // ARM.FreeRTOS::RTOS:Core

#include "i2c.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */
void game_task(void * params);
static void SD_ReadDemo(void);

static uint16_t cnt=100;
static SemaphoreHandle_t g_xIICMutex;
static char pcWriteBuffer[300];



/* USER CODE END Variables */
/* Definitions for defaultTask */
osThreadId_t defaultTaskHandle;
const osThreadAttr_t defaultTask_attributes = {
  .name = "defaultTask",
  .stack_size = 4096 * 4,
  .priority = (osPriority_t) osPriorityNormal,
};

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */
void GetI2C(void)
{
	xSemaphoreTake(g_xIICMutex,portMAX_DELAY);
}

void PutI2C(void)
{
	xSemaphoreGive(g_xIICMutex);
}

static void SD_ReadDemo(void)
{
    static DIR dir;
    static FILINFO info;
    static FIL file;
    static char buffer[129];

    FRESULT res;
    FRESULT close_res;
    UINT bytes_read;

    /* MX_FATFS_Init() 已在 main() 中注册驱动 */
    printf("\r\nSD demo started\r\n");

    if (retSD != 0)
    {
        printf("Link driver failed: %u\r\n",
               (unsigned int)retSD);
        return;
    }

    /* 1. 挂载文件系统 */
    res = f_mount(&SDFatFS, SDPath, 1);
    printf("mount: %u\r\n", (unsigned int)res);

    if (res != FR_OK)
        return;

    /* 2. 列出根目录，不递归进入子文件夹 */
    res = f_opendir(&dir, "0:/");
    printf("opendir: %u\r\n", (unsigned int)res);

    if (res != FR_OK)
        return;

    printf("----- root directory -----\r\n");

    for (;;)
    {
        res = f_readdir(&dir, &info);

        if (res != FR_OK)
        {
            printf("readdir failed: %u\r\n",
                   (unsigned int)res);
            break;
        }

        /* 空文件名表示读取结束 */
        if (info.fname[0] == '\0')
            break;

        if (info.fattrib & AM_DIR)
        {
            printf("[DIR]  %s\r\n", info.fname);
        }
        else
        {
            printf("[FILE] %s  %lu bytes\r\n",
                   info.fname,
                   (unsigned long)info.fsize);
        }
    }

    close_res = f_closedir(&dir);

    if (close_res != FR_OK)
    {
        printf("closedir failed: %u\r\n",
               (unsigned int)close_res);
    }

    if (res != FR_OK)
        return;

    /* 3. 以只读方式打开英文文本 */
    res = f_open(&file, "0:/test_english.txt", FA_READ);
    printf("open test_english.txt: %u\r\n",
           (unsigned int)res);

    if (res != FR_OK)
        return;

    printf("----- text begin -----\r\n");

    /* 4. 分块读取直到文件结束 */
    for (;;)
    {
        res = f_read(&file,
                     buffer,
                     sizeof(buffer) - 1,
                     &bytes_read);

        if (res != FR_OK)
        {
            printf("\r\nread failed: %u\r\n",
                   (unsigned int)res);
            break;
        }

        if (bytes_read == 0)
            break;

        buffer[bytes_read] = '\0';

        /* 文本内容中即使有 %，也会作为普通字符输出 */
        printf("%s", buffer);
    }

    printf("\r\n----- text end -----\r\n");

    /* 5. 关闭文件 */
    close_res = f_close(&file);

    if (close_res != FR_OK)
    {
        printf("close failed: %u\r\n",
               (unsigned int)close_res);
    }

    if (res == FR_OK && close_res == FR_OK)
        printf("SD demo finished\r\n");
}

static void bus_dly(void) { for (volatile int i = 0; i < 100; i++); }

/* 0-正常  1-SDA 一直被拉低(硬件问题)  2-重新初始化后仍然 BUSY */
static int I2C1_BusRecover(void)
{
    GPIO_InitTypeDef g = {0};
    int ret = 0;

    HAL_I2C_DeInit(&hi2c1);                 /* 关 I2C1，引脚恢复默认，参数保留 */

    __HAL_RCC_GPIOB_CLK_ENABLE();
    HAL_GPIO_WritePin(IIC1_SCL_GPIO_Port, IIC1_SCL_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(IIC1_SDA_GPIO_Port, IIC1_SDA_Pin, GPIO_PIN_SET);
    g.Pin   = IIC1_SCL_Pin | IIC1_SDA_Pin;  /* PB8/PB9 */
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &g);
    bus_dly();

    /* 最多打 9 个 SCL 时钟，让卡在半个字节中的从机把数据发完、松开 SDA */
    for (int i = 0; i < 9 &&
         HAL_GPIO_ReadPin(IIC1_SDA_GPIO_Port, IIC1_SDA_Pin) == GPIO_PIN_RESET; i++) {
        HAL_GPIO_WritePin(IIC1_SCL_GPIO_Port, IIC1_SCL_Pin, GPIO_PIN_RESET); bus_dly();
        HAL_GPIO_WritePin(IIC1_SCL_GPIO_Port, IIC1_SCL_Pin, GPIO_PIN_SET);   bus_dly();
    }
    if (HAL_GPIO_ReadPin(IIC1_SDA_GPIO_Port, IIC1_SDA_Pin) == GPIO_PIN_RESET)
        ret = 1;

    /* 手动产生一个 STOP 信号 */
    HAL_GPIO_WritePin(IIC1_SCL_GPIO_Port, IIC1_SCL_Pin, GPIO_PIN_RESET); bus_dly();
    HAL_GPIO_WritePin(IIC1_SDA_GPIO_Port, IIC1_SDA_Pin, GPIO_PIN_RESET); bus_dly();
    HAL_GPIO_WritePin(IIC1_SCL_GPIO_Port, IIC1_SCL_Pin, GPIO_PIN_SET);   bus_dly();
    HAL_GPIO_WritePin(IIC1_SDA_GPIO_Port, IIC1_SDA_Pin, GPIO_PIN_SET);   bus_dly();

    /* 复位 I2C1 外设，再按 CubeMX 原参数重新初始化 */
    __HAL_RCC_I2C1_FORCE_RESET();
    __HAL_RCC_I2C1_RELEASE_RESET();
    if (HAL_I2C_Init(&hi2c1) != HAL_OK)
        Error_Handler();

    if (ret == 0 && __HAL_I2C_GET_FLAG(&hi2c1, I2C_FLAG_BUSY))
        ret = 2;
    return ret;
}




/* USER CODE END FunctionPrototypes */

void StartDefaultTask(void *argument);

void MX_FREERTOS_Init(void); /* (MISRA C 2004 rule 8.1) */

/* Hook prototypes */
void vApplicationIdleHook(void);

/* USER CODE BEGIN 2 */
void vApplicationIdleHook( void )
{
   /* vApplicationIdleHook() will only be called if configUSE_IDLE_HOOK is set
   to 1 in FreeRTOSConfig.h. It will be called on each iteration of the idle
   task. It is essential that code added to this hook function never attempts
   to block in any way (for example, call xQueueReceive() with a block time
   specified, or call vTaskDelay()). If the application makes use of the
   vTaskDelete() API function (as this demo application does) then it is also
   important that vApplicationIdleHook() is permitted to return to its calling
   function, because it is the responsibility of the idle task to clean up
   memory allocated by the kernel to any task that has since been deleted. */
	    static TickType_t xLastPrintTick = 0;
    TickType_t xNowTick = xTaskGetTickCount();
//若想通过串口打印对应数据，可以使用以下代码
#if 0
    /* 每 1000ms 打印一次 */
    if ((xNowTick - xLastPrintTick) >= pdMS_TO_TICKS(1000))
    {
        xLastPrintTick = xNowTick;
        vTaskList(pcWriteBuffer);
//        vTaskGetRunTimeStats(pcWriteBuffer);
        for(int i=0;i<16;i++)
            printf("-");
        printf("\r\n");
        printf("%s\r\n",pcWriteBuffer); 
    }
#else
    
#endif
	
}
/* USER CODE END 2 */

/**
  * @brief  FreeRTOS initialization
  * @param  None
  * @retval None
  */
void MX_FREERTOS_Init(void) {
  /* USER CODE BEGIN Init */
//	OLED_Init();
//	MPU6050_Init();
	
  /* USER CODE END Init */

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
	g_xIICMutex = xSemaphoreCreateMutex();
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  /* add queues, ... */
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* creation of defaultTask */
  defaultTaskHandle = osThreadNew(StartDefaultTask, NULL, &defaultTask_attributes);

  /* USER CODE BEGIN RTOS_THREADS */
  /* add threads, ... */
  /* USER CODE END RTOS_THREADS */

  /* USER CODE BEGIN RTOS_EVENTS */
  /* add events, ... */
  /* USER CODE END RTOS_EVENTS */

}

/* USER CODE BEGIN Header_StartDefaultTask */
/**
  * @brief  Function implementing the defaultTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_StartDefaultTask */
void StartDefaultTask(void *argument)
{
  /* USER CODE BEGIN StartDefaultTask */
//  app_task(argument);
	
//	MPU6050_Test();
	/* I²C 总线恢复。必须放在第一句，在任何 I2C 通信之前 */
	int bus_ret = I2C1_BusRecover();   

	GetI2C();
	OLED_Init();
	MPU6050_Init();
	PutI2C();
	
	app_task(argument);                /* 或 MPU6050_Test(); */
	for (;;) vTaskDelay(portMAX_DELAY);
	
  /* USER CODE END StartDefaultTask */
}

/* Private application code --------------------------------------------------*/
/* USER CODE BEGIN Application */

/* USER CODE END Application */

