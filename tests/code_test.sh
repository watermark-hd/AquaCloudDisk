#!/bin/bash
# 認可コードの受付ページの試験。画面の自動試験から、受付の URL を渡されて実行される
U=$1; B=${U%/*}; C=$HOME/aquacloud-build/deps/curl/bin/curl
code() { "$C" -s -m 8 -o /dev/null -w '%{http_code}' "$@"; }
t() { [ "$2" = "$3" ] && echo "OK $1" || echo "NG $1: $2（期待 $3）"; }
# 何も送らない接続を残したままでも応答できること（ブラウザの先行接続を想定）
exec 3<>/dev/tcp/$(echo "$B" | sed 's#http://##; s#:#/#')
t "ページ表示" "$(code "$U")" 200
t "入力欄がある" "$("$C" -s "$U" | grep -c 'name="code"')" 1
t "入力欄の案内" "$("$C" -s "$U" | grep -c 'placeholder="..')" 1
[ -d /tmp/aq_e2e ] && "$C" -s "$U" > /tmp/aq_page.html
t "Dropboxの認可URLを載せない" "$("$C" -s "$U" | grep -c 'dropbox.com')" 0
t "乱数の無いURL" "$(code "$B/")" 404
t "乱数の違うURL" "$(code -d code=ABC "$B/00000000000000000000000000000000")" 404
t "空のコード" "$(code -d 'code=' "$U")" 400
t "不正な文字" "$(code --data-urlencode 'code=<script>' "$U")" 400
t "途中で切れた%" "$(code -d 'code=%4' "$U")" 400
t "長すぎる要求" "$(code -d "code=$(printf '%09000d' 0)" "$U" | sed 's/000/切断/')" 切断
t "別のメソッド" "$(code -X PUT "$U")" 405
t "空白と改行を除いて受け取る" "$(code --data-urlencode "code= lI0O_-TEST
 43 " "$U")" 200
exec 3>&-
