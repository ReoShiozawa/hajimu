#!/usr/bin/env bash
# 固定済みソースを空のビルド先でコンパイルし、対象OSの本体でロードする。
set -euo pipefail
target=$1
root=$PWD
out="$root/build/packages/$target"
mkdir -p "$out"
openssl dgst -sha256 -verify registry/public-key.pem -signature registry/index.json.sig registry/index.json
runner="$root/nihongo"
filter='true'
if [[ ${REBUILD_MSVCRT:-0} == 1 ]]; then
  test "$target" = windows-x64
  runner="$root/host/hajimu.exe"
  test "$MSYSTEM" = MINGW64
  filter='.key | IN("jp_cel","engine_core","engine_rpg","hajimu_gui","hajimu_web")'
else
  case "$target" in
    windows-x64)
      test "${MSYSTEM:-}" = UCRT64
      make -j3 TARGET=nihongo.exe CFLAGS="-O2 -std=gnu11 -D_WIN32_WINNT=0x0601" LDFLAGS="-lcurl -lws2_32 -lwsock32 -lpthread -lshell32 -lm -static-libgcc -Wl,--stack,16777216"
      ;;
    linux-x64) test "$(uname -sm)" = 'Linux x86_64'; make -j3 ;;
    *) exit 2 ;;
  esac
  # 全件を登録した後はソースの再ビルドではなく、配布するバイト列そのものを検査する。
  filter='(.value.kind != "script" and (.value.targets == null or (.value.targets | index("'$target'") != null)))'
  if jq -e --arg os "$target" '.packages | all(.[] | select(.kind != "script" and (.targets == null or (.targets | index($os) != null))); .[$os] != null)' registry/index.json >/dev/null; then
    exec bash scripts/test-installed-packages.sh "$target"
  fi
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
build_one() (
  set -e
  local name=$1 repo=$2 commit=$3 version=$4
  [[ $name =~ ^[a-zA-Z0-9_]+$ && $repo =~ ^ReoShiozawa/[a-zA-Z0-9_-]+$ && $commit =~ ^[a-f0-9]{40}$ ]] || exit 1
  git init -q "$work/$name"
  cd "$work/$name"
  git fetch -q --depth=1 "https://github.com/$repo.git" "$commit"
  git checkout -q --detach FETCH_HEAD
  test "$(git rev-parse HEAD)" = "$commit"
  jq -e --arg n "$name" --arg v "$version" '.name==$n and .version==$v' hajimu.json
  if [[ -f CMakeLists.txt && $name != hajimu_gui && $name != hajimu_web && $name != hajimu_discord ]]; then
    flags=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DHAJIMU_INCLUDE_DIR="$root/include" -DBUILD_TESTING=OFF)
    if [[ $target = windows-x64 ]]; then
      # ZLIBのincludeを-isystemで先頭に置くとGCCのinclude_nextがstdlib.hを見失う。
      flags+=(-DCMAKE_NO_SYSTEM_FROM_IMPORTED=ON "-DCMAKE_SHARED_LINKER_FLAGS=-static-libgcc -static-libstdc++")
    fi
    cmake -S . -B native "${flags[@]}"
    cmake --build native --target "$name" -j3
    cp "native/$name.hjp" "$out/"
  elif [[ $target = windows-x64 && $name = hajimu_discord ]]; then
    make -B "$name.hjp" HAJIMU_INCLUDE="$root/include" OPENSSL_PREFIX="$MINGW_PREFIX" \
      OPUS_CFLAGS="-I$MINGW_PREFIX/include/opus" OPUS_LDFLAGS="-lopus" \
      SODIUM_CFLAGS="-I$MINGW_PREFIX/include" SODIUM_LDFLAGS="-lsodium"
    cp "$name.hjp" "$out/"
  else
    make -B "$name.hjp" HAJIMU_INCLUDE="$root/include" OPENSSL_PREFIX="${MINGW_PREFIX:-/usr}"
    cp "$name.hjp" "$out/"
  fi
  cd "$out"
  if [[ $target = windows-x64 ]]; then
    objdump -p "$name.hjp" | grep 'DLL Name'
  else
    ldd "$name.hjp"
  fi
  printf '取り込む "./%s.hjp" として 試験\n表示("load-ok")\n' "$name" > check.jp
  "$runner" check.jp | grep -F load-ok
  rm check.jp
  jq -n --arg commit "$commit" --arg version "$version" --arg target "$target" '{commit:$commit,version:$version,target:$target}' > "$name.json"
)
failed=0
while read -r name repo commit version; do
  echo "::group::$name"
  set +e
  build_one "$name" "$repo" "$commit" "$version" </dev/null
  status=$?
  set -e
  echo "::endgroup::"
  if ((status)); then echo "::error::$name build or import failed"; failed=1; fi
done < <(jq -r '.packages|to_entries[]|select('"$filter"')|[.key,.value.source,.value.commit,.value.version]|@tsv' registry/index.json | tr -d '\r')
test "$(find "$out" -name '*.json' | wc -l)" -eq "$(jq '[.packages|to_entries[]|select('"$filter"')]|length' registry/index.json | tr -d '\r')"
exit "$failed"
