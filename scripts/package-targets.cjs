// 既存の登録は3環境を必須とする。未登録のハッシュから対応環境を推測しない。
const platforms = ['macos-arm64','linux-x64','windows-x64'];
function targets(pkg) {
  if (pkg.targets === undefined) return platforms;
  const selected = pkg.targets;
  if (!Array.isArray(selected) || !selected.length || new Set(selected).size !== selected.length ||
      selected.some(os => !platforms.includes(os)) ||
      platforms.some(os => Object.hasOwn(pkg,os) && !selected.includes(os))) {
    throw Error('配布対象の指定が不正です: '+pkg.source);
  }
  return selected;
}
module.exports = {platforms, targets};
