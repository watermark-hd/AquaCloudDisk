#!/bin/bash
# 画面の自動試験（iBook のデスクトップにログインした状態で、iBook 上で実行する）
# 本物の Dropbox・Keychain・利用中のアプリの設定には触れない。画像は /tmp/aq_*.png に残る
#   使い方: tests/ui_test.sh [en|ja]   省略時はシステムの言語
AQLANG=$1
SRC=$(cd "$(dirname "$0")/.." && pwd)
W=/tmp/aq_ui; D=/tmp/aq_e2e
rm -rf $W $D /tmp/aq_*.png; mkdir -p $W $D/dir $D/b $D/out $D/drag
cp -R "$SRC/Makefile" "$SRC/src" "$SRC/vendor" "$SRC/tests" $W/; cd $W
sed -i '' 's/local.watermark-hd.AquaCloudDisk/local.AquaCloudDiskTest/' src/app/Info.plist
# この試験だけで使う CA とサーバー証明書（SHA-1 署名は新しい Python が拒むため、使えれば SHA-256 にする）
MD=; openssl dgst -sha256 </dev/null >/dev/null 2>&1 && MD=-sha256
openssl req $MD -x509 -newkey rsa:2048 -nodes -days 2 -subj "/CN=AquaCloudDisk Test CA" -keyout ca.key -out ca.pem 2>/dev/null
openssl req -newkey rsa:2048 -nodes -subj "/CN=mock" -keyout srv.key -out srv.csr 2>/dev/null
echo "subjectAltName=DNS:api.dropboxapi.com,DNS:content.dropboxapi.com" > ext
openssl x509 -req -in srv.csr -CA ca.pem -CAkey ca.key $MD -CAcreateserial -days 2 -extfile ext -out srv.pem 2>/dev/null
make app UITEST=-DAQC_UI_TEST CACERT=$W/ca.pem 2>&1 | grep -E "warning:|error:|Error|Undefined|^_[A-Z]"
[ -d build/AquaCloudDisk.app ] || { echo "NG: ビルドに失敗"; exit 1; }
echo first > $D/a.txt; echo second > $D/b/a.txt; echo x > $D/b/phase4_test
dd if=/dev/urandom of=$D/big.bin bs=1048576 count=20 2>/dev/null
dd if=/dev/urandom of=$D/cancel.bin bs=1048576 count=40 2>/dev/null
echo '{"lose":"/2/files/delete_v2","times":1}' > faults.json  # 最初の削除だけ応答を失う
python3 tests/mock_dropbox.py 18090 srv.pem srv.key faults.json & M=$!
sleep 4
[ -n "$AQLANG" ] && defaults write local.AquaCloudDiskTest AppleLanguages "($AQLANG)"
# 直接実行するとペーストボードに接続できないため、open でデスクトップ側から起動する
open build/AquaCloudDisk.app
for ((i=0;i<200;i++)); do sleep 1; grep -q "^終了" $D/app.log 2>/dev/null && break; done
sleep 2
P=$(ps axww | grep "[a]q_ui/build/AquaCloudDisk.app/Contents/MacOS" | awk '{print $1}')
[ -n "$P" ] && { kill $P; echo "NG: 終了していない"; }
cat $D/app.log
kill $M
echo "--- 保存されたファイル"; ls -A $D/out
echo "--- ドラッグで保存されたファイル"; ls -A $D/drag; cmp $D/big.bin $D/drag/big.bin && echo "big.bin 一致"
cmp $D/big.bin $D/out/big.bin && echo "big.bin 一致"
cat "$D/out/a.txt" "$D/out/a (1).txt"
defaults delete local.AquaCloudDiskTest 2>/dev/null
cd /; rm -rf $W $D
