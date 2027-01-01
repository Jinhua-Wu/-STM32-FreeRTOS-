#include "audioplay.h"
#include "i2s.h"
#include "wm8978.h"
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

/*
 * 本模块使用 16 位双声道 PCM。
 * 一个采样值占 2 字节，一帧包含同一时刻的左、右声道各一个采样值。
 * 内存排列为 L0, R0, L1, R1, ...
 */
#define HALF_FRAMES 2048U                    // 每个 DMA 半区容纳 2048 帧
#define HALF_SAMPLES (2U * HALF_FRAMES)      // 即 4096 个 int16_t 采样值，共 8192 字节
#define COPY_GUARD_SAMPLES 256U              // 复制前要求预留的 DMA 传输余量，单位为采样值

/* 一种支持的采样率，以及对应的 I2S 专用 PLL 倍频、分频参数。 */
typedef struct {
    uint32_t sample_rate;    // 目标采样率，单位 Hz，即每秒播放的帧数
    uint16_t plli2sn;        // PLLI2S 倍频系数 N
    uint8_t plli2sr;         // PLLI2S 输出分频系数 R
} AudioClock;

static const AudioClock clocks[] = {
    /* 本项目 PLL 输入为 2 MHz（16 MHz HSI / PLLM=8），目标 MCLK 为采样率的 256 倍。 */
    { 8000, 128, 5}, {11025, 127, 3}, {12000, 192, 5},
    {16000, 213, 4}, {22050, 127, 3}, {24000, 212, 3},
    {32000, 213, 4}, {44100, 158, 2}, {48000, 172, 4}
};

/*
 * DMA 实际读取的循环缓冲区，需放在 DMA 可访问的普通 SRAM 中。
 * 两个半区在内存中连续，DMA 从 [0] 开始，读完 [1] 后自动回到 [0]。
 * aligned(4) 指定首地址按 4 字节对齐，元素仍然是 16 位。
 */
static int16_t dma_pcm[2][HALF_SAMPLES] __attribute__((aligned(4)));

/*
 * CPU 解码时先写 staging。这样即使解码耗时波动，
 * 也可以等整块数据准备好，再决定能否写入 DMA 半区。
 * 使用 ARM 编译器时，通过指定段名将 staging 放到项目指定的地址。
 */
static int16_t staging[HALF_SAMPLES]
#if defined(__ARMCC_VERSION)
    __attribute__((section(".bss.ARM.__at_0x1000E000")))
#endif
;

/* 以下状态由播放任务和 DMA 中断回调共享。 */
static volatile bool dma_running;           // 为 true 时，回调才处理本次播放的事件
static volatile bool dma_ready[2];          // 对应半区的数据已准备好，可供 DMA 本轮读取
static volatile uint32_t dma_completed;     // 已收到的半区完成事件数，每个半区记一次
static const char * volatile dma_error;     // 回调记录的错误信息，NULL 表示尚未报告错误

/* 根据解码器给出的采样率查找时钟参数。 */
static const AudioClock *find_clock(uint32_t rate)
{
    for (size_t i = 0; i < sizeof(clocks) / sizeof(clocks[0]); ++i)
        if (clocks[i].sample_rate == rate) return &clocks[i];
    return NULL;
}

/* 播放依赖 I2S2 主机发送、Philips 标准、16 位数据、MCLK 输出以及循环发送 DMA。 */
static bool i2s_ready(void)
{
    return hi2s2.Instance == SPI2 && hi2s2.Init.Mode == I2S_MODE_MASTER_TX &&
           hi2s2.Init.Standard == I2S_STANDARD_PHILIPS &&
           hi2s2.Init.DataFormat == I2S_DATAFORMAT_16B &&
           hi2s2.Init.MCLKOutput == I2S_MCLKOUTPUT_ENABLE &&
           hi2s2.Init.ClockSource == I2S_CLOCK_PLL &&
           hi2s2.hdmatx != NULL && hi2s2.hdmatx->Init.Mode == DMA_CIRCULAR;
}

/* 在启动 DMA 前，根据当前文件的采样率配置时钟。 */
static bool configure_clock(const AudioClock *clock)
{
    RCC_PeriphCLKInitTypeDef config = {0};

    __HAL_I2S_DISABLE(&hi2s2);
    config.PeriphClockSelection = RCC_PERIPHCLK_I2S;
    config.PLLI2S.PLLI2SN = clock->plli2sn;
    config.PLLI2S.PLLI2SR = clock->plli2sr;
    if (HAL_RCCEx_PeriphCLKConfig(&config) != HAL_OK) return false;

    /* PLL 提供 I2S 时钟源，HAL 再根据目标采样率设置 I2S 分频。 */
    hi2s2.Init.AudioFreq = clock->sample_rate;
    return HAL_I2S_Init(&hi2s2) == HAL_OK;
}

/*
 * 函数功能：
 *     解码并填充一个半区大小的 PCM 音频数据。
 *
 * 参数：
 *     out：
 *         输出缓冲区的首地址。
 *         用于存放解码后的16位双声道PCM数据。
 *         容量至少为4096个int16_t，即8192字节。
 *         可以传入dma_pcm[1]或者staging。
 *
 *     eof：
 *         文件结束标志的地址，属于输入输出参数。
 *         *eof == false：尚未检测到文件结束，继续解码。
 *         *eof == true ：已经检测到文件结束，直接填充静音。
 *         当读取帧数不足2048帧时，函数将其设置为true。
 *
 * 返回值：
 *     > 0：实际读取的有效音频帧数。
 *     = 0：没有有效音频数据，整个缓冲区填充静音。
 *     < 0：音频解码失败。
 */
static int fill_half(int16_t *out, bool *eof)
{
    /* 已到文件末尾时跳过解码，下面的 memset 会将整块填成静音。 */
    int frames = *eof ? 0 : AudioDecode_Read(out, HALF_FRAMES);
    if (frames < 0) return frames;

    if ((unsigned)frames < HALF_FRAMES) {
        *eof = true;

        /* 每帧有两个采样值，所以第一个待补零的位置是 out + 2 * frames。 */
        memset(out + 2U * (unsigned)frames, 0,
               (HALF_FRAMES - (unsigned)frames) * 2U * sizeof(*out));
    }
    return frames;
}

/* 调用方可以传入一个停止查询函数；传 NULL 表示没有外部停止请求。 */
static bool stopped(bool (*stop_requested)(void))
{
    return stop_requested != NULL && stop_requested();
}

/* 尝试将 staging 中已解码的一整块 PCM 复制到刚读完的半区。 */
static bool commit_half(unsigned half, uint32_t expected)
{
    /*
     * 临界区保护任务与中断共享的状态，但 DMA 硬件仍在传输。
     * 因此除了检查中断计数，还要读取硬件计数器 NDTR，判断 DMA 当前读到哪里。
     */
    taskENTER_CRITICAL();
    uint32_t remaining = __HAL_DMA_GET_COUNTER(hi2s2.hdmatx);

    /*
     * 本次循环共传输 8192 个 16 位采样值，remaining 随传输递减。
     *
     * 写 [0]：DMA 应已进入 [1]（remaining <= 4096），
     *         且距离绕回 [0] 还剩超过 256 个采样值。
     * 写 [1]：DMA 应仍在 [0]，且距离进入 [1] 还剩超过 256 个采样值，
     *         因此要求 remaining > 4096 + 256。
     *
     * 这段余量用于给 memcpy 留时间。复制必须在 DMA 进入目标半区前完成。
     */
    bool safe = half == 0U
              ? remaining <= HALF_SAMPLES && remaining > COPY_GUARD_SAMPLES
              : remaining > HALF_SAMPLES + COPY_GUARD_SAMPLES;

    /* 计数必须恰好等于 expected；超过它说明任务已错过本次更新时机。 */
    bool committed = safe && dma_completed == expected && dma_error == NULL;
    if (committed) {
        memcpy(dma_pcm[half], staging, sizeof(staging));
        __DMB();                    // 内存屏障，确保先写 PCM 数据，再发布就绪标志
        dma_ready[half] = true;
    }
    taskEXIT_CRITICAL();
    return committed;
}

/* DMA 启动后的播放任务循环：解码下一块、等待半区完成、提交新数据。 */
static const char *play_stream(uint32_t rate, bool eof, bool (*stop_requested)(void))
{
    /*
     * 按 DMA 完成半区的顺序编号：
     * 第 1 块是 [0] 的启动静音，第 2 块是 [1] 的首块音频。
     * last_audio 记录最后一块含有效音频的数据在哪次完成事件被读完。
     */
    uint32_t last_audio = 2;

    /* 等待上限为一个半区的播放时间（毫秒，向上取整）再加 50 ms。 */
    TickType_t timeout = pdMS_TO_TICKS((HALF_FRAMES * 1000U + rate - 1U) / rate + 50U);

    for (uint32_t expected = 1; !stopped(stop_requested); ++expected) {
        /* 先解码到临时区。此时 DMA 可以同时读取 dma_pcm。 */
        int frames = fill_half(staging, &eof);
        if (frames < 0) return AudioDecode_Error();

        /* 半区刚读完后还要隔一个半区才轮回，因此新数据在 expected + 2 时读完。 */
        if (frames > 0) last_audio = expected + 2U;

        /* 等待回调报告本次半区完成，每次让出 CPU 一个系统节拍。 */
        TickType_t start = xTaskGetTickCount();
        while (dma_completed < expected && dma_error == NULL && !stopped(stop_requested)) {
            if ((TickType_t)(xTaskGetTickCount() - start) >= timeout) return "I2S DMA timeout";
            vTaskDelay(1);
        }
        if (stopped(stop_requested)) break;
        if (dma_error != NULL) return dma_error;

        /* 最后一块音频之后，再让 DMA 读完一整块静音，然后退出。 */
        if (eof && expected > last_audio) break;

        /* expected 从 1 开始，目标半区依次是 0、1、0、1…… */
        if (!commit_half((expected - 1U) & 1U, expected))
            return dma_error != NULL ? dma_error : "Audio underrun";
    }
    return NULL;
}

/* 播放入口。正常播完或响应停止请求时返回 NULL，失败时返回错误信息。 */
const char *Audio_PlayFile(const char *path, AudioFormat format, bool (*stop_requested)(void))
{
    if (!i2s_ready()) return "I2S2 config";

    /* 打开文件和解码器，取得音频的采样率。 */
    uint32_t rate;
    const char *error = AudioDecode_Open(path, format, &rate);
    if (error != NULL) return error;

    const AudioClock *clock = find_clock(rate);
    bool eof = false;
    bool started = false;       // DMA 启动成功后置位，供清理阶段判断
    bool codec_ready = false;   // WM8978 准备成功后置位，退出时将其静音
    if (clock == NULL) {
        error = "Sample rate";
        goto cleanup;
    }

    /* 预填两个半区，使 DMA 一启动就有数据可读。 */
    memset(dma_pcm[0], 0, sizeof(dma_pcm[0]));    // [0] 先播放一块静音
    int frames = fill_half(dma_pcm[1], &eof);     // [1] 存放文件的首块音频
    if (frames <= 0) {
        error = frames < 0 ? AudioDecode_Error() : "Audio empty";
        goto cleanup;
    }

    if (stopped(stop_requested)) goto cleanup;
    if (!configure_clock(clock)) {
        error = "I2S2 clock";
        goto cleanup;
    }

    /* 通过 I2C 配置 WM8978 音频芯片，后续 PCM 音频数据通过 I2S 发送。 */
    if (WM8978_Prepare(rate) != HAL_OK) {
        error = "WM8978 I2C";
        goto cleanup;
    }
    codec_ready = true;
    if (stopped(stop_requested)) goto cleanup;

    /* 启动前初始化共享状态，保证第一次 DMA 回调看到有效标志。 */
    dma_completed = 0;
    dma_error = NULL;
    dma_ready[0] = true;
    dma_ready[1] = true;
    dma_running = true;

    /* 从 [0] 的首地址启动循环发送。长度为两个半区共 8192 个 16 位数据项。 */
    if (HAL_I2S_Transmit_DMA(&hi2s2, (uint16_t *)dma_pcm, 2U * HALF_SAMPLES) != HAL_OK) {
        error = "I2S DMA start";
        goto cleanup;
    }
    started = true;

    /* DMA 已开始供数，此时解除 WM8978 静音。 */
    if (WM8978_Mute(false) != HAL_OK) {
        error = "WM8978 I2C";
        goto cleanup;
    }

    error = play_stream(rate, eof, stop_requested);

cleanup:
    /* 正常结束、主动停止和错误退出共用此处。清理期间优先保留先前的错误。 */
    if (codec_ready && WM8978_Mute(true) != HAL_OK && error == NULL)
        error = "WM8978 I2C";
    dma_running = false;
    if (started && HAL_I2S_DMAStop(&hi2s2) != HAL_OK && error == NULL)
        error = "I2S DMA stop";
    AudioDecode_Close();
    return error;
}

/* 两个 DMA 完成回调共用的处理函数。finished 是刚读完的半区下标。 */
static void dma_boundary(I2S_HandleTypeDef *handle, unsigned finished)
{
    if (handle != &hi2s2 || !dma_running) return;

    dma_ready[finished] = false;    // 当前数据已读完，这个半区需要任务重新填充
    ++dma_completed;                // 通知播放任务又有一个半区读完了

    /* 下标只有 0 和 1，异或 1 即可得到另一个半区的下标。 */
    if (!dma_ready[finished ^ 1U]) {
        /*
         * DMA 已到切换边界，下一个半区仍未准备好，发生欠载。
         * 关闭 I2S 的发送 DMA 请求，避免继续重复发送旧数据。
         * 播放任务看到 dma_error 后会退出并执行清理。
         */
        CLEAR_BIT(handle->Instance->CR2, SPI_CR2_TXDMAEN);
        dma_error = "Audio underrun";
    }
}

/* 半传输完成：DMA 已读完 [0]，接下来读取 [1]。 */
void HAL_I2S_TxHalfCpltCallback(I2S_HandleTypeDef *handle)
{
    dma_boundary(handle, 0U);
}

/* 整轮传输完成：DMA 已读完 [1]，循环模式下接下来回到 [0]。 */
void HAL_I2S_TxCpltCallback(I2S_HandleTypeDef *handle)
{
    dma_boundary(handle, 1U);
}

/* 中断回调记录错误，播放任务负责停止 DMA 和关闭解码器。 */
void HAL_I2S_ErrorCallback(I2S_HandleTypeDef *handle)
{
    if (handle == &hi2s2 && dma_running) dma_error = "I2S DMA error";
}