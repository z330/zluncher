#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
version=$(python3 -c 'import json;print(json.load(open("version.json"))["app_version"])')
pkg=dist/ps3/UP0001-ZLUN00001_00-ZLUNCHERPS300001.pkg
staged=build/ps3/pkgwork/pkg
cmp assets/ps3/ICON0.PNG "$staged/ICON0.PNG"
strings "$staged/PARAM.SFO" | grep -Fx "$(python3 -c 'import sys;a,b,c=sys.argv[1].split(".");print(a.zfill(2)+"."+b+c)' "$version")"
dest="ftp://${1:?usage: upload-launcher.sh <ps3-ip>}/dev_hdd0/packages/ZLuncher-$version.pkg"
curl -fsS --max-time 90 -T "$pkg" "$dest"
curl -fsS --max-time 90 "$dest" | cmp "$pkg" -
echo "Verified $dest"
sha256sum "$pkg"
