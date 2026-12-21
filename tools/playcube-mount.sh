#!/usr/bin/env bash
# Map only ONE previously staged game directory. Pass "unmap" to disconnect.
set -euo pipefail
host=${1:?usage: playcube-mount.sh <ps3-ip>}
api="http://$host"
get() { curl -fsS --max-time 15 "$api$1"; }
if [[ ${2:-} == unmap ]]; then
    get /unmap.ps3/dev_usb007/GCISO >/dev/null
    exit
fi
[[ ${2:-} =~ ^[0-9]+$ ]] || { echo 'Supply host and numeric PlayCube cache folder, or unmap.' >&2; exit 1; }
if curl -fs --max-time 8 "ftp://$host/dev_usb007/" >/dev/null; then
    echo 'USB007 is in use, leaving it untouched.' >&2
    exit 1
fi
dir="/dev_hdd0/game/ZLUN00001/USRDIR/data/PlayCube/$2"
files=$(curl -fsS --max-time 10 "ftp://$host$dir/")
[[ $(grep -Eic '\.(iso|rvz|gcm|gcz|ciso)$' <<<"$files") == 1 ]]
get "/remap_ps3/dev_usb007/GCISO&to=$dir" >/dev/null
get /dev_usb007/GCISO | grep -oE '[1-9][0-9]* Files'
