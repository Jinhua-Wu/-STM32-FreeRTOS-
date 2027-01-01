"""Exercise the compiled MPU6050 driver with reset, stuck and tilted sensor frames."""
from pathlib import Path
from struct import pack, unpack
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP, UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_FPEXC

cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
cpu.mem_map(0x08000000,0x100000)
cpu.mem_map(0x20000000,0x20000)
with (Path(__file__).resolve().parents[1]/"MDK-ARM/FreeRTOS_Study/FreeRTOS_Study.axf").open("rb") as f:
    elf = ELFFile(f)
    flash = elf.get_section_by_name("ER_IROM1")
    cpu.mem_write(flash["sh_addr"],flash.data())
    syms = {s.name:s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()}
regs = {0x75:0x68}
tilted = pack(">7h",8192,4096,14000,-1000,0,0,164)
frame = bytes(14)
now = 20
def stub(cpu,addr,size,name):
    result = 0
    if name == "HAL_I2C_Mem_Read":
        reg = cpu.reg_read(UC_ARM_REG_R2)
        dest, = unpack("<I",cpu.mem_read(cpu.reg_read(UC_ARM_REG_SP),4))
        cpu.mem_write(dest,frame if reg==0x3b else bytes([regs.get(reg,0)]))
    elif name == "HAL_I2C_Master_Transmit":
        reg,val = cpu.mem_read(cpu.reg_read(UC_ARM_REG_R2),2)
        regs[reg] = val
    elif name == "HAL_GetTick":
        result = now
    cpu.reg_write(UC_ARM_REG_R0,result)
    cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
for name in ["HAL_I2C_Mem_Read","HAL_I2C_Master_Transmit","vTaskDelay","HAL_GetTick"]:
    addr = syms[name]&~1
    cpu.hook_add(UC_HOOK_CODE,stub,name,addr,addr)
def call(name="MPU6050_ParseData",arg=0):
    end = 0x080ffff0
    cpu.reg_write(UC_ARM_REG_R0,arg)
    cpu.reg_write(UC_ARM_REG_SP,0x2001ff00)
    cpu.reg_write(UC_ARM_REG_LR,end|1)
    cpu.reg_write(UC_ARM_REG_FPEXC,1<<30)
    cpu.emu_start(syms[name],end,count=200000)
    assert cpu.reg_read(UC_ARM_REG_PC)==end
    return cpu.reg_read(UC_ARM_REG_R0)
assert call()==1
now=2000
assert call()==1 and regs[0x6b]==1 and regs[0x1b]==0x18
frame=tilted
assert call()==0
now+=50
assert call()==0
roll,pitch,yaw=unpack("<3f",cpu.mem_read(syms["data"]+28,12))
assert roll>1 and pitch<-1 and yaw>0
print("All-zero rejection, wake configuration and signed angles passed")

dest=0x2001f000
frame=bytes(14)
assert call("MPU6050_ReadTemperature",dest)==0
frame=bytes.fromhex("0154ff0c3e30ee80ffc5006d00b2")
assert call("MPU6050_ReadTemperature",dest)==1
value,=unpack("<f",cpu.mem_read(dest,4))
assert abs(value-23.3535)<0.01
print("Clock temperature rejects a sleeping sensor and decodes the real board sample")
