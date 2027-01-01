#include "game_board.h"
#include "game_audio.h"
#include "OLED.h"
#include "mpu6050.h"
#include "usart.h"
#include <stdio.h>

extern void GetI2C(void);
extern void PutI2C(void);

_Static_assert(GAME_WIDTH == OLED_WIDTH && GAME_HEIGHT == OLED_HEIGHT, "Game display size");

void GameBoard_SampleAngles(GameFrame *frame)
{
    frame->angles_valid = false;
    if (!MPU6050_IsReady()) return;
    GetI2C();
    if (MPU6050_ParseData() == 0) {
        struct mpu6050_Angle angles = MPU6050_GetData().angle;
        frame->angx = angles.roll;
        frame->angy = angles.pitch;
        frame->angz = angles.yaw;
        frame->angles_valid = true;
    }
    PutI2C();
}

void GameBoard_PlayHits(const GameFrame *frame)
{
    if (frame->hits & HIT_SIDE)   GameAudio_Hit(2500, 80, false);
    if (frame->hits & HIT_BRICK)  GameAudio_Hit(2000, 100, frame->finished);
    if (frame->hits & HIT_PADDLE) GameAudio_Hit(5000, 200, false);
    if (frame->hits & HIT_FLOOR)  GameAudio_Hit(2000, 200, frame->finished);
    if (frame->hits & HIT_TOP)    GameAudio_Hit(2500, 200, frame->finished);
}

void GameBoard_SendTelemetry(const GameFrame *frame)
{
    char line[96];
    int len;
    if (frame->angles_valid) {
        len = snprintf(line, sizeof(line), "score=%u,angx=%.1f,angy=%.1f,angz=%.1f\r\n",
                       frame->score, (double)frame->angx, (double)frame->angy, (double)frame->angz);
    } else {
        len = snprintf(line, sizeof(line), "score=%u,angx=NA,angy=NA,angz=NA\r\n", frame->score);
    }
    if (len > 0 && (size_t)len < sizeof(line)) {
        HAL_UART_Transmit(&huart1, (uint8_t *)line, (uint16_t)len, 12);
    }
}

static const uint8_t paddle_bitmap[] = {
    0x60, 0x70, 0x50, 0x10, 0x30, 0xF0, 0xF0, 0x30, 0x10, 0x50, 0x70, 0x60
};
static const uint8_t life_bitmap[] = {0x06, 0x0F, 0x1F, 0x3E, 0x1F, 0x0F, 0x06};

static void draw_paddle_and_ball(const Breakout *game)
{
    OLED_ShowImage((int16_t)game->paddle_x, PADDLE_Y, PADDLE_WIDTH, 8, paddle_bitmap);
    OLED_DrawRectangle((int16_t)game->ball.x, (int16_t)game->ball.y, BALL_SIZE, BALL_SIZE, OLED_FILLED);
}

void GameBoard_DrawPaddle(const Breakout *game, int16_t old_x)
{
    int16_t new_x = (int16_t)game->paddle_x;
    if (old_x == new_x) return;
    int16_t left = old_x < new_x ? old_x : new_x;
    int16_t right = old_x > new_x ? old_x : new_x;
    uint8_t width = (uint8_t)(right - left + PADDLE_WIDTH);
    OLED_ClearArea(left, PADDLE_Y, width, 8);
    draw_paddle_and_ball(game);
    OLED_UpdateArea(left, PADDLE_Y, width, 8);
}

void GameBoard_Draw(const Breakout *game)
{
    OLED_Clear();
    OLED_Printf(0, 0, OLED_6X8, "%u", game->score);
    for (unsigned i = 0; i < game->lives; ++i) {
        OLED_ShowImage((int16_t)(GAME_WIDTH - STARTING_LIVES * 8 + i * 8), 1, 7, 6, life_bitmap);
    }
    for (int row = 0; row < BRICK_ROWS; ++row) {
        for (int col = 0; col < BRICK_COLUMNS; ++col) {
            if (!game->broken[row][col]) {
                OLED_DrawRectangle(col * BRICK_PITCH, BRICK_TOP + row * BRICK_PITCH,
                                   BRICK_SIZE, BRICK_SIZE, OLED_FILLED);
            }
        }
    }
    draw_paddle_and_ball(game);
    if (Breakout_Finished(game)) {
        OLED_ClearArea(19, 24, 90, 36);
        OLED_ShowString(game->score == BRICK_COUNT ? 48 : 28, 27,
                        game->score == BRICK_COUNT ? "WIN!" : "GAMEOVER!", OLED_8X16);
        OLED_ShowString(31, 43, "UP: restart", OLED_6X8);
        OLED_ShowString(40, 52, "SW: menu", OLED_6X8);
    }
    OLED_Update();
}

