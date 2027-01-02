<div align="center">

# STM32-FreeRTOS 智能手表

**一款基于 STM32F407 与 FreeRTOS 的嵌入式多功能智能手表**

![STM32](https://img.shields.io/badge/STM32-F407-03234B?style=flat-square&logo=stmicroelectronics)
![FreeRTOS](https://img.shields.io/badge/RTOS-FreeRTOS-65A637?style=flat-square)
![Language](https://img.shields.io/badge/Language-C-00599C?style=flat-square&logo=c)
![Keil](https://img.shields.io/badge/IDE-Keil%20MDK-394049?style=flat-square)
![Altium](https://img.shields.io/badge/PCB-Altium%20Designer-A5915F?style=flat-square&logo=altiumdesigner)

[项目介绍](#1-项目介绍) · [软件](#2-软件部分) · [硬件](#3-硬件复刻)· [PCB](#4-PCB设计)

</div>

---

## 1. 项目介绍

<img width="1840" height="915" alt="串口数据展示网页" title="数据展示网页" src="https://github.com/user-attachments/assets/3c3bbcc2-5ece-4ed2-8010-bd3b8bf83d0a" />
<img width="1955" height="1360" alt="PCB_3D" title="PCB_3D" src="https://github.com/user-attachments/assets/f0ebabd8-2f1a-452a-b505-a26d23696b5b" />
<img width="1752" height="897" alt="引脚示意图" title="引脚示意图" src="https://github.com/user-attachments/assets/dbd04705-939f-4974-8283-6c218447a1a8" />

本项目是一款基于 **STM32F407** 微控制器与 **FreeRTOS** 实时操作系统开发的多功能智能手表，集成了电子时钟、闹钟、姿态检测、文件管理、多媒体播放及体感交互相关功能。

并通过Altium Designer 进行原理图设计与 PCB Layout，仓库同时提供软件源码及硬件设计文件。


### 1.1 实现功能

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

## 2. 软件部分

### 2.1 FreeRTOS 任务管理

使用 FreeRTOS 实现多任务调度，根据功能需求划分任务，并通过消息队列、任务延时及中断等机制协调各模块运行。

| 功能模块 | 主要职责 |
| :--- | :--- |
| 应用主任务 | 菜单管理、用户输入、界面刷新及应用切换 |
| 时钟任务 | RTC 时间管理、按键检测、闹钟及时间同步 |
| 游戏音频任务 | 背景音乐播放、碰撞音效及音频状态管理 |
| 游戏输入模块 | 编码器信号采集、方向判断及输入事件传递 |
| 多媒体模块 | 文件读取、数据解码、音频输出及图像显示 |

### 2.2 图形用户界面

基于 WouoUI 图形库进行移植与开发，适配 128×64 单色 OLED 显示屏，实现图标式菜单及动态页面切换。

主要功能包括：

- 图标式主菜单
- 菜单滚动及过渡动画
- 摇杆方向输入与消抖
- 时钟及闹钟设置界面
- SD 卡文件浏览界面
- MPU6050 姿态数据显示
- 游戏界面及状态切换

### 2.3 电子时钟与闹钟

基于 STM32 内部 RTC 实现日期及时间管理，结合独立的 FreeRTOS 时钟任务，实现时钟显示、闹钟设置及时间校准。

- 日期与时间显示
- 温度数据显示
- 北京时间同步
- RTC 走时误差测量与校准
- 闹钟时间设置
- 闹钟启用、关闭及停止响铃

时间同步功能通过上位机获取网络时间，并借助 ST-LINK 的 SWD 接口与单片机交换时间信息。

相关辅助程序位于 `SourceCode/tools/` 目录。

### 2.4 SD 卡文件系统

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

### 2.5 多媒体播放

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

### 2.6 MPU6050 姿态检测

通过 I2C 接口与 MPU6050 六轴惯性传感器通信，读取传感器数据并进行姿态处理，将结果实时显示在 OLED 屏幕上。

MPU6050 集成三轴加速度计与三轴陀螺仪，可用于运动状态检测及姿态分析。

主要功能：

- MPU6050 初始化
- I2C 数据通信
- 传感器数据采集
- 姿态角计算
- X、Y、Z 三轴角度显示
- 通信异常状态提示

### 2.7 Breakout 打砖块游戏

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


## 3. 硬件复刻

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

### 3.2 主要引脚分配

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

## 4 PCB设计

硬件部分使用 Altium Designer 进行设计，包含原理图、PCB 布局布线、原理图库及封装库。

硬件工程位于 [PCB_Project](./PCB_Project/) 目录。

| 文件 | 说明 |
| :--- | :--- |
| [PCB_Project.PrjPcb](./PCB_Project/PCB_Project.PrjPcb) | Altium Designer 工程文件 |
| [Sheet1.SchDoc](./PCB_Project/Sheet1.SchDoc) | 电路原理图 |
| [PCB1.PcbDoc](./PCB_Project/PCB1.PcbDoc) | PCB 布局与布线 |
| [Schlib1.SchLib](./PCB_Project/Schlib1.SchLib) | 原理图元器件库 |
| [PcbLib1.PcbLib](./PCB_Project/PcbLib1.PcbLib) | PCB 封装库 |




<div align="center">

**如果这个项目对你有所帮助，欢迎点亮 Star ⭐**

欢迎通过 Issues 提出问题与改进建议。

</div>
