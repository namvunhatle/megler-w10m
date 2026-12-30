import zipfile,io,os,sys,subprocess
z=zipfile.ZipFile('Megler_0.1.0.1035_ARM.appx')
for n in ('PrebuiltGmsCore','MicroGGmsCore','Phonesky','GoogleServicesFramework'):
    p=f'gapps/{n}.apk'
    if not os.path.exists(p): open(p,'wb').write(z.read(f'bitgapps/{n}.apk'))
    a=zipfile.ZipFile(p); L=[i for i in a.infolist() if i.filename.endswith('.so')]
    dex=sum(i.file_size for i in a.infolist() if i.filename.endswith('.dex'))
    print('==',n,'dex MB',dex>>20,'abis',sorted({i.filename.split('/')[1] for i in L}),'libs',len(L))
    for i in L:
        if 'armeabi' not in i.filename: continue
        o=f'gapps/{n}'; os.makedirs(o,exist_ok=True); q=o+'/'+os.path.basename(i.filename); open(q,'wb').write(a.read(i))
