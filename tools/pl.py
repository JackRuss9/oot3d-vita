# The mod's payload for one country, as words: out of the zip (MODZIP), its code.ips put on the program (CODE: code.bin, unpacked).
import os,struct,zipfile
def ips(n):
    z=zipfile.ZipFile(os.environ['MODZIP']); c=n.split('_')[0]
    return z.read([x for x in z.namelist() if '/%s/Emulator/'%c in x and x.endswith('exefs/code.ips')][0])
def image(n):
    p=ips(n); d=bytearray(0x600000); c=open(os.environ['CODE'],'rb').read()
    if n[:3]=='EUR': d[:len(c)]=c
    i=5
    while p[i:i+3]!=b'EOF':
        o=int.from_bytes(p[i:i+3],'big'); k=int.from_bytes(p[i+3:i+5],'big'); i+=5
        if k: d[o:o+k]=p[i:i+k]; i+=k
        else: k=int.from_bytes(p[i:i+2],'big'); d[o:o+k]=p[i+2:i+3]*k; i+=3
    return bytes(d)
def w(n,b):
    c=image(n); o=b-0x100000; e=len(c)
    while c[e-1]==0: e-=1
    e=(e+3)&~3
    return list(struct.unpack_from('<%dI'%((e-o)//4),c,o))
