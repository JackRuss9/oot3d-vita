# The mod's payload for Europe next to the one for Korea, which is the same program at another place: what differs is an address.
import collections
from pl import *
A=w('EUR_emu',0x5c7000); K=w('KOR_emu',0x5ce000); B0=0x5c7000; N=len(A); CODEEND=None
def tok(x):
    if x>>28==14:
        if x>>25&7==5: return x>>24
        return x>>20
    if x>>25&7==5 and x>>28<14: return x>>24
    return 'p' if 0x100000<=x<0x640000 else x
ta=[tok(x) for x in A]; tk=[tok(x) for x in K]
M={}; i=j=0
while i<len(A) and j<len(K):
    if ta[i]==tk[j]: M[i]=j; i+=1; j+=1; continue
    best=None
    for d in range(1,60):
        for di,dj in((d,0),(0,d),(d,d)) if d>1 else ((1,1),(1,0),(0,1)):
            if ta[i+di:i+di+10]==tk[j+dj:j+dj+10]: best=(di,dj); break
        if best: break
    if not best: M[i]=j; i+=1; j+=1; continue
    i+=best[0]; j+=best[1]
lit=collections.defaultdict(list)
for i,x in enumerate(A):
    if x>>28==15 or x>>16&15!=15: continue
    if (x>>25&7)==2 and x>>20&1 and x>>24&1: o=x&0xfff
    elif (x>>24&15)==13 and (x>>20&3)==1: o=(x&255)*4
    elif (x&0x0e5000f0) in(0x005000d0,0x005000f0,0x005000b0) and x>>20&1: o=(x>>4&0xf0)|(x&15)
    else: continue
    t=i*4+8+(o if x>>23&1 else -o)
    if 0<=t<N*4: lit[t//4].append(i)
def kind(v): return 'text' if 0x100000<=v<0x4c99a8 else 'ro' if 0x4ca000<=v<0x4f8348 else 'data' if 0x4f9000<=v<0x55a220 else 'bss' if v<0x5c7000 and v>=0x55a220 else 'mod' if 0x5c7000<=v<0x631608 else None
