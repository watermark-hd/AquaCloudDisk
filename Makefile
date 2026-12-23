# AquaCloudDisk ビルド
#   PowerPC 版：iBook G4 / Mac OS X 10.4 / gcc-4.0 上で実行する（既定）
#   Intel 版  ：MacBook / macOS 10.13 / clang 上で TARGET=intel を付けて実行する
#   make        … CLI 検証ツールをビルド
#   make clean
#
# 依存: ~/aquacloud-build/deps 以下の静的 libcurl と OpenSSL 3（Phase1 手順書参照）

DEPS    ?= $(HOME)/aquacloud-build/deps
CURL    := $(DEPS)/curl
OSSL    := $(DEPS)/openssl-static

TARGET  ?= ppc
ifeq ($(TARGET),intel)
CC      := /usr/bin/clang
ARCH    := -arch x86_64 -mmacosx-version-min=10.13
APPSDK  :=
MINOS   := 10.13
else
CC      := /usr/bin/gcc-4.0
ARCH    := -arch ppc -mmacosx-version-min=10.4
APPSDK  := -isysroot /Developer/SDKs/MacOSX10.4u.sdk
MINOS   := 10.4
endif
CFLAGS  := -std=gnu99 -Os $(ARCH) \
           -Wall -Wextra -Wno-unused-parameter -DCURL_STATICLIB \
           -Isrc/core -Ivendor/cJSON -I$(CURL)/include -I$(OSSL)/include
# -search_paths_first：Tiger の ld は既定で全パスの .dylib を先に探すため、
# システムの古い OpenSSL 0.9.7 を誤って拾わないよう指定する
LDFLAGS := $(ARCH) -Wl,-dead_strip -Wl,-search_paths_first
LIBS    := $(CURL)/lib/libcurl.a $(OSSL)/lib/libssl.a $(OSSL)/lib/libcrypto.a \
           -framework CoreFoundation -framework CoreServices -framework SystemConfiguration -framework Security

CORE    := build/dbx_http.o build/dbx_files.o build/dbx_hash.o build/dbx_transfer.o build/dbx_oauth.o build/token_store.o build/dev_token.o build/cJSON.o

all: build/aqc

build:
	mkdir -p build

build/%.o: src/core/%.c src/core/*.h | build
	$(CC) $(CFLAGS) -c $< -o $@

build/cJSON.o: vendor/cJSON/cJSON.c vendor/cJSON/cJSON.h | build
	$(CC) $(CFLAGS) -w -c $< -o $@

build/aqc.o: src/cli/aqc.c src/core/*.h | build
	$(CC) $(CFLAGS) -c $< -o $@

build/aqc: build/aqc.o $(CORE)
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

# ---- 画面のあるアプリ（make app）。UITEST=-DAQC_UI_TEST を付けると画面確認用 ----
CACERT  ?= /usr/local/etc/openssl@3/cert.pem
APPOBJ  := build/app/AQEntry.o build/app/AQWorker.o build/app/AQLoginPanel.o build/app/AQTransfer.o build/app/code_server.o build/app/AQController.o build/app/main.o
# Cocoa のヘッダは SDK にしか無いため、コンパイル時だけ SDK を指定する（リンク時は付けない）
APPCF    = $(CFLAGS) $(APPSDK) -include src/app/AQCompat.h -Ivendor/qrcodegen $(UITEST)

build/app:
	mkdir -p build/app

build/app/%.o: src/app/%.m src/app/*.h src/core/*.h | build/app
	$(CC) $(APPCF) -c $< -o $@

build/app/code_server.o: src/app/code_server.c src/app/code_server.h | build/app
	$(CC) $(CFLAGS) -c $< -o $@

build/app/qrcodegen.o: vendor/qrcodegen/qrcodegen.c vendor/qrcodegen/qrcodegen.h | build/app
	$(CC) $(CFLAGS) -w -c $< -o $@

app: build build/app $(APPOBJ) build/app/qrcodegen.o $(CORE)
# 作りかけの .app を Finder が見ると、アイコンの無い状態を覚えてしまう。完成してから改名する
	rm -rf build/stage
	mkdir -p build/stage/Contents/MacOS build/stage/Contents/Resources
	$(CC) $(LDFLAGS) $(APPOBJ) build/app/qrcodegen.o $(filter-out build/dev_token.o,$(CORE)) $(LIBS) -framework Cocoa \
	      -o build/stage/Contents/MacOS/AquaCloudDisk
	strip -x build/stage/Contents/MacOS/AquaCloudDisk
	sed 's#<key>LSMinimumSystemVersion</key><string>[^<]*#<key>LSMinimumSystemVersion</key><string>$(MINOS)#' src/app/Info.plist > build/stage/Contents/Info.plist
	printf 'APPL????' > build/stage/Contents/PkgInfo
	cp -R src/app/ja.lproj src/app/en.lproj build/stage/Contents/Resources/
ifeq ($(TARGET),intel)
# 「このアプリについて」の説明文だけ、対象の機種を書き換える
	for l in en ja; do sed 's/PowerPC Mac/Intel Mac/' src/app/$$l.lproj/Credits.rtf > build/stage/Contents/Resources/$$l.lproj/Credits.rtf; done
endif
	cp src/app/AquaCloudDisk.icns build/stage/Contents/Resources/
# ライセンス文書の OpenSSL の版は、実際に組み込んだもの（ヘッダの版）に合わせる
	v=`sed -n 's/^# *define OPENSSL_VERSION_STR "\(.*\)"/\1/p' $(OSSL)/include/openssl/opensslv.h`; \
	if [ -n "$$v" ]; then sed "s/^OpenSSL [0-9.]* - /OpenSSL $$v - /" src/app/Licenses.txt; else cat src/app/Licenses.txt; fi \
	  > build/stage/Contents/Resources/Licenses.txt
	cp -L $(CACERT) build/stage/Contents/Resources/cacert.pem
	rm -rf build/AquaCloudDisk.app
	mv build/stage build/AquaCloudDisk.app

clean:
	rm -rf build

.PHONY: all app clean
