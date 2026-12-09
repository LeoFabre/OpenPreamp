#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Toolchain Pico sans root, hors du depot, sur Debian/Raspberry Pi OS (cmake, ninja, arm-none-eabi,
# pico-sdk). Il faut ~3,5 Go libres PENDANT l'installation (le paquet libstdc++ se deploie sur
# tous les multilibs ARM), ~770 Mo apres, parce qu'on ne garde que celui du RP2040 (v6-m).
set -euo pipefail
PREFIX="${1:-$HOME/.local/opt/pico-toolchain}"
SDK_TAG=2.2.0
mkdir -p "$PREFIX/bin" "$PREFIX/root"
cd "$PREFIX"
[ -x venv/bin/cmake ] || { python3 -m venv venv; venv/bin/pip -q install cmake ninja; }

work="$(mktemp -d "$PREFIX/dl.XXXXXX")"
trap 'rm -rf "$work"' EXIT
(cd "$work" && apt-get download binutils-arm-none-eabi gcc-arm-none-eabi libnewlib-arm-none-eabi \
    libnewlib-dev libstdc++-arm-none-eabi-newlib libstdc++-arm-none-eabi-dev >/dev/null)
for deb in "$work"/*.deb; do dpkg -x "$deb" root; rm -f "$deb"; done

R="$PREFIX/root/usr"
NL="$R/lib/arm-none-eabi/newlib"
L="$NL/thumb/v6-m/nofp"
GT="$(echo "$R"/lib/gcc/arm-none-eabi/*)/thumb"
for d in "$GT"/* "$NL"/thumb/*; do [ "$(basename "$d")" = v6-m ] || rm -rf "$d"; done
rm -rf "$NL/arm" "$(dirname "$GT")/arm"
rm -f "$NL"/*.a

CXXH="$(echo "$R"/include/newlib/c++/*)" # pas de find -name cstdlib : il existe aussi tr1/cstdlib
CFG="$CXXH/arm-none-eabi/thumb/v6-m/nofp"
# Les chemins compiles dans le gcc Debian (/usr) ne sont pas valides ici : enveloppes.
cat > bin/arm-none-eabi-gcc <<W
#!/bin/sh
exec "$R/bin/arm-none-eabi-gcc" -isystem "$R/include/newlib" -B"$L/" -L"$L" "\$@"
W
cat > bin/arm-none-eabi-g++ <<W
#!/bin/sh
exec "$R/bin/arm-none-eabi-g++" -isystem "$CXXH" -isystem "$CFG" -isystem "$CXXH/backward" -isystem "$R/include/newlib" -B"$L/" -L"$L" "\$@"
W
chmod +x bin/arm-none-eabi-gcc bin/arm-none-eabi-g++
for f in "$R"/bin/arm-none-eabi-*; do b="$(basename "$f")"; [ -e "bin/$b" ] || ln -s "$f" "bin/$b"; done

[ -d pico-sdk ] || git clone -q --depth 1 -b "$SDK_TAG" --recurse-submodules --shallow-submodules \
    https://github.com/raspberrypi/pico-sdk.git
echo "Pret. A exporter :"
echo "  export PICO_SDK_PATH=$PREFIX/pico-sdk PICO_TOOLCHAIN_PATH=$PREFIX/bin PATH=$PREFIX/venv/bin:\$PATH"
