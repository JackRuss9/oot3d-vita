from rl import *
mt.detail=False
seeds={t for t in blx if B<=t<TE}|{0x101cd0,0x300940,0x100b36,0x1003ee,0x10021c,0x100ba4,0x100200,0x1030c4,0x1002a4,0x1033ae,0x102c62,0x102c48,0x1032bc,0x103444,0x302cac,0x103338,0x10336c,0x10142c,0x1024f0,0x103304,0x30278c,0x103398}
for a in range(0x6b0900,0x6b0b68,4):
    if W(a)&1 and (0x100000<W(a)<0x104000 or 0x300000<W(a)<0x305000): seeds.add(W(a)-1)
W1=lambda a: c[a-B]|c[a+1-B]<<8
seen=set(); tl=collections.defaultdict(list); fun=set(seeds); q=list(seeds); toarm=set(); odd=[]
while q:
    a=q.pop()
    while a not in seen and B<=a<TE:
        i=next(mt.disasm(c[a-B:a-B+4],a),None)
        if i is None: odd.append(hex(a)); break
        seen.add(a); m=i.mnemonic; o=i.op_str
        if m.startswith('ldr') and '[pc' in o:
            t=((a+4)&~3)+(int(o.split('#')[1].rstrip(']'),0) if '#' in o else 0); tl[t].append(a)
        if m in('b','b.w') or (m[0]=='b' and m[1:].split('.')[0] in('eq','ne','hs','lo','mi','pl','vs','vc','hi','ls','ge','lt','gt','le')) or m in('cbz','cbnz'):
            t=int(o.split('#')[1],0); q.append(t)
            if m in('b','b.w'): break
        elif m=='bl': t=int(o[1:],0); fun.add(t); q.append(t)
        elif m=='blx' and o[0]=='#': toarm.add(int(o[1:],0))
        if m.startswith('ldr') and '[pc' in o:
            v=W(t) if t&3==0 else 0
            if v&1 and (0x100000<v<0x104100 or 0x2ff000<v<0x305000): q.append(v-1)
        if m in('bx',) or (m.startswith('pop') and 'pc' in o) or (m=='mov' and o.startswith('pc')): break
        a+=i.size
if __name__=='__main__':
    print(len(seen),len(tl),len(fun),'odd',odd); r=[]
    for a in sorted(seen):
        if r and a-r[-1][1]<=0x40: r[-1][1]=a
        else: r.append([a,a])
    print([(hex(x),hex(y)) for x,y in r]); print([(hex(t),hex(W(t)),kind(W(t))) for t in sorted(tl) if kind(W(t))]); print('to arm',[hex(x) for x in toarm])
