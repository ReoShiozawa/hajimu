#include "environment.h"
#include "gc.h"
#include <assert.h>
#include <stdio.h>
#ifndef _WIN32
#include <unistd.h>
#endif

static GC state;
GC *g_gc = &state;

int main(void) {
#ifndef _WIN32
    /* ロックの再取得が再発した場合、テスト自体が待ち続けないようにする。 */
    alarm(10);
#endif
    gc_init(g_gc);
    Environment *root = env_new(NULL);
    assert(root != NULL);
    Environment *child = env_new(root);
    assert(child != NULL);
    assert(gc_collect(g_gc) == 0);
    assert(g_gc->tracked_count == 2);
    env_release(child);

    Environment *parent = env_new(NULL);
    assert(parent != NULL);
    Value self = value_function(NULL, parent);
    assert(env_define(parent, "self", self, false));
    env_release(parent);
    child = env_new(parent);
    assert(child != NULL);
    /* 子スコープが生きている間は、循環だけを持つ親も参照可能。 */
    assert(gc_collect(g_gc) == 0);
    env_release(child);
    assert(gc_collect(g_gc) == 1);
    for (int i = 0; i < 2000; i++) {
        Environment *cycle = env_new(NULL);
        assert(cycle != NULL);
        Value container = value_dict();
        Value closure = value_function(NULL, cycle);
        assert(dict_set(&container, "closure", closure));
        value_free(&closure);
        assert(env_define(cycle, "container", container, false));
        env_release(cycle);
        gc_worker_enter();
        assert(gc_collect(g_gc) == 0);
        gc_worker_leave();
        assert(gc_collect(g_gc) == 1);
        assert(g_gc->tracked_count == 1);
    }
    env_release(root);
    assert(g_gc->tracked_count == 0);
    assert(gc_collect(g_gc) == 0);
    gc_shutdown(g_gc);
    puts("GC sweep and locking passed");
    return 0;
}
