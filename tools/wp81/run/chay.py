# chay.py <thu muc build co stage/ va guest/> <groups, hoac all> [giay cho]: dong goi .xap, cai, mo, doc core.log
import sys,os,time,uuid,zipfile,subprocess
sys.dont_write_bytecode=True
T=os.path.expanduser('~/Work/wp8-xap-linux'); sys.path.insert(0,T)
import ipoverusb,sirep,corecon
G='5B0F3C1E-6D0A-4D0F-9A53-0D1D7A7C8111'
d,groups=sys.argv[1:3]; wait=int(sys.argv[3]) if len(sys.argv)>3 else 40
x=os.path.join(d,'Wp81Core.xap')
with zipfile.ZipFile(x,'w',zipfile.ZIP_DEFLATED) as z:
    for top,pre in(('stage',''),('guest','selftest/')):
        for r,_,fs in os.walk(os.path.join(d,top)):
            for f in fs:
                p=os.path.join(r,f); n=pre+os.path.relpath(p,os.path.join(d,top))
                if n!='groups.txt': z.write(p,n)
    z.writestr('groups.txt','' if groups=='all' else groups)
def deploy(m):
    r=subprocess.run([T+'/.venv/bin/python',T+'/wpdeploy.py',m,x],capture_output=True,text=True); print(m,(r.stdout+r.stderr).strip().split('\n')[-2:]); return r.returncode==0
ok=deploy('update') or deploy('install') or deploy('install')
if not ok: sys.exit(1)
t=ipoverusb.Tunnel().start()
try:
    c=corecon.CoreCon(t,sirep.Sirep(t)).start()
    print('launch',c.call(26,uuid.UUID(G).bytes_le,timeout=20)[1].hex())
    end=time.time()+wait; b=b''; same=0
    while time.time()<end:
        time.sleep(3)
        try: n=c.receive_file(f'%FOLDERID_APPID_ISOROOT%\\{{{G}}}\\%LOCL%\\core.log')
        except corecon.CoreConError as e: print(e); continue
        same=same+1 if n==b else 0; b=n
        if b'SELFTEST ENDED' in b or same>=int(os.environ.get("SAME","12")): break
    open(os.path.join(d,'core.log'),'wb').write(b); print('log',len(b),'bytes; ended' if b'SELFTEST ENDED' in b else 'bytes; NOT ended')
finally: t.close()
