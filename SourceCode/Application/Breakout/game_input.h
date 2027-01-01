#ifndef GAME_INPUT_H
#define GAME_INPUT_H
#include <stdint.h>
#include <stdbool.h>
#define MOVE_CAPACITY 32U
void GameInput_Start(void);
void GameInput_Stop(void);
bool GameInput_Active(void);
bool GameInput_Read(int8_t *delta);
#endif
