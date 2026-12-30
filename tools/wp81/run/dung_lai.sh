#!/usr/bin/env bash
# Dung lai thu muc lam viec cua ban port WP8.1 tren may moi (Linux). Chay tu ban clone ~/Work/megler-w10m, nhanh wp81.
# Can: gh (da dang nhap), curl, python3 + Pillow, ~/Work/wp8-xap-linux da ./setup.sh. Bien W: thu muc lam viec khac; APPX: goi W10M da co san.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; W="${W:-$HOME/Work/mi4win10/port81/tmp_megler}"; mkdir -p "$W/w10m_1035" "$W/angle_nuget/vclibs"; cd "$W"
cp "$HERE"/*.py "$HERE"/*.sh .
A=w10m_1035/Megler_0.1.0.1035_ARM.appx
if [ ! -s $A ]; then
  if [ -n "${APPX:-}" ]; then cp "$APPX" $A; else gh release download v0.1.0.1035 -R Computershik73/megler-w10m -p "$(basename $A)" -D w10m_1035; fi
fi
echo "24d1ea5ab6de58b7edf4cc48128ff29c767c17f6de3c0b3faf370e15389b98f5  $A" | sha256sum -c -
python3 -I - $A w10m_1035/ra <<'P'
import os,sys,urllib.parse,zipfile
z=zipfile.ZipFile(sys.argv[1])
for i in z.infolist():
    n=urllib.parse.unquote(i.filename)
    if i.is_dir() or not n.startswith(('android/','demo/')): continue
    assert '..' not in n.split('/'), n
    p=os.path.join(sys.argv[2],n); os.makedirs(os.path.dirname(p),exist_ok=True); open(p,'wb').write(z.read(i))
P
if [ ! -d angle_nuget/v219 ]; then
  curl -sSfL -m 300 -o angle.zip https://api.nuget.org/v3-flatcontainer/angle.windowsstore/2.1.9/angle.windowsstore.2.1.9.nupkg
  python3 -I - angle.zip angle_nuget/v219 <<'P'
import os,sys,zipfile
z=zipfile.ZipFile(sys.argv[1])
for n in ('bin/Phone/ARM/libEGL.dll','bin/Phone/ARM/libGLESv2.dll','LICENSE'):
    p=os.path.join(sys.argv[2],n); os.makedirs(os.path.dirname(p),exist_ok=True); open(p,'wb').write(z.read(n))
P
  rm angle.zip
fi
# ART khong con ma ARM (tools/wp81/art-thumb.*)
[ -x venv/bin/python ] || python3 -m venv venv
venv/bin/pip -q install ziglang capstone setuptools
venv/bin/python -m ziglang cc -target thumb-freestanding-eabi -mcpu=cortex_a9 -c "$HERE/../art-thumb.S" -o w10m_1035/art-thumb.o
mkdir -p w10m_1035/va/android/lib-art
python3 -I "$HERE/../art-thumb.py" w10m_1035/ra/android/lib-art/libart.so w10m_1035/art-thumb.o w10m_1035/va/android/lib-art/libart.so
for f in msvcp120_app.dll msvcr120_app.dll; do [ -s angle_nuget/vclibs/$f ] || echo "THIEU angle_nuget/vclibs/$f: chep tay tu may cu (hoac tu goi VCLibs trong ROM WP8.1)"; done
echo "Xong: $W"
