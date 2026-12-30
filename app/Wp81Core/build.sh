#!/usr/bin/env bash
# Builds Wp81Core.xap with MSVC's ARM32 compiler, in Git Bash on Windows: Megler's core and its tests as tools/build-appx.sh
# compiles them, linked against the names Windows Phone 8.1's own DLLs export (lib/*.def) and nothing else.
#
# The memory functions named ...FromApp came with Windows 10. 8.1 gives an app the plain ones (app/Wp81Probe found that they
# make memory executable), and they take the same arguments, so the compiler is told the old names.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; HERE="$ROOT/app/Wp81Core"; OUT="$ROOT/build/wp81"
for cl in "/c/Program Files/Microsoft Visual Studio/2022/"*/VC/Tools/MSVC/*/bin/Hostx64/arm/cl.exe; do VC="${cl%/bin/Hostx64/arm/cl.exe}"; done
SDK="/c/Program Files (x86)/Windows Kits/10"; V=10.0.22621.0
CL="$VC/bin/Hostx64/arm/cl.exe"; LINK="$VC/bin/Hostx64/arm/link.exe"; LIBTOOL="$VC/bin/Hostx64/arm/lib.exe"
w() { cygpath -w "$1"; }
export INCLUDE="$(w "$VC/include");$(w "$SDK/Include/$V/ucrt");$(w "$SDK/Include/$V/shared");$(w "$SDK/Include/$V/um");$(w "$SDK/Include/$V/winrt");$(w "$SDK/Include/$V/cppwinrt")"
export LIB="$(w "$VC/lib/arm");$(w "$SDK/Lib/$V/ucrt/arm");$(w "$SDK/Lib/$V/um/arm")"
export PATH="$VC/bin/Hostx64/x64:$PATH" VSLANG=1033 MSYS2_ARG_CONV_EXCL="*"
COMMON=(/nologo /c /O2 /MT /utf-8 /FS "/MP$(nproc)" /DWINAPI_FAMILY=WINAPI_FAMILY_APP /DWIN32 /D_WIN32 /D_ARM_ /DUNICODE /D_UNICODE
        /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /D_CRT_NONSTDC_NO_WARNINGS /DNDEBUG
        /DMEGLER_WP81=1 /DVirtualAllocFromApp=VirtualAlloc /DVirtualProtectFromApp=VirtualProtect)
VIEWS=(/DCreateFileMappingFromApp=mg_wp81_create_mapping /DMapViewOfFileFromApp=mg_wp81_map_view)
Z="$ROOT/core/third_party/zlib"
CORE=(/TC /std:c11 /W3 "${VIEWS[@]}" "/I$(w "$Z")" "/I$(w "$ROOT/core/third_party/libxaac")" "/I$(w "$ROOT/core/third_party/libvpx")")

cd "$ROOT"
mkdir -p "$OUT/lib" "$OUT/stage"
# (The build machine's Git Bash has no unzip: Python in its place, for the one call sqlite-fetch.sh makes of it.)
if ! command -v unzip > /dev/null; then
  unzip() { python -c 'import os,sys,zipfile
z = zipfile.ZipFile(sys.argv[1])
for n in sys.argv[3:]: open(os.path.join(sys.argv[2], os.path.basename(n)), "wb").write(z.read(n))' "$(cygpath -w "$4")" "$(cygpath -w "${@: -1}")" "${@:5:$#-6}"; }
  export -f unzip
fi
env -u MSYS2_ARG_CONV_EXCL bash tools/sqlite-fetch.sh
CORE+=(/DMG_HAVE_SQLITE=1 "/I$(w "$ROOT/build/sqlite")")
MEGLER_PYTHON=python bash tools/build-dvm-fixtures.sh

compile() { # <object folder> <flags...> -- <sources...>
  local o="$OUT/obj/$1"; shift
  local flags=() srcs=()
  while [ "$1" != -- ]; do flags+=("$1"); shift; done; shift
  for s in "$@"; do srcs+=("$(w "$s")"); done
  mkdir -p "$o"
  "$CL" "${COMMON[@]}" "${flags[@]}" "/Fo$(w "$o")\\" "${srcs[@]}" > "$o/log.txt" 2>&1 || { grep -E 'error' "$o/log.txt" | head -40; exit 1; }
}
mapfile -t S < <(find "$Z" -maxdepth 1 -name '*.c' ! -name 'gz*.c' | sort); compile zlib /TC /w "/I$(w "$Z")" -- "${S[@]}"
while read -r d; do
  mapfile -t S < <(find "$d" -maxdepth 1 -name '*.c' | sort); r="${d#"$ROOT/core/src"}"; compile "core${r:-/root}" "${CORE[@]}" -- "${S[@]}"
done < <(find "$ROOT/core/src" -name '*.c' -printf '%h\n' | sort -u)
mapfile -t S < <(find "$ROOT/core/tests" -maxdepth 1 -name '*.c' ! -name mg_tests_main.c | sort); compile tests "${CORE[@]}" -- "${S[@]}"
compile app /EHsc /std:c++20 /permissive- /Zc:__cplusplus /bigobj "/I$(w "$ROOT/app/Megler")" "/I$(w "$ROOT/core/include")" -- "$HERE/main.cpp" "$ROOT/app/Megler/player/GfxHost.cpp"
compile wp81 /TC /W3 -- "$HERE/wp81.c"
# The interface: the shell's own files over app/Wp81Xaml (they are built as desktop code, as app/Wp81Ui is).
mkdir -p "$OUT/gen"; python "$(w "$ROOT/tools/strings-gen.py")" "$(w "$OUT/gen/TextData.h")"
UI="$ROOT/app"
compile ui /EHsc /std:c++20 /permissive- /Zc:__cplusplus /bigobj /UWINAPI_FAMILY /D_ARM_WINAPI_PARTITION_DESKTOP_SDK_AVAILABLE=1 \
  "/I$(w "$UI/Wp81Ui")" "/I$(w "$UI/Wp81Xaml")" "/I$(w "$UI/Megler")" "/I$(w "$OUT/gen")" "/I$(w "$ROOT/core/include")" -- \
  "$HERE/Library.cpp" "$UI/Wp81Ui/ShellParts.cpp" "$UI/Wp81Xaml/MiniXaml.cpp" "$UI/Megler/ui/Theme.cpp" "$UI/Megler/shell/Strings.cpp" "$UI/Megler/shell/Text.cpp"
echo "compiled $(find "$OUT/obj" -name '*.obj' | wc -l) objects"

LIBS=()
for d in "$HERE"/lib/*.def; do
  n="$(basename "$d" .def)"; "$LIBTOOL" /nologo /machine:arm "/def:$(w "$d")" "/out:$(w "$OUT/lib/wp_$n.lib")" > /dev/null; LIBS+=("wp_$n.lib")
done
NO=(); for n in kernel32 user32 ole32 oleaut32 advapi32 runtimeobject windowsapp shell32 gdi32 ws2_32 bcrypt iphlpapi d3d11 dxgi d2d1 dwrite; do NO+=("/NODEFAULTLIB:$n.lib"); done
find "$OUT/obj" -name '*.obj' | sort | while read -r o; do printf '"%s"\n' "$(w "$o")"; done > "$OUT/objects.rsp"
"$LINK" /nologo "@$(w "$OUT/objects.rsp")" "/OUT:$(w "$OUT/stage/Wp81Core.exe")" "/MAP:$(w "$OUT/Wp81Core.map")" /OPT:REF /OPT:ICF /INCREMENTAL:NO \
  /APPCONTAINER /SUBSYSTEM:WINDOWS /MACHINE:ARM /DYNAMICBASE /NXCOMPAT /MANIFEST:NO /STACK:0x80000 "/LIBPATH:$(w "$OUT/lib")" "${LIBS[@]}" uuid.lib dxguid.lib windowscodecs.lib "${NO[@]}" > "$OUT/link.txt" 2>&1 || {
    grep -oE 'unresolved external symbol [^ ]+' "$OUT/link.txt" | sort | uniq -c; grep -vE 'LNK2019|LNK2001' "$OUT/link.txt" | head -20; exit 1; }
cp "$HERE/WMAppManifest.xml" "$HERE/groups.txt" "$OUT/stage/"; cp -r "$HERE/Assets" "$OUT/stage/"; cp -r "$UI/Wp81Ui/fonts" "$OUT/stage/"
