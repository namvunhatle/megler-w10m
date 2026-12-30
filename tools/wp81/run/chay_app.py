# chay_app.py <thu muc core_*> <file .apk> [giay cho]: dong goi loi + ANGLE + mot APK, cai, mo, doc core.log
import sys,os,time,uuid,zipfile,subprocess
sys.dont_write_bytecode=True
T=os.path.expanduser('~/Work/wp8-xap-linux'); sys.path.insert(0,T)
import ipoverusb,sirep,corecon
G='5B0F3C1E-6D0A-4D0F-9A53-0D1D7A7C8111'
H=os.path.dirname(os.path.abspath(__file__))
d,groups=sys.argv[1:3]; wait=int(sys.argv[3]) if len(sys.argv)>3 else 40
x=os.path.join(d,'App.xap')
with zipfile.ZipFile(x,'w',zipfile.ZIP_DEFLATED) as z:
    for r,_,fs in os.walk(d+'/stage'):
        for f in fs:
            p=os.path.join(r,f); n=os.path.relpath(p,d+'/stage')
            if n!='groups.txt': z.write(p,n)
    for f in('v219/bin/Phone/ARM/libEGL.dll','v219/bin/Phone/ARM/libGLESv2.dll','vclibs/msvcp120_app.dll','vclibs/msvcr120_app.dll'): z.write(H+'/angle_nuget/'+f,os.path.basename(f))
    if os.environ.get('JAVA'):   # framework Android cua ban W10M 1035 (khong lay webview va code dung san cua Google)
        for r,_,fs in os.walk(H+'/w10m_1035/ra/android'):
            for f in fs:
                p=os.path.join(r,f); n=os.path.relpath(p,H+'/w10m_1035/ra')
                v=H+'/w10m_1035/va/'+n   # ban da va cho WP8.1 (tools/wp81)
                if not n.startswith(('android/app/','android/ready/')): z.write(v if os.path.exists(v) else p,n)
    if groups!='-': z.write(groups,os.path.basename(groups)); z.writestr('app.txt',os.path.basename(groups))   # '-': mo thu vien (APK trong Downloads)
def deploy(m):
    r=subprocess.run([T+'/.venv/bin/python',T+'/wpdeploy.py',m,x],capture_output=True,text=True); print(time.strftime('%X'),m,(r.stdout+r.stderr).strip().split('\n')[-2:]); return r.returncode==0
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
        if b'APP ENDED' in b: break
    try:
        r=c.receive_file(f'%FOLDERID_APPID_ISOROOT%\\{{{G}}}\\%LOCL%\\picture.raw'); open(os.path.join(d,'picture.raw'),'wb').write(r); print(subprocess.run(['/usr/bin/python3','-I','-c','import sys,struct;from PIL import Image;r=open(sys.argv[1],"rb").read();w,h=struct.unpack_from("<ii",r);Image.frombytes("RGB",(w,h),r[8:],"raw","BGRX").save(sys.argv[1][:-3]+"png")',os.path.join(d,'picture.raw')],capture_output=True,text=True).stderr[-200:]); print('picture.png')
    except Exception as e: print('picture:',e)
    for n in ('screen.log','library.bmp'):
        try: open(os.path.join(d,n),'wb').write(c.receive_file(f'%FOLDERID_APPID_ISOROOT%\\{{{G}}}\\%LOCL%\\{n}'))
        except Exception as e:
            if groups=='-': print(n,e)
    open(os.path.join(d,'app.log'),'wb').write(b); import re; print('\n'.join(l[:330] for l in b.decode('utf-8','replace').split('\n') if not re.match(r'log \d: (cpu:|trace:|ld:)',l))[-7000:])
finally: t.close()
