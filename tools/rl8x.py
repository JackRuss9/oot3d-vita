from rl import *
# jump tables
T=set()
for a in range(B,TE,4):
    w=W(a)
    if (w&0x0ffff000)==0x079ff000:
        r=w&15; n=None
        for k in range(1,8):
            x=W(a-4*k)
            if (x&0x0ff00000)==0x03500000 and (x>>16&15)==r: n=x&255; break
        t=a+8; m=0
        if n is not None and w>>28==9: n+=1
        assert n is None or w>>28 in (3,9),hex(a)
        while W(t+4*m)>>0 in range(B,TE) and W(t+4*m)&3==0 and m< (n if n is not None else 300): T.add(t+4*m); m+=1
        assert n is None or m==n,(hex(a),n,m)
if __name__=='__main__':
    print(len(T),'table words')
    rest=[a for a in range(B,TE,4) if a not in T and a not in lit and kind(W(a))]
    print(len(rest)); g=[]
    for a in rest:
        if g and a-g[-1][-1]<=8: g[-1].append(a)
        else: g.append([a])
    print(len(g)); print([(hex(x[0]),len(x),hex(W(x[0]))) for x in g][:120])
