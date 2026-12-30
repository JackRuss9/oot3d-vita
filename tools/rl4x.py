from rl import *
def pcrel(t):
    n=0
    for a in lit[t]:
        r=(W(a)>>12)&15
        if (W(a)>>25&7)!=2: continue
        for k in range(1,14):
            w=W(a+4*k)
            if (w&0x0fef0000)==0x008f0000 and (w&15)==r and w>>4&0xff==0: n+=1; break
            if (w&0x0ff00ff0)==0x07900000 and (w>>16&15)==15 and (w&15)==r: n+=1;break
            if (w>>25&7)==2 and w>>20&1 and (w>>12&15)==r and (w>>16&15)==15: break
    return n
if __name__=='__main__':
    p=[(hex(t),hex(W(t)),kind(W(t)),pcrel(t),len(lit[t])) for t in lit if kind(W(t)) and pcrel(t)]
    print(len(p),collections.Counter(x[2] for x in p),[x for x in p if x[3]!=x[4]][:5]); print([x[1] for x in p if x[2]!='text'][:40])
    q=[t for t in sorted(lit) if W(t) in FS and (W(t)&0xffff)<0x340 and W(t)!=0x100000 and not pcrel(t)]
    for t in q:
        a=lit[t][0]; print(hex(W(t)),end=': ')
        for i in md.disasm(c[a-B:a-B+12],a): print('%x %s %s'%(i.address,i.mnemonic,i.op_str), end=';')
        print()
    for v in (0x116904,0x4724e4,0x4b26bc,0x4b8cbc,0x4ac0bc,0x447fa4,0x202bf8): print(hex(v),[hex(W(v+4*i)) for i in range(4)])
