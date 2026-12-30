from rl import *; from rl5x import look
def strat(v):
    if not(B<v<B+len(c)): return False
    p=c[v-1-B]; s=c[v-B:v-B+4]; return p==0 and (s[0]==0 or all(x==0 or 9<=x<127 or x>=0x81 for x in s))
if __name__=='__main__':
    for v in (0x46062c,0x460050,0x3a4d0c,0x404a00,0x14fed4,0x26ec00,0x102100,0x4c87e0,0x231f00,0x105824,0x100150): 
        print(hex(v),' ; '.join('%s %s'%(i.mnemonic,i.op_str) for i in md.disasm(c[v-4-B:v+8-B],v-4)))
    for lo,hi in((RO,ROE),(DA,DE)):
        o=[x for x in look(lo,hi) if x[2] in 'dD' and x[1]&0xffff>=0x80]
        odd=[(hex(a),hex(v)) for a,v,s in o if s=='d' and v<DE and not strat(v)]
        print('odd not string',len(odd),odd[:150])
        odd=[(hex(a),hex(v)) for a,v,s in o if s=='d' and v>=DE]; print('odd bss',len(odd),odd[:40])
