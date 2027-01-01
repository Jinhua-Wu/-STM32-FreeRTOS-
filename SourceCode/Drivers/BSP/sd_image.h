#ifndef SD_IMAGE_H
#define SD_IMAGE_H
#include <stdbool.h>
/* 返回1表示已处理图片（含解码失败），0表示普通文件。仅在任务中调用。 */
int SD_ImageView(const char *path, bool (*stop_requested)(void));
#endif
