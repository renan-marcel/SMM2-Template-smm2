#!/usr/bin/env bash
# PS5 Vulkan Template - build the title into dist/<TITLE_ID>/.
#
#   ps5/tools/build.sh
#
# Configures ps5/ with the payload SDK's CMake toolchain (once), compiles what
# changed, links with RADV and packages the title folder (tools/link-title.sh),
# then lays the assets in (tools/build-assets.py).
#
#   PS5_VULKAN_DIR   the PS5_Vulkan checkout (default ../PS5_Vulkan): the RADV
#                    release archive, the link recipe, the native tool and libc.prx
#
# The payload SDK is this title's own pin of my fork (tools/setup-sdk.sh).
#   PS5_CLANG        the host clang the compiler wrappers drive (default: clang)
#   SMM2_EXEFS_DIR   optional private extracted ExeFS folder (main/sdk/npdm) to package
#   SMM2_ROMFS_DIR   optional private extracted RomFS folder (Pack/...) to package
#
# Copyright (C) 2026 Mihawk
# SPDX-License-Identifier: MIT

set -euo pipefail

ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
root=$(dirname "$ps5")
vulkan=$(cd -- "${PS5_VULKAN_DIR:-$root/../PS5_Vulkan}" && pwd)
sdk=$(bash "$ps5/tools/setup-sdk.sh")
build="$root/build/ps5"
ninja=$(command -v ninja || echo "$HOME/.local/bin/ninja")
export PS5_CLANG=${PS5_CLANG:-$(command -v clang || true)}

mkdir -p "$build"
cmake -S "$ps5" -B "$build" -G Ninja -DCMAKE_MAKE_PROGRAM="$ninja" \
    -DCMAKE_TOOLCHAIN_FILE="$sdk/toolchain/prospero.cmake" \
    -DPS5_VULKAN_DIR="$vulkan" -DSMM2_GAME_ARCHIVE="${SMM2_GAME_ARCHIVE:-}" \
    -DSMM2_RUNTIME_DIR="${SMM2_RUNTIME_DIR:-}" \
    -DSMM2_RUNTIME_OBJECT_DIR="${SMM2_RUNTIME_OBJECT_DIR:-}" \
    -DSMM2_RUNTIME_EXTRA_LIBS="${SMM2_RUNTIME_EXTRA_LIBS:-}" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_VERBOSE_MAKEFILE=OFF > "$build.configure.log" 2>&1 \
    || { cat "$build.configure.log" >&2; exit 1; }
"$ninja" -C "$build" title
python3 "$ps5/tools/build-assets.py" --install "$root/dist/$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$ps5/sce_sys/param.json")"

if [[ -n "${SMM2_EXEFS_DIR:-}" ]]; then
    if [[ ! -s "$SMM2_EXEFS_DIR/main" || ! -s "$SMM2_EXEFS_DIR/sdk" ]]; then
        echo "SMM2_EXEFS_DIR must contain readable main and sdk NSOs" >&2
        exit 1
    fi
    title_id=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$ps5/sce_sys/param.json")
    exefs="$root/dist/$title_id/extracted/exefs"
    mkdir -p "$exefs"
    cp -a "$SMM2_EXEFS_DIR/." "$exefs/"
fi

if [[ -n "${SMM2_ROMFS_DIR:-}" ]]; then
    if [[ ! -s "$SMM2_ROMFS_DIR/Pack/LayoutLocal.pack" ]]; then
        echo "SMM2_ROMFS_DIR must contain the extracted RomFS Pack/LayoutLocal.pack" >&2
        exit 1
    fi
    title_id=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$ps5/sce_sys/param.json")
    romfs="$root/dist/$title_id/extracted/romfs"
    mkdir -p "$romfs"
    cp -a "$SMM2_ROMFS_DIR/." "$romfs/"
fi
