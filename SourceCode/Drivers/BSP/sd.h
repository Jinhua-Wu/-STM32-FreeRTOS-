#ifndef APP_SD_H
#define APP_SD_H

#include <stdbool.h>

typedef enum {
    SD_NO_ACTION,	//无动作
    SD_PREVIOUS,	//上移
    SD_NEXT,		//下移
    SD_OPEN,		//打开
    SD_BACK			//返回
} SD_Action;

//“读动作”回调类型：每次调用返回一个 SD_Action。
typedef SD_Action (*SD_ReadAction)(void);
//“退出请求”回调类型：返回 true 表示请求退出本模块
typedef bool (*SD_TakeExit)(void);

/* 
	可注入读动作与退出回调的入口；
	退出事件也会停止正在读取/播放的文件并返回调用者。
*/
void SD_RunWithControls(SD_ReadAction action, SD_TakeExit exit);
/* 独立运行入口：使用板载 KEY0/KEY1/KEY2/WK_UP 浏览 SD 卡 */
void SD_Run(void);

#endif
