#ifndef ROTARY_H
#define ROTARY_H
#include <stdint.h>
#include <stdbool.h>
#include "FreeRTOS.h"
#include "queue.h"
void Rotary_Start(QueueHandle_t moves);
void Rotary_Stop(void);
bool Rotary_TakePress(void);
#endif
