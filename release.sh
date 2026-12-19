#!/bin/bash
# =============================================================================
# はじむ — ローカルビルド + GitHub Release スクリプト
# =============================================================================
# 使い方:
#   ./release.sh v1.3.1          macOS ビルド → タグ → CIでドラフト作成
#   ./release.sh v1.3.1 --win    macOS + Windows クロスコンパイル
#   ./release.sh v1.3.1 --push   ローカルビルドを省略（配布検査は必須）
# =============================================================================
set -euo pipefail

cd "$(dirname "$0")"

# ---------- 引数解析 ----------
VERSION="${1:-}"
CROSS_WIN=false
PUSH_ONLY=false

for arg in "$@"; do
  case "$arg" in
    --win)  CROSS_WIN=true ;;
    --push) PUSH_ONLY=true ;;
  esac
done

if [[ -z "$VERSION" ]]; then
  echo "使い方: ./release.sh <バージョン> [--win] [--push]"
  echo ""
  echo "  <バージョン>   v1.3.1 形式 (v は自動付与)"
  echo "  --win          Windows クロスコンパイルも行う (mingw 必要)"
  echo "  --push         ローカルビルドを省略"
  exit 1
fi

[[ "$VERSION" == v* ]] || VERSION="v$VERSION"

echo "=== はじむ $VERSION リリース ==="

[[ "$VERSION" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || exit 2
if [[ "$(git branch --show-current)" != main || -n "$(git status --porcelain)" ]]; then
  echo "リリース前に main の変更を確認し、必要なファイルをコミットしてください。" >&2
  exit 1
fi
openssl dgst -sha256 -verify registry/public-key.pem -signature registry/index.json.sig registry/index.json
node scripts/package-binaries.cjs --strict
if git rev-parse --verify --quiet "refs/tags/$VERSION" >/dev/null; then
  echo "タグが既に存在します: $VERSION" >&2
  exit 1
fi

# ---------- ビルド ----------
mkdir -p dist

if [[ "$PUSH_ONLY" == false ]]; then
  echo "--- macOS ビルド ---"
  make clean
  make release
  cp nihongo "dist/nihongo-macos"
  echo "  → dist/nihongo-macos"

  if [[ "$CROSS_WIN" == true ]]; then
    if command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
      echo "--- Windows クロスコンパイル ---"
      make windows-installer 2>/dev/null || make windows
      cp win/dist/hajimu.exe dist/ 2>/dev/null || true
      cp win/dist/hajimu_setup.exe dist/ 2>/dev/null || true
      echo "  → dist/hajimu.exe, dist/hajimu_setup.exe"
    else
      echo "⚠ mingw が見つかりません — Windows ビルドをスキップ"
    fi
  fi
fi

# 公開処理は Actions に一本化し、ローカルの dist/ や未コミット変更を送らない。
git tag -a "$VERSION" -m "Release $VERSION" HEAD
git push --atomic origin HEAD:refs/heads/main "refs/tags/$VERSION"
echo "タグを送信しました。Actions の成功後に Release ドラフトを確認してください。"
