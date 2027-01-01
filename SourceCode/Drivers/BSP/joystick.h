#ifndef JOYSTICK_H
#define JOYSTICK_H

#include <stdbool.h>
#include <stdint.h>
#include "stm32f4xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define JOYSTICK_X_MAX 1000
#define JOYSTICK_Y_MAX 1000

typedef struct
{
    int16_t x;       /* -JOYSTICK_X_MAX to +JOYSTICK_X_MAX */
    int16_t y;       /* -JOYSTICK_Y_MAX to +JOYSTICK_Y_MAX */
    uint16_t x_raw;  /* Averaged ADC counts, PA3 / ADC1_IN3 */
    uint16_t y_raw;  /* Trimmed average of ADC groups, PA1 / ADC1_IN1 */
    bool pressed;    /* PA2, true when pressed after debounce */
} Joystick_State_t;

/*
 * Call from one task after MX_GPIO_Init() and MX_ADC1_Init().
 * Leave the stick at rest on the first call to calibrate its center.
 * A full Y sweep sets its range. Y reports zero when displacement from
 * neutral cannot be confirmed from the current ADC burst.
 * On failure, the output structure is left unchanged.
 */
HAL_StatusTypeDef joystick_read(Joystick_State_t *state);

/* Compatibility with the previous function name. */
HAL_StatusTypeDef Joystick_Read(Joystick_State_t *state);

bool Joystick_ReadButton(void);
#ifdef __cplusplus
}
#endif

#endif /* JOYSTICK_H */
