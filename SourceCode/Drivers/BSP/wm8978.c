//#include "wm8978.h"
//#include "FreeRTOS.h"
//#include "task.h"
//#include <stddef.h>

//#define WM8978_ADDRESS (0x1AU << 1)
//#define WM8978_DAC_128X 0x008U
//#define WM8978_DAC_SOFTMUTE 0x040U
//#define WM8978_PGA_MUTE 0x040U
//#define WM8978_PGA_UPDATE 0x100U

///* Conservative initial output levels. Code 57 corresponds to 0 dB. */
//#define WM8978_HEADPHONE_GAIN 43U
//#define WM8978_SPEAKER_GAIN 40U

//typedef struct {
//    uint8_t address;
//    uint16_t value;
//} RegisterValue;

//extern void GetI2C(void);
//extern void PutI2C(void);

//static bool initialized;

//static HAL_StatusTypeDef write_register(uint8_t reg, uint16_t value)
//{
//    uint8_t bytes[] = {
//        (uint8_t)((reg << 1) | ((value >> 8) & 1U)),
//        (uint8_t)value
//    };
//    GetI2C();
//    HAL_StatusTypeDef status = HAL_I2C_Master_Transmit(&hi2c1, WM8978_ADDRESS,
//                                                       bytes, sizeof(bytes), 25U);
//    PutI2C();
//    if (status != HAL_OK) initialized = false;
//    return status;
//}

//static HAL_StatusTypeDef write_sequence(const RegisterValue *regs, size_t count)
//{
//    for (size_t i = 0; i < count; ++i) {
//        HAL_StatusTypeDef status = write_register(regs[i].address, regs[i].value);
//        if (status != HAL_OK) return status;
//    }
//    return HAL_OK;
//}

//static HAL_StatusTypeDef initialize(void)
//{
//    static const RegisterValue power_up[] = {
//        {10, WM8978_DAC_128X | WM8978_DAC_SOFTMUTE},
//        {52, WM8978_PGA_MUTE}, {53, WM8978_PGA_MUTE | WM8978_PGA_UPDATE},
//        {54, WM8978_PGA_MUTE}, {55, WM8978_PGA_MUTE | WM8978_PGA_UPDATE},
//        {4, 0x010},                 /* Philips I2S, 16-bit data. */
//        {6, 0x000},                 /* External MCLK, /1, BCLK and LRC inputs. */
//        {43, 0x010},                /* Invert ROUT2 for the bridged speaker. */
//        {49, 0x002},                /* Thermal protection, speaker boost off. */
//        {50, 0x001}, {51, 0x001},   /* Route each DAC into its output mixer. */
//        {3, 0x00F},                 /* Both DACs and output mixers on. */
//        {1, 0x007},                 /* BUFIOEN and 5 kOhm VMID for fast charge. */
//    };
//    static const RegisterValue outputs[] = {
//        {1, 0x00D},                 /* Bias on, VMID at 75 kOhm after charging. */
//        {2, 0x180},                 /* LOUT1 and ROUT1, ADCs off. */
//        {3, 0x06F},                 /* Enable LOUT2 and ROUT2 as well. */
//        {52, WM8978_HEADPHONE_GAIN},
//        {53, WM8978_HEADPHONE_GAIN | WM8978_PGA_UPDATE},
//        {54, WM8978_SPEAKER_GAIN},
//        {55, WM8978_SPEAKER_GAIN | WM8978_PGA_UPDATE},
//    };

//    HAL_StatusTypeDef status = write_register(0, 0);
//    if (status != HAL_OK) return status;
//    vTaskDelay(pdMS_TO_TICKS(2));
//    status = write_sequence(power_up, sizeof(power_up) / sizeof(power_up[0]));
//    if (status != HAL_OK) return status;

//    /* The schematic shows a 10 uF VMID capacitor. */
//    vTaskDelay(pdMS_TO_TICKS(250));
//    status = write_sequence(outputs, sizeof(outputs) / sizeof(outputs[0]));
//    initialized = status == HAL_OK;
//    return status;
//}

//HAL_StatusTypeDef WM8978_Prepare(uint32_t sample_rate)
//{
//    uint16_t sr;
//    switch (sample_rate) {
//    case 48000: case 44100: sr = 0; break;
//    case 32000: sr = 1; break;
//    case 24000: case 22050: sr = 2; break;
//    case 16000: sr = 3; break;
//    case 12000: case 11025: sr = 4; break;
//    case 8000: sr = 5; break;
//    default: return HAL_ERROR;
//    }

//    HAL_StatusTypeDef status = initialized ? WM8978_Mute(true) : initialize();
//    if (status != HAL_OK) return status;
//    return write_register(7, (uint16_t)(sr << 1));
//}

//HAL_StatusTypeDef WM8978_Mute(bool mute)
//{
//    return write_register(10, WM8978_DAC_128X | (mute ? WM8978_DAC_SOFTMUTE : 0U));
//}
#include "wm8978.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stddef.h>
#include <string.h>

#define WM8978_ADDRESS (0x1AU << 1)
#define WM8978_TIMEOUT 25U
#define WM8978_REGISTER_COUNT 58U
#define WM8978_DATA_MASK 0x1FFU
#define WM8978_DAC_128X 0x008U
#define WM8978_DAC_SOFTMUTE 0x040U
#define WM8978_PGA_MUTE 0x040U
#define WM8978_PGA_UPDATE 0x100U

/* Conservative initial output levels. Code 57 corresponds to 0 dB. */
#define WM8978_HEADPHONE_GAIN 43U
#define WM8978_SPEAKER_GAIN 40U

typedef struct {
    uint8_t address;
    uint16_t value;
} RegisterValue;

extern void GetI2C(void);
extern void PutI2C(void);

static bool initialized;
static uint16_t register_cache[WM8978_REGISTER_COUNT];

static HAL_StatusTypeDef write_register(uint8_t reg, uint16_t value)
{
    if (reg >= WM8978_REGISTER_COUNT || value > WM8978_DATA_MASK) return HAL_ERROR;

    /* The HAL address byte carries R[6:0] followed by D[8]. */
    uint8_t address = (uint8_t)((reg << 1) | (value >> 8));
    uint8_t data = (uint8_t)value;
    GetI2C();
    HAL_StatusTypeDef status = HAL_I2C_Mem_Write(&hi2c1, WM8978_ADDRESS, address,
                                                I2C_MEMADD_SIZE_8BIT, &data, 1U,
                                                WM8978_TIMEOUT);
    if (status != HAL_OK) {
        initialized = false;
    } else if (reg == 0U) {
        memset(register_cache, 0, sizeof(register_cache));
        initialized = false;
    } else {
        register_cache[reg] = value;
    }
    PutI2C();
    return status;
}

uint8_t WM8978_Write_Reg(uint8_t reg, uint16_t data)
{
    return write_register(reg, data) == HAL_OK ? 0U : 1U;
}

uint16_t WM8978_Read_Reg(uint8_t reg)
{
    return reg < WM8978_REGISTER_COUNT ? register_cache[reg] : 0U;
}

void WM8978_ADDA_Cfg(uint8_t dacen, uint8_t adcen)
{
    uint16_t dac = (uint16_t)(WM8978_Read_Reg(3) & ~0x003U);
    uint16_t adc = (uint16_t)(WM8978_Read_Reg(2) & ~0x003U);
    if (dacen) dac |= 0x003U;
    if (adcen) adc |= 0x003U;
    if (WM8978_Write_Reg(3, dac) == 0U) WM8978_Write_Reg(2, adc);
}

void WM8978_Output_Cfg(uint8_t dacen, uint8_t bpsen)
{
    uint16_t route = dacen ? 0x001U : 0U;
    if (bpsen) route |= (1U << 1) | (5U << 2);
    if (WM8978_Write_Reg(50, route) == 0U) WM8978_Write_Reg(51, route);
}

void WM8978_I2S_Cfg(uint8_t fmt, uint8_t len)
{
    uint16_t mode = (uint16_t)(((fmt & 3U) << 3) | ((len & 3U) << 5));
    WM8978_Write_Reg(4, mode);
}

static HAL_StatusTypeDef write_sequence(const RegisterValue *regs, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        HAL_StatusTypeDef status = write_register(regs[i].address, regs[i].value);
        if (status != HAL_OK) return status;
    }
    return HAL_OK;
}

uint8_t WM8978_Init(void)
{
    static const RegisterValue power_up[] = {
        {10, WM8978_DAC_128X | WM8978_DAC_SOFTMUTE},
        {52, WM8978_PGA_MUTE}, {53, WM8978_PGA_MUTE | WM8978_PGA_UPDATE},
        {54, WM8978_PGA_MUTE}, {55, WM8978_PGA_MUTE | WM8978_PGA_UPDATE},
        {4, 0x010},                 /* Philips I2S, 16-bit data. */
        {6, 0x000},                 /* External MCLK, /1, BCLK and LRC inputs. */
        {43, 0x010},                /* Invert ROUT2 for the bridged speaker. */
        {49, 0x002},                /* Thermal protection, speaker boost off. */
        {50, 0x001}, {51, 0x001},   /* Route each DAC into its output mixer. */
        {3, 0x00F},                 /* Both DACs and output mixers on. */
        {1, 0x007},                 /* BUFIOEN and 5 kOhm VMID for fast charge. */
    };
    static const RegisterValue outputs[] = {
        {1, 0x00D},                 /* Bias on, VMID at 75 kOhm after charging. */
        {2, 0x180},                 /* LOUT1 and ROUT1, ADCs off. */
        {3, 0x06F},                 /* Enable LOUT2 and ROUT2 as well. */
        {52, WM8978_HEADPHONE_GAIN},
        {53, WM8978_HEADPHONE_GAIN | WM8978_PGA_UPDATE},
        {54, WM8978_SPEAKER_GAIN},
        {55, WM8978_SPEAKER_GAIN | WM8978_PGA_UPDATE},
    };

    if (WM8978_Write_Reg(0, 0) != 0U) return 1U;
    vTaskDelay(pdMS_TO_TICKS(2));
    if (write_sequence(power_up, sizeof(power_up) / sizeof(power_up[0])) != HAL_OK)
        return 1U;

    /* The schematic shows a 10 uF VMID capacitor. */
    vTaskDelay(pdMS_TO_TICKS(250));
    initialized = write_sequence(outputs, sizeof(outputs) / sizeof(outputs[0])) == HAL_OK;
    return initialized ? 0U : 1U;
}

HAL_StatusTypeDef WM8978_Prepare(uint32_t sample_rate)
{
    uint16_t sr;
    switch (sample_rate) {
    case 48000: case 44100: sr = 0; break;
    case 32000: sr = 1; break;
    case 24000: case 22050: sr = 2; break;
    case 16000: sr = 3; break;
    case 12000: case 11025: sr = 4; break;
    case 8000: sr = 5; break;
    default: return HAL_ERROR;
    }

    if (initialized) {
        HAL_StatusTypeDef status = WM8978_Mute(true);
        if (status != HAL_OK) return status;
    } else if (WM8978_Init() != 0U) {
        return HAL_ERROR;
    }
    return write_register(7, (uint16_t)(sr << 1));
}

HAL_StatusTypeDef WM8978_Mute(bool mute)
{
    return write_register(10, WM8978_DAC_128X | (mute ? WM8978_DAC_SOFTMUTE : 0U));
}
