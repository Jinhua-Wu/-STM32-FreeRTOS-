#ifndef BREAKOUT_H
#define BREAKOUT_H
#include <stdbool.h>

#define GAME_WIDTH 128
#define GAME_HEIGHT 64
#define BRICK_COLUMNS 32
#define BRICK_ROWS 5
#define BRICK_PITCH 4
#define BRICK_SIZE 3
#define BRICK_TOP 8
#define BRICK_COUNT (BRICK_COLUMNS * BRICK_ROWS)
#define BALL_SIZE 2
#define PADDLE_WIDTH 12
#define PADDLE_Y (GAME_HEIGHT - 8)
#define PADDLE_TOP (PADDLE_Y + 4)
#define STARTING_LIVES 3

typedef struct {
    float x, y, vx, vy;
} Ball;

typedef struct {
    Ball ball;
    unsigned score, lives;
    float paddle_x;
    bool broken[BRICK_ROWS][BRICK_COLUMNS];
} Breakout;

enum BreakoutHit {
    HIT_SIDE = 1, HIT_BRICK = 2, HIT_PADDLE = 4, HIT_FLOOR = 8, HIT_TOP = 16
};

void Breakout_Reset(Breakout *game);
void Breakout_Move(Breakout *game, float pixels);
unsigned Breakout_Advance(Breakout *game);
bool Breakout_Finished(const Breakout *game);
#endif
