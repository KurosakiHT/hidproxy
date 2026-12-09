#!/bin/sh
# Rebuild the 64-bit hid.dll proxy (fills HID report IDs like Windows) and install it next to spice64.exe.
# Re-run after a wine upgrade so hid_wine.dll matches the new wine.
# Usage: GAMEDIR=/path/to/contents ./build.sh
set -e
cd "$(dirname "$0")"
W=/usr/lib/wine/x86_64-windows
C=${GAMEDIR:?set GAMEDIR to your game contents directory}
{ echo "LIBRARY hid"; echo "EXPORTS"
  for e in $(llvm-readobj --coff-exports $W/hid.dll | sed -n 's/.*Name: //p'); do
    case $e in
      HidP_SetUsageValue|HidP_SetUsages|HidP_UnsetUsages) echo "  $e=proxy_${e#HidP_}";;
      *) echo "  $e=hid_wine.$e";;
    esac
  done; } > hid.def
clang --target=x86_64-pc-windows-msvc -O2 -fno-stack-protector -fno-builtin -c hidproxy.c -o hidproxy.o
lld-link /nologo /dll /noentry /nodefaultlib /def:hid.def /out:hid.dll hidproxy.o $W/libkernel32.a
cp hid.dll "$C/hid.dll"; cp $W/hid.dll "$C/hid_wine.dll"
echo "installed to $C"
