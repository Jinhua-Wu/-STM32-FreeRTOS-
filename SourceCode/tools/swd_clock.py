"""Answer watch time requests over ST-LINK without stopping the running Cortex-M4."""
from contextlib import contextmanager
from datetime import datetime, timedelta, timezone
from pathlib import Path
import re
import struct
import subprocess
import time

from elftools.elf.elffile import ELFFile
from pyocd.probe.stlink.stlink import STLink
from pyocd.probe.stlink.usb import STLinkUSBInterface

TOOLS = Path(__file__).resolve().parent
IMAGE = TOOLS.parent / "MDK-ARM/FreeRTOS_Study/FreeRTOS_Study.axf"
BEIJING = timezone(timedelta(hours=8))


def layout():
    with IMAGE.open("rb") as image:
        elf = ELFFile(image)
        symbol, = elf.get_section_by_name(".symtab").get_symbol_by_name("clock_mailbox")
        address = symbol["st_value"]
        header = (TOOLS.parent/"Application/UI/build_clock.h").read_text()
        date, seconds = (int(re.search(r"^#define BUILD_"+key+r" (\d+)U$",header,re.M)[1])
                         for key in ("DATE","SECONDS"))
        signature = struct.pack("<III",0x424a5357,date,seconds)
        if not (0x20000000 <= address <= 0x2001ffe4 and symbol["st_size"] == 28):
            raise ValueError("Unexpected clock mailbox")
        return address, signature


@contextmanager
def probe():
    devices = STLinkUSBInterface.get_all_connected_devices()
    if len(devices) != 1:
        raise OSError("Expected one ST-LINK")
    link = STLink(devices[0])
    try:
        link.open()
        link.enter_debug(STLink.Protocol.SWD)
        yield link
    finally:
        link.close()


def pending(link, address, signature):
    block = bytes(link.read_mem32(address,20,0,0))
    if block[:12] == signature:
        request, reply = struct.unpack_from("<II",block,12)
        if request != reply:
            return request
    return None


def network_time():
    # Run from TOOLS so that a space or quote in the project path is harmless.
    cmd = ". ./network_utc.ps1; $ErrorActionPreference='Stop'; (Get-NetworkUtc).ToString('yyyy-MM-ddTHH:mm:ss.fffZ')"
    result = subprocess.run(["powershell.exe","-NoProfile","-ExecutionPolicy","Bypass","-Command",cmd],
                            cwd=TOOLS,capture_output=True,text=True,check=True,timeout=8,
                            creationflags=subprocess.CREATE_NO_WINDOW)
    return datetime.fromisoformat(result.stdout.strip().replace("Z","+00:00")).astimezone(BEIJING)


def serve_once(address, signature):
    with probe() as link:
        request = pending(link,address,signature)
    if request is None:
        return
    try:
        stamp = network_time()
        origin = time.monotonic()
        time.sleep(1-stamp.microsecond/1_000_000)
    except (ValueError, subprocess.SubprocessError):
        stamp = None
    with probe() as link:
        if pending(link,address,signature) != request:
            return
        if stamp is None:
            date, seconds = 0, 0xffffffff
        else:
            now = stamp + timedelta(seconds=time.monotonic()-origin)
            date = now.year*10000 + now.month*100 + now.day
            seconds = now.hour*3600 + now.minute*60 + now.second
        link.write_mem32(address+20,struct.pack("<II",date,seconds),0,0)
        link.write_mem32(address+16,struct.pack("<I",request),0,0)


def run():
    # Keep serving across USB power cycles and IDE restarts.
    modified = None
    while True:
        try:
            latest = IMAGE.stat().st_mtime_ns
            if latest != modified:
                address, signature = layout()
                modified = latest
            serve_once(address,signature)
        except Exception:
            # A disconnected or busy probe is retried on the next pass.
            time.sleep(1)
        time.sleep(1)


if __name__ == "__main__":
    run()
