// 既存の登録は3環境を必須とする。未登録のハッシュから対応環境を推測しない。
const platforms = ['macos-arm64','linux-x64','windows-x64'];
function targets(pkg) {
  // 純はじむはGitの固定コミットから導入する。バイナリの欠落とは区別する。
  if (pkg.kind === 'script') {
    if (!/^[a-f0-9]{40}$/.test(pkg.commit || '') || pkg.distribution || pkg.targets ||
        platforms.some(os => Object.hasOwn(pkg,os))) throw Error('不正なソース登録: '+pkg.source);
    return [];
  }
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
