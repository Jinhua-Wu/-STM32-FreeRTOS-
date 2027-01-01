#include "game1.h"       /* 挡球板游戏的对外接口。 */
#include "game_board.h"  /* 游戏绘制、姿态采样、命中音效和遥测接口。 */
#include "game_audio.h"  /* 游戏音频的启动、切换和停止接口。 */
#include "game_input.h"  /* 游戏输入的启停、队列读取和容量定义。 */
#include "rotary.h"      /* 旋转编码器按键事件的读取接口。 */
#include "mpu6050.h"    /* MPU6050 接口，本文件用它重置姿态采样的时间基准。 */

static Breakout game;     /* 保存球、挡板、砖块、分数和剩余生命等游戏状态。 */
static GameFrame frame;   /* 保存供音效、事件回调和遥测使用的当前帧。 */
static uint32_t last_ball, last_sample, last_report, last_manual;  /* 依次记录上次球体更新、姿态采样、遥测发送和手动移动的毫秒时间。 */

/* Override this in the application to drive another output from game events. */
/* 游戏事件回调。应用层可提供同名实现，用当前帧驱动其他输出。 */
__weak void Game1_OnFrame(const GameFrame *current)
{   /* 默认回调入口。 */
    (void)current;  /* 默认实现无需处理当前帧，显式标记参数未使用。 */
}   /* 结束默认回调。 */

/* 汇总游戏状态并发布事件。phase 是事件阶段，hits 是本次推进产生的命中次数。 */
static void publish(GamePhase phase, unsigned hits)
{   /* 开始更新并发布当前帧。 */
    frame.phase = phase;                        /* 写入启动、运行或停止阶段。 */
    frame.hits = hits;                          /* 记录本次更新产生的命中次数。 */
    frame.score = game.score;                   /* 复制当前分数。 */
    frame.lives = game.lives;                   /* 复制剩余生命数。 */
    frame.paddle_x = game.paddle_x;             /* 记录挡板当前的横坐标。 */
    frame.finished = Breakout_Finished(&game);  /* 查询并记录核心游戏是否已经结束。 */
    /* 将当前帧交给板级模块处理命中音效。 */
	GameBoard_PlayHits(&frame);                 
    Game1_OnFrame(&frame);                      /* 将当前帧通知应用层回调。 */
}   /* 完成本次事件发布。 */

/* 查询当前这局游戏是否已经结束。 */
bool Game1_IsFinished(void)
{   /* 进入结束状态查询。 */
    return Breakout_Finished(&game);  /* 直接返回核心游戏逻辑的判定结果。 */
}   /* 结束状态查询。 */

/* 重置游戏状态，启动音频和输入，并发布新一局的开始事件。 */
void Game1_Start(void)
{   /* 开始初始化新一局。 */
    Breakout_Reset(&game);                                  /* 把核心游戏恢复到开局状态。 */
    /* 清零帧字段，清除上一局留下的状态。 */
	frame = (GameFrame){0};   
	/* 启动游戏音频。 */	
    GameAudio_Start();    
	/* 绘制开局画面。 */
    GameBoard_Draw(&game);   
	
    last_ball = last_sample = last_report = HAL_GetTick();  /* 用同一个毫秒计数初始化球、采样和上报的计时基准。 */
    last_manual = last_ball - 200U;                         /* 将手动操作时间回推 200 ms，让首个有效姿态样本可参与控制。 */
    /* 重置姿态采样的时间基准，避免把局间停顿计入下一次更新。 */
	MPU6050_ResetTiming();                                  
    GameInput_Start();                                      /* 开启游戏输入处理。 */
	/* 发布开局事件，命中次数为 0。 */
    publish(GAME_STARTED, 0);                               
}   /* 完成新一局的初始化。 */

/* 执行一轮游戏更新。move_pixels 非零时，将这次水平位移请求提交给输入模块。 */
void Game1_Step(int8_t move_pixels)
{   /* 开始本轮输入、物理更新和绘制。 */
    if (!GameInput_Active()) return;            /* 输入模块未启用时，直接跳过整轮处理。 */
    if (Rotary_TakePress()) GameAudio_Toggle(); /* 取到编码器按键事件时切换游戏音频状态。 */
    
	uint32_t now = HAL_GetTick();               /* 获取本轮统一使用的毫秒计数。 */
    int16_t old_x = (int16_t)game.paddle_x;      /* 保存移动前的挡板横坐标，供局部重绘使用。 */
    
	/* 将非零的外部移动请求提交给游戏输入模块。 */
	if (move_pixels) Game1_PostMove(move_pixels);  
    int8_t delta;  /* 接收从输入队列取出的带符号位移。 */
	
	/* 本轮最多读取 MOVE_CAPACITY 条事件，队列读空时提前结束。 */
    for (unsigned i = 0; i < MOVE_CAPACITY && GameInput_Read(&delta); ++i) {  
        if (delta) {                              /* 只有非零位移才移动挡板。 */
            Breakout_Move(&game, delta);           /* 将手动位移应用到挡板。 */
            last_manual = now;                   /* 更新手动操作时间，暂时让手动输入优先于倾斜控制。 */
        }   /* 结束这条非零位移的处理。 */
    }   /* 结束本轮队列读取。 */

	
    if (now - last_sample >= 32U) {                 /* 距上次姿态采样满 32 ms 时采样。 */
        last_sample = now;                          /* 记录本次姿态采样时间。 */
        GameBoard_SampleAngles(&frame);             /* 将角度及其有效状态写入当前帧。 */
        if (frame.angles_valid && now - last_manual >= 200U) {  /* 姿态有效且至少 200 ms 没有手动移动时，才启用倾斜控制。 */
            if (frame.angx > 1.5f) Breakout_Move(&game, -3);       /* X 角度大于 1.5° 时，挡板向左移动 3 像素。 */
            else if (frame.angx < -1.5f) Breakout_Move(&game, 3);  /* X 角度小于 −1.5° 时向右移动 3 像素，阈值之间不移动。 */
        }   /* 结束本次倾斜控制判断。 */
    }   /* 结束本轮姿态采样。 */

    unsigned hits = 0;                         /* 默认本轮没有因球运动产生的命中。 */
    bool advanced = now - last_ball >= 50U;     /* 距上次更新满 50 ms 时，本轮推进一次球的运动。 */
    if (advanced) {                            /* 仅在球的更新周期到期时推进游戏。 */
        last_ball = now;                       /* 记录本次球体更新时间。 */
        /* 推进一步物理逻辑并保存本次的命中次数。 */
		hits = Breakout_Advance(&game);        
    }   /* 结束本轮球体更新。 */

    if (Breakout_Finished(&game)) {             /* 本轮更新后检查游戏是否已结束。 */
        GameInput_Stop();                      /* 游戏结束时停止接收输入。 */
    }   /* 结束游戏结束状态的处理。 */

    publish(GAME_FRAME, hits);  /* 发布当前帧，更新音效并通知应用层。 */
    if (advanced) GameBoard_Draw(&game);              /* 球已推进时重绘完整游戏画面。 */
    else GameBoard_DrawPaddle(&game, old_x);           /* 球未推进时，使用旧坐标局部更新挡板。 */
	
	/* 平时每隔至少 100 ms 上报，游戏结束时立即上报。 */
    if (now - last_report >= 100U || frame.finished) {  
        last_report = now;                             /* 保存本次遥测发送时间。 */
        GameBoard_SendTelemetry(&frame);              /* 发送当前帧的遥测数据。 */
    }   /* 结束本轮遥测处理。 */
}   /* 完成一轮游戏更新。 */

/* 停止游戏输入和音频，并发布停止事件。 */
void Game1_Stop(void)
{   /* 开始退出游戏。 */
    GameInput_Stop();          /* 停止游戏输入处理。 */
    GameAudio_Stop();          /* 停止游戏音频。 */
    publish(GAME_STOPPED, 0);  /* 发布停止事件，命中次数为 0。 */
}   /* 完成退出处理。 */ 