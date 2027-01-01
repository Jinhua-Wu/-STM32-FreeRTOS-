#include "sd.h"
#include "sd_image.h"
#include "audioplay.h"
#include "main.h"
#include "key.h"
#include "fatfs.h"
#include "OLED.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

#if _USE_LFN == 0
#error Enable long filenames (_USE_LFN=2) to open test_english.txt
#endif
#if _LFN_UNICODE != 0
#error This application expects ANSI/OEM TCHAR (_LFN_UNICODE=0)
#endif

#define SD_PATH_SIZE 512
#define OLED_COLS 16
#define VISIBLE_ROWS 4

/* Static buffers keep the task stack small. Run this module in one task only.
 * No directory-entry array: directory size is not limited to 32/64 entries.
 * Selected entry and first visible entry are zero based.
 * Four 8x16 rows, with a full-row inverse-video cursor.
 */
static char current_path[SD_PATH_SIZE];		//当前浏览目录的完整路径(如 "0:/")
static char candidate_path[SD_PATH_SIZE];	//临时拼接路径：进入子目录、打开父目录、打开文件时先写入此缓冲区，成功后再提交到 current_path
static DIR scan_dir;						//f_opendir 使用的目录对象，供 scan() 扫描目录时复用
static FILINFO scan_info;					//f_readdir 每次读出的单条目录项
static FILINFO pending_window[VISIBLE_ROWS];//先进行目录扫描，暂存的“待显示窗口”最多 4 条目录项，扫描成功后才复制到 visible_window
static FILINFO visible_window[VISIBLE_ROWS];//实际显示的 4 行目录项（含文件名、属性等）
static FILINFO current_info;				//当前光标选中的目录项（可能是文件或目录）
static FIL opened_file;						//print_file() 打开文件时使用的 FatFs 文件对象
static unsigned char read_buffer[128];		//print_file() 分块读取文件内容的缓冲区
//目录中“真实条目”总数
static unsigned long entry_count;			
//0,当前光标所在的逻辑行号,范围 0 .. entry_count-1
static unsigned long page;				
//屏幕第一行对应的逻辑行号（0 基），用于滚动窗口
static unsigned long first_visible;			
static SD_ReadAction read_action;			//外部注入的“读动作”回调；为 NULL 时使用板载按键
static SD_TakeExit take_exit;				//外部注入的“退出请求”回调；返回 true 表示请求退出本模块回到菜单
static bool return_to_menu;					//SD退出标志，true退出
static bool error_visible;					//当前屏幕是否正在显示错误信息

/*  
	OLED 模块提供的 16x16 字模查询函数，按 Unicode/GBK 码点取字模
	FatFs 的编码转换函数，用于把 GBK 双字节转换为字模码点
	长文件名横向滚动的像素偏移累计值,每250ms平移8像素
 */
extern const uint8_t *OLED_Glyph16(uint16_t code);
extern WCHAR ff_convert(WCHAR code, UINT direction);
static unsigned scroll_pixels;				

//是否应退出本模块,true退出
static bool exit_requested(void)
{
	//	若尚未退出		&&	外部提供了退出回调，则调用 take_exit()
    if (!return_to_menu && take_exit && take_exit()) return_to_menu = true;
    return return_to_menu;
}

//计算文件名字符串在 OLED 上占用的像素宽度
static unsigned name_width(const char *s) {
	
    unsigned n=0; 
	//无符号字节遍历，避免 GBK 高位字节被当作负 char
	const unsigned char *p=(const unsigned char*)s;
    while(*p) { if(*p>=0x81 && p[1]) {p+=2;n+=16;} else {p++;n+=8;} } return n;
}

//在指定行、指定 x 像素处绘制文件名，支持 GBK 与 ASCII 混排
static void draw_name(unsigned row,const char *s,int x) {
    const unsigned char *p=(const unsigned char*)s;
    while(*p) {
        if(*p>=0x81 && p[1]) {
            uint16_t code=ff_convert((WCHAR)((p[0]<<8)|p[1]),1);
            const uint8_t *glyph=OLED_Glyph16(code);
            if(glyph) OLED_ShowImage((int16_t)x,(int16_t)(row*16),16,16,glyph);
            else OLED_ShowChar((int16_t)x,(int16_t)(row*16),'?',OLED_8X16);
            p+=2;x+=16;
        } else {
            unsigned c=*p++; if(c<32||c>126)c='?';
            OLED_ShowImage((int16_t)x,(int16_t)(row*16),8,16,OLED_F8x16[c-32]); x+=8;
        }
        if(x>=128)break;
    }
}
//从 x=0 开始整行绘制字符串的便捷封装
static void screen_line(unsigned row,const char *s) {draw_name(row,s,0);}

//判断目录项是否为“真实条目,排除 . 与 ..
static int real_entry(const FILINFO *info)
{
    return strcmp(info->fname, ".") != 0 && strcmp(info->fname, "..") != 0;
}

/* 
	path扫描目录
	定位第 index 条，并收集从first开始的4条到pending_window
	count_all 为真实统计总数，total为目录的真实条目数量
 */
static FRESULT scan(const char *path, unsigned long index,
                    unsigned long first, int count_all,
                    unsigned long *total)
{
    FRESULT res, close_res;
    unsigned long n = 0;
    int found = 0;
    memset(pending_window, 0, sizeof(pending_window));
    res = f_opendir(&scan_dir, path);
    if (res != FR_OK) return res;
    while (!exit_requested()) {
        res = f_readdir(&scan_dir, &scan_info);
        if (res != FR_OK || scan_info.fname[0] == '\0') break;
        if (!real_entry(&scan_info)) continue;
        if (n == index) found = 1;
        if (n >= first && n - first < VISIBLE_ROWS)
            pending_window[n - first] = scan_info;
        ++n;
        if (!count_all && n >= first + VISIBLE_ROWS) break;
    }
    close_res = f_closedir(&scan_dir);
    if (res == FR_OK) res = close_res;
    if (res != FR_OK || return_to_menu) return res;
    if (!count_all && !found) return FR_NO_FILE;
    if (total) *total = n;
    return FR_OK;
}

//绘制当前列表页
static void show_page(void)
{
    unsigned row;
    error_visible = false;
    OLED_Clear();
    if (entry_count == 0) {
        screen_line(0, "(empty)");
        screen_line(3, take_exit ? "SW: menu" : "WK_UP: parent");
    } else {
        for (row = 0; row < VISIBLE_ROWS &&
                      first_visible + row < entry_count; ++row) {
            FILINFO *item = &visible_window[row];
            unsigned width=name_width(item->fname), offset=0;
            /* 两端停顿，所有四行独立滚动；D:/F:前缀固定不动。 */
            if(width>112) {
                unsigned travel=((width-112+7)/8)*8;
                unsigned phase=scroll_pixels%(travel+48);
                offset=phase<16?0:phase-16;
                if(offset>travel)offset=travel;
            }
            draw_name(row,item->fname,16-(int)offset);
            OLED_ClearArea(0,(int16_t)(row*16),16,16);
            screen_line(row,item->fattrib & AM_DIR ? "D:" : "F:");
        }
        /* Draw characters first, then invert background AND glyphs together.
         * The glyph stays legible; blue depends on the physical OLED panel.
         * Clearing/repainting above avoids leaving an old cursor behind.
         */
        OLED_ReverseArea(0, (int16_t)((page - first_visible) * 16), 128, 16);
    }
    OLED_Update();
}

/*显示错误页，错误信息保持到下一次正常按键。*/
static void show_error(const char *operation, FRESULT res)
{
    char s[OLED_COLS + 1];
    error_visible = true;
    printf("%s failed, FatFs=%u\r\n", operation, (unsigned int)res);
    OLED_Clear();
    screen_line(0, operation);
    snprintf(s, sizeof(s), "FatFs error: %u", (unsigned int)res);
    screen_line(1, s);
    screen_line(2, take_exit ? "DOWN: parent" : "K0/K1 move");
    screen_line(3, take_exit ? "SW: menu" : "WK_UP: parent");
    OLED_Update();
}

//进入目录：扫描并统计条目，成功后提交为当前目录
static FRESULT enter_directory(const char *path)
{
    unsigned long total;
	//扫描目标目录，定位第 0 条并统计总数
    FRESULT res = scan(path, 0, 0, 1, &total);
    if (res != FR_OK || return_to_menu) return res;
    /* path is candidate_path or a literal, never current_path itself. */
    snprintf(current_path, sizeof(current_path), "%s", path);
    entry_count = total;
    page = 0;
    scroll_pixels = 0;
    first_visible = 0;
    memcpy(visible_window, pending_window, sizeof(visible_window));
    current_info = visible_window[0];
    printf("Dir: %s, ALL=%lu\r\n", current_path, entry_count);
    return FR_OK;
}
//移动光标到 new_page，必要时滚动窗口，并重新扫描窗口内容
static FRESULT change_page(unsigned long new_page)
{
    unsigned long new_first = first_visible;
    unsigned long max_first = entry_count > VISIBLE_ROWS ?
                              entry_count - VISIBLE_ROWS : 0;
    FRESULT res;
    if (new_page > page) {
        /* Scroll the window first; at its bottom move only the cursor. */
        if (new_first < max_first) ++new_first;
    } else if (new_page < page) {
        /* Move the cursor up first, then scroll at the first row. */
        if (new_page < new_first) new_first = new_page;
    }
    res = scan(current_path, new_page, new_first, 0, NULL);
    if (res == FR_OK && !return_to_menu) {
        first_visible = new_first;
        memcpy(visible_window, pending_window, sizeof(visible_window));
        current_info = visible_window[new_page - new_first];
        page = new_page;
        scroll_pixels = 0;
    }
    return res;
}

//文件读取/图片/音频播放期间判断是否应停止,true停止
static bool file_stop_requested(void)
{
    if (exit_requested()) return true;
    if (take_exit == NULL)
        return HAL_GPIO_ReadPin(WK_UP_GPIO_Port, WK_UP_Pin) == GPIO_PIN_SET;
    return read_action() == SD_BACK;
}
//以文本方式读取文件并通过串口输出
static void print_file(const char *path)
{
    FRESULT res = f_open(&opened_file, path, FA_READ);
    if (res != FR_OK) {
        show_error("Open file", res);
        return;
    }

    printf("Path: %s\r\n", path);
    while (!file_stop_requested()) {
        UINT bytes_read;
        res = f_read(&opened_file, read_buffer, sizeof(read_buffer), &bytes_read);
        if (res != FR_OK || bytes_read == 0) break;
        for (UINT i = 0; i < bytes_read; ++i) putchar((int)read_buffer[i]);
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    FRESULT close_res = f_close(&opened_file);
    fflush(stdout);
    if (return_to_menu) return;
    if (res != FR_OK) show_error("Read file", res);
    else if (close_res != FR_OK) show_error("Close file", close_res);
    else show_page();
}
//播放音频文件并显示播放界面
static void play_audio(const char *path, AudioFormat format)
{
    printf("Play: %s\r\n", path);
    OLED_Clear();
    screen_line(0, current_info.fname);
    screen_line(1, "Playing");
    screen_line(2, take_exit ? "LEFT: stop" : "WK_UP: stop");
    if (take_exit) screen_line(3, "SW: menu");
    OLED_Update();

    const char *error = Audio_PlayFile(path, format, file_stop_requested);
    if (return_to_menu) return;
    if (error != NULL) {
        printf("Audio: %s\r\n", error);
        OLED_Clear();
        screen_line(0, "Audio error");
        screen_line(1, error);
        if (take_exit) screen_line(3, "SW: menu");
        OLED_Update();

        TickType_t start = xTaskGetTickCount();
        while (xTaskGetTickCount() - start < pdMS_TO_TICKS(1500) && !file_stop_requested()) {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
    if (!return_to_menu) show_page();
}

//打开当前光标选中的条目（目录进入，文件按类型处理）
static void open_entry(void)
{
    int length = snprintf(candidate_path, sizeof(candidate_path), "%s%s%s",
                          current_path, !strcmp(current_path, "0:/") ? "" : "/",
                          current_info.fname);
	//路径溢出则报错
    if (length < 0 || (unsigned)length >= sizeof(candidate_path)) 
	{
        show_error("Path too long", FR_INVALID_NAME);
    } 
	//目录：进入目录
	else if (current_info.fattrib & AM_DIR) 
	{
        FRESULT res = enter_directory(candidate_path);
        if (return_to_menu) return;
        if (res != FR_OK) show_error("Open directory", res);
        else show_page();
    } 
	else 
	{
		//先判断是否音频,扩展名识别音频格式
        AudioFormat format = AudioDecode_Format(candidate_path);
        if (format != AUDIO_FORMAT_NONE) 
		{
            play_audio(candidate_path, format);
        } 
		
		//非音频时尝试图片显示,SD_ImageView 返回失败则按文本打印
		else if (!SD_ImageView(candidate_path, take_exit ? file_stop_requested : NULL)) 
		{
            print_file(candidate_path);
        } 
		
		//图片显示成功且未退出则回到列表页
		else if (!return_to_menu) 
		{
            show_page();
        }
		
		//独立运行时等待 WK_UP 释放，避免同一次按键被连续处理
        if (!take_exit) {
            while (HAL_GPIO_ReadPin(WK_UP_GPIO_Port, WK_UP_Pin) == GPIO_PIN_SET) {
                vTaskDelay(pdMS_TO_TICKS(5));
            }
        }
    }
}
//返回上一级目录
static void open_parent(void)
{
	//已在根目录时，左滑退出，仍在根目录
	//与browse_directory()内的if (action == SD_BACK)二选一
//    if (!strcmp(current_path, "0:/")) {
//        if (error_visible) show_page();
//        return;
//    }
	
	//复制当前路径到候选缓冲
    strcpy(candidate_path, current_path);
	//找最后一个 /
    char *slash = strrchr(candidate_path, '/');
	//若父目录是根 0:/，保留 0:/；否则截断到上一级
    if (slash == candidate_path + 2) slash[1] = '\0';
    else if (slash) *slash = '\0';

    FRESULT res = enter_directory(candidate_path);
    if (return_to_menu) return;
    if (res != FR_OK) show_error("Parent directory", res);
    else show_page();
}
//判断当前可见窗口中是否有需要横向滚动的长文件名
static bool has_scrolling_name(void)
{
    for (unsigned row = 0; row < VISIBLE_ROWS && first_visible + row < entry_count; ++row) {
        if (name_width(visible_window[row].fname) > 112) return true;
    }
    return false;
}
//目录浏览主循环：处理按键、滚动、退出
static void browse_directory(void)
{	
	//记录上次滚动时间
    TickType_t last_scroll = xTaskGetTickCount();
	//先绘制当前页
    show_page();
	//没有请求退出时
    while (!exit_requested()) 
	{
		//每 5ms 读取一次joysttick摇杆动作
        SD_Action action = read_action();
		//上、下移动光标
        if (action == SD_NEXT || action == SD_PREVIOUS) 
		{
			//计算目标行号，边界处不动
            unsigned long next = page;
            if (action == SD_NEXT && page + 1 < entry_count) ++next;
            if (action == SD_PREVIOUS && page > 0) --next;
			//行号变化则重新扫描窗口并刷新；失败显示错误页
            if (next != page) 
			{
                FRESULT res = change_page(next);
                if (return_to_menu) return;
                if (res != FR_OK) show_error("Read entry", res);
                else show_page();
            } 
			//光标未动但当前是错误页时，按键恢复列表页
			else if (error_visible) 
			{
                show_page();
            }
        } 
		//打开选中条目
		else if (action == SD_OPEN) 
		{
            if (entry_count) open_entry();
            else if (error_visible) show_page();
        } 
		//返回上一级
		else if (action == SD_BACK) 
		{
			//当前已经是根目录，回到菜单
			if(!strcmp(current_path, "0:/")) return_to_menu = true;
			//返回父级目录
			else open_parent();
        }
		//未退出、非错误页、有长文件名且距上次滚动 ≥250ms 时滚动
        if (!return_to_menu && !error_visible && has_scrolling_name() &&
            xTaskGetTickCount() - last_scroll >= pdMS_TO_TICKS(250)) {
            last_scroll = xTaskGetTickCount();
            scroll_pixels += 8;
            show_page();
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
//本模块入口：挂载 SD、进入根目录、浏览，退出时卸载
void SD_RunWithControls(SD_ReadAction action, SD_TakeExit exit)
{
	//保存外部回调并清除退出标志
    read_action = action;
    take_exit = exit;
    return_to_menu = false;
	//默认结果表示未就绪
    FRESULT res = FR_NOT_READY;
	//SD 底层驱动链接失败
    if (retSD != 0) 
	{
        show_error("SD driver ERR", res);
    } 
	else 
	{
		//挂载文件系统；未退出且挂载失败则报错
        res = f_mount(&SDFatFS, SDPath, 1);
        if (!exit_requested() && res != FR_OK) 
		{
            show_error("Mount SD", res);
        }
		//挂载成功后进入根目录；失败报错
        if (!return_to_menu && res == FR_OK) 
		{
            res = enter_directory("0:/");
            if (!return_to_menu && res != FR_OK) show_error("Read root", res);
        }
    }
	//一切正常则进入浏览循环
    if (!return_to_menu && res == FR_OK) 
	{
        browse_directory();
    } 
	//有外部退出回调时，错误页保持到用户请求退出
	else if (take_exit) 
        while (!exit_requested()) vTaskDelay(pdMS_TO_TICKS(5));
	//驱动正常时卸载文件系统
    if (retSD == 0) (void)f_mount(NULL, SDPath, 0);
	//清除回调，避免悬空
    read_action = NULL;
    take_exit = NULL;
}
//独立运行时把【板载按键】映射为 SD_Action
static SD_Action board_input(void)
{
    switch (Key_Read()) {
    case 0: return SD_OPEN;			//打开
    case 1: return SD_NEXT;			//下移
    case 2: return SD_PREVIOUS;		//上移
    case 3: return SD_BACK;			//返回
    default: return SD_NO_ACTION;	//无动作
    }
}
//独立运行入口：使用板载按键，无外部退出回调
void SD_Run(void)
{
	//以board_input 作为读动作、NULL 作为退出回调运行
    SD_RunWithControls(board_input, NULL);
}
