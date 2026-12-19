#!/usr/bin/env bash
# macOS版は利用者側のHomebrewを不要にする。対象は署名済みのDiscordソースに限定。
set -euo pipefail
[[ $(uname -sm) = 'Darwin arm64' ]]
root=$PWD
openssl dgst -sha256 -verify registry/public-key.pem -signature registry/index.json.sig registry/index.json
pin=$(jq -r .packages.hajimu_discord.commit registry/index.json)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
git -C ../jp-discord archive "$pin" | tar -xf - -C "$work"
ssl=$(brew --prefix openssl@3)
opus=$(brew --prefix opus)
sodium=$(brew --prefix libsodium)
cd "$work"
make -B hajimu_discord.hjp HAJIMU_INCLUDE="$root/include" OPENSSL_PREFIX="$ssl" \
  OPENSSL_LDFLAGS="$ssl/lib/libssl.a $ssl/lib/libcrypto.a -framework Security -framework CoreFoundation" \
  OPUS_LDFLAGS="$opus/lib/libopus.a" SODIUM_LDFLAGS="$sodium/lib/libsodium.a"
otool -L hajimu_discord.hjp
if otool -L hajimu_discord.hjp | grep -E '/opt/homebrew|/usr/local'; then exit 1; fi
printf '取り込む "./hajimu_discord.hjp" として 試験\n表示("load-ok")\n' > check.jp
"$root/nihongo" check.jp | grep load-ok
out="$root/build/packages/macos-arm64"
mkdir -p "$out" "$root/registry/licenses"
cp hajimu_discord.hjp "$out/"
jq -n --arg commit "$pin" --arg version "$(jq -r .version hajimu.json)" \
  '{commit:$commit,version:$version,target:"macos-arm64"}' > "$out/hajimu_discord.json"
cp "$ssl/LICENSE.txt" "$root/registry/licenses/openssl.txt"
cp "$opus/COPYING" "$root/registry/licenses/opus.txt"
cp "$sodium/LICENSE" "$root/registry/licenses/libsodium.txt"
