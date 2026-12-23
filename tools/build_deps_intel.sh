#!/bin/bash
# Intel 版の依存ライブラリ（OpenSSL 3 と libcurl の静的ライブラリ）を作る
#   MacBook（macOS 10.13、コマンドラインツール）上で実行する。約 30 分
#   ~/aquacloud-build/src に openssl-3.5.10.tar.gz と curl-8.24.0.tar.gz を置いておく
#   （ハッシュ値と署名の確認済みのもの。docs/Phase8.md 参照）
set -e
B=$HOME/aquacloud-build
MIN=-mmacosx-version-min=10.13
OSSL=$B/deps/openssl3
S=$B/deps/openssl-static
mkdir -p $B/deps
cd $B/src
date
rm -rf openssl-3.5.10 && tar xzf openssl-3.5.10.tar.gz && cd openssl-3.5.10
./Configure darwin64-x86_64-cc no-shared no-tests no-docs no-apps \
  --prefix=$OSSL --openssldir=$OSSL/ssl --libdir=lib $MIN >/dev/null
make -j2 >../openssl.log 2>&1
make install_sw >>../openssl.log 2>&1
echo OPENSSL_OK
# libcurl には .a だけを見せる（dylib を誤って拾わないため）
rm -rf $S && mkdir -p $S/lib
ln -s $OSSL/include $S/include
ln -s $OSSL/lib/libssl.a $OSSL/lib/libcrypto.a $S/lib/
cd $B/src
rm -rf curl-8.24.0 && tar xzf curl-8.24.0.tar.gz && cd curl-8.24.0
export PKG_CONFIG=/usr/bin/false CC=/usr/bin/clang
export CFLAGS="-Os -arch x86_64 $MIN" LDFLAGS="$MIN" CPPFLAGS="-I$S/include"
./configure --prefix=$B/deps/curl \
  --disable-shared --enable-static \
  --with-openssl=$S --without-ca-bundle --without-ca-path --without-ca-fallback \
  --enable-threaded-resolver --enable-ipv6 \
  --without-zlib --without-brotli --without-zstd --without-libpsl --without-libidn2 \
  --without-nghttp2 --without-nghttp3 --without-ngtcp2 --without-librtmp --without-libssh2 --without-libgsasl \
  --disable-ldap --disable-ldaps --disable-rtsp --disable-dict --disable-telnet --disable-tftp \
  --disable-pop3 --disable-imap --disable-smtp --disable-gopher --disable-mqtt --disable-smb \
  --disable-ftp --disable-file --disable-ipfs --disable-websockets \
  --disable-manual --disable-docs --disable-ntlm --disable-kerberos-auth --disable-negotiate-auth \
  --disable-unix-sockets --disable-alt-svc --disable-headers-api --disable-dependency-tracking >../curl.log 2>&1
make -j2 >>../curl.log 2>&1
make install >>../curl.log 2>&1
date
echo BUILD_OK
