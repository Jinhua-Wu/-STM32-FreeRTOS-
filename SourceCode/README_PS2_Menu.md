# STM32F407 摇杆菜单工程

本工程以 `FreeRTOS_Study.zip` 为底包。Keil 设备目标为 STM32F407ZGT6，应用入口是 `freertos.c → StartDefaultTask() → app_task()`。用 Keil 打开 `MDK-ARM/FreeRTOS_Study.uvprojx`，使用 Arm Compiler 6.24 执行 Rebuild，也可直接烧录 `MDK-ARM/FreeRTOS_Study/FreeRTOS_Study.hex`。

## 接线

使用带 VRx、VRy、SW 的五线模拟摇杆模块。

| 摇杆 | STM32F407 |
| --- | --- |
| VCC | 3.3 V |
| GND | GND |
| VRx | PA3，ADC1 IN3 |
| VRy | PA1，ADC1 IN1 |
| SW | PA2，内部上拉，按下为低电平 |

| 旋转编码器 | STM32F407 |
| --- | --- |
| CLK（A 相） | PB1，内部上拉 |
| DT（B 相） | PB0，内部上拉 |
| SW（独立按键） | PE4，与板载 KEY0 共用，低电平按下 |
| 模块 GND 或公共接地端 | 开发板 GND |

将编码器 A 相的线从 PB12 移到 PB1。PB12 是 I2S2 的 WS 信号，PB13、PC3、PC6 分别对应 CK、SD、MCK。SDIO 继续使用 PC8～PC12 和 PD2。

原摇杆草稿的 X 轴设在 PA0。这个底包的 PA0 已接板载 WK_UP，因此 X 轴接 PA3。若模块实际方向和屏幕相反，可在 `Drivers/BSP/joystick.c` 翻转对应的 `JOYSTICK_INVERT_X` 或 `JOYSTICK_INVERT_Y`。OLED 的 I2C1 接线是 PB8（SCL）、PB9（SDA），默认地址 0x3C。本版将 I2C1 调到 400 kHz 供 OLED 动画刷新。

挡球板游戏由独立 FreeRTOS 音频任务在 PF8（TIM13_CH1）输出《孤勇者》的音符。乐谱、音高及节拍取自参考工程 music.c。碰撞时优先播放原版单音：左右墙 2500 Hz / 80 ms、顶墙 2500 Hz / 200 ms、底墙 2000 Hz / 200 ms、挡板 5000 Hz / 200 ms、砖块 2000 Hz / 100 ms。碰撞后接着播放下一音符，结束时播完末次碰撞，返回菜单立即静音。PWM 高电平占空比约 12.5%。板载有源蜂鸣器的固有音可能掩盖旋律；参考板使用无源蜂鸣器。

## 操作

主菜单顺序：① Breakout（挡球板）→ ② SD Card（文件系统）→ ③ MPU6050（正方形图标）→ ④ Rectangle（长方形）→ ⑤ Circle（圆形）。

| 界面 | 左 | 右 | 上 | 下 | 旋转编码器 | 按下 SW |
| --- | --- | --- | --- | --- | --- | --- |
| 主菜单 | 上一项 | 下一项 | 打开所选项 | 无功能 | | 回主菜单 |
| ① Breakout | | | | | 挡板左右移动 | 回主菜单 |
| ② SD Card | 返回上一级，或停止预览/播放 | 打开文件或目录 | 上一页 | 下一页 | | 回主菜单 |
| ③ MPU6050 | | | | | | 回主菜单 |
| ④ Rectangle / ⑤ Circle | | | | | | 回主菜单 |

开机显示主菜单。菜单和文件列表中，摇杆偏转超过 60% 并保持 30 ms 才执行一次，随后回中 50 ms 才能再次操作。

按一次编码器 SW 可暂停背景音乐和碰撞声，再按一次继续。按住只切换一次，静音期间撞击不会累积，重新开局和返回菜单后保留静音设置直至再次切换或复位。摇杆 SW（PA2）仍用于回菜单。

挡板支持编码器和 MPU6050 倾斜输入。编码器每步 3 像素，快转加速；手动移动后的 200 ms 内优先使用手动输入。

MPU6050 页面首行显示 `MPU6050 Data`，下面三行依次是 Roll、Pitch、Yaw（单位°，Yaw 折算到 ±180°）。第一次进入时会初始化并校准 Z 轴零偏约 2.5 s，此时请保持板子静止；校准过程中按 SW 也能立即返回。MPU6050 与 OLED 共用 I2C1（PB8/PB9），地址 0x68。

摇杆 SW（PA2）在 `main.c` 的 USER CODE 2 区域打开了内部上拉，引脚不变。

## SD 视频和 GIF

在 SD Card 文件列表中向右打开 MP4、AVI 或 GIF。左滑停止并回到当前目录，按 SW 返回主菜单。视频播完自动回到列表，GIF 循环播放。

视频轨支持自带 JPEG 表的基线 MJPEG。MP4 使用常规非分片采样表，AVI 使用 MJPG/JPEG 流。播放器按文件的帧时长显示画面，跳过内嵌音轨。建议准备 128×64、25 fps 素材；较大尺寸也会缩放，实际帧率取决于内容、SD 卡和 OLED 刷新。H.264、H.265、MPEG-4 Part 2 或渐进 JPEG 素材请先转码。

从工程根目录运行 PowerShell 命令。FFmpeg 已在 PATH 中时，可以省略 `-FFmpeg` 参数。脚本按显示宽高比等比放大并居中裁成 128×64，输出文件放在输入视频旁，已有同名文件会提示退出。

```powershell
.\tools\prepare_sd_video.ps1 "D:\视频\demo.mp4" -FFmpeg "D:\Software\EV录屏\EVCapture\ffmpeg.exe"
```

把 `demo-oled.mp4` 复制到 SD 卡即可。要生成 AVI，在命令末尾加 `-Format avi`。视频以局部亮度和轮廓转换成黑白画面。视频、静态图片、GIF 均居中等比铺满，长边超出部分被裁掉。旧文件若自带黑边，请从原素材重新转码。GIF 可直接使用，保留原始帧延时、透明区域、局部调色板和帧恢复方式。

实现参考了 GitHub 的 [FFmpeg AVI 解封装](https://github.com/FFmpeg/FFmpeg/blob/master/libavformat/avidec.c)、[minimp4](https://github.com/lieff/minimp4) 和 [AnimatedGIF](https://github.com/bitbank2/AnimatedGIF)。固件复用了工程内的 TJpgDec。

## 添加菜单功能

菜单入口是 `Application/UI/app.c` 的 `open_item()`。菜单、游戏更新和 OLED 绘制在同一个 FreeRTOS 应用任务中运行，音乐由独立的音频任务播放。

## 挡球板硬件扩展

| 目录或文件 | 职责 |
| --- | --- |
| `Core`、`Drivers/BSP` | CubeMX 启动与外设配置、FreeRTOS 启动和板级驱动 |
| `Application/UI` | 菜单、页面切换和游戏启动、重开、退出 |
| `Application/Breakout/breakout.c` | 接收移动量，计算挡板、小球、砖块、积分与碰撞；可独立于 STM32 编译 |
| `Application/Breakout/game_input.c` | FreeRTOS 静态移动队列，任务与编码器中断共用 |
| `Application/Breakout/game1.c` | 消费输入、更新游戏、发布每帧状态 |
| `Application/Breakout/game_board.c` | MPU6050 采样、OLED、碰撞音和串口数据 |
| `Application/Audio` | 游戏乐谱、蜂鸣器 PWM 和音频任务 |

**接入声控等输入。** 在新硬件的 FreeRTOS 任务中包含 `game1.h`，将识别结果换算为有符号像素位移。例如左移调用 `Game1_PostMove(-3)`，右移调用 `Game1_PostMove(3)`。此函数仅供任务上下文调用；中断产生的原始数据可先交给设备自己的处理任务。返回 `true` 表示已入队，返回 `false` 表示当前未开局、已结束或 32 项队列已满。瞬时控制指令可丢弃，避免在下一局补发。游戏任务按入队顺序逐次移动并限制边界。菜单摇杆仍用于导航。

**接入彩色 LED 等输出。** 在已加入 Keil 工程的应用源文件中包含 `game1.h`，实现 `void Game1_OnFrame(const GameFrame *frame)` 覆盖默认弱函数。用 `frame->hits & HIT_BRICK` 判断本帧是否击碎砖块，也可判断 `HIT_SIDE`、`HIT_TOP`、`HIT_PADDLE`、`HIT_FLOOR`。同一帧可能有多个标志。`phase` 区分开局、运行帧和离开，`finished` 标记胜负；`score`、`lives`、`paddle_x` 以及有效时的三轴角度可直接读取。回调运行在游戏任务中，耗时的灯效应发送到 LED 任务。跨任务时复制需要的字段，回调返回后不要保存帧指针。

**已有输出。** USB 串口沿用 USART1、115200、8N1，游戏中约每 100 ms 输出积分和三轴角度，采样失败写 `NA`，结算时发送最后一行。挡球板每 50 ms 推进小球，约每 32 ms 更新倾斜输入。

工程启用了原有中文字库与 SD 媒体功能。为使固件装入 STM32F407 的片内 Flash，CP936 的 OEM→Unicode 转码表按字节索引存储，映射值与底包一致。Keil 工程包含这些源码修改。需要用 CubeMX 调整外设时，在副本中生成并合并配置，保留本工程的 BSP、FatFs 移植及 Keil 源文件列表。

## 验证

Keil Arm Compiler 6.24 全量重建通过，0 错误、0 警告。通过 Cortex-M4 指令仿真检查了开机停在菜单、摇杆阈值和单次触发、SD 目录进退、BMP 预览、普通文件串口输出、PB1 中断、编码器步长和球速。实际摇杆方向、编码器和音频播放请以开发板测试为准。

硬件引脚和电气规格见 [STM32F407 数据手册](https://www.st.com/resource/en/datasheet/stm32f407vg.pdf)。
