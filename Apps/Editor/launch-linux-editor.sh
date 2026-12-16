#!/bin/sh
set -eu

editor_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
editor="$editor_dir/Editor.bin"

if [ ! -x "$editor" ]; then
	echo "Lucia Engine could not find its native Editor executable: $editor" >&2
	exit 1
fi

export GE_VK_USE_DESCRIPTOR_BUFFER="${GE_VK_USE_DESCRIPTOR_BUFFER:-0}"
export LD_LIBRARY_PATH="$editor_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

if [ -z "${DOTNET_ROOT:-}" ] && [ -d "$editor_dir/Dotnet" ]; then
	export DOTNET_ROOT="$editor_dir/Dotnet"
fi

exec "$editor" "$@"
