#include "string.h"
#include "usart.h"
#include "sdio_sdcard.h"
#include "sdio.h"
#include <stdio.h>

HAL_SD_CardInfoTypeDef g_sd_card_info_handle; /* SD卡信息结构体 */

uint8_t sd_init(void)
{
	if (HAL_SD_GetCardInfo(&hsd, &g_sd_card_info_handle) != HAL_OK)
    {
        return 1;
    }

    return 0;
}

/**
 * @brief       获取卡信息函数
 * @param       cardinfo:SD卡信息句柄
 * @retval      返回值:读取卡信息状态值
 */
uint8_t get_sd_card_info(HAL_SD_CardInfoTypeDef *cardinfo)
{
    uint8_t sta;
    
    sta = HAL_SD_GetCardInfo(&hsd, cardinfo);
    
    return sta;
}

/**
 * @brief       判断SD卡是否可以传输(读写)数据
 * @param       无
 * @retval      返回值:SD_TRANSFER_OK      传输完成，可以继续下一次传输
                       SD_TRANSFER_BUSY SD 卡正忙，不可以进行下一次传输
 */
uint8_t get_sd_card_state(void)
{
    return ((HAL_SD_GetCardState(&hsd) == HAL_SD_CARD_TRANSFER) ? SD_TRANSFER_OK : SD_TRANSFER_BUSY);
}

/**
 * @brief       读SD卡(fatfs/usb调用)
 * @param       pbuf  : 数据缓存区
 * @param       saddr : 扇区地址
 * @param       cnt   : 扇区个数
 * @retval      0, 正常;  其他, 错误代码(详见SD_Error定义);
 */
uint8_t sd_read_disk(uint8_t *pbuf, uint32_t saddr, uint32_t cnt)
{
    uint8_t sta = HAL_OK;
    uint32_t timeout = SD_TIMEOUT;
    long long lsector = saddr;                                                                    
    sta = HAL_SD_ReadBlocks(&hsd, (uint8_t *)pbuf, lsector, cnt, SD_TIMEOUT); 
	if (sta != HAL_OK)
	{
		return sta;
	}
    while (get_sd_card_state() != SD_TRANSFER_OK)
    {
        if (timeout-- == 0)
        {
            sta = SD_TRANSFER_BUSY;
			break;
        }
    } 
    return sta;
}

/**
 * @brief       写SD卡(fatfs/usb调用)
 * @param       pbuf  : 数据缓存区
 * @param       saddr : 扇区地址
 * @param       cnt   : 扇区个数
 * @retval      0, 正常;  其他, 错误代码(详见SD_Error定义);
 */
uint8_t sd_write_disk(uint8_t *pbuf, uint32_t saddr, uint32_t cnt)
{
    uint8_t sta = HAL_OK;
    uint32_t timeout = SD_TIMEOUT;
    long long lsector = saddr;
    
                                                                      
    sta = HAL_SD_WriteBlocks(&hsd, (uint8_t *)pbuf, lsector, cnt, SD_TIMEOUT);
	if (sta != HAL_OK)
	{
		return sta;
	}
    while (get_sd_card_state() != SD_TRANSFER_OK)
    {
        if (timeout-- == 0)
        {
            sta = SD_TRANSFER_BUSY;
			break;
        }
    }
    
    return sta;
}

void sd_test(void)
{
    /* 静态缓冲区，避免占用任务栈 */
    static uint8_t buffer[512];

    uint8_t res;
    uint32_t i;
    uint32_t sector = 0;   /* 要读取的扇区编号 */
	
	
	printf("B: before sector read\r\n");
	fflush(stdout);
    /*
     * 前提：已执行 MX_SDIO_SD_Init()
     * 这里只读取，不写入 SD 卡
     */
    res = sd_read_disk(buffer, sector, 1);
	printf("C: read returned, res=%u\r\n", (unsigned int)res);
	fflush(stdout);
	
	
    if (res != 0)
    {
        printf("Read sector %lu failed, code=%u\r\n",
               (unsigned long)sector,
               (unsigned int)res);
        return;
    }

    printf("Sector %lu:\r\n", (unsigned long)sector);

   /* 每行输出 16 字节，左侧为扇区内偏移 */
    for (i = 0; i < sizeof(buffer); i++)
    {
        if ((i % 16) == 0)
        {
            printf("%03lX: ", (unsigned long)i);
        }

        printf("%02X ", (unsigned int)buffer[i]);

        if ((i % 16) == 15)
        {
            printf("\r\n");
        }
    }
}
