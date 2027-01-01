#include "game_input.h"
#include "game1.h"
#include "rotary.h"
#include "task.h"

static StaticQueue_t queue_control;
static uint8_t queue_storage[MOVE_CAPACITY];
static QueueHandle_t moves;
static bool accepting;

void GameInput_Stop(void)
{
    taskENTER_CRITICAL();
    accepting = false;
    Rotary_Stop();
    taskEXIT_CRITICAL();
}
void GameInput_Start(void)
{
    GameInput_Stop();
    if (!moves) moves = xQueueCreateStatic(MOVE_CAPACITY, sizeof(int8_t), queue_storage, &queue_control);
    xQueueReset(moves);
    taskENTER_CRITICAL();
    Rotary_Start(moves);
    accepting = true;
    taskEXIT_CRITICAL();
}
bool GameInput_Active(void)
{
    return accepting;
}
bool GameInput_Read(int8_t *delta)
{
    return xQueueReceive(moves, delta, 0) == pdPASS;
}

bool Game1_PostMove(int8_t pixels)
{
    taskENTER_CRITICAL();
    bool sent = accepting && xQueueSend(moves, &pixels, 0) == pdPASS;
    taskEXIT_CRITICAL();
    return sent;
}

