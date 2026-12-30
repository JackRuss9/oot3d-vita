from rl import *
# words of ro/data with a value in the program: sure ones and doubtful ones, by neighbourhood
def look(lo,hi):
    out=[]
    for a in range(lo,hi-3,4):
        v=W(a); k=kind(v)
        if not k: continue
        if k=='text': s='F' if v in FS else ('t' if v&3==0 else 'x')
        else: s='D' if v&3==0 else 'd'
        out.append((a,v,s))
    return out
if __name__=='__main__':
    for n,lo,hi in(('ro',RO,ROE),('data',DA,DE)):
        o=look(lo,hi); print(n,collections.Counter(x[2] for x in o))
        # neighbours: how many sure within 32 bytes
        S={a for a,v,s in o if s=='F'}; Dd={a for a,v,s in o if s=='D'}
        for s in 'tDd':
            l=[(hex(a),hex(v)) for a,v,q in o if q==s and not any((a+4*i) in S for i in range(-8,9))]
            print(s,len(l),l[::max(1,len(l)//60)])
