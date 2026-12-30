# anh.py <thu muc ui_*>: doi shot*.bmp sang png va ghep thanh tat_ca.png
import sys,os
from PIL import Image
d=sys.argv[1]; ims=[]
for i in range(9):
    f=f'{d}/shot{i}.bmp'
    if os.path.exists(f) and os.path.getsize(f)>100: ims.append(Image.open(f).convert('RGB')); print(i,ims[-1].size)
if ims:
    h=1000; ims=[m.resize((m.width*h//m.height,h),Image.LANCZOS) for m in ims]
    o=Image.new('RGB',(sum(m.width+10 for m in ims),h),'red'); x=0
    for m in ims: o.paste(m,(x,0)); x+=m.width+10
    o.save(d+'/tat_ca.png')
