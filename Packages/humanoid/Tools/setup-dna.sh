#!/bin/bash
# Build only on the licensed workstation. Never stage this library into a package.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
dest="$HOME/Library/Application Support/Lucia/Humanoid"
mkdir -p "$dest"
exec >"$dest/setup.log" 2>&1
work=$(mktemp -d "$dest/build.XXXXXX")
trap 'rm -rf "$work"' EXIT
export work
cd "$1/Source/RigLogicLib"
test -f Public/dna/BinaryStreamReader.h
find Private/riglogic Private/dna Private/pma Private/status Private/trio -name '*.cpp' -print0 |
    xargs -0 -P 6 -n 1 /bin/bash -c '/usr/bin/c++ -DRL_BUILD_WITH_XYZ_ROTATION_ORDER -std=c++20 -O2 -IPrivate -IPublic -c "$0" -o "$work/$(echo "$0" | tr / _).o"'
cp "$here/FaceProvider.cpp.in" "$work/Provider.cpp"
/usr/bin/c++ -DRL_BUILD_WITH_XYZ_ROTATION_ORDER -std=c++20 -O2 -fvisibility=hidden -I"$here/../Native" -IPublic -dynamiclib \
    "$work/Provider.cpp" "$work"/*.o -Wl,-exported_symbol,_LuciaReadDnaV1,-exported_symbol,_LuciaWriteDnaV1,-exported_symbol,_LuciaRefitDnaV1,-exported_symbol,_LuciaCreatePlayerV1,-exported_symbol,_LuciaDestroyPlayerV1,-exported_symbol,_LuciaPosePlayerV1 \
    -o "$work/FaceDNA.dylib"
mv "$work/FaceDNA.dylib" "$dest/FaceDNA.dylib"
