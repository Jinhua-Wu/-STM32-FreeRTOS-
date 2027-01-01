//#ifndef WM8978_H
//#define WM8978_H

//#include "i2c.h"
//#include <stdbool.h>

///* Playback only: external MCLK at 256*Fs, codec slave, Philips I2S s16. */
//HAL_StatusTypeDef WM8978_Prepare(uint32_t sample_rate);
//HAL_StatusTypeDef WM8978_Mute(bool mute);

//#endif
#ifndef WM8978_H
#define WM8978_H

#include "i2c.h"
#include <stdbool.h>
#include <stdint.h>

/* Use from the audio task after CubeMX has initialized I2C1. */
uint8_t WM8978_Init(void); /* 0 on success. Leaves the DAC muted. */
uint8_t WM8978_Write_Reg(uint8_t reg, uint16_t data); /* 9-bit data. */
/* Last successful write since reset. Unwritten registers return 0. */
uint16_t WM8978_Read_Reg(uint8_t reg);

void WM8978_ADDA_Cfg(uint8_t dacen, uint8_t adcen);
void WM8978_Output_Cfg(uint8_t dacen, uint8_t bpsen);
void WM8978_I2S_Cfg(uint8_t fmt, uint8_t len);

/* Playback uses external MCLK at 256*Fs, codec slave, Philips I2S s16. */
HAL_StatusTypeDef WM8978_Prepare(uint32_t sample_rate);
HAL_StatusTypeDef WM8978_Mute(bool mute);

#endif
