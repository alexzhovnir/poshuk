#!/bin/sh
# Downloads LVGL (sources only) and the fonts into fw/third_party. Run once.
set -e
cd "$(dirname "$0")/../third_party"
if [ ! -d lvgl ]; then
  git clone -q --depth 1 --branch v9.6.0 --filter=blob:none --sparse https://github.com/lvgl/lvgl.git lvgl
  git -C lvgl sparse-checkout set src include
fi
mkdir -p fonts; cd fonts
get() { [ -f "$1" ] || curl -fsSL -o "$1" "https://raw.githubusercontent.com/google/fonts/main/ofl/$2"; }
get Tektur.ttf        'tektur/Tektur%5Bwdth,wght%5D.ttf'
get Tektur-OFL.txt    'tektur/OFL.txt'
get JetBrainsMono.ttf 'jetbrainsmono/JetBrainsMono%5Bwght%5D.ttf'
get JetBrainsMono-OFL.txt 'jetbrainsmono/OFL.txt'
cd ..
# NES emulator nofrendo and Doom engine PrBoom from retro-go (GPL 2), with the free part of Doom
if [ ! -d retro-go/prboom-go ]; then
  git init -q retro-go && cd retro-go
  git remote add origin https://github.com/ducalex/retro-go.git
  git config remote.origin.promisor true && git config remote.origin.partialclonefilter blob:none
  git sparse-checkout set retro-core/components/nofrendo prboom-go
  git fetch -q --depth 1 origin 4ced120669750ca7228fd0414211430c1d923166 && git checkout -q FETCH_HEAD
fi
