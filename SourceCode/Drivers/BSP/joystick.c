#include "joystick.h"
#include "adc.h"
#include <stddef.h>

#define JOYSTICK_ADC_TIMEOUT_MS  5U
#define JOYSTICK_SW_DEBOUNCE_MS 20U
#define JOYSTICK_CENTER_SAMPLES 32U
#define JOYSTICK_READ_SAMPLES    8U
#define JOYSTICK_DEAD_ZONE      80

/* Set these to the measured ADC values at the X-axis stops. */
#define JOYSTICK_X_ADC_MIN       0
#define JOYSTICK_X_ADC_MAX    4095

#define JOYSTICK_Y_GROUP_COUNT           8U
#define JOYSTICK_Y_GROUP_SAMPLES        16U
#define JOYSTICK_Y_CENTER_GROUP_SAMPLES 32U
#define JOYSTICK_Y_MIN_TRAVEL           (2 * JOYSTICK_DEAD_ZONE)
#define JOYSTICK_Y_END_MARGIN           16

typedef struct
{
    uint16_t raw;
    uint16_t low_group;
    uint16_t high_group;
} Joystick_YReading_t;

//把 ADC1 切换到指定通道（Rank 1，采样时间 480 周期）。
static HAL_StatusTypeDef Joystick_SelectChannel(uint32_t channel)
{
    ADC_ChannelConfTypeDef config = {0};

    config.Channel = channel;
    config.Rank = 1U;
    config.SamplingTime = ADC_SAMPLETIME_480CYCLES;
    return HAL_ADC_ConfigChannel(&hadc1, &config);
}
/*
	选择通道后做 count 次单次转换（每次都是 Start → Poll → Stop），
	四舍五入求平均值。用于读 X 轴（PA3 / IN3）。
	超时也会先停掉 ADC，下次调用可以重试。
*/
static HAL_StatusTypeDef Joystick_ReadAxis(uint32_t channel,
                                          uint32_t count,
                                          uint16_t *value)
{
    HAL_StatusTypeDef status = Joystick_SelectChannel(channel);
    uint32_t sum = 0U;

    if (status != HAL_OK)
    {
        return status;
    }

    for (uint32_t i = 0U; i < count; ++i)
    {
        HAL_StatusTypeDef stop_status;

        status = HAL_ADC_Start(&hadc1);
        if (status != HAL_OK)
        {
            return status;
        }

        status = HAL_ADC_PollForConversion(&hadc1, JOYSTICK_ADC_TIMEOUT_MS);
        if (status == HAL_OK)
        {
            sum += HAL_ADC_GetValue(&hadc1);
        }

        /* Stop even on timeout so the next call can retry. */
        stop_status = HAL_ADC_Stop(&hadc1);
        if (status != HAL_OK)
        {
            return status;
        }
        if (stop_status != HAL_OK)
        {
            return stop_status;
        }
    }

    *value = (uint16_t)((sum + count / 2U) / count);
    return HAL_OK;
}
/*
	连续采样 Y 轴（PA1 / IN1），丢掉切换通道后的第 1 个样本。
	剩下的样本分成 8 组，每组求平均，再按大小插入排序。去掉最大
	和最小的两组，用中间 6 组的平均值作为 raw。同时记下这 6 组里
	最小的组均值 low_group 和最大的 high_group。
*/
static HAL_StatusTypeDef Joystick_ReadY(uint32_t samples_per_group,
                                       Joystick_YReading_t *reading)
{
    HAL_StatusTypeDef status = Joystick_SelectChannel(ADC_CHANNEL_1);
    HAL_StatusTypeDef stop_status;
    const uint32_t sample_count = JOYSTICK_Y_GROUP_COUNT * samples_per_group;
    uint16_t groups[JOYSTICK_Y_GROUP_COUNT];
    uint32_t group_count = 0U;
    uint32_t samples_in_group = 0U;
    uint32_t sum = 0U;

    if (status != HAL_OK)
    {
        return status;
    }

    /* Keep ADC1 enabled for the Y burst. Discard the first sample after switching channels. */
    for (uint32_t i = 0U; i <= sample_count; ++i)
    {
        status = HAL_ADC_Start(&hadc1);
        if (status != HAL_OK)
        {
            break;
        }
        status = HAL_ADC_PollForConversion(&hadc1, JOYSTICK_ADC_TIMEOUT_MS);
        if (status != HAL_OK)
        {
            break;
        }

        const uint32_t sample = HAL_ADC_GetValue(&hadc1);
        if (i == 0U)
        {
            continue;
        }

        sum += sample;
        if (++samples_in_group == samples_per_group)
        {
            const uint16_t average = (uint16_t)((sum + samples_per_group / 2U) / samples_per_group);
            uint32_t j = group_count++;

            while (j > 0U && groups[j - 1U] > average)
            {
                groups[j] = groups[j - 1U];
                --j;
            }
            groups[j] = average;
            samples_in_group = 0U;
            sum = 0U;
        }
    }

    stop_status = HAL_ADC_Stop(&hadc1);
    if (status != HAL_OK)
    {
        return status;
    }
    if (stop_status != HAL_OK)
    {
        return stop_status;
    }

    /* Drop the highest and lowest group averages before estimating the position. */
    const uint32_t kept_groups = JOYSTICK_Y_GROUP_COUNT - 2U;
    for (uint32_t i = 1U; i <= kept_groups; ++i)
    {
        sum += groups[i];
    }
    reading->raw = (uint16_t)((sum + kept_groups / 2U) / kept_groups);
    reading->low_group = groups[1U];
    reading->high_group = groups[kept_groups];
    return HAL_OK;
}
//通用的轴缩放函数：以中心值为界，正负两侧分别把 ADC 值映射到 ±output_max。
//中心附近的死区内输出 0，超出量程就限幅。
static int16_t Joystick_ScaleAxis(uint16_t raw,
                                 uint16_t center,
                                 int32_t adc_min,
                                 int32_t adc_max,
                                 int32_t output_max)
{
    const int32_t offset = (int32_t)raw - center;
    const bool positive = (offset >= 0);
    const int32_t magnitude = positive ? offset : -offset;
    const int32_t span = positive ? adc_max - center : center - adc_min;
    int32_t scaled;

    if (magnitude <= JOYSTICK_DEAD_ZONE)
    {
        return 0;
    }

    if (magnitude >= span)
    {
        scaled = output_max;
    }
    else
    {
        const int32_t usable_span = span - JOYSTICK_DEAD_ZONE;

        /* Scale each side separately after removing the dead zone. */
        scaled = ((magnitude - JOYSTICK_DEAD_ZONE) * output_max
                  + usable_span / 2) / usable_span;
    }

    return (int16_t)(positive ? scaled : -scaled);
}

static int16_t Joystick_ScaleY(const Joystick_YReading_t *reading, bool startup)
{
    static int32_t center;
    static int32_t neutral_margin;
    static int32_t low_travel = JOYSTICK_Y_MIN_TRAVEL;
    static int32_t high_travel = JOYSTICK_Y_MIN_TRAVEL;

    if (startup)
    {
        const int32_t noise_margin = (reading->high_group - reading->low_group + 1) / 2;

        center = reading->raw;
        neutral_margin = (noise_margin > JOYSTICK_DEAD_ZONE) ? noise_margin : JOYSTICK_DEAD_ZONE;
        return 0;
    }

    /* All six retained groups must be clear of neutral on the same side. */
    if (reading->low_group <= center + neutral_margin
        && reading->high_group >= center - neutral_margin)
    {
        return 0;
    }

    const int32_t offset = (int32_t)reading->raw - center;
    if (offset < -low_travel)
    {
        low_travel = -offset;
    }
    else if (offset > high_travel)
    {
        high_travel = offset;
    }

    /* Use a new endpoint immediately. Increasing PA1 voltage makes Y negative. */
    return (int16_t)-Joystick_ScaleAxis(reading->raw, (uint16_t)center,
                                        center - low_travel + JOYSTICK_Y_END_MARGIN,
                                        center + high_travel - JOYSTICK_Y_END_MARGIN,
                                        JOYSTICK_Y_MAX);
}
//读 PA2 按键（低电平表示按下），做 20 ms 消抖，返回稳定后的按下状态。
//true-按下
bool Joystick_ReadButton(void)
{
    static bool candidate_pressed;
    static bool stable_pressed;
    static uint32_t candidate_since_ms;
    const bool raw_pressed =
        (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_2) == GPIO_PIN_RESET);
    const uint32_t now_ms = HAL_GetTick();

    if (raw_pressed != candidate_pressed)
    {
        candidate_pressed = raw_pressed;
        candidate_since_ms = now_ms;
    }
    else if ((uint32_t)(now_ms - candidate_since_ms) >= JOYSTICK_SW_DEBOUNCE_MS)
    {
        stable_pressed = candidate_pressed;
    }

    return stable_pressed;
}

HAL_StatusTypeDef joystick_read(Joystick_State_t *state)
{
    static bool calibrated;
    static uint16_t x_center;
    const uint32_t count = calibrated ? JOYSTICK_READ_SAMPLES
                                      : JOYSTICK_CENTER_SAMPLES;
    const uint32_t y_group_samples = calibrated ? JOYSTICK_Y_GROUP_SAMPLES
                                                : JOYSTICK_Y_CENTER_GROUP_SAMPLES;
    Joystick_State_t sample;
    Joystick_YReading_t y_reading;
    HAL_StatusTypeDef status;

    if (state == NULL)
    {
        return HAL_ERROR;
    }

    status = Joystick_ReadAxis(ADC_CHANNEL_3, count, &sample.x_raw);
    if (status != HAL_OK)
    {
        return status;
    }

    status = Joystick_ReadY(y_group_samples, &y_reading);
    if (status != HAL_OK)
    {
        return status;
    }

    sample.y_raw = y_reading.raw;
    sample.y = Joystick_ScaleY(&y_reading, !calibrated);

    if (!calibrated)
    {
        x_center = sample.x_raw;
        calibrated = true;
    }

    sample.x = Joystick_ScaleAxis(sample.x_raw, x_center,
                                  JOYSTICK_X_ADC_MIN, JOYSTICK_X_ADC_MAX,
                                  JOYSTICK_X_MAX);
    sample.pressed = Joystick_ReadButton();

    *state = sample;
    return HAL_OK;
}

HAL_StatusTypeDef Joystick_Read(Joystick_State_t *state)
{
    return joystick_read(state);
}
