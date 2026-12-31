#!/usr/bin/env bash
# 署名済み一覧と公開Gitだけを使う。ビルドスクリプトは許可しない。
set -euo pipefail
root=$PWD
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
unset HAJIMU_ALLOW_SCRIPTS HAJIMU_REGISTRY HAJIMU_REGISTRY_PUBLIC_KEY
export GIT_TERMINAL_PROMPT=0
runner="$root/nihongo"
target=$1
count=0
packages=$(jq -r --arg os "$target" '.packages | to_entries[] | select(.value.targets == null or (.value.targets | index($os) != null)) | .key' "$root/registry/index.json" | tr -d '\r')
while read -r name; do
  [[ $name =~ ^[a-zA-Z0-9_]+$ ]]
  echo "::group::$name"
  mkdir "$work/$name"
  cd "$work/$name"
  "$runner" pkg init
  if [[ $name == hajimu_gui ]]; then
    jq '.dependencies.hajimu_gui={"source":"ReoShiozawa/hajimu_gui","version":">=14.51.0"}' hajimu.json > project.json
    mv project.json hajimu.json
    "$runner" pkg install
    "$runner" pkg update --dry-run hajimu_gui | grep -F "$(jq -r '.packages.hajimu_gui.version' "$root/registry/index.json")"
  else
    "$runner" pkg add "$name"
  fi
  if jq -e --arg name "$name" '.packages[$name].kind == "script"' "$root/registry/index.json" >/dev/null; then
    commit=$(jq -r --arg name "$name" '.packages[$name].commit' "$root/registry/index.json")
    jq -e --arg name "$name" --arg commit "$commit" '.packages[$name].commit == $commit' hajimu.lock
  else
    jq -e --arg name "$name" --arg os "$target" '.packages[$name][$os] | length == 64' hajimu.lock
    test -f "hajimu_packages/$name/hajimu-prebuilt.hjp"
  fi
  printf '取り込む "%s" として 試験\n表示("load-ok")\n' "$name" > check.jp
  "$runner" pkg audit
  "$runner" check.jp | grep load-ok
  mv hajimu_packages first-install
  "$runner" pkg install
  "$runner" pkg audit
  "$runner" check.jp | grep load-ok
  if [[ $target == windows-x64 ]]; then
    printf 'read-only' > "hajimu_packages/$name/読み取り専用.txt"
    attrib.exe +R "$(cygpath -w "$PWD/hajimu_packages/$name/読み取り専用.txt")"
  fi
  "$runner" pkg remove "$name"
  test ! -d "hajimu_packages/$name"
  echo "::endgroup::"
  count=$((count+1))
done <<< "$packages"
test "$count" -eq "$(wc -l <<< "$packages")"
test "$count" -ge 41
echo "$target: $count packages passed"
