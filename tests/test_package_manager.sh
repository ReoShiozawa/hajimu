#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
HAJIMU_BIN=${HAJIMU_BIN:-"$ROOT/nihongo"}
WORK=$(mktemp -d "${TMPDIR:-/tmp}/hajimu-package-test.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

mkdir -p "$WORK/source" "$WORK/project"
# 日本語や空白のある作業フォルダでも初期化直後に検証できること。
mkdir "$WORK/はじむ 練習"
(
  cd "$WORK/はじむ 練習"
  "$HAJIMU_BIN" pkg init
  "$HAJIMU_BIN" pkg validate
  jq -e '.name == "my_project"' hajimu.json
)
cat > "$WORK/source/hajimu.json" <<'JSON'
{
  "schema_version": 2,
  "name": "sample_pkg",
  "version": "1.2.3",
  "entry": "main.jp",
  "dependencies": {}
}
JSON
printf '表示("package ok")\n' > "$WORK/source/main.jp"
git -C "$WORK/source" init -q
git -C "$WORK/source" config user.name "Hajimu Test"
git -C "$WORK/source" config user.email "test@hajimu.invalid"
git -C "$WORK/source" add hajimu.json main.jp
git -C "$WORK/source" commit -q -m initial

cat > "$WORK/project/hajimu.json" <<JSON
{
  "schema_version": 2,
  "name": "package_test",
  "version": "1.0.0",
  "entry": "main.jp",
  "dependencies": {
    "sample_pkg": {
      "version": "^1.2.0",
      "source": "$WORK/source"
    }
  }
}
JSON

cd "$WORK/project"
"$HAJIMU_BIN" pkg validate
"$HAJIMU_BIN" pkg install
test -f hajimu.lock
test -f hajimu_packages/sample_pkg/main.jp
"$HAJIMU_BIN" pkg audit
grep -q '"commit"' hajimu.lock

old_commit=$(jq -r '.packages.sample_pkg.commit' hajimu.lock)
sed 's/"1.2.3"/"1.3.0"/' "$WORK/source/hajimu.json" > "$WORK/source/hajimu.json.next"
mv "$WORK/source/hajimu.json.next" "$WORK/source/hajimu.json"
git -C "$WORK/source" add hajimu.json
git -C "$WORK/source" commit -q -m update
"$HAJIMU_BIN" pkg update sample_pkg
"$HAJIMU_BIN" pkg audit
test "$(jq -r '.packages.sample_pkg.version' hajimu.lock)" = "1.3.0"
test "$(jq -r '.packages.sample_pkg.commit' hajimu.lock)" != "$old_commit"

mkdir -p "$WORK/sample_native"
cat > "$WORK/sample_native/hajimu.json" <<'JSON'
{
  "schema_version": 2,
  "name": "sample_native",
  "version": "1.0.0",
  "entry": "sample_native.hjp",
  "build": "printf plugin > sample_native.hjp",
  "dependencies": {}
}
JSON
git -C "$WORK/sample_native" init -q
git -C "$WORK/sample_native" config user.name "Hajimu Test"
git -C "$WORK/sample_native" config user.email "test@hajimu.invalid"
git -C "$WORK/sample_native" add hajimu.json
git -C "$WORK/sample_native" commit -q -m initial

if "$HAJIMU_BIN" pkg add "$WORK/sample_native"; then
  echo "ビルドスクリプトが許可なしで実行されました" >&2
  exit 1
fi
test ! -d hajimu_packages/sample_native
"$HAJIMU_BIN" pkg add "$WORK/sample_native" --allow-scripts
test -f hajimu_packages/sample_native/sample_native.hjp
"$HAJIMU_BIN" pkg audit
mv hajimu_packages/sample_native/sample_native.hjp "$WORK/hidden-plugin"
if "$HAJIMU_BIN" pkg audit; then exit 1; fi
if "$HAJIMU_BIN" pkg install; then exit 1; fi
mv "$WORK/hidden-plugin" hajimu_packages/sample_native/sample_native.hjp

cat > "$WORK/unsafe-entry.json" <<'JSON'
{
  "schema_version": 2,
  "name": "unsafe_entry",
  "version": "1.0.0",
  "entry": "../outside.jp",
  "dependencies": {}
}
JSON
if "$HAJIMU_BIN" pkg validate "$WORK/unsafe-entry.json"; then
  echo "パッケージ外を指すentryが受理されました" >&2
  exit 1
fi

cat > "$WORK/insecure-source.json" <<'JSON'
{
  "schema_version": 2,
  "name": "insecure_source",
  "version": "1.0.0",
  "entry": "main.jp",
  "dependencies": {
    "unsafe_dep": {
      "version": "1.0.0",
      "source": "http://example.invalid/unsafe.git"
    }
  }
}
JSON
if "$HAJIMU_BIN" pkg validate "$WORK/insecure-source.json"; then
  echo "HTTP依存元が受理されました" >&2
  exit 1
fi

if "$HAJIMU_BIN" pkg remove ..; then
  echo "不正なパッケージ名で削除できました" >&2
  exit 1
fi
test -f hajimu.json

mkdir -p "$WORK/symlink-target"
printf 'preserve\n' > "$WORK/symlink-target/sentinel.txt"
ln -s "$WORK/symlink-target" hajimu_packages/symlink_pkg
"$HAJIMU_BIN" pkg remove symlink_pkg
test -f "$WORK/symlink-target/sentinel.txt"
test ! -e hajimu_packages/symlink_pkg

cp hajimu.lock "$WORK/hajimu.lock.safe"
mv hajimu_packages/sample_pkg "$WORK/sample_pkg.installed"
jq --arg payload '$(touch '"$WORK"'/lock-command-executed)' \
  '.packages.sample_pkg.commit = $payload' hajimu.lock > "$WORK/hajimu.lock.tampered"
mv "$WORK/hajimu.lock.tampered" hajimu.lock
if "$HAJIMU_BIN" pkg install; then
  echo "不正なlockコミットが受理されました" >&2
  exit 1
fi
test ! -e "$WORK/lock-command-executed"
mv "$WORK/hajimu.lock.safe" hajimu.lock
mv "$WORK/sample_pkg.installed" hajimu_packages/sample_pkg
"$HAJIMU_BIN" pkg audit

mkdir -p "$WORK/sample_parent"
cat > "$WORK/sample_parent/hajimu.json" <<JSON
{"schema_version":2,"name":"sample_parent","version":"1.0.0","entry":"main.jp","dependencies":{"sample_pkg":{"version":"^1.0.0","source":"$WORK/source"}}}
JSON
printf '表示("parent")\n' > "$WORK/sample_parent/main.jp"
git -C "$WORK/sample_parent" init -q
git -C "$WORK/sample_parent" config user.name "Hajimu Test"
git -C "$WORK/sample_parent" config user.email "test@hajimu.invalid"
git -C "$WORK/sample_parent" add .
git -C "$WORK/sample_parent" commit -q -m initial
"$HAJIMU_BIN" pkg add "$WORK/sample_parent"
"$HAJIMU_BIN" pkg audit
"$HAJIMU_BIN" pkg tree | grep -q '展開済み'
mkdir hajimu_packages/.update-backup-sample_pkg
if "$HAJIMU_BIN" pkg update sample_pkg; then exit 1; fi
rmdir hajimu_packages/.update-backup-sample_pkg
cp hajimu_packages/sample_parent/hajimu.json "$WORK/parent.safe"
jq '.dependencies.sample_pkg.version = "^9.0.0"' "$WORK/parent.safe" > hajimu_packages/sample_parent/hajimu.json
if "$HAJIMU_BIN" パッケージ 依存関係 2>"$WORK/conflict"; then exit 1; fi
grep -q 'sample_parent -> sample_pkg' "$WORK/conflict"
cp hajimu.lock "$WORK/locked"
if "$HAJIMU_BIN" pkg update sample_pkg; then exit 1; fi
cmp "$WORK/locked" hajimu.lock
test -f hajimu_packages/sample_pkg/main.jp
if "$HAJIMU_BIN" pkg audit; then
  echo "推移依存の競合が検出されませんでした" >&2
  exit 1
fi
mv "$WORK/parent.safe" hajimu_packages/sample_parent/hajimu.json
"$HAJIMU_BIN" pkg audit

# 登録コミットは開発ブランチより古くても取得でき、lockだけで復元できる。
mkdir "$WORK/pinned"
cd "$WORK/pinned"
export HAJIMU_REGISTRY="$WORK/catalog.json"
unset HAJIMU_REGISTRY_PUBLIC_KEY
jq -n --arg source "$WORK/source" --arg commit "$old_commit" \
  '{schema_version:1,packages:{sample_pkg:{version:"1.2.3",description:"sample",source:$source,commit:$commit}}}' > "$HAJIMU_REGISTRY"
"$HAJIMU_BIN" pkg --help
"$HAJIMU_BIN" pkg init
"$HAJIMU_BIN" パッケージ 詳細 sample_pkg | grep -q "$old_commit"
if "$HAJIMU_BIN" pkg add sample_pkg --typo; then exit 1; fi
"$HAJIMU_BIN" pkg add sample_pkg
test "$(jq -r '.packages.sample_pkg.commit' hajimu.lock)" = "$old_commit"
jq -e '.dependencies.sample_pkg.source == null' hajimu.json
mv "$HAJIMU_REGISTRY" "$WORK/old.json"
mv hajimu_packages "$WORK/old_packages"
"$HAJIMU_BIN" pkg install
"$HAJIMU_BIN" pkg audit
new_commit=$(git -C "$WORK/source" rev-parse HEAD)
jq --arg commit "$new_commit" '.packages.sample_pkg |= (.version="1.3.0" | .commit=$commit)' \
  "$WORK/old.json" > "$HAJIMU_REGISTRY"
"$HAJIMU_BIN" pkg outdated | grep -q '更新可'
cp hajimu.lock "$WORK/locked"
"$HAJIMU_BIN" pkg update --dry-run sample_pkg | grep -q '1.2.3 -> 1.3.0'
cmp "$WORK/locked" hajimu.lock
"$HAJIMU_BIN" pkg tree | grep -q 'sample_pkg@1.2.3'
jq '.packages.sample_pkg.security_minimum="1.3.0"' "$HAJIMU_REGISTRY" > "$WORK/minimum.json"
mv "$WORK/minimum.json" "$HAJIMU_REGISTRY"
"$HAJIMU_BIN" pkg info sample_pkg | grep -q 'セキュリティ最低版: 1.3.0'
"$HAJIMU_BIN" pkg outdated | grep -q 'セキュリティ更新が必要'
for invalid in 1.3 1.3.0-rc1 1.4.0; do
  jq --arg v "$invalid" '.packages.sample_pkg.security_minimum=$v' "$HAJIMU_REGISTRY" > "$WORK/invalid.json"
  status=0
  HAJIMU_REGISTRY="$WORK/invalid.json" "$HAJIMU_BIN" audit || status=$?
  test "$status" = 2
done
status=0
"$HAJIMU_BIN" audit 2>"$WORK/warning" || status=$?
test "$status" = 1
grep -q '要更新: sample_pkg' "$WORK/warning"
status=0
HAJIMU_REGISTRY="$WORK/missing" "$HAJIMU_BIN" audit || status=$?
test "$status" = 2
"$HAJIMU_BIN" pkg update sample_pkg
"$HAJIMU_BIN" 監査
status=0
jq '.packages.sample_pkg.source="another/project"' "$HAJIMU_REGISTRY" > "$WORK/other.json"
HAJIMU_REGISTRY="$WORK/other.json" "$HAJIMU_BIN" audit || status=$?
test "$status" = 2
test "$(jq -r '.packages.sample_pkg.commit' hajimu.lock)" = "$new_commit"
"$HAJIMU_BIN" パッケージ 更新確認 | grep -q '一致'
jq '.packages.sample_pkg.version="1.4.0"' "$WORK/old.json" > "$HAJIMU_REGISTRY"
if "$HAJIMU_BIN" pkg update sample_pkg; then exit 1; fi
test "$(jq -r '.packages.sample_pkg.commit' hajimu.lock)" = "$new_commit"
"$HAJIMU_BIN" pkg audit

mv hajimu_packages/sample_pkg/main.jp "$WORK/missing.jp"
if "$HAJIMU_BIN" pkg audit; then exit 1; fi
mv "$WORK/missing.jp" hajimu_packages/sample_pkg/main.jp

# 古い成果物が残っていても、ビルドに失敗した版を導入済みにしない。
cd "$WORK/sample_native"
printf 'old' > sample_native.hjp
jq '.build="exit 1"' hajimu.json > next.json
mv next.json hajimu.json
git add sample_native.hjp hajimu.json
git commit -q -m stale
jq -n --arg source "$PWD" --arg commit "$(git rev-parse HEAD)" \
  '{schema_version:1,packages:{sample_native:{version:"1.0.0",distribution:"source",source:$source,commit:$commit}}}' > "$HAJIMU_REGISTRY"
cd "$WORK/pinned"
if "$HAJIMU_BIN" pkg add --allow-scripts sample_native; then exit 1; fi
test ! -d hajimu_packages/sample_native
jq -e '.packages.sample_native == null' hajimu.lock
"$HAJIMU_BIN" pkg audit
echo "Package manager checks passed"
