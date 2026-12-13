#!/bin/bash
# 手元のソースを iBook へ転送してビルドする（Mac 側で実行）
#   使い方: tools/sync_ibook.sh [ホスト名]   既定: ibook
set -e
HOST=${1:-ibook}
cd "$(dirname "$0")/.."
TMP=$(mktemp -t aqc_src).tgz
tar czf "$TMP" Makefile src vendor docs
scp -q "$TMP" "$HOST":aquacloud-build/aqc_src.tgz
rm -f "$TMP"
# tar の m：更新日時を iBook の現在時刻にする。両機の時計がずれていると make が変更を見落とすため
ssh "$HOST" 'bash -lc "cd ~/aquacloud-build && mkdir -p AquaCloud && tar xzmf aqc_src.tgz -C AquaCloud && cd AquaCloud && make all app"'
