#!/bin/sh
# Puts the latest installers where the owner wants them: "00 INSTALL ASCEND (latest).pkg" (and the
# Windows zip) at the top of this folder, replaced every build; every version kept in releases/.
#   tools/ship-local.sh <Ascend.vst3> <Ascend.component> [Ascend-Windows.zip]
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
V=$(sed -n 's/^project(Skylift VERSION \([0-9.]*\)).*/\1/p' CMakeLists.txt)
mkdir -p releases
sh tools/make-installer.sh "$1" "$2" "releases/Ascend-$V-Mac-Installer.pkg"
rm -f ./"00 INSTALL ASCEND"*
cp "releases/Ascend-$V-Mac-Installer.pkg" "00 INSTALL ASCEND (latest).pkg"
if [ -n "$3" ]; then cp "$3" "releases/Ascend-$V-Windows.zip"; cp "$3" "00 INSTALL ASCEND (latest) Windows.zip"; fi
ls -1 | head -3
