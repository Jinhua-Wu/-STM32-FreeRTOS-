#include "breakout.h"
#include <stdlib.h>
#include <string.h>

/* 检查一个像素点是否落在尚未击碎的砖块上。 */
static bool break_brick(Breakout *game, int x, int y)
{
    /* 先排除砖块区域上方和下方的点，再计算行号。 */
    if (y < BRICK_TOP || y >= BRICK_TOP + BRICK_ROWS * BRICK_PITCH) {
        return false;
    }

    /* BRICK_PITCH 是砖块网格的步距，包含砖块本体和间隙。 */
    int row = (y - BRICK_TOP) / BRICK_PITCH;
    int col = x / BRICK_PITCH;

    /* 取余得到点在格子内的坐标。落在间隙或已碎砖块上都不计为碰撞。 */
    if (x % BRICK_PITCH >= BRICK_SIZE || (y - BRICK_TOP) % BRICK_PITCH >= BRICK_SIZE ||
        game->broken[row][col]) {
        return false;
    }

    game->broken[row][col] = true;
    ++game->score;
    return true;
}

/* 用球左上角的整数坐标检查其覆盖的 2×2 像素。 */
static bool hit_brick(Breakout *game, float x, float y)
{
    int left = (int)x;
    int top = (int)y;

    /* || 会短路，因此一次检查最多击碎一块砖。 */
    return break_brick(game, left, top) || break_brick(game, left + 1, top) ||
           break_brick(game, left, top + 1) || break_brick(game, left + 1, top + 1);
}

/* 推进一次球的运动，返回本次碰撞的类型标志。 */
unsigned Breakout_Advance(Breakout *game)
{
    unsigned hits = 0;

    /* 先处理 X 轴。碰到左右墙时，把球夹回屏幕内并反转水平速度。 */
    float next_x = game->ball.x + game->ball.vx;
    if (next_x < 0.0f || next_x > GAME_WIDTH - BALL_SIZE) {
        next_x = next_x < 0.0f ? 0.0f : GAME_WIDTH - BALL_SIZE;
        game->ball.vx = -game->ball.vx;
        hits |= HIT_SIDE;
    }

    /* 用候选 X 和当前 Y 检查砖块。撞砖时保留原 X，避免球进入砖块。 */
    if (hit_brick(game, next_x, game->ball.y)) {
        hits |= HIT_BRICK;
        game->ball.vx = -game->ball.vx;
    } else {
        game->ball.x = next_x;
    }

    /* 再处理 Y 轴，使用已经处理过的 X。竖直方向撞砖时保留原 Y。 */
    float next_y = game->ball.y + game->ball.vy;
    if (hit_brick(game, game->ball.x, next_y)) {
        game->ball.vy = -game->ball.vy;

        /* 合并此前的 X 轴碰撞标志，并结束本次推进。 */
        return hits | HIT_BRICK;
    }

    /* 球底刚好接触挡板顶面时，球左上角对应的 Y 坐标。 */
    float paddle_face = PADDLE_TOP - BALL_SIZE;

    /* 球向下运动、本步到达或跨过挡板顶面，且双方横向重叠时才反弹。 */
    if (game->ball.vy > 0.0f && game->ball.y <= paddle_face && next_y >= paddle_face &&
        game->ball.x + BALL_SIZE > game->paddle_x && game->ball.x < game->paddle_x + PADDLE_WIDTH) {
        next_y = paddle_face;
        game->ball.vy = -game->ball.vy;

        /* 将水平速度随机设在 [-1, 1]，让挡板反弹方向有所变化。 */
        game->ball.vx = ((float)rand() / (RAND_MAX / 2.0f)) - 1.0f;
        hits |= HIT_PADDLE;
    } else if (next_y > GAME_HEIGHT - BALL_SIZE) {
        /* 漏接后球从底边反弹，同时扣一条命。 */
        next_y = GAME_HEIGHT - BALL_SIZE;
        game->ball.vy = -game->ball.vy;
        --game->lives;
        hits |= HIT_FLOOR;
    } else if (next_y < 0.0f) {
        /* 碰到顶边时，将球拉回边界并反转竖直速度。 */
        next_y = 0.0f;
        game->ball.vy = -game->ball.vy;
        hits |= HIT_TOP;
    }

    game->ball.y = next_y;
    return hits;
}

void Breakout_Move(Breakout *game, float pixels)
{
    /* 位移可以为正或负，限制挡板位置以保证整个挡板留在屏幕内。 */
    game->paddle_x += pixels;
    if (game->paddle_x < 0.0f) game->paddle_x = 0.0f;
    else if (game->paddle_x > GAME_WIDTH - PADDLE_WIDTH) game->paddle_x = GAME_WIDTH - PADDLE_WIDTH;
}

bool Breakout_Finished(const Breakout *game)
{
    /* 生命耗尽或所有砖块都被击碎时结束游戏。 */
    return game->lives == 0 || game->score == BRICK_COUNT;
}

void Breakout_Reset(Breakout *game)
{
    /* broken 为 false 表示砖块仍在场上。 */
    memset(game->broken, 0, sizeof(game->broken));

    /* 球从屏幕下方靠近中央的位置出发，初始速度朝左上方。 */
    game->ball = (Ball){GAME_WIDTH / 2.0f, GAME_HEIGHT - 10, -0.5f, -0.6f};

    /* 挡板居中，恢复初始分数和生命值。 */
    game->paddle_x = (GAME_WIDTH - PADDLE_WIDTH) / 2.0f;
    game->score = 0;
    game->lives = STARTING_LIVES;
}