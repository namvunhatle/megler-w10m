import sys,os
sys.dont_write_bytecode=True
sys.path.insert(0,os.path.expanduser('~/Work/wp8-xap-linux'))
import ipoverusb,sirep,corecon
t=ipoverusb.Tunnel().start()
try:
    c=corecon.CoreCon(t,sirep.Sirep(t)).start()
    b=c.receive_file('%FOLDERID_APPID_ISOROOT%\\{5B0F3C1E-6D0A-4D0F-9A53-0D1D7A7C8111}\\%LOCL%\\'+sys.argv[2]); open(sys.argv[1],'wb').write(b); print(len(b)); print(b.decode('utf8','replace')[-600:])
finally: t.close()
