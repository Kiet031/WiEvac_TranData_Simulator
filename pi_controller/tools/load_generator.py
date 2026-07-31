"""Software-only UDP load generator; never bind feature/telemetry receive ports."""
from __future__ import annotations

import argparse, socket, struct, time, zlib

def frame(sequence: int) -> bytes:
    body = bytearray(struct.pack("<fffBBBB", .2, .1, .05, 0, 2, 1, 0)); body.extend(b"\x5a" * (150-len(body)))
    data = bytearray(182); struct.pack_into("<IBBBB HBBHHIII", data, 0, 0x32564657,2,1,8,32,182,1,1,1,1,sequence,sequence,123)
    data[32:] = body; struct.pack_into("<I", data, 28, zlib.crc32(data)&0xffffffff); return data
parser=argparse.ArgumentParser(); parser.add_argument("--host",default="127.0.0.1"); parser.add_argument("--port",type=int,default=8888); parser.add_argument("--pps",type=int,default=1000); parser.add_argument("--seconds",type=int,default=10)
args=parser.parse_args(); sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); deadline=time.monotonic()+args.seconds; sequence=0
while time.monotonic()<deadline:
    sock.sendto(frame(sequence),(args.host,args.port)); sequence+=1; time.sleep(1/args.pps)
print(f"sent={sequence}")
