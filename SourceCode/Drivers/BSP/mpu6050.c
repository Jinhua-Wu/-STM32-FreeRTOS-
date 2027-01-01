#include "mpu6050.h"
#include "OLED.h"
#include "timer.h"
#include <math.h>
#include <string.h>
#include <i2c.h>
#include "FreeRTOS.h"                   // ARM.FreeRTOS::RTOS:Core
#include "task.h"                       // ARM.FreeRTOS::RTOS:Core
#include "event_groups.h"               // ARM.FreeRTOS::RTOS:Event Groups

// 定义MPU6050内部地址
#define	MPU6050_ADDRESS			0xD0
//电源管理，典型值：0x00(正常启用)
#define	MPU6050_PWR_MGMT_1		0x6B 
#define MPU6050_TIMEOUT     	500
#define	MPU6050_SMPLRT_DIV		0x19  // 陀螺仪采样率
#define	MPU6050_ACCEL_CONFIG	0x1C  // 加速计自检、量程及高通滤波频
#define	MPU6050_GYRO_CONFIG		0x1b  // 陀螺仪自检、量程

#if 1
	#define	MPU6050_ACCEL_XOUT_H	0x3B
	#define	MPU6050_ACCEL_XOUT_L	0x3C
	#define	MPU6050_ACCEL_YOUT_H	0x3D
	#define	MPU6050_ACCEL_YOUT_L	0x3E
	#define	MPU6050_ACCEL_ZOUT_H	0x3F
	#define	MPU6050_ACCEL_ZOUT_L	0x40

	#define	MPU6050_TEMP_OUT_H		0x41
	#define	MPU6050_TEMP_OUT_L		0x42

	#define	MPU6050_GYRO_XOUT_H		0x43
	#define	MPU6050_GYRO_XOUT_L		0x44
	#define	MPU6050_GYRO_YOUT_H		0x45
	#define	MPU6050_GYRO_YOUT_L		0x46
	#define	MPU6050_GYRO_ZOUT_H		0x47
	#define	MPU6050_GYRO_ZOUT_L		0x48

	#define	MPU6050_CONFIG			0x1A  // 低通滤波频率，典型值：0x06(5Hz)
	#define MPU6050_MOT_THR 0x1f
	#define MPU6050_MOT_DUR 0x20
	#define	MPU6050_INT_PIN_CFG     0x37
	#define	MPU6050_INT_ENABLE      0x38
	#define	MPU6050_PWR_MGMT_2		0x6C
	#define	MPU6050_WHO_AM_I		0x75 //IIC地址寄存器(默认数值0x68，只读)
#endif

struct mpu6050_data data;
static QueueHandle_t g_xQueueMPU6050;
static EventGroupHandle_t g_xEventGroupMPU6050;

/* 发送“寄存器地址 + 1 字节数据”，返回 HAL 的发送状态。 */
static HAL_StatusTypeDef MPU6050_WriteData(uint8_t reg, uint8_t data)
{
    uint8_t buf[2];
    buf[0] = reg;
    buf[1] = data;
    return HAL_I2C_Master_Transmit(&hi2c1, MPU6050_ADDRESS, buf, 2, MPU6050_TIMEOUT);
}

/* 通过 HAL 的寄存器写接口写入 1 字节，调用方拿不到写入状态。 */
void MPU6050_WriteDatas(uint8_t reg, uint8_t data)
{
    HAL_I2C_Mem_Write(&hi2c1, MPU6050_ADDRESS, reg,
        I2C_MEMADD_SIZE_8BIT, &data, sizeof(data), MPU6050_TIMEOUT);
}

/* 从固定寄存器地址 0x40 开始写入 Count 字节。 */
void MPU6050_WriteData1(uint8_t *Data, uint8_t Count)
{
    HAL_I2C_Mem_Write(&hi2c1, MPU6050_ADDRESS, 0x40,
        I2C_MEMADD_SIZE_8BIT, Data, Count, MPU6050_TIMEOUT);
}

/* 分两次 HAL 调用读取单字节，返回第二次调用的接收状态。 */
HAL_StatusTypeDef MPU6050_ReadData(uint8_t reg, uint8_t *data)
{
    // 先发送寄存器地址，指定接下来要读的位置。
    HAL_I2C_Master_Transmit(&hi2c1, MPU6050_ADDRESS, &reg, 1, MPU6050_TIMEOUT);
    return HAL_I2C_Master_Receive(&hi2c1, MPU6050_ADDRESS, data, 1, MPU6050_TIMEOUT);
}

/* 从 reg 开始连续读取 len 字节，结果写入调用方提供的缓冲区。 */
HAL_StatusTypeDef MPU6050_ReadDatas(uint8_t reg, uint8_t *data, uint8_t len)
{
    return HAL_I2C_Mem_Read(&hi2c1, MPU6050_ADDRESS, reg,
        I2C_MEMADD_SIZE_8BIT, data, len, MPU6050_TIMEOUT);
}

/* 将高字节在前的有符号温度原始值换算为摄氏度。 */
static float raw_temperature(const uint8_t *buf)
{
    return (int16_t)((buf[0] << 8) | buf[1]) / 340.0f + 36.53f;
}

static float gz_bias = 0.0f;    // Z 轴陀螺仪零偏，单位为 °/s。
static uint32_t last_ms;       // 上一次成功采样的时刻，单位为 ms。
static uint8_t time_valid = 0; // 上一次采样时刻能否用于计算积分间隔。

/* 板子静止时，取 200 次 Z 轴角速度的平均值作为零偏。 */
//正常运行时从 Z 轴角速度里减掉这个值，再积分得到 Yaw
static int MPU6050_CalibrateZ(void)
{
    uint8_t buf[2];
    float sum = 0.0f;

    // 等待传感器和板子稳定后再采样。
    vTaskDelay(pdMS_TO_TICKS(500));

    for (int i = 0; i < 200; i++)
    {
        if (MPU6050_ReadDatas(MPU6050_GYRO_ZOUT_H, buf, 2) != HAL_OK)
            return 1;

        sum += (int16_t)((buf[0] << 8) | buf[1]) / 16.4f;
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    gz_bias = sum / 200.0f;
    data.angle.yaw = 0.0f;
    time_valid = 0; // 下次采样重新建立积分起点。
    return 0;
}

/* 核对器件 ID、解除睡眠并配置采样，回读电源状态和陀螺仪量程。 */
static bool wake_sensor(void)
{
    uint8_t id, power, range;
    if (MPU6050_ReadDatas(MPU6050_WHO_AM_I, &id, 1) != HAL_OK || id != 0x68)
        return false;
    if (MPU6050_WriteData(MPU6050_PWR_MGMT_1, 0x01) != HAL_OK)
        return false;

    // 唤醒后留出稳定时间，再配置采样分频和量程。
    vTaskDelay(pdMS_TO_TICKS(100));
    return MPU6050_ReadDatas(MPU6050_PWR_MGMT_1, &power, 1) == HAL_OK && power == 1 &&
           MPU6050_WriteData(MPU6050_SMPLRT_DIV, 0x04) == HAL_OK &&
           MPU6050_WriteData(MPU6050_ACCEL_CONFIG, 0x00) == HAL_OK &&
           MPU6050_WriteData(MPU6050_GYRO_CONFIG, 0x18) == HAL_OK &&
           MPU6050_ReadDatas(MPU6050_GYRO_CONFIG, &range, 1) == HAL_OK && range == 0x18;
}

/* 最多尝试配置 3 次，失败后等待 20 ms 再继续。 */
static bool configure_sensor(void)
{
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (wake_sensor()) return true;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return false;
}

/* 执行 MPU6050 的启动配置，接口本身不向调用方返回配置结果。 */
void MPU6050_Init(void)
{
    (void)configure_sensor();
}

/* 读取 WHO_AM_I 寄存器，I²C 读取失败时返回 -1。 */
int MPU6050_GetID(void)
{
    uint8_t id;
    return MPU6050_ReadDatas(MPU6050_WHO_AM_I, &id, 1) == HAL_OK ? id : -1;
}

/* 一次读取三轴加速度、温度和三轴角速度，将全零帧视为无效。 */
static bool read_motion(uint8_t buf[14])
{
    static const uint8_t zero[14] = {0};
    return MPU6050_ReadDatas(MPU6050_ACCEL_XOUT_H, buf, 14) == HAL_OK &&
           memcmp(buf, zero, 14) != 0;
}

/* 采样失败时尝试重新唤醒并重读，两次恢复尝试至少相隔 1 秒。 */
static bool sample_motion(uint8_t buf[14])
{
    static uint32_t last_retry;
    if (read_motion(buf)) return true;

    time_valid = 0; // 避免恢复采样后把中断期间的时间计入姿态积分。
    uint32_t now = HAL_GetTick();
    if (now - last_retry < 1000U) return false;

    last_retry = now;
    return configure_sensor() && read_motion(buf);
}

/* 从有效采样帧的第 7、8 字节提取温度，采样失败时不写入输出值。 */
bool MPU6050_ReadTemperature(float *celsius)
{
    uint8_t buf[14];
    if (!sample_motion(buf)) return false;

    *celsius = raw_temperature(buf + 6);
    return true;
}

int MPU6050_ParseData(void)
{
    uint8_t buf[14];
    vTaskDelay(pdMS_TO_TICKS(5));
    float roll_a,pitch_a,yaw_g,roll_g,pitch_g;
    if (!sample_motion(buf)) return 1;

	/* 新增：两次成功采样之间的时间，单位秒 */
	uint32_t now_ms = HAL_GetTick();
	float dt = time_valid? (uint32_t)(now_ms - last_ms) * 0.001f: 0.0f;

	last_ms = now_ms;
	time_valid = 1;
	
	
	data.acc.ax=(int16_t)((buf[0]<<8)|buf[1])/16384.0f;
	data.acc.ay=(int16_t)((buf[2]<<8)|buf[3])/16384.0f;
	data.acc.az=(int16_t)((buf[4]<<8)|buf[5])/16384.0f;
	
	data.temp=raw_temperature(buf+6);
	
	
	data.gyr.gx=(int16_t)((buf[8]<<8)|buf[9])/16.4f;
	data.gyr.gy=(int16_t)((buf[10]<<8)|buf[11])/16.4f;
	data.gyr.gz =(int16_t)((buf[12] << 8) | buf[13]) / 16.4f - gz_bias;
	
	//加速度计初始值
	roll_a=atan2(data.acc.ay,data.acc.az)/3.1415926*180;
	pitch_a=-atan2(data.acc.ax,data.acc.az)/3.1415926*180;
	
	//陀螺仪计初始值
	roll_g  = data.angle.roll  + dt * data.gyr.gx;
	pitch_g = data.angle.pitch + dt * data.gyr.gy;
	yaw_g   = data.angle.yaw   + dt * data.gyr.gz;
	
	
	//陀螺仪权重【a=ε/（ε+▲t）】
	//ε为加速度计对陀螺仪的纠偏，ε越小越接近加速度计的结果，ε越大越接近陀螺仪的结果，一般取0.1s
	//▲t为读取时间，若采样频率为200Hz，则▲t=5ms
	float a = 0.1f / (0.1f + dt);

	data.angle.roll  = a * roll_g  + (1.0f - a) * roll_a;
	data.angle.pitch = a * pitch_g + (1.0f - a) * pitch_a;
	data.angle.yaw   = yaw_g;
	return 0;
}

struct mpu6050_data MPU6050_GetData()
{
	return data;
}

void MPU6050_Test(void)
{
    int id,ret;
	struct mpu6050_data result;

    MPU6050_Init();
	
    if (MPU6050_CalibrateZ() != 0)
		return;
	
    id = MPU6050_GetID();
//    OLED_ShowString(0, 0, "MPU6050 ID:",OLED_8X16);
//    OLED_ShowHexNum(13*8, 0, id, 3,OLED_8X16);
	
	OLED_ShowString(0,0,"ABC",OLED_8X16);
	
    OLED_Update();
    mdelay(1000);
	
	extern void GetI2C(void);
	extern void PutI2C(void);
    while (1)
    {    
		GetI2C();
		ret=MPU6050_ParseData();
		PutI2C();
		if(!ret)
		{
			result = MPU6050_GetData();
			OLED_ShowString(0, 16, "AngX:",OLED_8X16);
			OLED_ShowFloatNum(6*8,16,result.angle.roll,3,1,OLED_8X16);
			
			OLED_ShowString(0, 32, "AngY:",OLED_8X16);
			OLED_ShowFloatNum(6*8,32,result.angle.pitch,3,1,OLED_8X16);
			
			OLED_ShowString(0, 48, "AngZ:",OLED_8X16);
			OLED_ShowFloatNum(6*8,48,result.angle.yaw,3,1,OLED_8X16);
			
			
		}else OLED_ShowString(0, 48, "ERR:",OLED_8X16);
		OLED_Update();
		
		vTaskDelay(20);
    }
}

void MPU6050_Task(void *params)
{	
    int16_t AccX;
	struct mpu6050_data result;
	int ret;
	//extern volatile int bInUsed;
	extern void GetI2C(void);
	extern void PutI2C(void);

    while (1)
    {    
		/* 等待事件:bit0 */
		xEventGroupWaitBits(g_xEventGroupMPU6050, (1<<0), pdTRUE, pdFALSE, portMAX_DELAY);		
		do 
		{
			/* 读数据 */
			GetI2C();
			ret = MPU6050_ParseData();
			PutI2C();
			if (0 == ret)
			{
				/* 解析数据 */
				result = MPU6050_GetData();

				/* 写队列 */
				xQueueSend(g_xQueueMPU6050, &result, 0);
				
				if (result.angle.roll != 90)
					vTaskDelay(50);
			}
		} while (!ret && (result.angle.roll != 90));
		
		/* delay */
		vTaskDelay(20);
	}
}

//void EXTI9_5_IRQHandler()
void MPU6050_Callback(void)
{
	BaseType_t xHigherPriorityTaskWoken = pdFALSE;
	
	/* 设置事件组: bit0 */
	xEventGroupSetBitsFromISR(g_xEventGroupMPU6050, (1<<0), &xHigherPriorityTaskWoken);
	
	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

/* ======================= 菜单接口（新增，原有函数未改动） ======================= */
extern void GetI2C(void);
extern void PutI2C(void);
static uint8_t mpu_ready;

/* 初始化 MPU6050 并校准 Z 轴零偏（需静止约 2.5 s）。
 * abort 非空且返回 true 时立即中止（菜单里用于"按下 SW 回主菜单"）。
 * 返回：0-成功，1-I2C/器件错误，2-被中止 */
int MPU6050_Begin(bool (*abort)(void))
{
    uint8_t buf[2];
    float sum = 0.0f;
    uint8_t motion[14];
    mpu_ready = 0;
    GetI2C();
    bool ok = configure_sensor() && read_motion(motion);
    PutI2C();
    if (!ok) return 1;

    /* 等待传感器稳定 500 ms，期间响应中止 */
    for (int i = 0; i < 50; i++)
    {
        if (abort && abort())
            return 2;
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    /* 与 MPU6050_CalibrateZ() 相同：200 次 × 10 ms 求 Z 轴零偏 */
    for (int i = 0; i < 200; i++)
    {
        HAL_StatusTypeDef st;

        GetI2C();
        st = MPU6050_ReadDatas(MPU6050_GYRO_ZOUT_H, buf, 2);
        PutI2C();
        if (st != HAL_OK)
            return 1;

        sum += (int16_t)((buf[0] << 8) | buf[1]) / 16.4f;

        if (abort && abort())
            return 2;
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    gz_bias = sum / 200.0f;
    data.angle.roll  = 0.0f;
    data.angle.pitch = 0.0f;
    data.angle.yaw   = 0.0f;
    time_valid = 0;
    mpu_ready = 1;
    return 0;
}

int MPU6050_IsReady(void)
{
    return mpu_ready;
}

/* 下次 MPU6050_ParseData() 不积分 dt（页面长时间未采样后重新进入时调用） */
void MPU6050_ResetTiming(void)
{
    time_valid = 0;
}
