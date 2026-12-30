import json,struct,collections,re
from capstone import *
c=open(__import__('os').environ['CODE'],'rb').read(); md=Cs(CS_ARCH_ARM,CS_MODE_ARM); md.detail=False
B=0x100000; TE=0x4c99a8; RO=0x4ca000; ROE=0x4f8348; DA=0x4f9000; DE=0x55a220; END=0x5c6608
W=lambda a: struct.unpack_from('<I',c,a-B)[0]
j=json.load(open('/tmp/tri/r/tools/oot3d/native_a32_runtime/whole_aot_functions.json'))
F=sorted({f['entry'] if isinstance(f,dict) else f for k in('functions','external_functions') for f in j[k]}); FS=set(F)
lit=collections.defaultdict(list) # word -> readers
for a in range(B,TE,4):
    w=W(a)
    if w>>28==15 or w>>16&15!=15: continue
    if (w>>25&7)==2 and w>>20&1 and w>>24&1: o=w&0xfff
    elif (w>>24&15)==13 and (w>>20&3)==1: o=(w&255)*4
    else: continue
    t=a+8+(o if w>>23&1 else -o)
    if B<=t<TE: lit[t].append(a)
def kind(v): return 'text' if B<=v<TE else 'ro' if RO<=v<ROE else 'data' if DA<=v<DE else 'bss' if DE<=v<END+4 else None
