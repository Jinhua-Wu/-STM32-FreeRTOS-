#ifndef SD_VIDEO_H
#define SD_VIDEO_H
#include "ff.h"
#include <stdbool.h>
#include <stdint.h>

/* The SD browser owns the open file and plays one stream at a time. */
const char *SD_VideoOpen(FIL *file, bool avi, bool (*stop)(void));
/* 1 = JPEG sample, 0 = end, -1 = invalid data, -2 = user exit. */
int SD_VideoNext(uint32_t *position, uint32_t *size, uint32_t *delay_ms);
#endif
