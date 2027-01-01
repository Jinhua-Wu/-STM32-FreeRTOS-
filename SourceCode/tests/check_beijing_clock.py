"""Check the SWD mailbox writer against the freshly linked image."""
from contextlib import nullcontext
from datetime import datetime
from pathlib import Path
from unittest.mock import patch
import struct
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import swd_clock as clock

address, signature = clock.layout()
class Memory:
    def __init__(self):
        self.data = bytearray(signature+struct.pack('<IIII',3,2,0,0))
        self.writes = []
    def read_mem32(self,pos,size,*args):
        return self.data[pos-address:pos-address+size]
    def write_mem32(self,pos,data,*args):
        self.writes.append(pos-address)
        self.data[pos-address:pos-address+len(data)] = data

memory = Memory()
now = datetime(2028,2,29,23,59,59,tzinfo=clock.BEIJING)
with patch.object(clock,'probe',lambda:nullcontext(memory)), patch.object(clock,'network_time',return_value=now), patch.object(clock.time,'sleep'), patch.object(clock.time,'monotonic',return_value=1):
    clock.serve_once(address,signature)
    assert memory.writes == [20,16]
    assert struct.unpack_from('<III',memory.data,16)==(3,20280229,86399)
    clock.serve_once(address,signature)
    memory.data[12:16] = struct.pack('<I',4)
    clock.serve_once(address,b'x'*12)
    assert memory.writes == [20,16]
print('SWD reply, commit order, repeated request and image mismatch passed')
