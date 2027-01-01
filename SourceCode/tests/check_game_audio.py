"""Run against the Keil 6.24 AXF with Python, unicorn and pyelftools."""
from pathlib import Path
from struct import pack, unpack, iter_unpack
from hashlib import sha256

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_FPEXC

cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
for base, size in [(0x08000000, 0x100000), (0x20000000, 0x20000), (0x40023000, 0x1000), (0x40001000, 0x1000), (0x40020000, 0x2000)]:
    cpu.mem_map(base, size)
with (Path(__file__).resolve().parents[1] / "MDK-ARM/FreeRTOS_Study/FreeRTOS_Study.axf").open("rb") as f:
    elf = ELFFile(f)
    flash = elf.get_section_by_name("ER_IROM1")
    cpu.mem_write(flash["sh_addr"], flash.data())
    symbols = {s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()}

ball_clock = 0
messages = []
frames = []
serial_lines = []
imu_ready = False
imu_status = 0
item_size = 0
script = []
timer = 0x40001c00

def reg32(address):
    return unpack("<I", cpu.mem_read(address, 4))[0]

def stub(cpu, address, size, name):
    global item_size, ball_clock
    arg = cpu.reg_read(UC_ARM_REG_R1)
    result = 0
    if name in ("xQueueGenericSend", "xQueueReceive") and cpu.reg_read(UC_ARM_REG_R0) != 1:
        return  # Execute the linked FreeRTOS move queue. Only the audio queue is stubbed.
    if name == "Game1_OnFrame":
        ptr = cpu.reg_read(UC_ARM_REG_R0)
        frames.append((cpu.mem_read(ptr, 1)[0], reg32(ptr + 4), reg32(ptr + 8)))
    elif name in ("HAL_GetTick", "xTaskGetTickCount", "xTaskGetTickCountFromISR"):
        result = ball_clock
    elif name == "HAL_UART_Transmit":
        assert cpu.reg_read(UC_ARM_REG_R0) == symbols["huart1"]
        serial_lines.append(bytes(cpu.mem_read(arg, cpu.reg_read(UC_ARM_REG_R2))))
    elif name == "MPU6050_IsReady":
        result = int(imu_ready)
    elif name == "MPU6050_ParseData":
        result = imu_status
    elif name == "MPU6050_GetData":
        cpu.mem_write(cpu.reg_read(UC_ARM_REG_R0), pack("<10f", *([0]*7), -3.5, 1.5, -90))
    elif name == "HAL_RCC_GetPCLK1Freq":
        result = 42000000
    elif name == "HAL_GPIO_Init":
        assert cpu.reg_read(UC_ARM_REG_R0) == 0x40021400
        assert reg32(arg) == 1 << 8 and reg32(arg + 16) == 9
    elif name == "xQueueGenericCreate":
        item_size = arg
        result = 1
    elif name == "xTaskCreate":
        result = 1
    elif name == "xQueueGenericSend":
        messages.append(bytes(cpu.mem_read(arg, item_size)))
        result = 1
    elif name == "xQueueReceive":
        step = script.pop(0)
        hz, ticks, command = step[:3]
        if len(step)>3:
            ball_clock += step[3]
        assert cpu.reg_read(UC_ARM_REG_R2) == ticks
        assert reg32(timer + 0x28) == 83
        period = 1000000 // hz if hz else 0
        assert reg32(timer + 0x34) == period // 8
        if hz:
            assert reg32(timer + 0x2c) == period - 1
        if not script:
            cpu.emu_stop()
            return
        if command is not None:
            cpu.mem_write(arg, command)
            result = 1
    cpu.reg_write(UC_ARM_REG_R0, result)
    cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

for name in ("HAL_GPIO_Init", "HAL_RCC_GetPCLK1Freq", "HAL_GetTick", "xTaskGetTickCount", "xTaskGetTickCountFromISR", "vPortValidateInterruptPriority", "xQueueGenericCreate",
             "xTaskCreate", "uxTaskPriorityGet", "xQueueGenericSend", "xQueueReceive",
             "vPortEnterCritical", "vPortExitCritical", "GameBoard_Draw", "GameBoard_DrawPaddle", "Game1_OnFrame", "MPU6050_ResetTiming", "MPU6050_IsReady",
             "rand", "HAL_UART_Transmit", "GetI2C",
             "PutI2C", "MPU6050_ParseData", "MPU6050_GetData"):
    address = symbols[name] & ~1
    cpu.hook_add(UC_HOOK_CODE, stub, name, address, address)

def run(name, arg=0):
    end = 0x080ffff0
    cpu.reg_write(UC_ARM_REG_SP, 0x2001fff0)
    cpu.reg_write(UC_ARM_REG_LR, end | 1)
    cpu.reg_write(UC_ARM_REG_R0, arg & 0xffffffff)
    cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
    cpu.emu_start(symbols[name], end, count=200000)
    assert cpu.reg_read(UC_ARM_REG_PC) == end
    return cpu.reg_read(UC_ARM_REG_R0)

idle = 0xffffffff
cpu.mem_write(0x40021010,pack("<I",16))  # PE4 released
cpu.mem_write(0x40023808, pack("<I", 4 << 10))  # APB1 prescaler /2
for ball, hz, duration, final in [
    ((0, 40, -1, 0), 2500, 80, False), ((126, 40, 1, 0), 2500, 80, False),
    ((64, 0, 0, -1), 2500, 200, False), ((60, 57, 0, 1), 5000, 200, False),
    ((40, 28, 0, -2), 2000, 100, False), ((10, 62, 0, 1), 2000, 200, True),
]:
    messages.clear()
    run("Game1_Start")
    for i, value in enumerate(ball):
        cpu.mem_write(symbols["game"] + 4*i, pack("<f", value))
    if final:
        cpu.mem_write(symbols["game"] + 20, pack("<I", 1))
    ball_clock += 50
    run("Game1_Step")
    run("Game1_Stop")
    start, hit, stop = messages
    script.extend([(0, idle, start), (587, 460, hit), (hz, duration, None),
                   (0 if final else 494, idle if final else 460, stop), (0, idle, None)])
    cpu.emu_start(symbols["audio_task"], 0, count=10000)
    assert not script

# Digest of the complete score in the reference ZIP's music.o (including tempo).
score = bytes(cpu.mem_read(symbols["Music_Lone_Brave"], 3942))
assert sha256(score).hexdigest() == "f37184081f3267dbdde03911dd32bc0e36b78d4bc94d81180a5dc788f7b07cf7"
notes = list(iter_unpack("<3H", score))
tones = [(0,0,0), (262,523,1046), (294,587,1175), (330,659,1318), (349,698,1397),
         (392,784,1568), (440,880,1760), (494,988,1976)]
script.append((0, idle, start))
for pitch, octave, divisor in notes[1:] + notes[1:2]:
    script.append((tones[pitch][octave], notes[0][2] // divisor, None))
cpu.emu_start(symbols["audio_task"], 0, count=1000000)
assert not script
print(f"{len(notes)-1} score entries, loop, collisions, resume and silence passed")

assert serial_lines == [b"score=0,angx=NA,angy=NA,angz=NA\r\n"]  # terminal floor hit
run("Game1_Start")
imu_ready = True
ball_clock += 99
run("Game1_Step")
assert len(serial_lines) == 1
for i, value in enumerate((40, 28, 0, -2)):
    cpu.mem_write(symbols["game"] + 4*i, pack("<f", value))
ball_clock += 50
run("Game1_Step")
assert serial_lines[-1] == b"score=1,angx=-3.5,angy=1.5,angz=-90.0\r\n"
imu_status = 1
ball_clock += 100
run("Game1_Step")
assert serial_lines[-1] == b"score=1,angx=NA,angy=NA,angz=NA\r\n"
print("UART score, signed angles, timing and missing-sample checks passed")

# Use the actual queue implementation across its lifecycle, including saturation.
run("Game1_Stop")
assert not run("Game1_PostMove", 3)
imu_ready = False
run("Game1_Start")
def paddle():
    return unpack("<f", cpu.mem_read(symbols["game"] + 24, 4))[0]
assert paddle() == 58
for _ in range(32):
    assert run("Game1_PostMove", 3)
assert not run("Game1_PostMove", -3)
run("Game1_Step")
assert paddle() == 116
assert run("Game1_PostMove", -12)
run("Game1_Step")
assert paddle() == 104
assert run("Game1_PostMove", -12)
run("Game1_Stop")
run("Game1_Start")
run("Game1_Step")
assert paddle() == 58
assert (1, 2, 1) in frames and (2, 0, 0) in frames
print("Move queue, bounds, restart and output events passed")

# Physical quadrature sequence (PB1/PB0) reaches the same FreeRTOS queue.
for contacts in (1, 3, 2, 0):
    cpu.mem_write(0x40020410, pack("<I", contacts))
    run("vApplicationTickHook")
run("Game1_Step")
assert paddle() == 61
imu_ready, imu_status = True, 0
ball_clock += 40
run("Game1_Step")
assert paddle() == 61
ball_clock += 200
run("Game1_Step")
assert paddle() == 64
print("Encoder ISR delivery and tilt priority passed")

def button(down, ticks):
    cpu.mem_write(0x40021010,pack("<I",0 if down else 16))
    for _ in range(ticks):
        run("vApplicationTickHook")
    run("Game1_Step")

messages.clear()
run("Game1_Start")
button(True,8)
button(False,4)
assert len(messages)==1
button(True,20)
button(True,30)
assert len(messages)==2
ball_clock+=50
cpu.mem_write(symbols["game"],pack("<4f",0,40,-1,0))
run("Game1_Step")
assert len(messages)==2
button(False,20)
button(True,20)
start,pause,resume=messages
script.extend([(0,idle,start),(587,460,pause,120),(0,idle,resume,2000),
               (587,340,None),(494,460,None)])
cpu.emu_start(symbols["audio_task"],0,count=10000)
assert not script
print("Button bounce, long press, muted collision and note resume passed")
