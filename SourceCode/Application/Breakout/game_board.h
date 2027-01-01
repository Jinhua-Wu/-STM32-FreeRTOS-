#ifndef GAME_BOARD_H
#define GAME_BOARD_H
#include "game1.h"

void GameBoard_SampleAngles(GameFrame *frame);
void GameBoard_Draw(const Breakout *game);
void GameBoard_DrawPaddle(const Breakout *game, int16_t old_x);
void GameBoard_PlayHits(const GameFrame *frame);
void GameBoard_SendTelemetry(const GameFrame *frame);
#endif
