# AquaCloudDisk ビルド（iBook G4 / Mac OS X 10.4 / gcc-4.0 上で実行する）
#   make        … CLI 検証ツールをビルド
#   make clean
#
# 依存: ~/aquacloud-build/deps 以下の静的 libcurl と OpenSSL 3（Phase1 手順書参照）

DEPS    ?= $(HOME)/aquacloud-build/deps
CURL    := $(DEPS)/curl
OSSL    := $(DEPS)/openssl-static

CC      := /usr/bin/gcc-4.0
CFLAGS  := -std=gnu99 -Os -arch ppc -mmacosx-version-min=10.4 \
           -Wall -Wextra -Wno-unused-parameter -DCURL_STATICLIB \
           -Isrc/core -Ivendor/cJSON -I$(CURL)/include -I$(OSSL)/include
# -search_paths_first：Tiger の ld は既定で全パスの .dylib を先に探すため、
# システムの古い OpenSSL 0.9.7 を誤って拾わないよう指定する
LDFLAGS := -arch ppc -mmacosx-version-min=10.4 -Wl,-dead_strip -Wl,-search_paths_first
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
APPCF    = $(CFLAGS) -isysroot /Developer/SDKs/MacOSX10.4u.sdk -Ivendor/qrcodegen $(UITEST)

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
	cp src/app/Info.plist build/stage/Contents/
	printf 'APPL????' > build/stage/Contents/PkgInfo
	cp -R src/app/ja.lproj src/app/en.lproj build/stage/Contents/Resources/
	cp src/app/AquaCloudDisk.icns src/app/Licenses.txt build/stage/Contents/Resources/
	cp -L $(CACERT) build/stage/Contents/Resources/cacert.pem
	rm -rf build/AquaCloudDisk.app
	mv build/stage build/AquaCloudDisk.app

clean:
	rm -rf build

.PHONY: all app clean
