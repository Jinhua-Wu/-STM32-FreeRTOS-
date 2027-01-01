#ifndef AUDIOPLAY_H
#define AUDIOPLAY_H

#include "audio_decode.h"
#include <stdbool.h>

/* Synchronous playback in the browser task. NULL means EOF or user stop. */
const char *Audio_PlayFile(const char *path, AudioFormat format, bool (*stop_requested)(void));

#endif
