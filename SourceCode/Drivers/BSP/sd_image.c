#include "sd_image.h"
#include "OLED.h"
#include <string.h>
/* 仅识别文件后缀并转交OLED层，实际格式由文件头校验。 */


/* 判断 path 的最后一个扩展名是否与 wanted 匹配。
 * wanted 要用小写，并带上开头的点，例如 ".jpg"。
 */
static int extension(const char *path, const char *wanted)
{
    // 从最后一个点开始比较，"photo.backup.JPG" 会从 ".JPG" 开始。
    const char *p = strrchr(path, '.');
	//空指针
    if (!p) return 0;

    while (*p && *wanted) {
        // 取出路径中的当前字符，再把 p 移到下一个字符。
        char c = *p++;

        // ASCII 大写字母转小写，让 ".JPG" 也能匹配 ".jpg"。
        if (c >= 'A' && c <= 'Z') c += 32;

        // 比较 wanted 中的当前字符，同时把 wanted 移到下一位。
        if (c != *wanted++) return 0;
    }

    // 两边必须同时到达 '\0'，否则 ".jpgx" 也会被当成 ".jpg"。
    return !*p && !*wanted;
}

/* 根据扩展名决定是否把文件交给 OLED 预览。
 * 返回 0 表示扩展名不支持，返回 1 表示已交给预览函数处理。
 */
int SD_ImageView(const char *path, bool (*stop_requested)(void))
{
    // 所有支持的扩展名都匹配失败时，直接返回。
    if (!extension(path, ".png") && !extension(path, ".jpg") &&
        !extension(path, ".jpeg") && !extension(path, ".gif") &&
        !extension(path, ".bmp") && !extension(path, ".avi") &&
        !extension(path, ".mp4")) return 0;

    // 将退出检查回调传给预览函数，供它在解码或播放期间判断是否停止。
    OLED_ShowImageFileUntil(path, stop_requested);
    return 1;
}
