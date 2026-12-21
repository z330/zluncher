#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
font=DejaVu-Sans-Bold
convert assets/ps3/Z.png -resize 320x176^ -gravity center -extent 320x176 PNG32:assets/ps3/ICON0.PNG
convert -size 1920x1080 gradient:'#071226-#12445a' -fill none -stroke '#18556b' -strokewidth 3 \
 -draw 'circle 1620,950 900,950 circle 1620,950 840,950 circle 1620,950 780,950 circle 1620,950 720,950' \
 -stroke none -fill '#58ebcb' -draw 'polygon 1410,370 1800,370 1530,700 1800,700 1800,785 1340,785 1610,455 1410,455' PNG24:assets/ps3/PIC1.PNG
