#include "rotary.h"
#include "main.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

static QueueHandle_t queue;
static volatile bool active;
static uint8_t previous;
static int quarters;
static TickType_t last_step;
static bool seen;
static bool button_down;
static uint8_t button_ticks;
static volatile bool toggle_pending;

static uint8_t read_phases(void)
{
    uint32_t pins = GPIOB->IDR;
    return ((pins & ENCODER_A_Pin) ? 2U : 0U) |
           ((pins & ENCODER_B_Pin) ? 1U : 0U);
}

void Rotary_Start(QueueHandle_t moves)
{
    Rotary_Stop();
    queue = moves;
    taskENTER_CRITICAL();
    previous = read_phases();
    quarters = 0;
    seen = false;
    button_down = (KEY0_GPIO_Port->IDR & KEY0_Pin) == 0;
    button_ticks = 0;
    toggle_pending = false;
    active = true;
    taskEXIT_CRITICAL();
}

bool Rotary_TakePress(void)
{
    taskENTER_CRITICAL();
    bool pending = toggle_pending;
    toggle_pending = false;
    taskEXIT_CRITICAL();
    return pending;
}

void Rotary_Stop(void)
{
    taskENTER_CRITICAL();
    active = false;
    taskEXIT_CRITICAL();
}

/* Sample both contacts on the 1 ms FreeRTOS tick. Contact bounce
 * retraces a transition and cancels its contribution to the step. */
void vApplicationTickHook(void)
{
    static const int8_t delta[16] = {
         0, 1,-1, 0, -1, 0, 0, 1,
         1, 0, 0,-1,  0,-1, 1, 0
    };
    if (!active) return;
    bool down = (KEY0_GPIO_Port->IDR & KEY0_Pin) == 0;
    if (down == button_down) button_ticks = 0;
    else if (++button_ticks >= pdMS_TO_TICKS(20)) {
        button_ticks = 0;
        button_down = down;
        if (down) toggle_pending = !toggle_pending;
    }
    uint8_t state = read_phases();
    if ((state ^ previous) == 3U) quarters = 0;
    else quarters += delta[previous * 4U + state];
    previous = state;
    if (quarters != 4 && quarters != -4) return;

    TickType_t now = xTaskGetTickCountFromISR();
    TickType_t elapsed = now - last_step;
    int8_t pixels = 3;
    if (seen && elapsed < pdMS_TO_TICKS(10)) pixels = 12;
    else if (seen && elapsed < pdMS_TO_TICKS(20)) pixels = 6;
    if (quarters < 0) pixels = -pixels;
    quarters = 0;
    seen = true;
    last_step = now;
    (void)xQueueSendFromISR(queue, &pixels, NULL);
}
