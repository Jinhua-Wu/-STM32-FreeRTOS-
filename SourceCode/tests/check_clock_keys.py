"""Run the compiled clock task with debounced GPIO input on a simulated board."""
from pathlib import Path
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_SP, UC_ARM_REG_PC, UC_ARM_REG_LR

cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
for base, size in [(0x08000000,0x100000),(0x20000000,0x20000),(0x40020000,0x2000),(0x40002000,0x1000)]:
    cpu.mem_map(base,size)
with (Path(__file__).resolve().parents[1]/'MDK-ARM/FreeRTOS_Study/FreeRTOS_Study.axf').open('rb') as f:
    elf=ELFFile(f)
    syms={s.name:s for s in elf.get_section_by_name('.symtab').iter_symbols()}
    for section in elf.iter_sections():
        if section.name in ('ER_IROM1','RW_IRAM1') and section['sh_type']!='SHT_NOBITS':
            cpu.mem_write(section['sh_addr'],section.data())

def put(name,n):
    sym=syms[name]
    cpu.mem_write(sym['st_value'],n.to_bytes(sym['st_size'],'little'))

def get(name):
    sym=syms[name]
    return int.from_bytes(cpu.mem_read(sym['st_value'],sym['st_size']),'little')

mailbox=syms['clock_mailbox']['st_value']
def request_id():
    return int.from_bytes(cpu.mem_read(mailbox+12,4),'little')

def answer(date,seconds):
    import struct
    cpu.mem_write(mailbox+20,struct.pack('<II',date,seconds))
    cpu.mem_write(mailbox+16,struct.pack('<I',request_id()))

now=0
def hook(cpu,addr,size,name):
    if name=='HAL_GetTick': cpu.reg_write(UC_ARM_REG_R0,now)
    cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    if name=='vTaskDelay': cpu.emu_stop()

for name in ['HAL_GetTick','vTaskDelay','GameAudio_Alarm']:
    addr=syms[name]['st_value'] & ~1
    cpu.hook_add(UC_HOOK_CODE,hook,name,addr,addr)
cpu.reg_write(UC_ARM_REG_SP,0x2001fff0)
pc=syms['clock_task']['st_value']
def hold(k):
    global pc,now
    for _ in range(6):
        cpu.mem_write(0x40021010,((7<<2) ^ (k & 28)).to_bytes(4,'little'))
        cpu.mem_write(0x40020010,(k & 1).to_bytes(4,'little'))
        cpu.emu_start(pc|1,0,count=10000)
        pc=cpu.reg_read(UC_ARM_REG_PC)
        now+=10
def press(k):
    hold(0)
    hold(k)

put('clock_page',1)
put('synced',1)

press(4)
assert get('menu_requested')
put('menu_requested',0)
put('clock_page',0)
hold(4)
assert not get('clock_requested')
press(4)
assert get('clock_requested')
put('clock_requested',0)
put('submenu_active',1)
press(4)
assert not get('clock_requested')
put('clock_page',1)
press(8)
assert get('settings') and get('minute')==0
put('hour',23)
put('minute',59)
press(4)
press(8)
assert get('hour')==get('minute')==0
press(16)
assert get('armed')
press(1)
assert not get('settings') and get('armed')
put('ringing',1)
put('clock_page',0)
press(1)
assert not get('ringing')
print('Board key mapping, hold, wraparound and dismissal passed')

put('clock_page',1)
put('armed',0)
put('rtc_ready',1)
rtc=0x40002800
cpu.mem_write(rtc,(0x235959).to_bytes(4,'little'))
cpu.mem_write(rtc+4,(0x260228).to_bytes(4,'little'))
hold(0)
assert get('date_now')==20260228 and get('seconds_now')==86399
cpu.mem_write(rtc,(0).to_bytes(4,'little'))
cpu.mem_write(rtc+4,(0x260301).to_bytes(4,'little'))
hold(0)
assert get('date_now')==20260301 and get('seconds_now')==0
count=request_id()
press(16)
assert request_id()==count+1
cpu.mem_write(rtc+12,(1<<6).to_bytes(4,'little'))
answer(20280301,3601)
hold(0)
assert get('date_now')==20280301 and get('seconds_now')==3601
assert int.from_bytes(cpu.mem_read(rtc,4),'little')==0x010001
print('RTC midnight, KEY0 time request and RTC correction passed')

# Advance the hardware calendar independently of the network clock.
def reg(offset):
    return int.from_bytes(cpu.mem_read(rtc+offset,4),'little')

def calendar_sample(day, tr):
    cpu.mem_write(rtc+0x28,(255).to_bytes(4,'little'))
    cpu.mem_write(rtc+4,(0x280300+day).to_bytes(4,'little'))
    cpu.mem_write(rtc,tr.to_bytes(4,'little'))
    press(16)
    answer(20280300+day,3601)
    hold(0)

anchor=reg(0x54)
calendar_sample(2,0x010003)
assert get('seconds_now')==3601 and reg(0)==0x010003
assert reg(0x54)==anchor and reg(0x3c)==0
calendar_sample(4,0x010006) # Five seconds fast in three days.
assert reg(0x3c)==20 and reg(0)==0x010001
calendar_sample(7,0x005953) # Eight seconds slow with the existing trim.
assert reg(0x3c)==0x8000+500  # +12 net pulses: -20 + 32.
hold(0)
assert reg(0x3c)==0x8000+500
calendar_sample(10,0x020001) # An hour jump cannot be fixed by crystal trim.
assert reg(0x3c)==0x8000+500
print('Three-day fast/slow calibration, intermediate sync and outlier rejection passed')

press(16)
answer(20270229,3601)
hold(0)
assert get('date_now')==20280310
