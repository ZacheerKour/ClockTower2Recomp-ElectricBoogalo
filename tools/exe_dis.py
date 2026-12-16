#!/usr/bin/env python3
"""Read the code in the player's own disc/SLUS_006.95 (prints only, saves nothing).

  python tools/exe_dis.py dis 800146b0 80014b7c      disassemble a range
  python tools/exe_dis.py refs 8007314a [...]        code that reads or writes an address

The title and in-game modules are loaded at run time and are not in this file:
add  --ram build/devtest/ram.bin  to read them from a RAM dump (devtest.py dump).
"""
import struct
import sys
from pathlib import Path

BASE = 0x80010000
if "--ram" in sys.argv:
    _i = sys.argv.index("--ram")
    TEXT = Path(sys.argv[_i + 1]).read_bytes()[BASE & 0x1fffff:]
    del sys.argv[_i:_i + 2]
else:
    TEXT = (Path(__file__).resolve().parent.parent / "disc/SLUS_006.95").read_bytes()[0x800:0x800 + 0x56000]


def dis(start, end):
    d=TEXT; b=BASE; a=int(start,16); e=int(end,16)
    R="zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra".split()
    I={8:'addi',9:'addiu',10:'slti',11:'sltiu',12:'andi',13:'ori',14:'xori'}
    M={0x20:'lb',0x21:'lh',0x23:'lw',0x24:'lbu',0x25:'lhu',0x28:'sb',0x29:'sh',0x2b:'sw',0x22:'lwl',0x26:'lwr'}
    F={0x20:'add',0x21:'addu',0x22:'sub',0x23:'subu',0x24:'and',0x25:'or',0x26:'xor',0x27:'nor',0x2a:'slt',0x2b:'sltu'}
    while a<e:
        w=struct.unpack_from('<I',d,a-b)[0]; o=w>>26; rs,rt,rd,sh=R[w>>21&31],R[w>>16&31],R[w>>11&31],w>>6&31; im=w&0xffff; s=im-65536 if im>>15 else im; f=w&63
        if w==0:x='nop'
        elif o==0: x={0:f'sll {rd},{rt},{sh}',2:f'srl {rd},{rt},{sh}',3:f'sra {rd},{rt},{sh}',8:f'jr {rs}',9:f'jalr {rs}',0x18:f'mult {rs},{rt}',0x12:f'mflo {rd}',0x10:f'mfhi {rd}'}.get(f) or f'{F.get(f,hex(f))} {rd},{rs},{rt}'
        elif o in(2,3): x=('j ' if o==2 else 'jal ')+hex((w&0x3ffffff)<<2|0x80000000)
        elif o in(4,5): x=f"{'beq' if o==4 else 'bne'} {rs},{rt},{hex(a+4+s*4)}"
        elif o in(6,7): x=f"{'blez' if o==6 else 'bgtz'} {rs},{hex(a+4+s*4)}"
        elif o==1: x=f"{'bgez' if w>>16&1 else 'bltz'} {rs},{hex(a+4+s*4)}"
        elif o==15: x=f'lui {rt},{hex(im)}'
        elif o in I: x=f'{I[o]} {rt},{rs},{s if o<12 else hex(im)}'
        elif o in M: x=f'{M[o]} {rt},{s}({rs})'
        else: x=hex(w)
        print(hex(a)[2:],x); a+=4


def refs(addresses):
    targets=[int(x,16) for x in addresses]
    for t in targets:
        for i in range(0,len(TEXT)-4,4):
            w=struct.unpack_from('<I',TEXT,i)[0]; op=w>>26; imm=w&0xffff; s=imm-65536 if imm&0x8000 else imm
            if op in(0x20,0x21,0x23,0x24,0x25,0x28,0x29,0x2b,9,0xd):
                rs=(w>>21)&31
                for j in range(i-4,max(0,i-80),-4):
                    v=struct.unpack_from('<I',TEXT,j)[0]
                    if v>>26==0xf and ((v>>16)&31)==rs:
                        if (((v&0xffff)<<16)+s)&0xffffffff==t: print(hex(t),"ref at",hex(BASE+i),"op",hex(op))
                        break


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "dis":
        dis(sys.argv[2], sys.argv[3])
    elif len(sys.argv) > 2 and sys.argv[1] == "refs":
        refs(sys.argv[2:])
    else:
        sys.exit(__doc__)
