#!/usr/bin/env bash
# Supply a local recording. The audio is kept separate from the install package.
set -euo pipefail
input=${1:?Usage: import-mayonaise.sh path-to-audio [ps3-address]}
host=${2:?usage: import-mayonaise.sh <file.wav> <ps3-ip>}
[[ -f "$input" ]] || { echo 'Cannot find audio file' >&2; exit 1; }
temp=$(mktemp)
trap 'rm -f "$temp"' EXIT
ffmpeg -v error -nostdin -y -i "$input" -map 0:a:0 -vn -ar 48000 -ac 2 -c:a pcm_s16be -f s16be "$temp"
[[ -s "$temp" ]]
if [[ $host == --check ]]; then
    echo "Converted $(stat -c%s "$temp") bytes"
    exit
fi
folder=/dev_hdd0/game/ZLUN00001/USRDIR/data/Music
url="ftp://$host$folder"
curl -fsS --ftp-create-dirs --max-time 240 -T "$temp" "$url/Mayonaise.upload"
curl -fsS --max-time 240 "$url/Mayonaise.upload" | cmp "$temp" -
curl -fsS -Q "RNFR $folder/Mayonaise.upload" -Q "RNTO $folder/Mayonaise.s16be" "$url/" >/dev/null
echo 'Verified and installed. Restart ZLuncher to play Mayonaise.'
