#!/bin/bash
# 配布用ディスクイメージを作る（Mac 側で実行。iBook で最初からビルドし、dist/ に受け取る）
#   使い方: tools/make_dmg.sh [ホスト名]   既定: ibook
# 普段使う ~/aquacloud-build/AquaCloud には触れないため、アプリの使用中でも実行できる
set -e
HOST=${1:-ibook}
cd "$(dirname "$0")/.."
VER=$(sed -n 's/.*CFBundleShortVersionString<\/key><string>\([^<]*\).*/\1/p' src/app/Info.plist)
DMG=AquaCloudDisk-$VER.dmg
mkdir -p dist
TMP=$(mktemp -d -t aqc_rel)
COPYFILE_DISABLE=1 tar czf "$TMP/rel.tgz" Makefile LICENSE src vendor
scp -q "$TMP/rel.tgz" "$HOST":aquacloud-build/rel.tgz
rm -rf "$TMP"
ssh "$HOST" bash -l -s "$DMG" <<'R'
set -e
DMG=$1; W=~/aquacloud-build/release
rm -rf "$W"; mkdir -p "$W/img"; cd "$W"
tar xzmf ../rel.tgz; rm ../rel.tgz
make app >make.log 2>&1 || { tail -20 make.log; exit 1; }
cp -R build/AquaCloudDisk.app src/dist/*.rtf img/
cp LICENSE img/License.txt
ln -s /Applications img/Applications
hdiutil create -quiet -volname AquaCloudDisk -fs HFS+ -srcfolder img -format UDZO "$DMG"
hdiutil verify -quiet "$DMG"
R
scp -q "$HOST:aquacloud-build/release/$DMG" dist/
ls -l "dist/$DMG"
shasum -a 256 "dist/$DMG"
