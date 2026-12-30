# The program's words that hold its own addresses: places only, nothing of what is in them.
from rl import *; from rl5x import look; from rl4x import pcrel; from rl8x import T
P=set(T)|{0x4ac0bc,0x4b26bc,0x4b8cbc}
NOT={0x202bf8}
notlit={0x465f04,0x2c48b4,0x44b260,0x4bb440}
for t in lit:
    v=W(t); k=kind(v)
    if not k or v==0x100000 or t in notlit or pcrel(t): continue
    if any((W(a)>>24&15)==13 or ((W(a)>>25&7)==2 and W(a)>>22&1) for a in lit[t]): continue
    if k=='text':
        if v not in FS and v not in(0x116904,0x4724e4,0x4b26bc,0x4b8cbc,0x4ac0bc,0x447fa4): continue
        if 0x400000<=v<0x402000 and any(0x312000<=a<0x313400 for a in lit[t]): continue
    P.add(t)
real={0x50cfb8,0x510558,0x522410,0x523244,0x525208,0x5308dc,0x5308e0,0x4ddaa8,0x4ddd48,0x4ddd78,0x4de8b8,0x4de8d8,0x4fa690,0x4fdc4c,0x4fdc74,0x4fdc9c,0x500494,0x54c96c,0x54cbac,0x54cbb4}
text_extra={0x16cc8c,0x34d4e8,0x2dbe4c,0x310140}
badodd={0x4e454d,0x4e4953,0x4e5f45,0x4e5f59,0x4f474f,0x4f4b55,0x53534f,0x544847,0x545345,0x524553,0x542039,0x53015a,0x4fff07,0x570a93,0x5b01a1,0x5b0103,0x5affff,0x5affd3,0x56ff9e,0x5c20bd,0x5a010f,0x560107,0x5b00b6,0x4d2463,0x4f2463,0x4e2463,0x4d009a}
for lo,hi in((RO,ROE),(DA,DE)):
    for a,v,s in look(lo,hi):
        if s=='F': P.add(a)
        elif s in 'tx': 
            if v in text_extra: P.add(a)
        else:
            if v in badodd or v&0xffff==0x2463: continue
            if v&0xffff<0x80 and a not in real: continue
            P.add(a)
# lonely words among others that are no addresses
keep={0x4cf0e4,0x4d4f30,0x4d4f34,0x4d94fc,0x4d9500,0x4df41c,0x521be0,0x522e78,0x5265e8,0x526604,0x52e510,0x535e9c}|real
dropped=[]
for a in sorted(P):
    if a<RO or a in keep: continue
    v=W(a)
    if 0x4ec000<=a<0x4ed300: continue
    if v in FS and v&0xffff<0x100 and a not in(0x5152d4,0x51b0dc,0x525178): dropped.append(a); continue
    if 0x54cc8c<=a<0x558a98: P.discard(a); continue
    def small(b): return b>=RO and 0<W(b)<0x100 and W(b-4)<0x1000
    near=[b for b in range(a-16,a+20,4) if b!=a and b in P]
    stride=any((a-k in P) and (a+k in P) for k in range(20,200,4))
    if v in FS and v&0xffff<0x80 and (W(a-4)>>16<0x100 and W(a+4)>>16<0x100 and 0<W(a-4)>>16 and 0<W(a+4)>>16): dropped.append(a); continue
    if len(near)>=2 or (near and stride) or small(a-4): continue
    w=[W(b) for b in (a-12,a-8,a-4,a+4,a+8,a+12) if RO<=b<DE]
    odd=sum(1 for x in w if x>0xffff and not kind(x) and x<0xffff0000)
    if odd>=2: dropped.append(a)
for a in dropped: P.discard(a)
if __name__=='__main__' and 0:
    print('dropped',len(dropped),[(hex(a),hex(W(a))) for a in dropped if W(a) not in(0x410044,0x380030,0x390030)])
P=sorted(P); print(len(P), __name__=='__main__' and collections.Counter(kind(W(a)) for a in P))
# places as differences, in words: a byte, or 255 and two more
out=bytearray(); last=B-4
for a in P:
    d=(a-last)//4; last=a
    if d<255: out.append(d)
    else:
        while d>=65535: out+=bytes([255,255,255]); d-=65535
        out+=bytes([255,d&255,d>>8])
fix=[]
import re
def F_(name,*a): fix.extend((x,name) for x in a)
F_('LINEAR_LESS',0x2c83fc,0x4bacec,0x4bae4c); F_('LINEAR_FROM',0x4bad94,0x4baed4); F_('LINEAR_TO',0x4bad9c,0x4baedc)
F_('LINEAR_SIZE',0x2c8400,0x4bacf0,0x4bae50); F_('LINEAR_PHYS',0x2c8408,0x4badb4,0x4baef0); F_('VRAM_LESS',0x2c8410,0x4939c0); F_('VRAM_END',0x2c841c); F_('VRAM_PHYS',0x2c8428)
F_('VRAM',0x3284dc); F_('HEAP',0x41612c,0x301fe8,0x302030); F_('SHARED',0x417d08)
for t in lit:
    v=W(t)
    if v in(0x1f180000,0x1f300000,0x1f380000,0x1f2fffff,0x1f5fffff) : F_('VRAM_WORD',t)
    if 0x1ff80000<=v<0x1ff81100: F_('CONFIG_WORD',t)
if __name__=='__main__':
  with open(__import__('os').path.dirname(__import__('os').path.abspath(__file__))+'/../src/table_eur.inc','w') as f:
      f.write('// Places in the European program (revision 1): made by tools/mktab.py. No byte of the program is here.\n')
      f.write('static const Fix kFixes[] = {%s};\n'%', '.join('{0x%06x, %s}'%x for x in sorted(fix)))
      f.write('static const u32 kPlaces = %d;\nstatic const u8 kTable[] = {\n'%len(P))
      for i in range(0,len(out),64): f.write(','.join(map(str,out[i:i+64]))+',\n')
      f.write('};\n')
  print(len(out),len(fix))
