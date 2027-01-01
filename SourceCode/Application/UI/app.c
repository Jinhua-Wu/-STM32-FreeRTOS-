#include "app.h"  /* 应用任务的对外声明。 */
#include "FreeRTOS.h"  /* FreeRTOS 的基础类型和配置。 */
#include "task.h"  /* 任务创建、延时及节拍计数接口。 */
#include "OLED.h"  /* OLED 绘图、文字显示和屏幕刷新接口。 */
#include "WouoUI.h"  /* WouoUI 页面、输入消息和绘制接口。 */
#include "game1.h"  /* 挡球板游戏的启动、推进和停止接口。 */
#include "joystick.h"  /* 摇杆轴值和 SW 按键的读取接口。 */
#include "main.h"  /* 主板引脚定义以及本文件使用的 HAL 接口。 */
#include "sd.h"  /* SD 卡浏览和播放控制接口。 */
#include "mpu6050.h"  /* MPU6050 初始化、姿态和温度读取接口。 */
#include <stdlib.h>  /* 提供 abs，用于取得整数的绝对值。 */
#include <stdio.h>  /* 提供 snprintf，用于格式化显示文字。 */
#include "build_clock.h"  /* 提供固件编译时的日期与当天秒数。 */
#include <string.h>  /* 提供 strlen 和 strcpy，用于处理显示字符串。 */
#include "OLED_Data.h"  /* 提供 OLED_F6x8 字模数据。 */
#include "game_audio.h"  /* 提供闹铃音频控制接口。 */

#define UI_TIME_SCALE 25  /* 传给 WouoUI_Proc 的时间参数。 */
#define UI_POLL_MS 5  /* UI 和子页面的轮询延时，单位为毫秒。 */
/* 阈值单位：满量程的百分比（0~100） */
#define DIRECTION_THRESHOLD 60  /* 至少一轴的偏移量大于 60% 才可进入方向判定。 */
#define CENTER_THRESHOLD 20  /* 两轴偏移量都不超过 20% 时视为回中。 */
#define CENTER_STABLE_MS 50  /* 回中保持 50 ms 后允许识别下一次方向动作。 */
#define DIRECTION_STABLE_MS 30  /* 候选方向至少保持 30 ms 才发出消息。 */
#define MPU_REFRESH_MS 100      /* MPU6050 页面刷新间隔 */  /* 原预留的刷新间隔，本文件未引用此宏。 */

extern void GetI2C(void);   /* freertos.c 中的 I2C1 互斥锁 */  /* 获取 I2C1 互斥锁，使共用总线的任务串行访问。 */
extern void PutI2C(void);  /* 释放 I2C1 互斥锁。 */

/* 菜单顺序：1 挡球板游戏 / 2 文件系统 / 3 正方形(MPU6050) / 4 长方形 / 5 圆形 */
typedef enum {  /* 定义菜单项编号，供菜单标题、图标和动作分支共用。 */
    MENU_BREAKOUT,  /* 挡球板游戏入口。 */
    MENU_SD,  /* SD 卡浏览入口。 */
    MENU_SQUARE,  /* 用正方形作图标的 MPU6050 页面入口。 */
    MENU_RECTANGLE,  /* 长方形占位页入口。 */
    MENU_CIRCLE,  /* 圆形占位页入口。 */
    MENU_COUNT  /* 菜单项总数，也用作没有待打开菜单项的标记。 */
} MenuItem;  /* 将这组枚举值的类型命名为 MenuItem。 */

/* menu_options[]、_Static_assert、menu_icons[] 保持原样，此处省略 */
static Option menu_options[MENU_COUNT] = {  /* 按枚举下标初始化各菜单项的显示文字。 */
    [MENU_BREAKOUT]  = {.text = "- Breakout"},  /* 显示挡球板游戏名称。 */
    [MENU_SD]        = {.text = "- SD Card"},  /* 显示 SD 卡页面名称。 */
    [MENU_SQUARE]    = {.text = "- MPU6050"},  /* 显示 MPU6050 页面名称。 */
    [MENU_RECTANGLE] = {.text = "- Rectangle"},  /* 显示长方形页面名称。 */
    [MENU_CIRCLE]    = {.text = "- Circle"},  /* 显示圆形页面名称。 */
};  /* 结束菜单文字表初始化。 */

_Static_assert(TILE_ICON_W == 30 && TILE_ICON_H == 30, "Menu icons are 30x30");  /* 编译时确认 UI 图标的宽、高与下方位图数据一致。 */
// WouoUI bitmaps store one vertical group of eight pixels per byte.
static Icon menu_icons[MENU_COUNT] = {  /* 按菜单项编号存放 30×30 的单色图标。 */
    [MENU_BREAKOUT] = {  /* 开始填写挡球板游戏图标。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 挡球板图标 y=0–7、x=0–14 的位图数据，每字节编码一列。 */
        0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 挡球板图标 y=0–7、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x3E, 0x7F, 0x7F,  /* 挡球板图标 y=8–15、x=0–14 的位图数据，每字节编码一列。 */
        0xFF, 0x7F, 0x7F, 0x3E, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 挡球板图标 y=8–15、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0xE0, 0xE0, 0xE0, 0xE0, 0xE0, 0xE0, 0xE0, 0xE0,  /* 挡球板图标 y=16–23、x=0–14 的位图数据，每字节编码一列。 */
        0xE0, 0xE0, 0xE0, 0xE0, 0xE0, 0xE0, 0xE0, 0xE0, 0xC0, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 挡球板图标 y=16–23、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,  /* 挡球板图标 y=24–29、x=0–14 的位图数据，每字节编码一列。 */
        0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 挡球板图标 y=24–29、x=15–29 的位图数据，每字节编码一列。 */
    },  /* 结束挡球板图标的位图数据。 */
    [MENU_SD] = {  /* 开始填写 SD 卡图标。 */
        0x00, 0x00, 0x00, 0xE0, 0xE0, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0xE0, 0xC0,  /* SD 卡图标 y=0–7、x=0–14 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* SD 卡图标 y=0–7、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0xFF, 0xFF, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0B, 0x0B,  /* SD 卡图标 y=8–15、x=0–14 的位图数据，每字节编码一列。 */
        0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0xFF, 0xFF, 0x00, 0x00, 0x00,  /* SD 卡图标 y=8–15、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0xFF, 0xFF, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80,  /* SD 卡图标 y=16–23、x=0–14 的位图数据，每字节编码一列。 */
        0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0xFF, 0xFF, 0x00, 0x00, 0x00,  /* SD 卡图标 y=16–23、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,  /* SD 卡图标 y=24–29、x=0–14 的位图数据，每字节编码一列。 */
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00,  /* SD 卡图标 y=24–29、x=15–29 的位图数据，每字节编码一列。 */
    },  /* 结束SD 卡图标的位图数据。 */
    [MENU_CIRCLE] = {  /* 开始填写圆形图标。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0xC0, 0xE0, 0x70, 0x30, 0x30, 0x30, 0x30,  /* 圆形图标 y=0–7、x=0–14 的位图数据，每字节编码一列。 */
        0x30, 0x30, 0x30, 0x30, 0x70, 0xE0, 0xC0, 0xC0, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 圆形图标 y=0–7、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0xFC, 0xFE, 0x07, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 圆形图标 y=8–15、x=0–14 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x07, 0xFE, 0xFC, 0x00, 0x00, 0x00, 0x00,  /* 圆形图标 y=8–15、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x0F, 0x1F, 0x78, 0xF0, 0xC0, 0xC0, 0x80, 0x00, 0x00, 0x00, 0x00,  /* 圆形图标 y=16–23、x=0–14 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0xC0, 0xF0, 0x78, 0x1F, 0x0F, 0x00, 0x00, 0x00, 0x00,  /* 圆形图标 y=16–23、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x03, 0x03, 0x03, 0x03,  /* 圆形图标 y=24–29、x=0–14 的位图数据，每字节编码一列。 */
        0x03, 0x03, 0x03, 0x03, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 圆形图标 y=24–29、x=15–29 的位图数据，每字节编码一列。 */
    },  /* 结束圆形图标的位图数据。 */
    [MENU_SQUARE] = {  /* 开始填写 MPU6050 页的正方形图标。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0xE0, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60,  /* 正方形图标 y=0–7、x=0–14 的位图数据，每字节编码一列。 */
        0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0xE0, 0xE0, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 正方形图标 y=0–7、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 正方形图标 y=8–15、x=0–14 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 正方形图标 y=8–15、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80,  /* 正方形图标 y=16–23、x=0–14 的位图数据，每字节编码一列。 */
        0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 正方形图标 y=16–23、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,  /* 正方形图标 y=24–29、x=0–14 的位图数据，每字节编码一列。 */
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 正方形图标 y=24–29、x=15–29 的位图数据，每字节编码一列。 */
    },  /* 结束正方形图标的位图数据。 */
    [MENU_RECTANGLE] = {  /* 开始填写长方形图标。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 长方形图标 y=0–7、x=0–14 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 长方形图标 y=0–7、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0xFE, 0xFE, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06,  /* 长方形图标 y=8–15、x=0–14 的位图数据，每字节编码一列。 */
        0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0xFE, 0xFE, 0x00, 0x00, 0x00,  /* 长方形图标 y=8–15、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x1F, 0x1F, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18,  /* 长方形图标 y=16–23、x=0–14 的位图数据，每字节编码一列。 */
        0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x1F, 0x1F, 0x00, 0x00, 0x00,  /* 长方形图标 y=16–23、x=15–29 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 长方形图标 y=24–29、x=0–14 的位图数据，每字节编码一列。 */
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  /* 长方形图标 y=24–29、x=15–29 的位图数据，每字节编码一列。 */
    },  /* 结束长方形图标的位图数据。 */
};  /* 结束菜单图标表初始化。 */


static TitlePage menu_page;  /* WouoUI 主菜单的标题页对象。 */
static MenuItem requested_item = MENU_COUNT;  /* 延迟到 UI 处理之后再打开的菜单项，初始为无请求。 */
static bool direction_armed;  /* 记录是否已稳定回中、允许识别方向动作。 */
static bool tracking_center;  /* 记录当前是否正在累计回中时间。 */
static TickType_t center_since;  /* 记录本次连续回中开始时的 FreeRTOS 节拍。 */
static InputMsg pending_direction = msg_none;  /* 等待确认的候选方向，初始为空。 */
static TickType_t direction_since;  /* 记录候选方向开始稳定时的节拍。 */
static bool button_was_pressed;  /* 保存上次轮询读到的 SW 布尔值，用于边沿检测。 */

/* 把驱动输出（±JOYSTICK_X_MAX / ±JOYSTICK_Y_MAX）换算成 ±100 */
static int axis_percent(int16_t value, int16_t full_scale)  /* 将 value 按对应轴的非零满量程 full_scale 换算为带符号的整数百分比。 */
{  /* 开始 axis_percent 函数体。 */
    return (int)value * 100 / full_scale;  /* 先转成 int 并乘 100，再做整数除法并截去小数。 */
}  /* 结束 axis_percent 函数。 */

/* 按键边沿检测：只在"松开→按下"时返回一次 true，按住不放不会重复触发 */
//false 按下， true没按下
static bool take_press(void)  /* 轮询 SW，只在驱动返回值从 false 变为 true 时返回 true，具体电平由驱动解释。 */
{  /* 开始 take_press 函数体。 */
    const bool pressed = Joystick_ReadButton();  /* 读取驱动提供的当前 SW 布尔状态。 */
    const bool edge = pressed && !button_was_pressed;  /* 当前为 true 且上次为 false 才记为一个边沿。 */
    button_was_pressed = pressed;  /* 保存当前读数，供下次轮询比较。 */
    return edge;  /* 返回本次是否捕获到边沿。 */
}  /* 结束 take_press 函数。 */

static void reset_direction(void)  /* 清除方向识别状态，下一次动作必须重新稳定回中。 */
{  /* 开始 reset_direction 函数体。 */
    direction_armed = false;  /* 撤销方向触发许可。 */
    tracking_center = false;  /* 结束本次回中计时。 */
    pending_direction = msg_none;  /* 清除等待确认的候选方向。 */
}  /* 结束 reset_direction 函数。 */

/* 读一次摇杆，转换成方向消息（需要周期调用） */
static InputMsg read_direction(void)  /* 读取一次摇杆，完成回中和方向的稳定判定后才返回一个方向消息。 */
{  /* 开始 read_direction 函数体。 */
    Joystick_State_t joystick;  /* 接收摇杆驱动返回的本次采样。 */
    if (joystick_read(&joystick) != HAL_OK) {  /* 读取 X、Y 轴，检查驱动是否报告失败。 */
        reset_direction();  /* 丢弃失败前累计的方向状态。 */
        return msg_none;  /* 本次采样无法产生方向事件。 */
    }  /* 结束此条件分支。 */

    const int norm_x = axis_percent(joystick.x, JOYSTICK_X_MAX);  /* 把 X 轴读数换算为带符号的满量程百分比。 */
    const int norm_y = axis_percent(joystick.y, JOYSTICK_Y_MAX);  /* 把 Y 轴读数换算为带符号的满量程百分比。 */
    TickType_t now = xTaskGetTickCount();  /* 读取当前系统节拍，用于两段稳定时间的判断。 */
    int x = abs(norm_x);  /* 取 X 轴的偏移幅度。 */
    int y = abs(norm_y);  /* 取 Y 轴的偏移幅度。 */

    if (x <= CENTER_THRESHOLD && y <= CENTER_THRESHOLD) {  /* 两轴都落入回中阈值时处理回中状态。 */
        if (!tracking_center) {  /* 首次进入本次回中区间时开始计时。 */
            tracking_center = true;  /* 标记正在跟踪本次回中。 */
            center_since = now;  /* 保存此次回中的起始节拍。 */
        }  /* 结束此条件分支。 */
        if (now - center_since >= pdMS_TO_TICKS(CENTER_STABLE_MS)) {  /* 检查连续回中的时间是否达到规定值。 */
            direction_armed = true;  /* 允许下次推出摇杆时识别方向。 */
        }  /* 结束此条件分支。 */
        pending_direction = msg_none;  /* 清除之前尚未确认的方向。 */
        return msg_none;  /* 回中本身不产生方向消息。 */
    }  /* 结束此条件分支。 */
    tracking_center = false;  /* 摇杆已离开回中区，停止累计回中时间。 */
    if (!direction_armed || (x <= DIRECTION_THRESHOLD && y <= DIRECTION_THRESHOLD)) {  /* 尚未获得触发许可，或两轴都未超过方向阈值时，不接受方向。 */
        pending_direction = msg_none;  /* 让下次出现的候选方向从头计时。 */
        return msg_none;  /* 本次不发送方向消息。 */
    }  /* 结束此条件分支。 */

    InputMsg direction = x >= y ? (norm_x > 0 ? msg_right : msg_left)  /* 选偏移幅度较大的轴，同幅度时取 X 轴，X 的符号决定右或左。 */
                                : (norm_y > 0 ? msg_up : msg_down);  /* Y 轴幅度更大时，按 Y 的符号决定上或下。 */
    if (direction != pending_direction) {  /* 候选方向发生变化时重新开始稳定计时。 */
        pending_direction = direction;  /* 保存本次计算出的候选方向。 */
        direction_since = now;  /* 以当前节拍作为新方向的计时起点。 */
        return msg_none;  /* 等待之后的采样确认方向。 */
    }  /* 结束此条件分支。 */
    if (now - direction_since < pdMS_TO_TICKS(DIRECTION_STABLE_MS)) {  /* 同一方向尚未维持满规定时长时继续等待。 */
        return msg_none;  /* 暂不发出方向消息。 */
    }  /* 结束此条件分支。 */
    reset_direction();  /* 本次动作即将发出，重置状态以防持续推杆重复触发。 */
    return direction;  /* 返回已通过稳定判定的方向。 */
}  /* 结束 read_direction 函数。 */

static bool menu_input(const Page *page, InputMsg msg)  /* WouoUI 标题页的输入回调，收到点击时记录所选项。 */
{  /* 开始 menu_input 函数体。 */
    if (msg == msg_click) {  /* 仅处理点击消息。 */
        requested_item = (MenuItem)((const TitlePage *)page)->select_item;  /* 将通用页面指针转为标题页指针，取得当前选中项。 */
    }  /* 结束此条件分支。 */
    return false;  /* 向 WouoUI 返回固定的 false。 */
}  /* 结束 menu_input 函数。 */

static void reset_menu(void)  /* 重建并显示主菜单，同时清理上个页面遗留的输入。 */
{  /* 开始 reset_menu 函数体。 */
    requested_item = MENU_COUNT;  /* 清除待打开菜单项。 */
    reset_direction();  /* 回到主菜单后要求摇杆重新回中。 */
    WOUOUI_MSG_QUE_CLEAR();  /* 清空 WouoUI 队列里的旧输入消息。 */
    WouoUI_TitlePageInit(&menu_page, MENU_COUNT, menu_options, menu_icons, menu_input);  /* 用文字、图标及回调初始化标题页。 */
    WouoUI_PageReturn(&menu_page);  /* 让 WouoUI 返回主菜单页。 */
    p_cur_ui->state = ui_page_in;  /* 将 UI 状态设为页面进入阶段。 */
#if SOFTWARE_DYNAMIC_REFRESH  /* 仅在编译启用软件动态刷新时包含下一行。 */
    p_cur_ui->is_motionless = false;  /* 清除静止状态，使返回主菜单后继续刷新。 */
#endif  /* 结束软件动态刷新的条件编译。 */
}  /* 结束 reset_menu 函数。 */

/* Breakout uses the encoder and MPU6050 roll. */
static void run_breakout(void)  /* 运行挡球板游戏，必要时先初始化 MPU6050。 */
{  /* 开始 run_breakout 函数体。 */
    if (!MPU6050_IsReady()) {  /* 传感器尚未就绪时进入校准准备。 */
        OLED_Clear();  /* 清空 OLED 缓冲区，为校准提示腾出画面。 */
        OLED_ShowString(0, 16, "Keep board still", OLED_8X16);  /* 提醒用户保持电路板静止。 */
        OLED_Update();  /* 将校准提示刷到 OLED。 */
        if (MPU6050_Begin(take_press) == 2) return;  /* 使用 SW 边沿作为取消回调，返回值为 2 时直接离开。 */
    }  /* 结束此条件分支。 */
    Game1_Start();  /* 初始化并开始一局游戏。 */
    while (!take_press()) {  /* 持续轮询，检测到 SW 边沿即结束循环。 */
        InputMsg direction = read_direction();  /* 读取本轮摇杆方向。 */
        if (direction == msg_left) break;  /* 摇杆左推也会退出游戏。 */
        if (direction == msg_up && Game1_IsFinished()) Game1_Start();  /* 游戏已结束时，摇杆上推开始新一局。 */
        Game1_Step(0);  /* 推进一帧游戏，参数沿用当前入口的固定值 0。 */
        vTaskDelay(pdMS_TO_TICKS(UI_POLL_MS));  /* 按 UI 轮询间隔让出 CPU。 */
    }  /* 结束本轮循环体。 */
    Game1_Stop();  /* 停止游戏并执行游戏模块的退出清理。 */
}  /* 结束 run_breakout 函数。 */

/* 菜单二：上=上一页 下=下一页 右=打开 左=返回上级/停止播放 */
static SD_Action sd_input(void)  /* 将摇杆方向映射为 SD 浏览器操作，供 SD 页面周期调用。 */
{  /* 开始 sd_input 函数体。 */
    switch (read_direction()) {  /* 根据本轮确认的方向分派操作。 */
    case msg_up:    return SD_PREVIOUS;  /* 上推切换到上一页。 */
    case msg_down:  return SD_NEXT;  /* 下推切换到下一页。 */
    case msg_right: return SD_OPEN;  /* 右推打开当前条目。 */
    case msg_left:  return SD_BACK;  /* 左推返回上级或停止播放，由 SD 页面决定。 */
    default:        return SD_NO_ACTION;  /* 其余消息不触发 SD 操作。 */
    }  /* 结束各分支的选择处理。 */
}  /* 结束 sd_input 函数。 */

/* 把 yaw 限制到 -180 ~ +180，方便显示 */
static float wrap_angle(float angle)  /* 把以度表示的 angle 按整圈折回到闭区间 −180° 到 180°。 */
{  /* 开始 wrap_angle 函数体。 */
    while (angle > 180.0f)  angle -= 360.0f;  /* 大于 180° 时逐圈减去 360°。 */
    while (angle < -180.0f) angle += 360.0f;  /* 小于 −180° 时逐圈加上 360°。 */
    return angle;  /* 返回折回后的角度。 */
}  /* 结束 wrap_angle 函数。 */

//可删除
static void mpu_show_message(const char *line1, const char *line2)  /* 用两行说明文字绘制 MPU6050 提示页，本文件当前未调用。 */
{  /* 开始 mpu_show_message 函数体。 */
    OLED_Clear();  /* 清空显示缓冲区。 */
    OLED_ShowString(16, 0, "MPU6050 Data", OLED_8X16);  /* 在屏幕顶部写入页面标题。 */
    OLED_ShowString(0, 24, (char *)line1, OLED_8X16);  /* 在 y=24 用大字绘制第一行提示。 */
    OLED_ShowString(0, 48, (char *)line2, OLED_6X8);  /* 在 y=48 用小字绘制第二行提示。 */
    OLED_Update();  /* 将提示页面刷到屏幕。 */
}  /* 结束 mpu_show_message 函数。 */

static void mpu_draw(const struct mpu6050_data *d, bool ok)  /* 根据 ok 绘制采样 d 中的三轴姿态或错误提示，本文件当前未调用。 */
{  /* 开始 mpu_draw 函数体。 */
    OLED_Clear();  /* 清除上一帧的标题及数据。 */
    OLED_ShowString(16, 0, "MPU6050 Data", OLED_8X16);  /* 绘制固定的 MPU6050 页面标题。 */
    if (ok) {  /* 只在调用者表示数据有效时访问 d。 */
        OLED_ShowString(0, 16, "Roll :", OLED_8X16);  /* 绘制横滚角标签。 */
        OLED_ShowFloatNum(48, 16, d->angle.roll, 3, 1, OLED_8X16);  /* 用 3 位整数宽度和 1 位小数显示横滚角。 */
        OLED_ShowString(0, 32, "Pitch:", OLED_8X16);  /* 绘制俯仰角标签。 */
        OLED_ShowFloatNum(48, 32, d->angle.pitch, 3, 1, OLED_8X16);  /* 用同样的格式显示俯仰角。 */
        OLED_ShowString(0, 48, "Yaw  :", OLED_8X16);  /* 绘制偏航角标签。 */
        OLED_ShowFloatNum(48, 48, wrap_angle(d->angle.yaw), 3, 1, OLED_8X16);  /* 将偏航角折回 ±180° 后再显示。 */
    } else {  /* 数据无效时进入错误显示分支。 */
        OLED_ShowString(0, 32, "Read error", OLED_8X16);  /* 在中间一行显示读取错误。 */
    }  /* 结束备选分支。 */
    OLED_Update();  /* 将本次绘制结果刷到屏幕。 */
}  /* 结束 mpu_draw 函数。 */

/* 菜单三：正方形图标，显示 MPU6050 的 roll / pitch / yaw */
static void run_mpu6050(void)  /* 进入 MPU6050 页面，初始化传感器并轮询姿态，按 SW 或左推退出。 */
{  /* 开始 run_mpu6050 函数体。 */
	OLED_Clear();  /* 清除前一页的画面缓冲。 */
    if (!MPU6050_IsReady()) {  /* 传感器尚未就绪时尝试初始化。 */
        /* 第一次进入时初始化并校准 Z 轴零偏，期间可随时按 SW 退出 */
        int ret = MPU6050_Begin(take_press);  /* 执行初始化与校准，传入 SW 边沿检测供驱动判断是否取消。 */
		if(ret != 0)   /* 按现有逻辑，任何非零返回值都进入错误处理。 */
		{  /* 开始处理 MPU6050 初始化的非零返回值。 */
			OLED_ShowString(16, 0, "MPU6050 ERROR", OLED_8X16);  /* 在顶部写入 MPU6050 错误提示。 */
			OLED_Update();  /* 立即刷新错误提示。 */
            while (!take_press()) {  /* 保留错误页面，直到再次检测到 SW 边沿。 */
                vTaskDelay(pdMS_TO_TICKS(UI_POLL_MS));  /* 分次延时，避免等待按键时占满 CPU。 */
            }  /* 结束本轮循环体。 */
            return;  /* 结束姿态页面并返回调用方。 */
		}  /* 结束此条件分支。 */
    }  /* 结束此条件分支。 */
	
	OLED_ShowString(16, 0, "MPU6050 Datas", OLED_8X16);  /* 绘制实际姿态页面的标题文字。 */
	OLED_Update();  /* 先把标题刷到 OLED。 */
	
    /* 离开页面期间不采样，重新进入时清掉时间差，避免角度跳变 */
    MPU6050_ResetTiming();  /* 重置积分使用的时间基准，避免把离开页面的时间算进下一帧。 */
	int ret;  /* 保存每轮解析姿态数据的返回值。 */
	InputMsg action;  /* 保存本轮摇杆输入。 */
	struct mpu6050_data result;  /* 保存解析成功后取得的姿态数据。 */
	while(1)  /* 循环采样并刷新，直到检测到退出输入。 */
	{  /* 开始本轮姿态页面轮询。 */
		action = read_direction();  /* 获取本轮摇杆方向。 */
		//若没有	按键按下 && 左滑动
		if(!take_press() && action != msg_left )  /* 无 SW 边沿且摇杆没有左推时继续采样。 */
		{  /* 进入本轮姿态采样。 */
			GetI2C();  /* 获取 I2C1 互斥锁，避免其他任务同时操作总线。 */
			ret=MPU6050_ParseData();  /* 读取并解析本轮 MPU6050 数据。 */
			PutI2C();  /* 读取完立即释放总线锁。 */
			if(!ret)  /* 返回值为 0 表示本轮解析成功。 */
			{  /* 开始绘制本轮成功读取的姿态。 */
				result = MPU6050_GetData();  /* 取得驱动保存的解析结果。 */
				OLED_ShowString(0, 16, "AngX:",OLED_8X16);  /* 绘制 X 轴角度标签。 */
				OLED_ShowFloatNum(6*8,16,result.angle.roll,3,1,OLED_8X16);  /* 从 x=48 开始绘制横滚角。 */
				
				OLED_ShowString(0, 32, "AngY:",OLED_8X16);  /* 绘制 Y 轴角度标签。 */
				OLED_ShowFloatNum(6*8,32,result.angle.pitch,3,1,OLED_8X16);  /* 从 x=48 开始绘制俯仰角。 */
				
				OLED_ShowString(0, 48, "AngZ:",OLED_8X16);  /* 绘制 Z 轴角度标签。 */
				OLED_ShowFloatNum(6*8,48,result.angle.yaw,3,1,OLED_8X16);  /* 绘制原始偏航角；这一页没有调用 wrap_angle。 */
				
			}else OLED_ShowString(0, 48, "ERR:",OLED_8X16);  /* 解析失败时在 y=48 写入错误提示。 */
			OLED_Update();  /* 将这一轮数据或错误提示刷到 OLED。 */
			vTaskDelay(20);  /* 让任务睡眠 20 个 FreeRTOS 节拍。 */
		}  /* 结束此条件分支。 */
		else return;  /* 检测到 SW 边沿或左推时返回主菜单流程。 */
		
	}  /* 结束本轮循环体。 */
}  /* 结束 run_mpu6050 函数。 */

/* 菜单四、五：长方形 / 圆形，暂无功能，只显示图标 */
static void run_placeholder(MenuItem item)  /* 居中显示 item 对应的占位图标，等待 SW 返回。 */
{  /* 开始 run_placeholder 函数体。 */
    OLED_Clear();  /* 清除上一页面的缓冲区。 */
    OLED_ShowImage((OLED_WIDTH - TILE_ICON_W) / 2, 9, TILE_ICON_W, TILE_ICON_H, menu_icons[item]);  /* 根据 OLED 宽度计算图标水平居中的 X 坐标，从 y=9 绘制图标。 */
    OLED_ShowString(40, 48, "SW: menu", OLED_6X8);  /* 绘制按 SW 返回菜单的提示。 */
    OLED_Update();  /* 把图标与提示刷到 OLED。 */
    while (!take_press()) {  /* 等待摇杆 SW 出现新边沿。 */
        vTaskDelay(pdMS_TO_TICKS(UI_POLL_MS));  /* 等待期间按 UI 轮询间隔让出 CPU。 */
    }  /* 结束本轮循环体。 */
}  /* 结束 run_placeholder 函数。 */

static void open_item(MenuItem item)  /* 打开指定菜单项，页面退出后返回调用方。 */
{  /* 开始 open_item 函数体。 */
    reset_direction();  /* 清除进入子页面前的摇杆方向状态。 */
    switch (item) {  /* 按当前选中项分派各子页面。 */
		//挡球板游戏
    case MENU_BREAKOUT:  run_breakout(); break;	  /* 进入挡球板游戏，返回后结束此分支。 */
		//读SD卡
    case MENU_SD:        SD_RunWithControls(sd_input, take_press); break;  /* 进入 SD 页面，并提供方向和 SW 边沿的输入回调。 */
		//读MPU6050
    case MENU_SQUARE:    run_mpu6050(); break;  /* 进入 MPU6050 实时姿态页面。 */
    case MENU_RECTANGLE:  /* 长方形与下一项共用占位页处理。 */
    case MENU_CIRCLE:    run_placeholder(item); break;  /* 圆形和长方形都显示各自的图标。 */
    default:             break;  /* 未知菜单值不执行页面操作。 */
    }  /* 结束各分支的选择处理。 */
}  /* 结束 open_item 函数。 */

static volatile unsigned date_now = BUILD_DATE;  /* 当前显示日期，格式为 YYYYMMDD，启动时取固件编译日期。 */

static unsigned month_days(unsigned y, unsigned m)  /* 返回公历 y 年 m 月的天数，无效月份返回 0。 */
{  /* 开始 month_days 函数体。 */
    static const unsigned char days[] = {31,28,31,30,31,30,31,31,30,31,30,31};  /* 按 1 至 12 月的顺序存放平年每月天数。 */
    if (m < 1 || m > 12) return 0;  /* 先拒绝无效月份，以免数组越界。 */
    return days[m-1] + (m == 2 && y%4 == 0 && (y%100 != 0 || y%400 == 0));  /* 二月遇到公历闰年时在 28 日上加 1。 */
}  /* 结束 month_days 函数。 */

static unsigned next_date(unsigned date)  /* 把有效的 YYYYMMDD 日期推进一天，处理跨月和跨年。 */
{  /* 开始 next_date 函数体。 */
    unsigned y = date/10000, m = date/100%100, d = date%100;  /* 拆出年、月、日三个十进制字段。 */
    if (d < month_days(y,m)) return date+1;  /* 当天不是月底时，直接给日字段加 1。 */
    if (m == 12) return (y+1)*10000+101;  /* 12 月月底跳到下一年的 1 月 1 日。 */
    return y*10000+(m+1)*100+1;  /* 其他月底跳到当年下一月的 1 日。 */
}  /* 结束 next_date 函数。 */

/* SWD writes date and seconds first, then publishes the matching reply ID. */
static volatile struct {  /* 声明由固件和 SWD 主机共享的易失时钟邮箱。 */
    uint32_t magic, build_date, build_seconds, request, reply, date, seconds;  /* 依次存放识别值、编译日期与秒数、请求号、回复号、回复日期与当天秒数。 */
} clock_mailbox = {0x424a5357U, BUILD_DATE, BUILD_SECONDS};  /* 初始化识别值和编译时间，其余邮箱字段初始为 0。 */

static volatile bool clock_page = true, synced = true, armed, ringing;  /* 保存时钟页、同步、闹钟启用和正在响铃的状态。 */
static volatile unsigned seconds_now = BUILD_SECONDS, hour, minute;  /* 保存当前当天秒数，以及闹钟的小时和分钟。 */

static volatile bool settings, menu_requested, submenu_active, clock_requested;  /* 保存设置页、菜单跳转、子页面占用和返回时钟的状态。 */

static unsigned bcd(unsigned value)  /* 把两位十进制数转换成 RTC 寄存器使用的 BCD。 */
{  /* 开始 bcd 函数体。 */
    return (value / 10 << 4) | value % 10;  /* 十位放进高半字节，个位放进低半字节。 */
}  /* 结束 bcd 函数。 */

static unsigned decimal_pair(unsigned value)  /* 将最低两组 BCD 半字节转换为十进制整数。 */
{  /* 开始 decimal_pair 函数体。 */
    return ((value >> 4) & 15)*10 + (value & 15);  /* 高半字节乘 10 后加低半字节。 */
}  /* 结束 decimal_pair 函数。 */

static bool rtc_ready;  /* 记录当前是否可以从硬件 RTC 读取日期和时间。 */
static const char *volatile sync_message;  /* 保存时钟页暂时显示的同步状态文本指针。 */

static unsigned read_calendar(unsigned *date, unsigned *seconds)  /* 读取 RTC 日历，通过 date、seconds 输出日期和当天秒数，返回 1/256 秒单位的小数部分。 */
{  /* 开始 read_calendar 函数体。 */
    unsigned fraction = 255U - (RTC->SSR & 255U);  /* 低 8 位亚秒计数向下递减，用 255 减去它得到已过去的刻度。 */
    unsigned tr = RTC->TR, dr = RTC->DR;  /* 读取时间寄存器和日期寄存器的字段。 */
    *date = (2000 + decimal_pair(dr>>16))*10000  /* 将两位 BCD 年份解码后加上 2000，移到日期的年份位置。 */
           + decimal_pair((dr>>8)&31)*100 + decimal_pair(dr&63);  /* 解码月和日，组合为 YYYYMMDD。 */
    *seconds = decimal_pair(tr>>16)*3600 + decimal_pair(tr>>8)*60 + decimal_pair(tr);  /* 解码时、分、秒并换算为当天累计秒数。 */
    return fraction;  /* 返回当前秒内已经走过的亚秒刻度。 */
}  /* 结束 read_calendar 函数。 */

static bool write_calendar(unsigned date, unsigned seconds)  /* 写入硬件 RTC，接受 YYYYMMDD 和当天秒数，初始化成功返回 true。 */
{  /* 开始 write_calendar 函数体。 */
    static const unsigned offset[] = {0,3,2,5,0,3,5,1,4,6,2,4};  /* 星期计算公式使用的逐月偏移量。 */
    unsigned year = date/10000, month = date/100%100, day = date%100;  /* 从输入日期拆出年、月、日。 */
    if (year < 2000 || year > 2099 || !day || day > month_days(year,month)) return false;  /* 拒绝 RTC 支持范围之外的年份及无效的月日组合。 */
    year -= month < 3;  /* 计算星期时将一月和二月视作上一年的延续。 */
    unsigned weekday = (year+year/4-year/100+year/400+offset[month-1]+day)%7;  /* 根据年、月、日求星期，余数为 0 表示星期日。 */
    if (!weekday) weekday = 7;  /* 把星期日改成 RTC 使用的编号 7。 */
    uint32_t started = HAL_GetTick();  /* 声明用于统计等待时长的 HAL 毫秒计时变量。 */
    RTC->WPR = 0xca;  /* 写入解除 RTC 写保护的第一把密钥。 */
    RTC->WPR = 0x53;  /* 写入第二把密钥，允许修改受保护寄存器。 */
    RTC->ISR |= RTC_ISR_INIT;  /* 请求 RTC 进入初始化模式。 */
    started = HAL_GetTick();  /* 重新取时，作为本次等待初始化确认的起点。 */
    while (!(RTC->ISR & RTC_ISR_INITF))  /* 循环等待 RTC 置位初始化就绪标志。 */
        if (HAL_GetTick()-started >= 100) { RTC->ISR &= ~RTC_ISR_INIT; RTC->WPR = 0xff; return false; }  /* 超过 100 ms 时退出初始化、恢复写保护并报告失败。 */
    RTC->CR &= ~RTC_CR_FMT;  /* 清除格式位，选用 24 小时制。 */
    RTC->PRER = (127U<<16) | 255U;  /* 设置异步预分频为 127、同步预分频为 255。 */
    RTC->TR = bcd(seconds/3600)<<16 | bcd(seconds/60%60)<<8 | bcd(seconds%60);  /* 将当天秒数分解并编码到 RTC 的时、分、秒字段。 */
    RTC->DR = bcd(date/10000%100)<<16 | weekday<<13  /* 开始组合日期寄存器中的两位年份和星期字段。 */
            | bcd(date/100%100)<<8 | bcd(date%100);  /* 加入 BCD 月份和日期字段，完成写入。 */
    RTC->ISR &= ~RTC_ISR_INIT;  /* 退出初始化模式，使 RTC 继续走时。 */
    RTC->BKP0R = 0x424a434c;  /* 保存本程序已写过 RTC 日历的识别值。 */
    RTC->WPR = 0xff;  /* 恢复 RTC 寄存器写保护。 */
    return true;  /* 返回日历写入成功。 */
}  /* 结束 write_calendar 函数。 */

/* The raw calendar runs undisturbed between reference samples. Intermediate
 * syncs adjust only display phase, so they cannot erase or accumulate drift. */
#define CAL_MARK 0x43414c31U  /* 备份寄存器中的校准有效标记。 */
#define CAL_INTERVAL (3U * 86400U)  /* 两次频率校准之间要求的最短观测时间，为三天。 */

static unsigned calendar_epoch(unsigned date, unsigned seconds)  /* 把 2000 至 2099 年间的日期和当天秒数换算为从 2000 年元旦起的累计秒数。 */
{  /* 开始 calendar_epoch 函数体。 */
    unsigned year = date/10000 - 2000, month = date/100%100;  /* 取相对 2000 年的年数及当前月份。 */
    unsigned days = year*365 + (year+3)/4 + date%100-1;  /* 统计之前各年的天数及本月内已经过去的天数。 */
    for (unsigned m=1; m<month; ++m) days += month_days(year+2000,m);  /* 累加当年从一月到上月的每月天数。 */
    return days*86400U + seconds;  /* 将累计天数换成秒，再加当天已经过去的秒数。 */
}  /* 结束 calendar_epoch 函数。 */

static void read_corrected_calendar(unsigned *date, unsigned *seconds)  /* 读取 RTC 日历，按备份寄存器里的相位补偿修正输出日期和当天秒数。 */
{  /* 开始 read_corrected_calendar 函数体。 */
    int fraction = (int)read_calendar(date,seconds);  /* 先读取硬件日期、秒数及亚秒刻度。 */
    if (RTC->BKP3R != CAL_MARK) return;  /* 没有有效校准标记时直接保留硬件读数。 */
    int ticks = (int)(*seconds)*256 + fraction + (int32_t)RTC->BKP2R;  /* 将当前时间和有符号补偿量统一换成 1/256 秒刻度再相加。 */
    if (ticks < 0) {  /* 补偿后落在当日零点之前时，日期回退一天。 */
        unsigned year = *date/10000, month = *date/100%100;  /* 取出年份和月份，供跨月回退使用。 */
        if (*date%100 > 1) --*date;  /* 当月日期大于 1 时直接回退一天。 */
        else {  /* 当天为月初时退到上一个月的月底。 */
            if (--month == 0) { month = 12; --year; }  /* 月份回退到 0 时切换到上一年十二月。 */
            *date = year*10000 + month*100 + month_days(year,month);  /* 组合上一月最后一天的日期。 */
        }  /* 结束备选分支。 */
        ticks += 86400*256;  /* 加回一天的刻度，得到前一日的日内时间。 */
    } else if (ticks >= 86400*256) {  /* 补偿超过本日终点时，日期前进一天。 */
        *date = next_date(*date);  /* 求出下一日，处理月末和年末。 */
        ticks -= 86400*256;  /* 减去一天的刻度，得到次日的日内时间。 */
    }  /* 结束备选分支。 */
    *seconds = (unsigned)ticks/256;  /* 去掉秒以下部分，返回修正后的当天整秒数。 */
}  /* 结束 read_corrected_calendar 函数。 */

static const char *discipline_calendar(unsigned date, unsigned seconds, bool dated)  /* 用外部日期和时间对齐 RTC，并在观测充分时校准速率，返回状态文本。 */
{  /* 开始 discipline_calendar 函数体。 */
    unsigned raw_date, raw_seconds;  /* 保存未经相位补偿的硬件日历读数。 */
    unsigned fraction = read_calendar(&raw_date,&raw_seconds);  /* 读取 RTC 原始日期、秒数及小数部分。 */
    unsigned reference = calendar_epoch(date,seconds);  /* 将参考日期和时间换为累计秒数。 */
    int64_t error = ((int64_t)calendar_epoch(raw_date,raw_seconds)-reference)*256 + fraction;  /* 计算硬件 RTC 相对参考时间的误差，单位为 1/256 秒。 */
    unsigned anchor = RTC->BKP1R;  /* 取出上次写入的观测基线。 */
    bool measured = dated && RTC->BKP3R == CAL_MARK && reference >= anchor;  /* 参考日期、校准标记及时间顺序都有效时，才可用这次观测计算漂移。 */
    unsigned elapsed = measured ? reference-anchor : 0;  /* 有有效基线时计算观测时长，单位为秒。 */
    const char *status = "Cal baseline set";  /* 默认提示这次操作建立了新的校准基线。 */
    if (measured && error > -43200LL*256 && error < 43200LL*256) {  /* 只对存在有效基线且绝对误差小于 12 小时的观测计算补偿。 */
        if (elapsed < CAL_INTERVAL || (RTC->ISR & RTC_ISR_RECALPF)) {  /* 观测未满三天，或硬件还在处理校准时，先调整显示相位。 */
            RTC->BKP2R = (uint32_t)(-error);  /* 保存与误差方向相反的亚秒补偿量。 */
            return "Synced / measuring";  /* 报告已同步显示，RTC 仍保留原走时以供后续测量。 */
        }  /* 结束此条件分支。 */
        /* One signed pulse per 2^20 crystal periods in the 32-second window. */
        int old = ((RTC->CALR & RTC_CALR_CALP) ? 512 : 0) - (int)(RTC->CALR & RTC_CALR_CALM);  /* 将现有 CALP 和 CALM 位解码为有符号的脉冲校准量。 */
        int64_t numerator = error * 4096;  /* 将累计误差缩放到 RTC 频率校准计算使用的单位。 */
        int adjustment = (int)((numerator + (error < 0 ? -(int64_t)elapsed : (int64_t)elapsed)/2)/elapsed);  /* 除以观测秒数，按误差符号加半个除数以便四舍五入。 */
        int trim = old-adjustment;  /* 从旧校准量减去本次测得的调整量。 */
        if (trim >= -511 && trim <= 512) {  /* 只写入硬件支持的 −511 到 +512 个脉冲。 */
            RTC->WPR = 0xca;  /* 写入解除 RTC 写保护的第一个密钥。 */
            RTC->WPR = 0x53;  /* 写入第二个密钥，允许更新校准寄存器。 */
            RTC->CALR = trim > 0 ? RTC_CALR_CALP | (unsigned)(512-trim) : (unsigned)(-trim);  /* 正校准量启用加脉冲位并编码抵消量，非正量直接编码减脉冲数。 */
            RTC->WPR = 0xff;  /* 恢复 RTC 写保护。 */
            status = adjustment > 0 ? "Fast: rate reduced" :  /* 测得 RTC 走快时报告已减慢走时。 */
                     adjustment < 0 ? "Slow: rate increased" : "Rate on target";  /* 测得 RTC 走慢时报告已加快走时，调整量为 0 时报告速率符合目标。 */
        } else status = "Rate out of range";  /* 所需校准量超出寄存器范围时显示对应提示。 */
    }  /* 结束此条件分支。 */
    RTC->BKP3R = 0;  /* 清除原校准标记，准备重建基线。 */
    if (!write_calendar(date,seconds)) {  /* 将外部参考时间写入 RTC，检查是否成功。 */
        rtc_ready = false;  /* 写入失败便标记硬件 RTC 不可用。 */
        return "Synced / RTC offline";  /* 保留同步结果，并提示硬件 RTC 离线。 */
    }  /* 结束此条件分支。 */
    RTC->BKP1R = reference;  /* 保存此次参考时间作为新的观测基线。 */
    RTC->BKP2R = 0;  /* 硬件时间已重设，清零先前的显示相位补偿。 */
    if (dated) RTC->BKP3R = CAL_MARK;  /* 参考数据带有效日期时才标记基线有效。 */
    return status;  /* 返回本次校准或建立基线的结果。 */
}  /* 结束 discipline_calendar 函数。 */

static void request_clock(void)  /* 向 SWD 主机发布一个新的校时请求。 */
{  /* 开始 request_clock 函数体。 */
    ++clock_mailbox.request;  /* 自增共享邮箱请求号，供主机识别新请求。 */
}  /* 结束 request_clock 函数。 */

/* Use the backup-powered 32.768 kHz crystal when present. */
static void start_calendar(void)  /* 启动由 LSE 晶振驱动的 RTC，尝试恢复备份日历或用编译时间初始化。 */
{  /* 开始 start_calendar 函数体。 */
    __HAL_RCC_PWR_CLK_ENABLE();  /* 使能电源控制外设的时钟。 */
    HAL_PWR_EnableBkUpAccess();  /* 允许访问 RTC 所在的备份域。 */
    if ((RCC->BDCR & RCC_BDCR_RTCSEL) &&  /* 检查 RTC 是否已经选过时钟源。 */
        (RCC->BDCR & RCC_BDCR_RTCSEL) != RCC_BDCR_RTCSEL_0) return;  /* 先前已选用非 LSE 时退出，避免直接改写已有时钟源。 */
    RCC->BDCR |= RCC_BDCR_LSEON;  /* 启动 32.768 kHz 的 LSE 外部低速晶振。 */
    uint32_t started = HAL_GetTick();  /* 记录等待晶振起振的起始时间。 */
    while (!(RCC->BDCR & RCC_BDCR_LSERDY))  /* 轮询 LSE 就绪标志。 */
        if (HAL_GetTick()-started >= 5000) return;  /* 等待达到 5 秒仍未就绪则返回。 */
    RCC->BDCR |= RCC_BDCR_RTCSEL_0 | RCC_BDCR_RTCEN;  /* 选择 LSE 作为 RTC 时钟，并开启 RTC。 */
    RTC->WPR = 0xca;  /* 写入解除 RTC 写保护的第一个密钥。 */
    RTC->WPR = 0x53;  /* 写入第二个密钥，允许清同步标志。 */
    RTC->ISR &= ~RTC_ISR_RSF;  /* 清掉寄存器同步标志，等待 RTC 影子寄存器重新同步。 */
    started = HAL_GetTick();  /* 记录等待影子寄存器同步的起始时间。 */
    while (!(RTC->ISR & RTC_ISR_RSF))  /* 轮询同步完成标志。 */
        if (HAL_GetTick()-started >= 100) goto lock;  /* 100 ms 内未完成同步则跳到恢复写保护的出口。 */

    if (RTC->BKP0R == 0x424a434c && (RTC->ISR & RTC_ISR_INITS)) {  /* 仅在签名匹配且硬件报告已初始化时尝试恢复备份日历。 */
        unsigned d,t;  /* 接收 RTC 日期和当天秒数。 */
        read_corrected_calendar(&d,&t);  /* 读取经过相位补偿的日期和当天秒数。 */
        if (RTC->BKP3R == CAL_MARK || d > BUILD_DATE || (d == BUILD_DATE && t >= BUILD_SECONDS)) {  /* 校准标记有效或 RTC 时间不早于编译时间时采用备份日历。 */
            date_now = d;  /* 将恢复的日期交给显示逻辑。 */
            seconds_now = t;  /* 将恢复的当天秒数交给显示逻辑。 */
            rtc_ready = true;  /* 标记硬件日历可用。 */
            goto lock;  /* 跳到统一的写保护恢复出口。 */
        }  /* 结束此条件分支。 */
    }  /* 结束此条件分支。 */
    RTC->BKP3R = 0;  /* 需要初始化新日历时，清除旧校准标记。 */
    rtc_ready = write_calendar(BUILD_DATE, BUILD_SECONDS);  /* 用编译时间写入新日历并记录结果。 */
lock:  /* 所有已解除写保护的路径都可从此处恢复保护。 */
    RTC->WPR = 0xff;  /* 重新锁定 RTC 受保护寄存器。 */
}  /* 结束 start_calendar 函数。 */


static void clock_task(void *arg)  /* FreeRTOS 时钟任务，维护时间、校时、闹钟和板载按键状态。 */
{  /* 开始 clock_task 函数体。 */
    unsigned stable = 0, candidate = 0;  /* 分别记住已确认的按键位图与当前消抖候选。 */
    uint32_t last = HAL_GetTick(), changed = last, requested = last-60000U, message_since = last;  /* 保存走时、按键变化、校时请求和提示的计时起点；让首次自动请求立即到期。 */
    bool waiting = false;  /* 记录是否正在等候用户手动校时。 */
    (void)arg;  /* 消除任务参数未使用的编译提示。 */
    for (;;) {  /* 持续循环处理走时和板载按键。 */
        uint32_t now = HAL_GetTick();  /* 保存本轮处理使用的 HAL 毫秒计数。 */
        unsigned previous = seconds_now;  /* 保存更新前的当天秒数，供后备走时和闹钟判断使用。 */
        unsigned sample = UINT32_MAX, date = 0;  /* 以 UINT32_MAX 表示本轮无有效时间样本，日期先设为 0。 */
        bool failed = false;  /* 记录本轮是否收到了无效的回复数据。 */
        static unsigned consumed;  /* 保存上次已处理的回复号，跨循环保留。 */
        unsigned reply = clock_mailbox.reply;  /* 读取 SWD 主机发布的回复号。 */
        if (reply != consumed && reply == clock_mailbox.request) {  /* 只接收与当前请求匹配且尚未消费的回复。 */
            __DMB();  /* 执行数据内存屏障，再读取回复的数据字段。 */
            consumed = reply;  /* 标记该回复已处理，即使后续校验失败也不重复消费。 */
            date = clock_mailbox.date;  /* 读取主机写入的 YYYYMMDD 日期。 */
            unsigned seconds = clock_mailbox.seconds;  /* 读取主机写入的当天秒数。 */
            unsigned day = date%100;  /* 提取日期中的日字段供范围校验。 */
            if (date/10000 >= 2000 && date/10000 <= 2099 && day >= 1 &&  /* 校验年份处于 2000 至 2099 且日字段为正。 */
                day <= month_days(date/10000,date/100%100) && seconds < 86400)  /* 继续检查月日组合有效且秒数未到次日。 */
                sample = seconds;  /* 将通过校验的秒数作为本轮同步样本。 */
            else failed = true;  /* 任何校验项失败时记录失败状态。 */
        }  /* 结束此条件分支。 */
        if (sample != UINT32_MAX) {  /* 收到有效样本时，优先使用主机时间。 */
            seconds_now = sample;  /* 将当天秒数更新为主机样本。 */
            if (date) date_now = date;  /* 样本包含日期时更新当前日期。 */
            else if (date_now && previous > 82800 && sample < 3600) date_now = next_date(date_now);  /* 若无日期且时间看似跨过午夜则推进日期，当前回复校验已要求有效日期。 */
            const char *result = rtc_ready ? discipline_calendar(date_now,sample,date != 0)  /* RTC 可用时，将参考时间交给硬件日历校准逻辑。 */
                                           : "Synced / RTC offline";  /* RTC 不可用时，使用相应的同步状态文本。 */
            if (waiting) {  /* 只有在等候手动校时结果时才显示这次结果。 */
                sync_message = result;  /* 保存同步或校准状态提示。 */
                message_since = now;  /* 记录提示开始显示的时刻。 */
                waiting = false;  /* 结束手动校时等待。 */
            }  /* 结束此条件分支。 */
            synced = true;  /* 将时间标记为已同步。 */
            last = now;  /* 重设软件走时的毫秒基准。 */
        } else if (rtc_ready) {  /* 没有新样本但 RTC 可用时，从硬件日历取时间。 */
            unsigned date, seconds;  /* 接收修正后的日期和当天秒数。 */
            read_corrected_calendar(&date,&seconds);  /* 读取应用相位补偿后的 RTC 日历。 */
            date_now = date;  /* 用硬件日历更新当前日期。 */
            seconds_now = seconds;  /* 用硬件日历更新当天秒数。 */
        } else {  /* 无主机样本且 RTC 不可用时，使用 HAL 毫秒计数维持走时。 */
            unsigned elapsed = (now-last)/1000;  /* 取自软件走时基准以来经过的完整秒数。 */
            seconds_now = (previous + elapsed)%86400;  /* 累加经过的秒数，到午夜后从零开始。 */
            if (date_now && seconds_now < previous) date_now = next_date(date_now);  /* 检测到当天秒数回绕时推进日期。 */
            last += elapsed*1000;  /* 只消耗完整秒所对应的毫秒，保留不足一秒的余量。 */
        }  /* 结束备选分支。 */
        unsigned distance = (hour*3600 + minute*60 + 86400 - previous)%86400;  /* 计算从更新前时间到闹钟设定时刻的正向日内距离。 */
        unsigned advance = (seconds_now + 86400 - previous)%86400;  /* 计算本次时间更新前进的秒数，包含跨午夜的情况。 */
        if (armed && distance && distance <= advance && advance < 43200) {  /* 闹钟已启用且这次前进跨过设定点时触发，排除整点距离为零和至少 12 小时的大跨度。 */
            armed = false;  /* 清除启用标记，避免同一设定继续触发。 */
            ringing = true;  /* 进入响铃状态。 */
            GameAudio_Alarm(true);  /* 启动闹铃音频。 */
        }  /* 结束触发闹铃的分支。 */
        if (now-requested >= 60000U) {  /* 距上次请求满 60 秒时自动发起校时。 */
            request_clock();  /* 递增邮箱请求号通知 SWD 主机。 */
            requested = now;  /* 保存本次请求发送时间。 */
        }  /* 结束自动校时判断。 */
        if (waiting && (failed || now-requested >= 10000U)) {  /* 手动请求收到无效回复或等待 10 秒时结束等待。 */
            sync_message = failed ? "Network time failed" : "Check ST-LINK / Keil";  /* 按无效回复或超时分别选择提示文本。 */
            message_since = now;  /* 记录错误提示的显示起点。 */
            waiting = false;  /* 清除手动校时等待状态。 */
        } else if (!waiting && sync_message && now-message_since >= 3000U) {  /* 有结果提示且已显示 3 秒时清理提示。 */
            sync_message = NULL;  /* 将同步提示指针置空。 */
        }  /* 结束同步提示状态判断。 */
        unsigned pins = ~GPIOE->IDR;  /* 对 GPIOE 输入取反，将接在该端口的低有效按键映射为高位有效。 */
        unsigned keys = !!(pins & KEY0_Pin) | (!!(pins & KEY1_Pin)<<1) |  /* 将 KEY0、KEY1 的按下状态打包到位 0 和位 1。 */
                        (!!(pins & KEY2_Pin)<<2) | (!!(GPIOA->IDR & WK_UP_Pin)<<3);  /* 将 KEY2 打包到位 2，高有效的 WK_UP 打包到位 3。 */
        if (keys != candidate) { candidate = keys; changed = now; }  /* 按键位图变化时更新候选状态，并从此刻重新消抖。 */
        if (candidate != stable && now-changed >= 30) {  /* 候选与稳定状态不同且已保持至少 30 ms 时接受候选。 */
            unsigned press = candidate & ~stable;  /* 仅保留从松开变成按下的按键位。 */
            stable = candidate;  /* 更新已确认的按键位图。 */
            if (ringing && (press & 8)) {  /* 正在响铃且按下 WK_UP 时优先停止闹铃。 */
                ringing = false;  /* 清除响铃状态。 */
                GameAudio_Alarm(false);  /* 停止闹铃音频。 */
            } else if (clock_page && !ringing && !settings) {  /* 在时钟主页且未响铃时处理主页快捷键。 */
                if (press & 4) menu_requested = true;  /* KEY2 请求切换到主菜单。 */
                else if (press & 2) settings = true;  /* KEY1 打开闹钟设置页。 */
                else if (press & 1) {  /* KEY0 发起手动校时。 */
                    request_clock();  /* 发布新的校时请求。 */
                    requested = now;  /* 记录手动请求的发送时间。 */
                    waiting = true;  /* 置位等待标志，供后续回复和超时逻辑使用。 */
                    sync_message = "Syncing...";  /* 暂时显示正在同步的提示。 */
                }  /* 结束备选分支。 */
            } else if (clock_page && settings && !ringing) {  /* 在闹钟设置页且未响铃时处理设置按键。 */
                if (press & 8) settings = false;  /* WK_UP 退出闹钟设置。 */
                if (press & 4) { hour = (hour+1)%24; armed = false; }  /* KEY2 将小时加 1 并按 24 小时回绕，修改后解除闹钟启用。 */
                if (press & 2) { minute = (minute+1)%60; armed = false; }  /* KEY1 将分钟加 1 并按 60 分钟回绕，修改后解除闹钟启用。 */
                if ((press & 1) && synced) armed = !armed;  /* 已同步时，KEY0 切换闹钟启用状态。 */
            } else if (!clock_page && !submenu_active && (press & 4)) {  /* 处于主菜单且没有子页面活动时，响应 KEY2。 */
                clock_requested = true;  /* 通知 UI 任务返回时钟页。 */
            }  /* 结束备选分支。 */
        }  /* 结束此条件分支。 */
        vTaskDelay(pdMS_TO_TICKS(10));  /* 延时约 10 ms 后进入下一次轮询。 */
    }  /* 结束本轮循环体。 */
}  /* 结束 clock_task 函数。 */

static const uint8_t menu_label[] = {  /* 时钟底部菜单提示的 32×16 单色位图。 */
    0x00, 0x04, 0x24, 0x64, 0xa4, 0x2e, 0x24, 0x64, 0xe4, 0x24, 0x24, 0x9e, 0xd4, 0x54, 0x14, 0x04, 0x00, 0x00, 0xf8, 0x28, 0x2a, 0x2c, 0x28, 0xf8, 0x28, 0x2c, 0x2c, 0x2a, 0xf8, 0x00, 0x00, 0x00,  /* 菜单提示图的上半部，每字节编码同一列的 8 个像素。 */
    0x00, 0x12, 0x12, 0x12, 0x0a, 0x0a, 0x06, 0x02, 0x3f, 0x02, 0x06, 0x0a, 0x0a, 0x12, 0x12, 0x12, 0x00, 0x08, 0x0b, 0x09, 0x09, 0x09, 0x09, 0x3f, 0x09, 0x09, 0x09, 0x09, 0x0b, 0x08, 0x00, 0x00,  /* 菜单提示图的下半部，一共 32 列。 */
};  /* 结束菜单提示图的位图数据。 */
static const uint8_t alarm_label[] = {  /* 闹钟提示文字的 64×16 单色位图。 */
    0x00, 0x00, 0x20, 0x22, 0xe4, 0x08, 0x20, 0xb0, 0x8e, 0x82, 0x82, 0x82, 0x82, 0xbe, 0xa0, 0x20, 0x20, 0x00, 0x20, 0x2e, 0xaa, 0xaa, 0xaa, 0xae, 0xfa, 0xaa, 0xae, 0xaa, 0xaa, 0xaa, 0x2e, 0x20, 0x40, 0x58, 0x48, 0x48, 0x48, 0x48, 0x4e, 0xcc, 0x48, 0x48, 0x48, 0x48, 0x48, 0x58, 0x40, 0x00, 0xfc, 0x84, 0x84, 0x84, 0xfc, 0x10, 0x50, 0x90, 0x10, 0x10, 0x10, 0xfe, 0x10, 0x10, 0x00, 0x00,  /* 闹钟提示图的上半部，一共 64 列。 */
    0x00, 0x00, 0x00, 0x10, 0x1f, 0x28, 0x2c, 0x30, 0x11, 0x16, 0x0c, 0x08, 0x14, 0x12, 0x31, 0x20, 0x20, 0x00, 0x20, 0x20, 0x3f, 0x2a, 0x2a, 0x2a, 0x2a, 0x2a, 0x2a, 0x2a, 0x2a, 0x3f, 0x20, 0x20, 0x20, 0x10, 0x0c, 0x0f, 0x10, 0x30, 0x20, 0x3f, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x20, 0x00, 0x3f, 0x10, 0x10, 0x10, 0x3f, 0x00, 0x00, 0x21, 0x22, 0x20, 0x20, 0x3f, 0x00, 0x00, 0x00, 0x00,  /* 闹钟提示图的下半部，一共 64 列。 */
};  /* 结束闹钟提示图的位图数据。 */

static void draw_clock(void)  /* 根据当前状态绘制时钟主页或闹钟设置页并刷新 OLED。 */
{  /* 开始 draw_clock 函数体。 */
    char line[24];  /* 共享的短字符串缓冲，可存放日期、温度和时间等文字。 */
    unsigned t = seconds_now, date = date_now;  /* 将当前秒数和日期复制到局部变量，本次绘制使用这两个读数。 */
    OLED_Clear();  /* 擦除上一帧显示缓冲。 */
    if (settings) {  /* 设置标志有效时切到闹钟设置画面。 */
        OLED_ShowImage(32,0,64,16,alarm_label);  /* 在页面顶部水平居中绘制闹钟标题位图。 */
        snprintf(line,sizeof line,"%02u:%02u  %s",hour,minute,armed ? "ON":"OFF");  /* 格式化闹钟时分和启用标记，时分各补齐两位。 */
        OLED_ShowString(24,20,line,OLED_8X16);  /* 在设置页绘制时间和开关状态。 */
        OLED_ShowString(0,40,"K2:hour  K1:minute",OLED_6X8);  /* 显示 KEY2 调小时、KEY1 调分钟的提示。 */
        OLED_ShowString(0,54,ringing ? "UP:stop alarm" : "K0:on/off  UP:back",OLED_6X8);  /* 响铃时提示用 WK_UP 停止，否则提示 KEY0 切换和 WK_UP 返回。 */
    } else {  /* 未进入闹钟设置时绘制时钟主页。 */
        snprintf(line,sizeof line,"%04u-%02u-%02u",date/10000,date/100%100,date%100);  /* 将 YYYYMMDD 数值格式化为年-月-日。 */
        OLED_ShowString(0,0,date ? line : "----/--/--",OLED_6X8);  /* 在屏幕左上角显示日期，日期为 0 时显示占位符。 */
        float celsius;  /* 接收 MPU6050 读取到的摄氏温度。 */
        GetI2C();  /* 加锁，独占共用的 I2C1 总线。 */
        bool ok = MPU6050_ReadTemperature(&celsius);  /* 从 MPU6050 读取摄氏温度并记录是否成功。 */
        PutI2C();  /* 释放 I2C1 总线供其他任务使用。 */
        if (ok) {  /* 温度读取成功时生成一位小数的文本。 */
            int n = (int)(celsius*10 + (celsius < 0 ? -0.5f : 0.5f));  /* 温度乘以 10 后按符号加上半个单位，再转成整数完成舍入。 */
            snprintf(line,sizeof line,"%s%d.%d",n<0?"-":"",abs(n)/10,abs(n)%10);  /* 拼接符号、整数部分和十分位。 */
        } else strcpy(line,"--.-");  /* 温度读取失败时生成占位文本。 */
        OLED_ShowString(116-6*(int)strlen(line),0,line,OLED_6X8);  /* 根据文本宽度计算起点，使温度在右上角右对齐。 */
        OLED_DrawCircle(118,2,1,0);  /* 在温度后绘制小圆作为度数符号。 */
        OLED_ShowString(122,0,"C",OLED_6X8);  /* 在最右侧绘制摄氏单位 C。 */
        snprintf(line,sizeof line,"%02u:%02u:%02u",t/3600,t/60%60,t%60);  /* 将当天秒数格式化为 HH:MM:SS。 */
        const char *digits = synced ? line : "--:--:--";  /* 已同步时显示格式化时间，否则显示占位时间。 */
        for (int i=0;i<8;i++) {  /* 遍历时钟字符串中的 8 个字符，包括两个冒号。 */
            const uint8_t *glyph = OLED_F6x8[digits[i]-' '];  /* 用字符相对空格的下标获取 6×8 字模。 */
            for (int x=0;x<6;x++)  /* 逐列读取字模的 6 列。 */
                for (int y=0;y<8;y++)  /* 在当前字模列中检查 8 个像素位。 */
                    if (glyph[x] & (1u<<y))  /* 只有字模中置位的像素才绘制。 */
                        OLED_DrawRectangle(16+i*12+x*2,24+y*2,2,2,1);  /* 用 2×2 实心方块表示一个字模像素，将字符放大两倍。 */
        }  /* 结束本轮循环体。 */
        if (ringing) OLED_ShowString(28,40,"UP:stop alarm",OLED_6X8);  /* 响铃时在时间下方显示停止闹铃的提示。 */
        else {  /* 未响铃时查看同步提示和 RTC 状态。 */
            const char *message = sync_message;  /* 获取当前需要显示的同步消息。 */
            if (!message && !rtc_ready) message = "RTC offline";  /* 没有同步消息且硬件 RTC 不可用时显示离线提示。 */
            if (message) OLED_ShowString(0,40,(char *)message,OLED_6X8);  /* 仅在有提示内容时绘制消息。 */
        }  /* 结束备选分支。 */
        OLED_ShowImage(0,48,32,16,menu_label);  /* 显示底部左侧菜单提示位图。 */
        OLED_ShowImage(64,48,64,16,alarm_label);  /* 显示底部右侧闹钟设置提示位图。 */
    }  /* 结束备选分支。 */
    OLED_Update();  /* 将准备完成的整帧刷到 OLED。 */
}  /* 结束 draw_clock 函数。 */

void app_task(void *params)  /* 应用的 FreeRTOS 任务入口，初始化设备和时钟任务，再负责页面切换与 UI 绘制。 */
{  /* 开始 app_task 函数体。 */
    (void)params;  /* 标记 FreeRTOS 传入的任务参数当前未使用。 */

    /* 第一次读取会校准中心，上电时摇杆要保持不动。
       失败也没关系，下一次读取会重新校准。 */
    Joystick_State_t joystick;  /* 接收用于触发摇杆首次校准的采样。 */
    (void)joystick_read(&joystick);  /* 首次读取摇杆，主动触发校准中心点，返回值按原逻辑忽略。 */

    WouoUI_SelectDefaultUI();  /* 选择 WouoUI 默认的界面实例。 */
    WouoUI_AttachSendBuffFun(My_WouoUI_Send_Buff);  /* 绑定 WouoUI 向 OLED 发送帧缓冲的回调。 */
    start_calendar();  /* 尝试启动并恢复硬件 RTC。 */
	
	
	//1、时钟任务(默认任务、背景音乐任务)
    BaseType_t created = xTaskCreate(clock_task, "Clock", 256, NULL, uxTaskPriorityGet(NULL)+1, NULL);  /* 创建 Clock 任务，栈深为 256 个栈单位，优先级比当前任务高一级。 */
    configASSERT(created == pdPASS);  /* 在启用断言的构建中检查时钟任务是否创建成功。 */
    uint32_t drawn = HAL_GetTick()-200;  /* 回推刷新时间基准，使进入时钟页后立即画第一帧。 */
    for (;;) {  /* 持续运行应用的 UI 轮询。 */
        if (clock_page) {  /* 当前处于时钟页时处理时钟的绘制与导航。 */
            if (HAL_GetTick()-drawn >= 200) { draw_clock(); drawn = HAL_GetTick(); }  /* 至少间隔 200 ms 再绘制时钟，并记录绘制完成时间。 */
            InputMsg direction = read_direction();  /* 读取摇杆方向，检查是否需要打开菜单。 */
            if (!settings && (menu_requested || direction == msg_right)) {  /* 闹钟设置页关闭时，接受板载按键的菜单请求或摇杆右推。 */
                clock_page = false;  /* 将当前活动页面切换到菜单模式。 */
                menu_requested = false;  /* 消费已处理的菜单进入请求。 */
                reset_menu();  /* 重新初始化并进入主菜单。 */
            }  /* 结束此条件分支。 */
            vTaskDelay(pdMS_TO_TICKS(UI_POLL_MS));  /* 延时一个 UI 轮询间隔。 */
            continue;  /* 进入下一轮，跳过本轮的菜单输入处理。 */
        }  /* 结束此条件分支。 */
        /* 任何时候按下 SW 都回到主菜单（子页面内部也各自检测 take_press） */
        if (take_press()) {  /* 主菜单模式下收到 SW 边沿时重新进入主菜单。 */
            reset_menu();  /* 清除菜单输入并重新显示主菜单。 */
        }  /* 结束此条件分支。 */

        InputMsg msg = msg_none;  /* 本轮输入先设为没有方向消息。 */
        if (p_cur_ui->state == ui_page_proc) {  /* 只有 WouoUI 处于常规页面处理状态才读取菜单方向。 */
            msg = read_direction();  /* 获取本轮可用于菜单导航的摇杆输入。 */
        } else {  /* 页面尚处于切换等其他状态时走这个分支。 */
            reset_direction();  /* 取消动作判定，避免切换期间保留旧方向。 */
        }  /* 结束备选分支。 */
        /* 主菜单：左右切换，上滑打开，下滑暂无功能 */
        if (clock_requested || (msg == msg_left && menu_page.select_item == MENU_BREAKOUT)) {  /* 有返回时钟请求，或者在第一项挡球板游戏上左推时，退出菜单。 */
            clock_page = true;  /* 切回时钟页。 */
            clock_requested = false;  /* 清除已处理的返回请求。 */
            reset_direction();  /* 清空摇杆方向识别状态。 */
            drawn = HAL_GetTick()-200;  /* 使下一轮时钟页无需等待刷新周期。 */
            continue;  /* 跳到下一轮执行时钟页逻辑。 */
        } else if (msg == msg_left || msg == msg_right) {  /* 留在菜单时，左右消息用于切换选中项。 */
            WOUOUI_MSG_QUE_SEND(msg);  /* 将左右导航消息送入 WouoUI 队列。 */
        } else if (msg == msg_up) {  /* 摇杆上推用于确认当前菜单项。 */
            WOUOUI_MSG_QUE_SEND(msg_click);  /* 将上推转换为标题页的点击消息。 */
        }  /* 结束备选分支。 */
        WouoUI_Proc(UI_TIME_SCALE);  /* 推进一轮 WouoUI 状态与绘制处理。 */

        if (requested_item != MENU_COUNT) {  /* 标题页回调记录了有效选择时打开子页面。 */
            submenu_active = true;  /* 标记子页面正在运行，防止时钟任务把 KEY2 当作主菜单返回操作。 */
            open_item(requested_item);  /* 进入选中的子页面，等待它结束后继续执行。 */
            reset_menu();  /* 离开子页面后重建并显示主菜单。 */
            submenu_active = false;  /* 清除子页面活动状态。 */
        }  /* 结束此条件分支。 */
        vTaskDelay(pdMS_TO_TICKS(UI_POLL_MS));  /* 等待一个轮询间隔并让出 CPU。 */
    }  /* 结束本轮循环体。 */
}  /* 结束 app_task 函数。 */
