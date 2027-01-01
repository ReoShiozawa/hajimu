# 日本語プログラミング言語 - Makefile

CC = gcc
CFLAGS = -Wall -Wextra -std=gnu11 -g -O2
LDFLAGS = -lm -lcurl -lpthread

# Linux では -ldl が必要（macOS では不要）
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Linux)
    LDFLAGS += -ldl
endif

ifeq ($(UNAME_S),Darwin)
    BLAS_CFLAGS = -DHAJIMU_USE_ACCELERATE -DACCELERATE_NEW_LAPACK
    BLAS_LDFLAGS = -framework Accelerate
else
    BLAS_CFLAGS = -DHAJIMU_USE_CBLAS
    BLAS_LDFLAGS = -lopenblas
endif

# ディレクトリ
SRC_DIR = src
BUILD_DIR = build
EXAMPLES_DIR = examples

# ソースファイル
SOURCES = $(SRC_DIR)/main.c \
          $(SRC_DIR)/app_bundle.c \
          $(SRC_DIR)/format.c \
          $(SRC_DIR)/dev_cli.c \
          $(SRC_DIR)/lexer.c \
          $(SRC_DIR)/ast.c \
          $(SRC_DIR)/parser.c \
          $(SRC_DIR)/value.c \
          $(SRC_DIR)/tensor.c \
          $(SRC_DIR)/environment.c \
          $(SRC_DIR)/gc.c \
          $(SRC_DIR)/evaluator.c \
          $(SRC_DIR)/diag.c \
          $(SRC_DIR)/tooling.c \
          $(SRC_DIR)/debug_protocol.c \
          $(SRC_DIR)/http.c \
          $(SRC_DIR)/json.c \
          $(SRC_DIR)/async.c \
          $(SRC_DIR)/sha256.c \
          $(SRC_DIR)/package.c \
          $(SRC_DIR)/plugin.c \
          $(SRC_DIR)/bytecode.c

WASM_SOURCES = $(SRC_DIR)/wasm_api.c \
          $(SRC_DIR)/lexer.c \
          $(SRC_DIR)/ast.c \
          $(SRC_DIR)/parser.c \
          $(SRC_DIR)/value.c \
          $(SRC_DIR)/tensor.c \
          $(SRC_DIR)/environment.c \
          $(SRC_DIR)/gc.c \
          $(SRC_DIR)/evaluator.c \
          $(SRC_DIR)/diag.c \
          $(SRC_DIR)/tooling.c \
          $(SRC_DIR)/debug_protocol.c \
          $(SRC_DIR)/http_wasm.c \
          $(SRC_DIR)/json.c \
          $(SRC_DIR)/async.c \
          $(SRC_DIR)/sha256.c \
          $(SRC_DIR)/package.c \
          $(SRC_DIR)/plugin.c \
          $(SRC_DIR)/bytecode.c

# オブジェクトファイル
OBJECTS = $(SOURCES:$(SRC_DIR)/%.c=$(BUILD_DIR)/%.o)

# 実行ファイル
TARGET = nihongo

# デフォルトターゲット
APP_HOST = $(dir $(TARGET))hajimu-app-host
all: $(BUILD_DIR) $(TARGET) $(APP_HOST)

$(BUILD_DIR)/app_main.o: $(SRC_DIR)/main.c $(SRC_DIR)/app_bundle.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -DHAJIMU_APP_HOST -c $< -o $@

$(APP_HOST): $(BUILD_DIR)/app_main.o $(filter-out $(BUILD_DIR)/main.o,$(OBJECTS))
	$(CC) $^ -o $@ $(LDFLAGS)

# ビルドディレクトリ作成
$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# リンク
$(TARGET): $(OBJECTS)
	$(CC) $(OBJECTS) -o $(TARGET) $(LDFLAGS)
	@echo "ビルド完了: $(TARGET)"

# コンパイル
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

# 依存関係
$(BUILD_DIR)/main.o: $(SRC_DIR)/main.c $(SRC_DIR)/lexer.h $(SRC_DIR)/parser.h $(SRC_DIR)/evaluator.h
$(BUILD_DIR)/lexer.o: $(SRC_DIR)/lexer.c $(SRC_DIR)/lexer.h
$(BUILD_DIR)/ast.o: $(SRC_DIR)/ast.c $(SRC_DIR)/ast.h $(SRC_DIR)/value.h
$(BUILD_DIR)/parser.o: $(SRC_DIR)/parser.c $(SRC_DIR)/parser.h $(SRC_DIR)/lexer.h $(SRC_DIR)/ast.h
$(BUILD_DIR)/value.o: $(SRC_DIR)/value.c $(SRC_DIR)/value.h
$(BUILD_DIR)/environment.o: $(SRC_DIR)/environment.c $(SRC_DIR)/environment.h $(SRC_DIR)/value.h
$(BUILD_DIR)/gc.o: $(SRC_DIR)/gc.c $(SRC_DIR)/gc.h $(SRC_DIR)/environment.h $(SRC_DIR)/value.h
$(BUILD_DIR)/evaluator.o: $(SRC_DIR)/evaluator.c $(SRC_DIR)/evaluator.h $(SRC_DIR)/ast.h $(SRC_DIR)/environment.h $(SRC_DIR)/http.h $(SRC_DIR)/async.h
$(BUILD_DIR)/diag.o: $(SRC_DIR)/diag.c $(SRC_DIR)/diag.h $(SRC_DIR)/lexer.h
$(BUILD_DIR)/http.o: $(SRC_DIR)/http.c $(SRC_DIR)/http.h $(SRC_DIR)/value.h
$(BUILD_DIR)/json.o: $(SRC_DIR)/json.c $(SRC_DIR)/http.h $(SRC_DIR)/value.h $(SRC_DIR)/array_grow.h
$(BUILD_DIR)/async.o: $(SRC_DIR)/async.c $(SRC_DIR)/async.h $(SRC_DIR)/evaluator.h $(SRC_DIR)/value.h
$(BUILD_DIR)/sha256.o: $(SRC_DIR)/sha256.c $(SRC_DIR)/sha256.h
$(BUILD_DIR)/package.o: $(SRC_DIR)/package.c $(SRC_DIR)/package.h $(SRC_DIR)/package_runtime.h $(SRC_DIR)/package_runtime.inc $(SRC_DIR)/sha256.h
$(BUILD_DIR)/plugin.o: $(SRC_DIR)/plugin.c $(SRC_DIR)/plugin.h $(SRC_DIR)/value.h
$(BUILD_DIR)/bytecode.o: $(SRC_DIR)/bytecode.c $(SRC_DIR)/bytecode.h
$(BUILD_DIR)/main.o: $(SRC_DIR)/package.h
$(BUILD_DIR)/main.o $(BUILD_DIR)/dev_cli.o: $(SRC_DIR)/dev_cli.h
$(BUILD_DIR)/dev_cli.o $(BUILD_DIR)/format.o: $(SRC_DIR)/tooling.h $(SRC_DIR)/lexer.h
$(BUILD_DIR)/tooling.o: $(SRC_DIR)/tooling.h $(SRC_DIR)/diag.h $(SRC_DIR)/ast.h $(SRC_DIR)/evaluator.h
$(BUILD_DIR)/debug_protocol.o: $(SRC_DIR)/debug_protocol.h $(SRC_DIR)/evaluator.h $(SRC_DIR)/environment.h
$(BUILD_DIR)/package.o: $(SRC_DIR)/registry_key.h
$(BUILD_DIR)/plugin.o: include/hajimu_abi.h
$(BUILD_DIR)/evaluator.o: $(SRC_DIR)/package.h $(SRC_DIR)/plugin.h $(SRC_DIR)/bytecode.h

# 実行
run: $(TARGET)
	./$(TARGET)

# サンプル実行
hello: $(TARGET)
	./$(TARGET) $(EXAMPLES_DIR)/hello.jp

factorial: $(TARGET)
	./$(TARGET) $(EXAMPLES_DIR)/factorial.jp

fibonacci: $(TARGET)
	./$(TARGET) $(EXAMPLES_DIR)/fibonacci.jp

# テスト
tests/lib_math.hjp: tests/lib_math.jp $(TARGET)
	./$(TARGET) build tests/lib_math.jp tests/lib_math.hjp

.PHONY: test-runtime
test-runtime: $(TARGET)
	$(CC) $(CFLAGS) -Isrc tests/runtime_regression.c $(filter-out $(BUILD_DIR)/main.o $(BUILD_DIR)/async.o,$(OBJECTS)) -o $(BUILD_DIR)/runtime_regression $(LDFLAGS)
	$(BUILD_DIR)/runtime_regression
	python3 tests/runtime_limits.py

test: $(TARGET) tests/lib_math.hjp test-gc-sweep test-ast-memory test-runtime
	@echo "テスト実行中..."
	@status=0; \
	for file in tests/*.jp; do \
		echo "テスト: $$file"; \
		./$(TARGET) $$file || status=$$?; \
	done; \
	exit $$status

.PHONY: test-gc-sweep
test-gc-sweep: | $(BUILD_DIR)
	$(CC) $(CFLAGS) -I$(SRC_DIR) tests/test_gc_sweep.c $(SRC_DIR)/gc.c $(SRC_DIR)/environment.c $(SRC_DIR)/value.c -o $(BUILD_DIR)/test-gc-sweep -lm -lpthread
	$(BUILD_DIR)/test-gc-sweep

.PHONY: test-ast-memory
test-ast-memory: | $(BUILD_DIR)
	$(CC) $(CFLAGS) -I$(SRC_DIR) tests/test_ast_memory.c $(SRC_DIR)/parser.c $(SRC_DIR)/lexer.c $(SRC_DIR)/ast.c $(SRC_DIR)/diag.c -o $(BUILD_DIR)/test-ast-memory -lm
	$(BUILD_DIR)/test-ast-memory

# デュアルモード統合テスト（バイトコード含む）
test-dual: $(TARGET)
	@echo "=== デュアルモードシステム統合テスト ==="
	@echo "--- スクリプトパッケージテスト ---"
	./$(TARGET) tests/test_dual_mode.jp
	@echo ""
	@echo "--- バイトコード構築 ---"
	./$(TARGET) 構築 tests/lib_math.jp
	@echo ""
	@echo "--- バイトコードインポートテスト ---"
	./$(TARGET) tests/test_bytecode_import.jp
	@echo ""
	@echo "--- ネイティブプラグイン後方互換テスト ---"
	./$(TARGET) examples/test_plugin.jp
	@echo ""
	@echo "=== 全テスト完了 ==="

test-sha256: $(BUILD_DIR)
	$(CC) $(CFLAGS) -I$(SRC_DIR) tests/test_sha256.c $(SRC_DIR)/sha256.c -o $(BUILD_DIR)/test_sha256
	$(BUILD_DIR)/test_sha256

test-package: $(TARGET) test-sha256
	HAJIMU_BIN="$(CURDIR)/$(TARGET)" sh tests/test_package_manager.sh

.PHONY: generate-api
generate-api: $(TARGET)
	node scripts/generate-api.cjs

test-tooling: $(TARGET) $(APP_HOST)
	node scripts/generate-api.cjs --check
	node tests/offline-sbom.test.cjs
	node tests/tooling.test.cjs
	node tests/developer_cli.test.cjs
	node tests/publish.test.cjs
	node tests/profile_json.test.cjs

test-conformance: $(TARGET) test-json test-checked-numeric
	node tests/conformance/equivalence.test.cjs

.PHONY: test-json
test-json: $(TARGET)
	node tests/json.test.cjs
	node tests/json_strict.test.cjs
	node tests/json_deterministic.test.cjs

.PHONY: test-checked-numeric
test-checked-numeric: $(TARGET)
	node tests/numeric_checked.test.cjs

test-abi: $(TARGET) test-registry
	node tests/plugin_abi.test.cjs
	node tests/plugin_ownership.test.cjs

.PHONY: test-utf8 fuzz-smoke test-registry test-distribution

test-distribution:
	node tests/distribution.test.cjs

test-registry: $(TARGET)
	node tests/registry_signature.test.cjs

test: test-utf8

test-utf8: $(BUILD_DIR)
	$(CC) $(CFLAGS) -Isrc tests/test_utf8.c src/lexer.c src/diag.c -o $(BUILD_DIR)/test-utf8
	$(BUILD_DIR)/test-utf8

fuzz-parser: $(BUILD_DIR)
	clang -std=gnu11 -g -O1 -fsanitize=fuzzer,address,undefined -Isrc tests/fuzz_parser.c $(filter-out $(SRC_DIR)/main.c,$(SOURCES)) -o $(BUILD_DIR)/fuzz-parser $(LDFLAGS)

fuzz-smoke: $(BUILD_DIR)
	clang -std=gnu11 -g -O1 -fsanitize=address,undefined -Isrc tests/fuzz_parser.c tests/fuzz_driver.c $(filter-out $(SRC_DIR)/main.c,$(SOURCES)) -o $(BUILD_DIR)/fuzz-smoke $(LDFLAGS)
	ASAN_OPTIONS=detect_leaks=0 $(BUILD_DIR)/fuzz-smoke

embed: $(BUILD_DIR)
	$(CC) $(CFLAGS) -fPIC -shared $(filter-out $(SRC_DIR)/main.c,$(SOURCES)) $(SRC_DIR)/embed.c -o $(BUILD_DIR)/libhajimu$(if $(filter Darwin,$(UNAME_S)),.dylib,.so) $(LDFLAGS)

test-embed: embed
	$(CC) -Iinclude tests/test_embed.c -L$(BUILD_DIR) -lhajimu -lpthread -Wl,-rpath,$(CURDIR)/$(BUILD_DIR) -o $(BUILD_DIR)/test-embed
	$(BUILD_DIR)/test-embed
	PYTHONDONTWRITEBYTECODE=1 PYTHONPATH=bindings/python python3 tests/test_embed.py $(BUILD_DIR)/libhajimu$(if $(filter Darwin,$(UNAME_S)),.dylib,.so)

# ベンチマーク
bench: $(TARGET)
	@echo "ベンチマーク実行中..."
	@for file in benchmarks/*.jp; do \
		echo "ベンチ: $$file"; \
		/usr/bin/time -p ./$(TARGET) $$file; \
	done

# クリーンアップ
clean:
	rm -rf $(BUILD_DIR) $(TARGET) $(APP_HOST)
	@echo "クリーンアップ完了"

# デバッグビルド
debug: CFLAGS += -DDEBUG -g3
debug: clean all

# リリースビルド
release: CFLAGS += -O3 -DNDEBUG
release: clean all

# BLAS/Accelerate を使った行列積高速化ビルド
linalg-blas: CFLAGS += $(BLAS_CFLAGS)
linalg-blas: LDFLAGS += $(BLAS_LDFLAGS)
linalg-blas: clean all

# 再ビルド
rebuild: clean all

# ヘルプ
help:
	@echo "使用可能なターゲット:"
	@echo "  all               - ビルド（デフォルト）"
	@echo "  run               - REPL起動"
	@echo "  hello             - Hello Worldサンプル実行"
	@echo "  test              - テスト実行"
	@echo "  bench             - benchmarks/*.jp を /usr/bin/time 付きで実行"
	@echo "  clean             - クリーンアップ"
	@echo "  debug             - デバッグビルド"
	@echo "  release           - リリースビルド"
	@echo "  linalg-blas       - BLAS/Accelerate 連携で matmul を高速化してビルド"
	@echo "  windows           - Windows向けクロスコンパイル (hajimu.exe)"
	@echo "  windows-installer - Windows インストーラー .exe を生成 (NSIS必要)"
	@echo "  install           - /usr/local/bin/hajimu にインストール (sudo)"
	@echo "  uninstall         - アンインストール (sudo)"
	@echo "  help              - このヘルプを表示"

# =============================================================================
# Windows クロスコンパイル (macOS/Linux ホストから MinGW-w64 を使用)
# =============================================================================

WIN_CC      = x86_64-w64-mingw32-gcc
WIN_CFLAGS  = -Wall -Wextra -std=c11 -O2 -D_WIN32_WINNT=0x0601
WIN_BUILD   = win/build
WIN_DIST    = win/dist
WIN_TARGET  = $(WIN_DIST)/hajimu.exe

# Windows 向けソースは同じ SOURCES を使用
WIN_OBJECTS = $(SOURCES:$(SRC_DIR)/%.c=$(WIN_BUILD)/%.o)

# curl for Windows のパス (win/build_win.sh でセットアップ)
WIN_CURL_DIR = win/curl-win64
WIN_CFLAGS  += -I$(WIN_CURL_DIR)/include
WIN_LDFLAGS  = -L$(WIN_CURL_DIR)/lib -lcurl -lws2_32 -lwsock32 -lpthread -lshell32 -lm

windows: win/curl-win64 $(WIN_BUILD) $(WIN_DIST) $(WIN_TARGET)
	@echo "Windows ビルド完了: $(WIN_TARGET)"
	@echo "同梱 DLL を $(WIN_DIST)/ にコピー中..."
	@bash win/copy_dlls.sh "$(WIN_DIST)" "$(WIN_CURL_DIR)"

$(WIN_BUILD):
	mkdir -p $(WIN_BUILD)

$(WIN_DIST):
	mkdir -p $(WIN_DIST)

$(WIN_TARGET): $(WIN_OBJECTS) | $(WIN_DIST)
	$(WIN_CC) $(WIN_OBJECTS) -o $@ $(WIN_LDFLAGS) -static-libgcc -static-libstdc++
	@echo "リンク完了: $@"

$(WIN_BUILD)/%.o: $(SRC_DIR)/%.c win/setup_curl.sh $(wildcard src/*.h include/*.h) | $(WIN_BUILD) win/curl-win64
	$(WIN_CC) $(WIN_CFLAGS) -c $< -o $@

# curl for Windows を自動取得
.PHONY: win/curl-win64
win/curl-win64:
	@echo "curl for Windows をダウンロード中..."
	bash win/setup_curl.sh

# NSIS インストーラー生成
windows-installer: windows
	@command -v makensis >/dev/null 2>&1 || \
	  { echo "NSISが必要です: brew install nsis"; exit 1; }
	makensis -NOCD win/installer.nsi
	@echo "インストーラー生成完了: win/dist/hajimu_setup.exe"

# Windows ビルド成果物をクリーン
clean-windows:
	rm -rf $(WIN_BUILD) $(WIN_DIST)
	@echo "Windows ビルドをクリーンアップ完了"

# =============================================================================
# WebAssembly ビルド (jp-edu 連携用)
# =============================================================================

EMCC ?= emcc
WASM_OUT_DIR ?= ../jp-edu/public
WASM_TARGET_JS = $(WASM_OUT_DIR)/hajimu_wasm.js
WASM_TARGET_WASM = $(WASM_OUT_DIR)/hajimu_wasm.wasm
WASM_CFLAGS = -Wall -Wextra -std=gnu11 -O3 -DHAJIMU_WASM=1
WASM_LDFLAGS = -lm \
	-sMODULARIZE=1 \
	-sEXPORT_ES6=1 \
	-sEXPORT_NAME=createHajimuRuntimeModule \
	-sENVIRONMENT=web \
	-sALLOW_MEMORY_GROWTH=1 \
	-sEXIT_RUNTIME=0 \
	-sEXPORTED_FUNCTIONS='["_hajimu_run_source","_hajimu_run_source_utf8","_hajimu_wasm_utf8_abi_version","_hajimu_version","_malloc","_free"]' \
	-sEXPORTED_RUNTIME_METHODS='["ccall","UTF8ToString","HEAPU8"]'

wasm: $(WASM_OUT_DIR) $(WASM_TARGET_JS)
	@echo "WebAssembly ビルド完了: $(WASM_TARGET_JS) $(WASM_TARGET_WASM)"

$(WASM_OUT_DIR):
	mkdir -p $(WASM_OUT_DIR)

$(WASM_TARGET_JS): $(WASM_SOURCES) $(SRC_DIR)/source_bytes.h
	$(EMCC) $(WASM_CFLAGS) $(WASM_SOURCES) -o $@ $(WASM_LDFLAGS)

clean-wasm:
	rm -f $(WASM_TARGET_JS) $(WASM_TARGET_WASM)
	@echo "WebAssembly ビルドをクリーンアップ完了"

# インストール先
PREFIX      ?= /usr/local
BIN_DIR      = $(PREFIX)/bin
INCLUDE_DIR  = $(PREFIX)/include/hajimu
SHARE_DIR    = $(PREFIX)/share/hajimu

# インストール (sudo make install)
install: $(TARGET) $(APP_HOST)
	@echo "インストール中 → $(BIN_DIR)/hajimu"
	@mkdir -p $(BIN_DIR)
	cp $(TARGET) $(BIN_DIR)/hajimu
	cp $(APP_HOST) $(BIN_DIR)/hajimu-app-host
	@echo "ヘッダーをインストール中 → $(INCLUDE_DIR)/"
	@mkdir -p $(INCLUDE_DIR)
	cp include/hajimu_plugin.h include/hajimu_abi.h include/hajimu_embed.h $(INCLUDE_DIR)/
	@echo "パッケージ仕様をインストール中 → $(SHARE_DIR)/"
	@mkdir -p $(SHARE_DIR)/registry $(SHARE_DIR)/schemas
	cp LICENSE $(SHARE_DIR)/
	cp registry/index.json registry/index.json.sig registry/public-key.pem $(SHARE_DIR)/registry/
	@mkdir -p $(SHARE_DIR)/registry/binaries
	cp registry/binaries/*.hjp $(SHARE_DIR)/registry/binaries/
	@mkdir -p $(SHARE_DIR)/registry/licenses
	cp registry/licenses/*.txt $(SHARE_DIR)/registry/licenses/
	cp schemas/*.json $(SHARE_DIR)/schemas/
	@mkdir -p $(SHARE_DIR)/tools
	cp tools/*.cjs tools/api.json $(SHARE_DIR)/tools/
	@echo "インストール完了"

# アンインストール (sudo make uninstall)
uninstall:
	rm -f $(BIN_DIR)/hajimu
	rm -f $(BIN_DIR)/hajimu-app-host
	rm -rf $(INCLUDE_DIR)
	rm -rf $(SHARE_DIR)
	@echo "アンインストール完了"

.PHONY: all run hello factorial fibonacci test test-dual test-sha256 test-package test-tooling test-conformance test-abi test-embed embed fuzz-parser bench clean debug release linalg-blas rebuild help \
        install uninstall windows windows-installer clean-windows wasm clean-wasm

# CAD等で使う文書交換と、評価済み配列レシーバの所有権移譲の契約。
# HAJIMU_LEGACY_BIN, HAJIMU_WASM_JS は検証済みの実バイナリを任意で指定する。
.PHONY: test-typed-document-contract
test-typed-document-contract: $(TARGET)
	HAJIMU_BIN="$(abspath $(TARGET))" node tests/typed_document_contract.test.cjs
	HAJIMU_BIN="$(abspath $(TARGET))" node tests/owned_index_integration.test.cjs
	HAJIMU_BIN="$(abspath $(TARGET))" node tests/typed_abi_contract.test.cjs
