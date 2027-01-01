#ifndef AUDIO_DECODE_H
#define AUDIO_DECODE_H

#include "ff.h"
#include <stddef.h>
#include <stdint.h>

typedef enum {
    AUDIO_FORMAT_NONE,
    AUDIO_FORMAT_WAV,
    AUDIO_FORMAT_MP3,
    AUDIO_FORMAT_FLAC
} AudioFormat;

AudioFormat AudioDecode_Format(const char *path);

/* Single stream. Call from the SD browser task. Each output frame is L,R s16. */
const char *AudioDecode_Open(const char *path, AudioFormat format, uint32_t *sample_rate);
int AudioDecode_Read(int16_t *stereo, size_t frames);
const char *AudioDecode_Error(void);
void AudioDecode_Close(void);

/* PNG and audio are opened synchronously by the same browser task. */
#define MEDIA_PNG_ROW_BYTES 16384U
uint8_t (*Media_PngRows(void))[MEDIA_PNG_ROW_BYTES];

#endif
