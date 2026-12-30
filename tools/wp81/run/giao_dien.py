# giao_dien.py <thu muc ui_*> <auto|tay> [giay cho]: dong goi app giao dien (Wp81Ui), cai, mo, doc screen.log; auto: lay ca anh shot0..3.bmp
import sys,os,time,uuid,zipfile,subprocess
sys.dont_write_bytecode=True
T=os.path.expanduser('~/Work/wp8-xap-linux'); sys.path.insert(0,T)
import ipoverusb,sirep,corecon
H=os.path.dirname(os.path.abspath(__file__)); G=os.environ.get('GUID','5B0F3C1E-6D0A-4D0F-9A53-0D1D7A7C8123')
d,mode=sys.argv[1:3]; wait=int(sys.argv[3]) if len(sys.argv)>3 else 12
x=os.path.join(d,'Wp81Ui.xap'); A=H+'/angle_nuget/'
with zipfile.ZipFile(x,'w',zipfile.ZIP_DEFLATED) as z:
    for r,_,fs in os.walk(d+'/stage'):
        for f in fs:
            p=os.path.join(r,f); n=os.path.relpath(p,d+'/stage'); b=open(p,'rb').read()
            z.writestr(n,b.replace(b'5b0f3c1e-6d0a-4d0f-9a53-0d1d7a7c8123',G.lower().encode()) if n=='WMAppManifest.xml' else b)
    if mode=='auto': z.writestr('auto.txt','1')
def deploy(m):
    r=subprocess.run([T+'/.venv/bin/python',T+'/wpdeploy.py',m,x],capture_output=True,text=True); print(m,(r.stdout+r.stderr).strip().split('\n')[-2:],flush=True); return r.returncode==0
if 'NOINSTALL' not in os.environ and not(deploy('update') or deploy('install')): sys.exit(1)
t=ipoverusb.Tunnel().start()
try:
    c=corecon.CoreCon(t,sirep.Sirep(t)).start()
    print('launch',c.call(26,uuid.UUID(G).bytes_le,timeout=20)[1].hex(),flush=True)
    time.sleep(wait)
    for i in range(5):
        try: b=c.receive_file(f'%FOLDERID_APPID_ISOROOT%\\{{{G}}}\\%LOCL%\\screen.log'); break
        except corecon.CoreConError as e: print(e); time.sleep(2); b=b''
    open(os.path.join(d,mode+'.log'),'wb').write(b); print(b.decode('utf-8','replace'))
    if mode=='auto':
        for i in range(4):
            try: open(f'{d}/shot{i}.bmp','wb').write(c.receive_file(f'%FOLDERID_APPID_ISOROOT%\\{{{G}}}\\%LOCL%\\shot{i}.bmp')); print('shot',i)
            except Exception as e: print('shot',i,e)
finally: t.close()
