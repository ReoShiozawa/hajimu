const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const assert = require('node:assert/strict');
const { spawnSync } = require('node:child_process');
const root = path.resolve(__dirname, '..');
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hajimu-ownership-'));
const source = `#define _DARWIN_C_SOURCE 1
#include "hajimu_plugin.h"
#ifdef __APPLE__
#include <malloc/malloc.h>
#include <dlfcn.h>
#endif
static Value saved;
static Value inspect(int n, Value *v) { (void)n; (void)v; return hajimu_string("owned"); }
static Value keep(int n, Value *v) { (void)n; saved=v[0]; return hajimu_null(); }
static Value read_saved(int n, Value *v) { (void)n; (void)v; return hajimu_number(saved.array.length); }
static Value bytes(int n, Value *v) {
    (void)n; (void)v;
#ifdef __APPLE__
    /* ASanの隔離領域はリークではないため、生きた割当だけを取得する。 */
    size_t (*allocated)(void)=(size_t (*)(void))dlsym(RTLD_DEFAULT,"__sanitizer_get_current_allocated_bytes");
    if (allocated) return hajimu_number(allocated());
    malloc_statistics_t s={0}; malloc_zone_statistics(NULL,&s); return hajimu_number(s.size_in_use);
#else
    return hajimu_number(0);
#endif
}
HAJIMU_PLUGIN_EXPORT bool hajimu_plugin_borrows_arguments(Value (*fn)(int, Value *)) { return fn==inspect; }
static HajimuPluginFunc functions[]={{"inspect",inspect,1,1},{"keep",keep,1,1},{"read",read_saved,0,0},{"bytes",bytes,0,0}};
HAJIMU_PLUGIN_ABI_EXPORT()
HAJIMU_PLUGIN_EXPORT HajimuPluginInfo *hajimu_plugin_init(void) {
    static HajimuPluginInfo p={"ownership","1.0.0","test","test",functions,4}; return &p;
}
`;
try {
  const cfile = path.join(dir, 'fixture.c');
  const plugin = path.join(dir, 'fixture.hjp');
  const jpfile = path.join(dir, 'test.jp');
  fs.writeFileSync(cfile, source);
  fs.writeFileSync(jpfile, `取り込む "${plugin}" として P
P.keep([1, 2, 3])
変数 基準 = P.bytes()
i を 1 から 2000 繰り返す
    変数 結果 = P.inspect({"nested": range(0, 1024)})
    表明(結果 == "owned", "戻り値が引数の解放で破損しています")
終わり
変数 増加 = P.bytes() - 基準
表明(増加 < 1048576, "解放可能と宣言したプラグイン引数が残っています")
表明(P.read() == 3, "宣言していないAPIの保持引数を解放しています")
表示("plugin argument ownership passed")
`);
  const compile = spawnSync('cc', ['-shared', '-fPIC', '-I' + path.join(root, 'include'), cfile, '-o', plugin], { encoding: 'utf8' });
  assert.equal(compile.status, 0, compile.stderr);
  const run = spawnSync(process.env.HAJIMU_BIN || path.join(root, 'nihongo'), [jpfile], { encoding: 'utf8', timeout: 30000 });
  assert.equal(run.status, 0, `${run.stderr}\n${run.stdout}\n${run.error || ''}`);
  process.stdout.write(run.stdout);
} finally {
  fs.rmSync(dir, { recursive: true, force: true });
}
