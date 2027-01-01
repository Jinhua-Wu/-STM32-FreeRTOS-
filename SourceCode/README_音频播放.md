# FreeRTOS_Study 音频播放

本工程基于已生成 I2S2 配置的 STM32F407ZGTx 项目。音频从 SD 卡经 FatFs 分块读取，在 STM32 上解码为 16 位 PCM，再经 I2S2 循环 DMA 送到 WM8978。播放结束后回到文件列表。

## 编译与使用

1. 解压工程，用 Keil 打开 `MDK-ARM/FreeRTOS_Study.uvprojx`。使用工程原有的 ARM Compiler 6.24 和设备包，Rebuild 后烧录到开发板。
2. 将 WAV、MP3 或 FLAC 文件复制到 SD 卡。建议先用 48 kHz、16 位、双声道 PCM WAV 检查耳机和扬声器。
3. 在 OLED 文件列表用 KEY1 / KEY2 移动光标，按 KEY0 播放选中的文件，按 WK_UP 停止。串口 USART1 会输出文件路径和播放错误。图片浏览和普通文件的串口输出沿用原入口。

## 支持的输入

| 格式 | 范围 |
|---|---|
| WAV | RIFF PCM，8 / 16 / 24 / 32 位，含 PCM WAVE_FORMAT_EXTENSIBLE |
| MP3 | MPEG Layer III，CBR / VBR，支持常见 ID3v2 和 ID3v1 标签 |
| FLAC | 原生 FLAC，最高 24 位。帧及元数据工作区上限为 56 KiB，常用 4096 / 4608 帧块适用 |

支持 1 或 2 声道。单声道复制到左右声道。支持的采样率为 8、11.025、12、16、22.05、24、32、44.1 和 48 kHz。播放器在换曲时按文件采样率调整 PLLI2S。

## 工程文件

- `Drivers/BSP/audioplay.c/.h` 管理 I2S2 时钟、循环 DMA、启动和停止。
- `Drivers/BSP/audio_decode.c/.h` 负责 FatFs 文件操作、WAV 解析及 MP3 / FLAC 解码。
- `Drivers/BSP/wm8978.c/.h` 负责 I2C1 上的 WM8978 初始化、输出通路及软静音。
- `Drivers/BSP/audio_vendor/` 内含解码库及许可证，Keil 工程已经加入三个应用源文件。
- `Drivers/BSP/sd.c` 从既有 SD 浏览器进入播放器。PNG 与音频在同一浏览任务中互斥使用，共享 CCM 工作区。SDIO 和 I2S2 的 DMA 缓冲区位于普通 SRAM。

交付副本沿用已生成的 `.ioc`、`i2s.c`、`dma.c` 和 IRQ。原 `.ioc` 中 PE2、PE3、PE4、PA0 的按键模式为输出，本副本在 `Core/Src/gpio.c` 中设为输入，使文件选择和停止键可用。若再次用 CubeMX 生成代码，请先在 CubeMX 手动将 PE2、PE3、PE4 设为 GPIO_Input + Pull-up，PA0 设为 GPIO_Input + Pull-down。

## 验证

完整工程在 Keil ARM Compiler 6.24 下重建通过，0 错误、0 警告。链接映射确认音频 DMA 缓冲区位于 0x2000 开头的 SRAM。PC 端用实际 WAV、MP3、FLAC 文件验证解码输出、EOF、异常文件报错和随后重开。实际出声和持续播放时序需要在开发板上验证。

## 参考与第三方源码

- Wolfson WM8978 数据手册，https://www.mouser.com/catalog/specsheets/wm8978.pdf
- minimp3，提交 ea99364f61c14656440e8d77e9c233ccf3124633，https://github.com/lieff/minimp3 。本工程加了一个可选的临时区钩子，将 MP3 帧工作区放进 CCM，节省 FreeRTOS 任务栈。
- dr_flac，提交 35b5c392cc15456736c440a68dbe073178bbffe0，https://github.com/mackron/dr_libs 。
