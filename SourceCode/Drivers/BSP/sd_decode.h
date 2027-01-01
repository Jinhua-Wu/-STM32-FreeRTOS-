#ifndef SD_DECODE_H
#define SD_DECODE_H
#include <stdbool.h>
#include <stdint.h>
/* 返回1=动画帧，3=视频结束，2=静态图片，0=GIF结束，-1=格式/IO错误，-2=用户返回。
 * 第一次传路径，后续同一路径继续解码；path=NULL关闭并复位解码器。
 * output固定1024字节，纵向8点，直接供OLED_ShowImage使用。 */
int SD_DecodeNext(const char *path, uint8_t output[1024], uint32_t *delay_ms,
                  bool (*stop_requested)(void));
const char *SD_DecodeError(void);
#endif
