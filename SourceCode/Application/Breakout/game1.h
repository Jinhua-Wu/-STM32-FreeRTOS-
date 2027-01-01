#ifndef GAME1_H
#define GAME1_H
#include "breakout.h"
#include <stdint.h>

typedef enum { GAME_STARTED, GAME_FRAME, GAME_STOPPED } GamePhase;
typedef struct {
    GamePhase phase;
    unsigned hits;  /* Bitmask of enum BreakoutHit for this frame. */
    unsigned score, lives;
    float paddle_x;
    bool finished, angles_valid;
    float angx, angy, angz;
} GameFrame;

/* Other FreeRTOS tasks can submit signed pixel deltas without waiting. */
bool Game1_PostMove(int8_t pixels);
/* Called on the UI task. Copy the frame if another task will consume it. */
void Game1_OnFrame(const GameFrame *frame);

bool Game1_IsFinished(void);
void Game1_Start(void);
void Game1_Step(int8_t move_pixels);
void Game1_Stop(void);
#endif
