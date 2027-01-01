<div align="center">

# STM32-FreeRTOS 智能手表

**一款基于 STM32F407 与 FreeRTOS 的嵌入式多功能智能手表**

![STM32](https://img.shields.io/badge/STM32-F407-03234B?style=flat-square&logo=stmicroelectronics)
![FreeRTOS](https://img.shields.io/badge/RTOS-FreeRTOS-65A637?style=flat-square)
![Language](https://img.shields.io/badge/Language-C-00599C?style=flat-square&logo=c)
![Keil](https://img.shields.io/badge/IDE-Keil%20MDK-394049?style=flat-square)
![Altium](https://img.shields.io/badge/PCB-Altium%20Designer-A5915F?style=flat-square&logo=altiumdesigner)

[项目介绍](#1-项目介绍) · [软件](#2-软件) · [硬件](#3-硬件)

</div>

---

## 1. 项目介绍

本项目是一款基于 **STM32F407** 微控制器与 **FreeRTOS** 实时操作系统开发的多功能智能手表，集成了电子时钟、闹钟、姿态检测、文件管理、多媒体播放及体感交互相关功能。

项目采用 128×64 OLED 作为显示终端，基于 WouoUI 图形库构建动态菜单，通过摇杆、旋转编码器及独立按键实现人机交互。

软件部分采用模块化设计，结合 FreeRTOS 多任务调度、中断、DMA 及消息队列等机制，实现外设管理、界面刷新、传感器数据处理及多媒体播放。

硬件部分使用 Altium Designer 进行原理图设计与 PCB Layout，仓库同时提供软件源码及硬件设计文件。

### 1.1 功能特性

| 功能 | 描述 |
| :--- | :--- |
| 🕒 电子时钟 | 日期、时间、温度显示，支持 RTC 走时及校准 |
| ⏰ 闹钟 | 支持闹钟时间设置、启用与关闭 |
| 🌐 时间同步 | 支持通过 ST-LINK 与上位机进行网络时间同步 |
| 🖥️ 图形界面 | 基于 WouoUI 实现图标菜单、动画及页面切换 |
| 📂 文件管理 | 基于 FatFs 实现 SD 卡目录浏览与文件访问 |
| 🖼️ 图片浏览 | 支持 JPEG、PNG 等图片格式解码与显示 |
| 🎵 音频播放 | 支持 WAV、MP3、FLAC 音频解码与播放 |
| 🎬 视频播放 | 支持符合解码要求的 MJPEG 视频播放 |
| 📐 姿态检测 | 基于 MPU6050 实现三轴姿态角显示 |
| 🎮 休闲游戏 | 内置 Breakout 打砖块游戏，支持背景音乐及碰撞音效 |

### 1.2 项目结构

```text
STM32-FreeRTOS
├── PCB_Project                     # 硬件设计
│   ├── PCB_Project.PrjPcb          # Altium Designer 工程
│   ├── Sheet1.SchDoc               # 原理图
│   ├── PCB1.PcbDoc                 # PCB 布局与布线
│   ├── Schlib1.SchLib              # 原理图库
│   └── PcbLib1.PcbLib              # PCB 封装库
│
├── SourceCode                      # 软件源码
│   ├── Application                 # 应用层
│   │   ├── Audio                   # 音乐与音效
│   │   ├── Breakout                # 打砖块游戏
│   │   └── UI                      # 用户界面与应用管理
│   ├── Core                        # 系统初始化及外设配置
│   ├── Drivers                     # 底层驱动
│   │   ├── BSP                     # 板级支持包
│   │   ├── CMSIS                   # ARM CMSIS
│   │   └── STM32F4xx_HAL_Driver    # STM32 HAL 库
│   ├── FATFS                       # 文件系统接口
│   ├── Middlewares                 # FreeRTOS、FatFs 等中间件
│   ├── WouoUI                      # 图形界面库
│   ├── MDK-ARM                     # Keil 工程
│   ├── tools                       # 时间同步等辅助工具
│   ├── tests                       # 功能测试脚本
│   └── FreeRTOS_Study.ioc          # STM32CubeMX 配置文件
│
└── README.md
```

---

## 2. 软件

### 2.1 开发环境

| 开发工具 | 说明 |
| :--- | :--- |
| 开发语言 | C |
| 开发平台 | Keil MDK-ARM |
| 编译器 | Arm Compiler 6.24 |
| 外设配置 | STM32CubeMX |
| 实时操作系统 | FreeRTOS |
| 驱动库 | STM32 HAL |
| 文件系统 | FatFs |
| 图形界面 | WouoUI |
| 调试工具 | ST-LINK |
| 辅助工具 | Python、PowerShell |

### 2.2 软件架构

项目采用分层式软件架构，将应用逻辑、系统服务、外设驱动与底层硬件分离，降低各功能模块之间的耦合。

```mermaid
flowchart TB
    A["应用层<br/>电子时钟 · 闹钟 · 文件管理 · 姿态检测 · 游戏 · 多媒体"]
    B["中间件层<br/>FreeRTOS · FatFs · WouoUI · 音视频解码"]
    C["板级驱动层 BSP<br/>OLED · MPU6050 · SD Card · WM8978 · 摇杆 · 编码器"]
    D["硬件抽象层<br/>STM32 HAL · CMSIS"]
    E["硬件层<br/>STM32F407 · GPIO · ADC · I2C · I2S · SDIO · DMA · TIM"]

    A --> B
    B --> C
    C --> D
    D --> E
```

### 2.3 FreeRTOS 任务管理

使用 FreeRTOS 实现多任务调度，根据功能需求划分任务，并通过消息队列、任务延时及中断等机制协调各模块运行。

| 功能模块 | 主要职责 |
| :--- | :--- |
| 应用主任务 | 菜单管理、用户输入、界面刷新及应用切换 |
| 时钟任务 | RTC 时间管理、按键检测、闹钟及时间同步 |
| 游戏音频任务 | 背景音乐播放、碰撞音效及音频状态管理 |
| 游戏输入模块 | 编码器信号采集、方向判断及输入事件传递 |
| 多媒体模块 | 文件读取、数据解码、音频输出及图像显示 |

主要使用以下机制：

- **任务调度**：管理不同功能模块的运行与切换。
- **消息队列**：传递旋转编码器等输入事件。
- **任务延时**：控制任务执行周期，减少 CPU 空转。
- **外部中断**：响应编码器等外部输入信号。
- **DMA 传输**：降低音频输出及数据传输过程中的 CPU 负担。
- **定时器**：实现 PWM 音频输出及相关时序控制。

### 2.4 图形用户界面

基于 WouoUI 图形库进行移植与开发，适配 128×64 单色 OLED 显示屏，实现图标式菜单及动态页面切换。

主要功能包括：

- 图标式主菜单
- 菜单滚动及过渡动画
- 摇杆方向输入与消抖
- 时钟及闹钟设置界面
- SD 卡文件浏览界面
- MPU6050 姿态数据显示
- 游戏界面及状态切换

当前页面结构如下：

```text
Clock
├── Alarm Settings
└── Main Menu
    ├── Breakout
    ├── SD Card
    ├── MPU6050
    ├── Rectangle
    └── Circle
```

其中 Rectangle 与 Circle 为预留功能页面。

### 2.5 电子时钟与闹钟

基于 STM32 内部 RTC 实现日期及时间管理，结合独立的 FreeRTOS 时钟任务，实现时钟显示、闹钟设置及时间校准。

- 日期与时间显示
- 温度数据显示
- 北京时间同步
- RTC 走时误差测量与校准
- 闹钟时间设置
- 闹钟启用、关闭及停止响铃

时间同步功能通过上位机获取网络时间，并借助 ST-LINK 的 SWD 接口与单片机交换时间信息。

相关辅助程序位于 `SourceCode/tools/` 目录。

### 2.6 SD 卡文件系统

基于 SDIO 接口与 FatFs 文件系统实现 SD 卡访问，为图片、音频及视频文件提供统一的存储与读取接口。

支持：

- SD 卡初始化与文件系统挂载
- 多级目录浏览
- 文件列表显示
- 文件类型识别
- 文件分块读取
- 图片预览及多媒体播放

```text
SD Card
   │
   ▼
  SDIO
   │
   ▼
 FatFs
   │
   ├── 文件浏览
   ├── 图片解码 ──────────► OLED
   ├── 视频解码 ──────────► OLED
   └── 音频解码 ──────────► I2S + DMA ──► WM8978
```

### 2.7 多媒体播放

#### 图片解码

针对 STM32 内存资源及单色 OLED 显示特性，对图片进行解码、缩放和单色化处理。

- 支持 JPEG、PNG 等格式
- 图片尺寸适配
- 单色图像转换
- OLED 图像显示

#### 音频播放

使用 FatFs 从 SD 卡分块读取音频文件，在 STM32 上完成音频解码，将数据转换为 PCM 格式，通过 I2S 与 DMA 输出至 WM8978 音频编解码芯片。

```text
SD Card
   ↓
FatFs 分块读取
   ↓
音频解码
   ↓
PCM 数据缓冲
   ↓
I2S + DMA
   ↓
WM8978
   ↓
耳机 / 扬声器
```

| 音频格式 | 支持情况 |
| :---: | :---: |
| WAV | ✅ |
| MP3 | ✅ |
| FLAC | ✅ |

利用 DMA 循环传输与缓冲区管理协调音频解码及输出，减少 CPU 参与逐个采样点传输的开销。

#### 视频播放

通过解析视频容器并提取 MJPEG 图像帧，在 STM32 上完成逐帧解码及 OLED 显示。

- 视频文件解析
- MJPEG 逐帧解码
- 图像缩放与单色化
- 播放及退出控制

> 视频播放对编码格式存在要求，目前主要支持 Baseline MJPEG 编码的视频文件。普通 H.264、H.265 编码的视频需要提前转码。

### 2.8 MPU6050 姿态检测

通过 I2C 接口与 MPU6050 六轴惯性传感器通信，读取传感器数据并进行姿态处理，将结果实时显示在 OLED 屏幕上。

MPU6050 集成三轴加速度计与三轴陀螺仪，可用于运动状态检测及姿态分析。

主要功能：

- MPU6050 初始化
- I2C 数据通信
- 传感器数据采集
- 姿态角计算
- X、Y、Z 三轴角度显示
- 通信异常状态提示

### 2.9 Breakout 打砖块游戏

基于 OLED 显示屏与旋转编码器开发的打砖块小游戏，通过旋转编码器控制挡板移动，利用定时器 PWM 实现游戏背景音乐及碰撞音效。

游戏模块主要包含：

- 小球运动与方向控制
- 挡板移动控制
- 砖块生成与消除
- 边界碰撞检测
- 挡板及砖块碰撞检测
- 背景音乐与碰撞音效
- 游戏状态管理

游戏逻辑、输入处理与音频播放分别进行管理，使音效播放能够与游戏运行相互配合。

### 2.10 操作说明

#### 时钟界面

| 操作 | 功能 |
| :--- | :--- |
| KEY0 | 发起时间同步 |
| KEY1 | 进入闹钟设置 |
| KEY2 | 进入主菜单 |
| 摇杆向右 | 进入主菜单 |
| WK_UP | 停止闹钟响铃 |

#### 闹钟设置

| 操作 | 功能 |
| :--- | :--- |
| KEY2 | 调整小时 |
| KEY1 | 调整分钟 |
| KEY0 | 启用或关闭闹钟 |
| WK_UP | 返回时钟界面 |

#### 主菜单与应用

| 操作 | 功能 |
| :--- | :--- |
| 摇杆向左 | 上一个菜单项 |
| 摇杆向右 | 下一个菜单项 |
| 摇杆向上 | 进入当前菜单项 |
| 摇杆按下 | 返回主菜单 |
| KEY2 | 主菜单返回时钟界面 |
| 旋转编码器 | 控制游戏挡板左右移动 |

#### SD 卡文件浏览

| 操作 | 功能 |
| :--- | :--- |
| 摇杆向上 | 向上翻页 |
| 摇杆向下 | 向下翻页 |
| 摇杆向右 | 打开目录或文件 |
| 摇杆向左 | 返回上一级或停止播放 |
| 摇杆按下 | 返回主菜单 |

### 2.11 编译与烧录

#### 1. 获取源码

```bash
git clone https://github.com/Jinhua-Wu/-STM32-FreeRTOS-.git
```

也可以直接通过 GitHub 的 `Code → Download ZIP` 下载工程。

#### 2. 打开工程

使用 Keil MDK 打开以下工程文件：

```text
SourceCode/MDK-ARM/FreeRTOS_Study.uvprojx
```

#### 3. 配置开发环境

- 安装 STM32F4xx Device Family Pack。
- 配置 Arm Compiler 6.24。
- 安装 ST-LINK 驱动。
- 如需使用上位机校时功能，安装 Python 及相关依赖。

```bash
pip install pyocd pyelftools
```

工程配置了编译前脚本，用于生成时间信息并启动上位机校时服务。

#### 4. 编译与下载

1. 连接 ST-LINK 与目标开发板。
2. 在 Keil 中选择对应的调试器。
3. 执行 `Rebuild` 编译工程。
4. 执行 `Download` 下载程序。
5. 复位开发板，进入时钟界面。

---

## 3. 硬件

### 3.1 硬件平台

项目以 STM32F407 为核心，结合 OLED 显示屏、六轴惯性传感器、SD 卡及音频编解码芯片等外设，构建多功能嵌入式系统。

| 硬件模块 | 型号 / 规格 | 通信接口 |
| :--- | :--- | :--- |
| 主控芯片 | STM32F407ZGT6 | ARM Cortex-M4 |
| 显示屏 | 128×64 OLED | I2C |
| 惯性传感器 | MPU6050 | I2C |
| 音频编解码器 | WM8978 | I2S |
| 存储设备 | Micro SD Card | SDIO |
| 模拟摇杆 | 双轴模拟摇杆 | ADC / GPIO |
| 旋转编码器 | 增量式旋转编码器 | GPIO / EXTI |
| 蜂鸣器 | PWM 音频输出 | TIM |
| 独立按键 | KEY0、KEY1、KEY2、WK_UP | GPIO |
| 下载调试器 | ST-LINK | SWD |

### 3.2 硬件系统框图

```mermaid
flowchart TB
    MCU["STM32F407<br/>ARM Cortex-M4"]

    MCU -->|I2C| OLED["OLED 显示屏"]
    MCU <-->|I2C| MPU["MPU6050"]
    MCU <-->|SDIO| SD["Micro SD Card"]
    MCU -->|I2S + DMA| WM["WM8978"]
    WM --> AUDIO["耳机 / 扬声器"]
    MCU -->|TIM PWM| BEEP["蜂鸣器"]

    JOY["模拟摇杆"] -->|ADC / GPIO| MCU
    ENC["旋转编码器"] -->|EXTI| MCU
    KEY["独立按键"] -->|GPIO| MCU
    ST["ST-LINK"] <-->|SWD| MCU
```

### 3.3 主要引脚分配

以下引脚对应当前固件配置。

#### OLED 与 MPU6050

| 信号 | STM32 引脚 | 功能 |
| :--- | :---: | :--- |
| SCL | PB8 | I2C1 时钟 |
| SDA | PB9 | I2C1 数据 |

#### 模拟摇杆

| 信号 | STM32 引脚 | 功能 |
| :--- | :---: | :--- |
| VRx | PA3 | ADC1_IN3 |
| VRy | PA1 | ADC1_IN1 |
| SW | PA2 | 摇杆按键 |
| VCC | 3.3V | 模块供电 |
| GND | GND | 公共地 |

#### 旋转编码器

| 信号 | STM32 引脚 | 功能 |
| :--- | :---: | :--- |
| CLK | PB1 | 编码器 A 相 |
| DT | PB0 | 编码器 B 相 |
| SW | PE4 | 编码器按键，与 KEY0 共用 |

#### SD 卡

| 信号 | STM32 引脚 | 功能 |
| :--- | :---: | :--- |
| D0 | PC8 | SDIO 数据线 0 |
| D1 | PC9 | SDIO 数据线 1 |
| D2 | PC10 | SDIO 数据线 2 |
| D3 | PC11 | SDIO 数据线 3 |
| CLK | PC12 | SDIO 时钟 |
| CMD | PD2 | SDIO 命令线 |

#### I2S 音频接口

| 信号 | STM32 引脚 | 功能 |
| :--- | :---: | :--- |
| WS | PB12 | 左右声道选择 |
| CK | PB13 | 位时钟 |
| SD | PC3 | 音频数据 |
| MCK | PC6 | 主时钟 |

#### 蜂鸣器

| 信号 | STM32 引脚 | 功能 |
| :--- | :---: | :--- |
| PWM | PF8 | TIM13_CH1 |

> 移植至其他开发板时，请根据实际原理图检查引脚复用、外设时钟及供电配置。

### 3.4 PCB 设计

硬件部分使用 Altium Designer 进行设计，包含原理图、PCB 布局布线、原理图库及封装库。

硬件工程位于 [PCB_Project](./PCB_Project/) 目录。

| 文件 | 说明 |
| :--- | :--- |
| [PCB_Project.PrjPcb](./PCB_Project/PCB_Project.PrjPcb) | Altium Designer 工程文件 |
| [Sheet1.SchDoc](./PCB_Project/Sheet1.SchDoc) | 电路原理图 |
| [PCB1.PcbDoc](./PCB_Project/PCB1.PcbDoc) | PCB 布局与布线 |
| [Schlib1.SchLib](./PCB_Project/Schlib1.SchLib) | 原理图元器件库 |
| [PcbLib1.PcbLib](./PCB_Project/PcbLib1.PcbLib) | PCB 封装库 |

使用 Altium Designer 打开 `PCB_Project.PrjPcb` 即可查看完整硬件工程。

> PCB 设计文件与当前软件工程分别维护，打样前请核对元器件封装、网络连接及固件引脚映射。

---

<div align="center">

**如果这个项目对你有所帮助，欢迎点亮 Star ⭐**

欢迎通过 Issues 提出问题与改进建议。

</div>
