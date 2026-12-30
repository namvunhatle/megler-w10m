import sys,struct
b=open(sys.argv[1],'rb').read()
if len(b)<4000: sys.exit()
ph=[struct.unpack_from('<8I',b,struct.unpack_from('<I',b,28)[0]+32*i) for i in range(struct.unpack_from('<H',b,44)[0])]
off=lambda v: next((p[1]+v-p[2] for p in ph if p[0]==1 and p[2]<=v<p[2]+p[4]),None)
tg={}
for p in ph:
    if p[0]!=1 or not p[6]&1: continue
    for o in range(p[1],p[1]+p[4]-4,2):
        h,l=struct.unpack_from('<HH',b,o)
        if h&0xf800!=0xf000 or l&0xd001!=0xc000: continue
        s,j1,j2=h>>10&1,l>>13&1,l>>11&1; a=p[2]+o-p[1]
        t=(a+4&~3)+(s<<24|(1-(j1^s))<<23|(1-(j2^s))<<22|(h&0x3ff)<<12|(l&0x7ff)<<1)-(s<<25)
        tg[t]=tg.get(t,0)+1
def isplt(t):
    o=off(t)
    if o is None or o+12>len(b): return None
    w=struct.unpack_from('<3I',b,o)
    return w[0]&0xfffff000==0xe28fc000 and w[2]&0xfffff000==0xe5bcf000 or w[0]&0xfffff000==0xe28fc000
r=[(hex(t),n,b[off(t):off(t)+8].hex()) for t,n in tg.items() if isplt(t) is False and b[off(t)+3]>>4==14]
print(sys.argv[1],'plt callers',sum(1 for t in tg if isplt(t)),'other ARM-looking targets',len(r),r[:14])
