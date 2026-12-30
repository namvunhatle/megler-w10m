import sys,struct,capstone
b=open(sys.argv[1],'rb').read()
sho=0
def dyn():
    n=struct.unpack_from('<H',b,48)[0]; o=struct.unpack_from('<I',b,32)[0]
    S=[struct.unpack_from('<10I',b,o+40*i) for i in range(n)]
    r={}
    for s in S:
        if s[1]==11:
            t=S[s[6]]
            for i in range(s[5]//16):
                x,v,z,info,oth,sec=struct.unpack_from('<IIIBBH',b,s[4]+16*i)
                r[b[t[4]+x:b.index(b'\0',t[4]+x)].decode()]=(v,z,info&15,sec)
    return r
if __name__=='__main__':
    D=dyn(); names={v[0]&~1:k for k,v in D.items() if v[0]}
    for a in sys.argv[2:]:
        at,n,m=a.split(':'); at=int(at,16) if at[0] in '0123456789' else D[at][0]&~1; n=int(n)
        print('==',hex(at),names.get(at,''))
        c=capstone.Cs(capstone.CS_ARCH_ARM,capstone.CS_MODE_THUMB if m=='t' else capstone.CS_MODE_ARM); c.skipdata=True
        for i in c.disasm(b[at:at+n],at):
            t=''
            if i.op_str.startswith('#0x'):
                try: t=names.get(int(i.op_str[1:],16),'')
                except: pass
            print(f'{i.address:x}: {i.bytes.hex():8} {i.mnemonic} {i.op_str} {t}')
