# Places in the SingleScreen mod (EUR, emulator's code.ips, 3.3.1) that hold addresses. Places only.
from cls import *
import struct
import os; m=image('EUR_emu'); o=open(os.environ['CODE'],'rb').read()
Q={0x5cd7a0,0x5cd7a4,0x5cd8e8,0x5d9ed4,0x5e31c0,0x5e31f4,0x603374}
NEG={0x609678,0x60967c,0x609680}
CONST={0x5ddd54,0x5fc998,0x6012fc,0x537ac4,0x4c9a60}
SAME=set()
P=set()
def isaddr(v): return 0x100000<=v<0x632000
for i in lit:
    a=B0+4*i; v=A[i]
    if a in Q or a in CONST or not isaddr(v): continue
    if i in M and K[M[i]]==v: continue
    P.add(a)
P|={0x60ed94+4*k for k in range(4)}|{0x60f3a0+4*k for k in range(10)}
for i in range(0x47d00//4,N):
    a=B0+4*i; v=A[i]
    if i in lit or i not in M: continue
    k=K[M[i]]
    if 0x5c7000<=v<0x632000 and v!=k and 0x5ce000<=k<0x639000: P.add(a)
P.add(0x613560)
for a in range(0x100004,0x100000+len(o),4):
    p=struct.unpack_from('<I',m,a-0x100000)[0]
    if p!=struct.unpack_from('<I',o,a-0x100000)[0] and 0x5c7000<=p<0x632000 and a not in CONST: P.add(a)
W_=lambda a: struct.unpack_from('<I',m,a-0x100000)[0]
F=[]
def f(k,*a): F.extend((x,k,t) for x,t in a)
f('M_QUARTER',*((a,0) for a in sorted(Q))); f('M_LESS',*((a,0) for a in sorted(NEG)))
f('M_SUM',*((a,0) for a in(0x5cd088,0x5d3588,0x5d44fc,0x5e330c,0x5fa950,0x5fce40,0x601170,0x603274,0x6034b0,0x603b90,0x6093cc,0x609408,0x6098f4,0x609904,0x609ea4)),(0x5db4bc,0x4fdafc),(0x60957c,0))
f('M_SUM_QUARTER',(0x5e34e0,0x50a1cc))
f('M_SHARED_WORD',*((a,0) for a in(0x5cc150,0x5eb190,0x5ebe3c,0x60e640)))
f('M_SHARED_TOP',(0x5eb354,0),(0x60e600,0),(0x60e7a4,0),(0x60e7a0,1))
f('M_PAD_WORD',(0x5dbf08,0))
f('M_CONFIG_WORD',*((a,0) for a in(0x5cbcdc,0x5d7950,0x60ebc4)))
for a,k,t in F: assert a not in P,hex(a)
P=sorted(P); out=bytearray(); last=0x100000-4
for a in P:
    d=(a-last)//4; last=a
    if d<255: out.append(d)
    else:
        while d>=65535: out+=bytes([255,255,255]); d-=65535
        out+=bytes([255,d&255,d>>8])
ips=ips('EUR_emu')
h=0xcbf29ce484222325
for b in ips: h=((h^b)*0x100000001b3)&0xffffffffffffffff
with open(os.path.dirname(os.path.abspath(__file__))+'/../src/table_mod.inc','w') as g:
    g.write('// Places in the SingleScreen mod (3.3.1, European, "Emulator"): made by tools/mkmod.py. No byte of the mod is here.\n')
    g.write('static const u32 kModSize = %d; static const u64 kModHash = 0x%016xull; static const u32 kModCode = 0x60ED00;\n'%(len(ips),h))
    g.write('static const ModFix kModFixes[] = {%s};\n'%', '.join('{0x%06x, %s, 0x%x}'%x for x in sorted(F)))
    g.write('static const u32 kModPlaces = %d;\nstatic const u8 kModTable[] = {\n'%len(P))
    for i in range(0,len(out),64): g.write(','.join(map(str,out[i:i+64]))+',\n')
    g.write('};\n')
print(len(P),len(F),len(out))
