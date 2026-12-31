#!/usr/bin/env bash
# ビルド用MSYS2から、対象プラグインが実際に参照するUCRT64 DLLだけを収集する。
set -euo pipefail
test "$MSYSTEM" = UCRT64
out=runtime
mkdir -p "$out/licenses/runtime"
declare -A seen
collect() {
  local src=$1 name pkg deps dep
  name=$(basename "$src")
  if [[ -n ${seen[${name,,}]:-} ]]; then return; fi
  seen[${name,,}]=1
  if [[ $src == "$MINGW_PREFIX"/bin/* ]]; then
    pkg=$(pacman -Qqo "$src")
    cp "$src" "$out/$name"
    pacman -Q "$pkg" >> "$out/licenses/runtime/packages.txt"
    while read -r license; do
      if [[ -f "$license" ]]; then
        mkdir -p "$out/licenses/runtime/$pkg"
        cp "$license" "$out/licenses/runtime/$pkg/"
      fi
    done < <(pacman -Qlq "$pkg" | grep '/share/licenses/')
  fi
  deps=$(objdump -p "$src" | awk '/DLL Name:/ {print $3}' | tr -d '\r')
  for dep in $deps; do
    if [[ -f "$MINGW_PREFIX/bin/$dep" ]]; then collect "$MINGW_PREFIX/bin/$dep"; fi
  done
}
# libcurl-x64.dll は win/setup_curl.sh の配布物。MSYS2 の libcurl と混ぜない。
collect "$MINGW_PREFIX/bin/libwinpthread-1.dll"
(cd "$out" && find . -type f | sed 's|^\./||' | LC_ALL=C sort) > app-runtime-ucrt.txt
mv app-runtime-ucrt.txt "$out/"
collect "$MINGW_PREFIX/bin/openssl.exe"
# sdl2-compat は SDL3 を実行時にロードするため、PE のインポート表には現れない。
if [[ -f "$MINGW_PREFIX/bin/SDL3.dll" ]]; then collect "$MINGW_PREFIX/bin/SDL3.dll"; fi
while read -r hash; do
  [[ "$hash" =~ ^[a-f0-9]{64}$ ]]
  collect "registry/binaries/$hash.hjp"
done < <(jq -r '.packages[] | select(.kind != "script") | select(.targets == null or (.targets | index("windows-x64") != null)) | .["windows-x64"]' registry/index.json | tr -d '\r')
sort -u -o "$out/licenses/runtime/packages.txt" "$out/licenses/runtime/packages.txt"
ls "$out"
