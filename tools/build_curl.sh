#!/bin/bash
# libcurl 静的ビルド（Tiger/PPC, OpenSSL 3 静的リンク, 必要機能のみ）
set -e
cd ~/aquacloud-build/src
rm -rf curl-8.24.0 && tar xzf curl-8.24.0.tar.gz && cd curl-8.24.0
# OpenSSL：静的ライブラリ(.a)だけを見せる専用ディレクトリを作る（dylib を誤って拾わないため）
S=$HOME/aquacloud-build/deps/openssl-static
rm -rf $S && mkdir -p $S/lib
ln -s /usr/local/opt/openssl3/include $S/include
ln -s /usr/local/opt/openssl3/lib/libssl.a /usr/local/opt/openssl3/lib/libcrypto.a $S/lib/
O=$S
export PKG_CONFIG=/usr/bin/false
export CC=/usr/bin/gcc-4.0
export CFLAGS="-Os -arch ppc -mmacosx-version-min=10.4"
export LDFLAGS="-mmacosx-version-min=10.4 -Wl,-search_paths_first"
# OpenSSL は .a のみをリンクさせる（dylib を拾わないよう静的ライブラリを直接指定）
export CPPFLAGS="-I$O/include"
date
./configure --prefix=$HOME/aquacloud-build/deps/curl \
  --disable-shared --enable-static \
  --with-openssl=$O --without-ca-bundle --without-ca-path --without-ca-fallback \
  --enable-threaded-resolver --enable-ipv6 \
  --without-zlib --without-brotli --without-zstd --without-libpsl --without-libidn2 \
  --without-nghttp2 --without-nghttp3 --without-ngtcp2 --without-librtmp --without-libssh2 --without-libgsasl \
  --disable-ldap --disable-ldaps --disable-rtsp --disable-dict --disable-telnet --disable-tftp \
  --disable-pop3 --disable-imap --disable-smtp --disable-gopher --disable-mqtt --disable-smb \
  --disable-ftp --disable-file --disable-ipfs --disable-websockets \
  --disable-manual --disable-docs --disable-ntlm --disable-kerberos-auth --disable-negotiate-auth \
  --disable-unix-sockets --disable-alt-svc --disable-headers-api --disable-dependency-tracking
make -j1
make install
date
echo BUILD_OK
