#!/bin/bash
# 配布用ディスクイメージを作る（Mac 側で実行。iBook で最初からビルドし、dist/ に受け取る）
#   使い方: tools/make_dmg.sh [ホスト名] [ppc|intel]   既定: ibook ppc
#   Intel 版: tools/make_dmg.sh mb intel（MacBook / macOS 10.13 でビルドし、AquaCloudDisk-版-intel.dmg を作る）
# 普段使う ~/aquacloud-build/AquaCloud には触れないため、アプリの使用中でも実行できる
set -e
HOST=${1:-ibook}
TARGET=${2:-ppc}
cd "$(dirname "$0")/.."
VER=$(sed -n 's/.*CFBundleShortVersionString<\/key><string>\([^<]*\).*/\1/p' src/app/Info.plist)
DMG=AquaCloudDisk-$VER.dmg
[ "$TARGET" = intel ] && DMG=AquaCloudDisk-$VER-intel.dmg
mkdir -p dist
TMP=$(mktemp -d -t aqc_rel)
COPYFILE_DISABLE=1 tar czf "$TMP/rel.tgz" Makefile LICENSE src vendor
scp -q "$TMP/rel.tgz" "$HOST":aquacloud-build/rel.tgz
rm -rf "$TMP"
ssh "$HOST" bash -l -s "$DMG" "$TARGET" <<'R'
set -e
DMG=$1; TARGET=$2; W=~/aquacloud-build/release
rm -rf "$W"; mkdir -p "$W/img"; cd "$W"
tar xzmf ../rel.tgz; rm ../rel.tgz
if [ "$TARGET" = intel ]; then
    # 証明書は 0.3 の配布物と同じものを ~/aquacloud-build/cacert.pem に置いておく
    make app TARGET=intel CACERT=$HOME/aquacloud-build/cacert.pem >make.log 2>&1 || { tail -20 make.log; exit 1; }
    cp -R build/AquaCloudDisk.app src/dist/intel/*.rtf img/
else
    make app >make.log 2>&1 || { tail -20 make.log; exit 1; }
    cp -R build/AquaCloudDisk.app src/dist/*.rtf img/
fi
cp LICENSE img/License.txt
ln -s /Applications img/Applications
hdiutil create -quiet -volname AquaCloudDisk -fs HFS+ -srcfolder img -format UDZO "$DMG"
hdiutil verify -quiet "$DMG"
R
scp -q "$HOST:aquacloud-build/release/$DMG" dist/
ls -l "dist/$DMG"
shasum -a 256 "dist/$DMG"
