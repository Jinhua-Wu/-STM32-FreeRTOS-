"""Run the linked ARM decoder with real media bytes and an in-memory FatFs file.

Requires Pillow, Unicorn, pyelftools and FFmpeg (FFMPEG may point to its exe).
"""
import io
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from PIL import Image, ImageDraw
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_SP,
)

ROOT = Path(__file__).resolve().parents[1]
AXF = ROOT / "MDK-ARM/FreeRTOS_Study/FreeRTOS_Study.axf"
REG = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
SCRATCH = 0x21000000


class Board:
    def __init__(self, axf, media):
        self.cpu = c = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        for base, size in [(0x08000000,0x100000), (0x20000000,0x20000),
                           (0x10000000,0x10000), (SCRATCH,0x10000), (0x40023000,0x1000)]:
            c.mem_map(base,size)
        with axf.open("rb") as f:
            elf=ELFFile(f)
            flash=elf.get_section_by_name("ER_IROM1")
            c.mem_write(flash["sh_addr"],flash.data())
            self.sym={s.name:s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()}
        self.media=media
        self.reads=self.tick=self.closes=self.polls=self.sent=0
        self.divisions=0
        self.cancel_at=None
        self.stop_after_loop=False
        c.mem_write(SCRATCH,b"0:/media\0")
        for name in ("f_open","f_close","f_read","f_lseek","xTaskGetTickCount","vTaskDelay",
                     "HAL_I2C_Mem_Write","__aeabi_uldivmod"):
            addr=self.sym[name]&~1
            c.hook_add(UC_HOOK_CODE,self.stub,name,addr,addr)
        c.hook_add(UC_HOOK_CODE,self.stub,"stop",SCRATCH+0x2000,SCRATCH+0x2000)

    def word(self,addr):
        return struct.unpack("<I",self.cpu.mem_read(addr,4))[0]

    def put(self,addr,value):
        self.cpu.mem_write(addr,struct.pack("<I",value))

    def stub(self,c,address,size,name):
        a,b,n,out=(c.reg_read(r) for r in REG)
        result=0
        if name=="__aeabi_uldivmod":
            self.divisions+=1
            quotient, remainder=divmod(a+(b<<32),n+(out<<32))
            result=quotient&0xffffffff
            for r,v in zip(REG[1:],(quotient>>32,remainder&0xffffffff,remainder>>32)):
                c.reg_write(r,v)
        elif name=="f_open":
            self.put(a+12,len(self.media)); self.put(a+24,0)
        elif name=="f_read":
            pos=self.word(a+24)
            data=self.media[pos:pos+n]
            if data: c.mem_write(b,data)
            self.put(out,len(data)); self.put(a+24,pos+len(data)); self.reads+=1
        elif name=="f_lseek":
            assert b<=len(self.media)
            self.put(a+24,b)
        elif name=="f_close": self.closes+=1
        elif name=="xTaskGetTickCount": result=self.tick
        elif name=="vTaskDelay": self.tick+=a
        elif name=="HAL_I2C_Mem_Write" and n==0x40:
            self.sent+=self.word(c.reg_read(UC_ARM_REG_SP)+4)
        elif name=="stop":
            self.polls+=1
            result=int((self.cancel_at is not None and self.polls>=self.cancel_at) or
                       (self.stop_after_loop and self.closes>0))
        c.reg_write(REG[0],result)
        c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))

    def call(self,name,*args):
        c=self.cpu
        for r,v in zip(REG,args): c.reg_write(r,v)
        c.reg_write(UC_ARM_REG_SP,SCRATCH+0xf000)
        end=SCRATCH+0x4000
        c.reg_write(UC_ARM_REG_LR,end|1)
        c.emu_start(self.sym[name],end,count=80000000)
        assert c.reg_read(UC_ARM_REG_PC)==end,name
        return struct.unpack("<i",struct.pack("<I",c.reg_read(REG[0])))[0]

    def next(self):
        result=self.call("SD_DecodeNext",SCRATCH,SCRATCH+256,SCRATCH+1400,SCRATCH+0x2001)
        return result,self.word(SCRATCH+1400),bytes(self.cpu.mem_read(SCRATCH+256,1024))


def make_gif():
    frames=[]
    for x in (0,12,24,36):
        frame=Image.new("P",(192,96),0)
        frame.putpalette([v for g in range(256) for v in (g,g,g)])
        ImageDraw.Draw(frame).rectangle((x,16,x+23,47),fill=255)
        frames.append(frame)
    stream=io.BytesIO()
    frames[0].save(stream,"GIF",save_all=True,append_images=frames[1:],duration=[40,60,80,40],
                   disposal=[1,2,3,1],loop=0,optimize=False)
    return stream.getvalue()


def gif_frames(board):
    frames=[board.next() for _ in range(4)]
    assert [(r,t) for r,t,_ in frames]==[(1,40),(1,60),(1,80),(1,40)]
    assert board.next()[0]==0
    return [pixels for _,_,pixels in frames]


if __name__=="__main__":
    ff=os.environ.get("FFMPEG","ffmpeg")
    with tempfile.TemporaryDirectory() as tmp:
        avi=Path(tmp)/"sample.avi"; mp4=Path(tmp)/"sample.mp4"
        cmd=[ff,"-loglevel","error","-y"]
        subprocess.run(cmd+["-f","lavfi","-i","testsrc2=size=128x64:rate=25","-frames:v","8",
                            "-an","-c:v","mjpeg","-pix_fmt","yuvj420p","-q:v","4",str(avi)],check=True)
        subprocess.run(cmd+["-i",str(avi),"-c","copy","-movflags","+faststart",str(mp4)],check=True)
        results=[]
        for path in (avi,mp4):
            data=path.read_bytes()
            board=Board(AXF,data)
            frames=[board.next() for _ in range(8)]
            assert all((r,t)==(1,40) for r,t,_ in frames),(path,[(r,t) for r,t,_ in frames])
            assert len({pixels for _,_,pixels in frames})>1 and board.next()[0]==3
            results.append(frames)
            board=Board(AXF,data)
            board.call("OLED_ShowImageFileUntil",SCRATCH,SCRATCH+0x2001)
            assert board.closes==1 and 0<board.sent<=8192
            board=Board(AXF,data); board.cancel_at=3
            board.call("OLED_ShowImageFileUntil",SCRATCH,SCRATCH+0x2001)
            assert board.closes==1 and board.sent<8192
            assert Board(AXF,data[:53]).next()[0]==-1
        assert results[0]==results[1]
        for suffix,codec in [("mp4","aac"),("avi","pcm_s16le")]:
            mux=Path(tmp)/("with-audio."+suffix)
            subprocess.run(cmd+["-i",str(avi),"-f","lavfi","-i","sine=frequency=400",
                                "-map","1:a","-map","0:v","-c:v","copy","-c:a",codec,
                                "-t","0.32",str(mux)],check=True)
            board=Board(AXF,mux.read_bytes())
            assert [board.next() for _ in range(8)]==results[0]
            assert board.next()[0]==3
    gif=make_gif()
    board=Board(AXF,gif)
    frames=gif_frames(board)
    im=Image.open(io.BytesIO(gif))
    for i,out in enumerate(frames):
        im.seek(i); g=im.convert("L")
        expected=bytearray(1024)
        for y in range(64):
            for x in range(128):
                if g.getpixel(((2*x+1)*g.width//256,(2*y+1)*g.height//128))==255:
                    expected[y//8*128+x]|=1<<(y%8)
        assert out==expected
    print("AVI/MP4 frames, timing, EOF, cancel, truncation and GIF disposal passed")
    for w,h in [(48,80),(180,40),(32,16)]:
        src=Image.new("RGB",(w,h),"white")
        ImageDraw.Draw(src).rectangle((w//2-4,h//2-4,w//2+3,h//2+3),fill="black")
        span=min(w,2*h)
        expected=bytearray(1024)
        for y in range(64):
            for x in range(128):
                sx=((w-span)*128+(2*x+1)*span)//256
                sy=((2*h-span)*64+(2*y+1)*span)//256
                if src.getpixel((sx,sy))[0]:
                    expected[y//8*128+x]|=1<<(y%8)
        for fmt in ("PNG","BMP","GIF","JPEG"):
            buf=io.BytesIO(); src.save(buf,fmt,quality=100)
            result,_,packed=Board(AXF,buf.getvalue()).next()
            assert result>0 and packed==expected,(fmt,w,h)
    print("Portrait, wide and small media: full viewport and equal X/Y scale passed")
    if "OLD_AXF" in os.environ:
        old=Board(Path(os.environ["OLD_AXF"]),gif)
        assert gif_frames(old)==frames
        print(f"Four-frame GIF FatFs reads {old.reads} -> {board.reads}")
        bus=[]
        for firmware in (Path(os.environ["OLD_AXF"]),AXF):
            display=Board(firmware,gif)
            display.stop_after_loop=True
            display.call("OLED_ShowImageFileUntil",SCRATCH,SCRATCH+0x2001)
            bus.append(display.sent)
        assert 1024<=bus[1]<bus[0]
        print(f"Four-frame GIF OLED data bytes {bus[0]} -> {bus[1]}")
