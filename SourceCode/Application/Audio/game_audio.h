#ifndef GAME_AUDIO_H
#define GAME_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

void GameAudio_Alarm(bool on);
void GameAudio_Start(void);
void GameAudio_Hit(uint16_t hz, uint16_t ms, bool final_hit);
void GameAudio_Stop(void);
void GameAudio_Toggle(void);

#endif
