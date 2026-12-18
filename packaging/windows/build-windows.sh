#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Builds CamTune for Windows in an MSYS2 UCRT64 shell and produces
#   dist/CamTune/                          portable folder (camtune.exe + DLLs)
#   dist/CamTune-<ver>-Windows-Portable.zip
#   dist/CamTune-<ver>-Windows-Setup.exe   (if Inno Setup's iscc is available)
#
# Needs: pacman -S --needed mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,
#        qt6-base,libjpeg-turbo,pkgconf} zip

set -eu
cd "$(dirname "$0")/../.."

version=$(sed -n 's/^project(CamTune VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win
ctest --test-dir build-win --output-on-failure

out=dist/CamTune
rm -rf "$out"
mkdir -p "$out"
cp build-win/camtune.exe build-win/camtune-vcam.dll LICENSE "$out/"

deploy=$(command -v windeployqt6 || command -v windeployqt-qt6 || command -v windeployqt)
"$deploy" --release --no-translations --no-system-d3d-compiler --no-opengl-sw "$out/camtune.exe"

# windeployqt copies Qt itself; also copy the MinGW runtime and the libraries
# Qt and CamTune link against (repeat until nothing new is found).
prefix=$(cygpath -m "${MINGW_PREFIX:-/ucrt64}" | tr 'A-Z' 'a-z')
while :; do
    added=0
    for f in $(find "$out" -iname '*.exe' -o -iname '*.dll'); do
        for dep in $(ldd "$f" 2>/dev/null | awk '{print $3}'); do
            case "$(cygpath -m "$dep" | tr 'A-Z' 'a-z')" in
            "$prefix"/*)
                name=$(basename "$dep")
                if [ ! -e "$out/$name" ]; then
                    cp "$dep" "$out/"
                    added=1
                fi
                ;;
            esac
        done
    done
    [ "$added" = 0 ] && break
done

# The filter DLL is loaded into other programs: it must need system DLLs only.
if ldd "$out/camtune-vcam.dll" | grep -qi "$prefix"; then
    echo "camtune-vcam.dll depends on MSYS2 libraries:" >&2
    ldd "$out/camtune-vcam.dll" >&2
    exit 1
fi

(cd dist && rm -f "CamTune-$version-Windows-Portable.zip" && zip -qr "CamTune-$version-Windows-Portable.zip" CamTune)

iscc=""
for c in iscc "/c/Program Files (x86)/Inno Setup 6/ISCC.exe" "/c/Program Files/Inno Setup 6/ISCC.exe"; do
    if command -v "$c" >/dev/null 2>&1; then iscc=$c; break; fi
done
if [ -n "$iscc" ]; then
    # Keep MSYS2 from rewriting the /switches as paths.
    (cd packaging/windows && MSYS2_ARG_CONV_EXCL='*' "$iscc" /Q "/DAppVersion=$version" "/DSourceDir=..\\..\\dist\\CamTune" \
        "/DOutputDir=..\\..\\dist" camtune.iss)
else
    echo "Inno Setup (iscc) not found: skipping the installer." >&2
fi
ls -la dist
