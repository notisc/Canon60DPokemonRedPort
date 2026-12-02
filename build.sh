#!/bin/sh
# Builds gbemu.mo for the Canon 60D 1.1.1 from the reticulatedpines ML tree.
# Needs: arm-none-eabi-gcc (version required by that tree's docs), make, python3, git.
set -e
[ -d magiclantern_simplified ] || git clone --depth 1 https://github.com/reticulatedpines/magiclantern_simplified
rm -rf magiclantern_simplified/modules/gbemu
cp -r gbemu magiclantern_simplified/modules/gbemu
cd magiclantern_simplified/modules/gbemu
make clean >/dev/null 2>&1 || true
make
echo "Built: $(pwd)/build/gbemu.mo   -> copy to the card as ML/MODULES/GBEMU.MO"
