#!/bin/bash
# Turn amnesia.elf into a signed SELF and an installable PKG (no game data inside).
set -e
HERE=$(cd $(dirname $0) && pwd)
export PS3DEV=${PS3DEV:-/usr/local/ps3dev}; export PSL1GHT=${PSL1GHT:-$PS3DEV}
export PATH=$PS3DEV/bin:$PS3DEV/ppu/bin:$PATH
OUT=${OUT:-$HOME/ps3out}; B=$OUT/build/amnesia
TITLE="Amnesia: The Dark Descent (HPL2 port)"
APPID=AMNE00001
CONTENTID=UP0001-${APPID}_00-0000000000000000
cd $B; rm -rf pkg stripped.elf
ppu-strip amnesia.elf -o stripped.elf
sprxlinker stripped.elf
make_self stripped.elf amnesia.self
fself stripped.elf amnesia.fake.self
mkdir -p pkg/USRDIR
# xmb/ICON0.PNG was drawn for this port. For your own use, tools/make_xmb_art.py
# can make art from your copy of the game (never commit or share that).
XMB=${XMB_ART:-$OUT/xmb}
if [ -f $XMB/ICON0.PNG ]; then cp $XMB/ICON0.PNG pkg/ICON0.PNG; else cp $HERE/xmb/ICON0.PNG pkg/ICON0.PNG; fi
if [ -f $XMB/PIC1.PNG ]; then cp $XMB/PIC1.PNG pkg/PIC1.PNG; fi
make_self_npdrm stripped.elf pkg/USRDIR/EBOOT.BIN $CONTENTID > /dev/null
sfo --title "$TITLE" --appid "$APPID" -f $PS3DEV/bin/sfo.xml pkg/PARAM.SFO
pkg --contentid $CONTENTID pkg/ amnesia-ps3.pkg > /dev/null
cp amnesia-ps3.pkg amnesia-ps3.gnpdrm.pkg; package_finalize amnesia-ps3.gnpdrm.pkg
ls -la amnesia.elf stripped.elf amnesia.self amnesia-ps3.pkg amnesia-ps3.gnpdrm.pkg
