#!/bin/sh
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=${1:?Pass the path to the macOS Editor.app built with the tinyNeDO package.}
shift
package="$app/Contents/MacOS/Packages/tinynedo"
build="$project/.Build/ClothSDK"
cmake -S "$package" -B "$build" -DCMAKE_BUILD_TYPE=Release -DTINYNEDO_BUILD_METAL=ON -DTINYNEDO_BUILD_VULKAN=OFF
cmake --build "$build" --config Release
cmake --install "$build" --config Release --prefix "$project/Assets"
cp "$package/Source/Metal/tinynedo_metal.h" "$project/Assets/Scripts/"
# The generated project script module links the SDK archive into UserScripts.
export LDFLAGS="-L\"$build\" -ltinynedo_metal -framework Metal -framework Foundation ${LDFLAGS:-}"
exec "$app/Contents/MacOS/Editor" --project "$project" "$@"
