#include "gc.h"
#include "environment.h"
#include "value.h"
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>

// 非同期タスクの detached 評価器も同じ GC リストを使うため、
// 追跡リストの追加・削除・収集はプロセス全体で直列化する。
static pthread_mutex_t g_gc_mutex = PTHREAD_MUTEX_INITIALIZER;

typedef void (*ClosureVisitor)(Environment *env, void *ctx);

static void gc_untrack_locked(GC *gc, Environment *env);

static bool gc_is_tracked(GC *gc, Environment *env) {
    (void)gc;
    if (env == NULL) return false;
    return env->gc_node.gc_tracked;
}

static void gc_visit_value_closures(Value *v, ClosureVisitor visitor, void *ctx) {
    if (v == NULL || visitor == NULL) return;

    switch (v->type) {
        case VALUE_FUNCTION:
            if (v->function.closure != NULL) {
                visitor(v->function.closure, ctx);
            }
            break;
        case VALUE_ARRAY:
            for (int i = 0; i < v->array.length; i++) {
                gc_visit_value_closures(&v->array.elements[i], visitor, ctx);
            }
            break;
        case VALUE_DICT:
            for (int i = 0; i < v->dict.length; i++) {
                gc_visit_value_closures(&v->dict.values[i], visitor, ctx);
            }
            break;
        case VALUE_INSTANCE:
            if (v->instance.class_ref != NULL) {
                gc_visit_value_closures(v->instance.class_ref, visitor, ctx);
            }
            for (int i = 0; i < v->instance.field_count; i++) {
                gc_visit_value_closures(&v->instance.fields[i], visitor, ctx);
            }
            break;
        case VALUE_CLASS:
            if (v->class_value.parent != NULL) {
                gc_visit_value_closures(v->class_value.parent, visitor, ctx);
            }
            break;
        case VALUE_GENERATOR:
            if (v->generator.state != NULL) {
                for (int i = 0; i < v->generator.state->length; i++) {
                    gc_visit_value_closures(&v->generator.state->values[i], visitor, ctx);
                }
            }
            break;
        default:
            break;
    }
}

static void gc_clear_function_closures(Value *v) {
    if (v == NULL) return;

    switch (v->type) {
        case VALUE_FUNCTION:
            v->function.closure = NULL;
            break;
        case VALUE_ARRAY:
            for (int i = 0; i < v->array.length; i++) {
                gc_clear_function_closures(&v->array.elements[i]);
            }
            break;
        case VALUE_DICT:
            for (int i = 0; i < v->dict.length; i++) {
                gc_clear_function_closures(&v->dict.values[i]);
            }
            break;
        case VALUE_INSTANCE:
            if (v->instance.class_ref != NULL) {
                gc_clear_function_closures(v->instance.class_ref);
            }
            for (int i = 0; i < v->instance.field_count; i++) {
                gc_clear_function_closures(&v->instance.fields[i]);
            }
            break;
        case VALUE_CLASS:
            if (v->class_value.parent != NULL) {
                gc_clear_function_closures(v->class_value.parent);
            }
            break;
        case VALUE_GENERATOR:
            if (v->generator.state != NULL) {
                for (int i = 0; i < v->generator.state->length; i++) {
                    gc_clear_function_closures(&v->generator.state->values[i]);
                }
            }
            break;
        default:
            break;
    }
}

static void gc_update_refs(GC *gc) {
    for (GCNode *node = gc->head.gc_next; node != &gc->head; node = node->gc_next) {
        Environment *env = (Environment *)node;
        node->gc_refs = env->ref_count;
        node->gc_marked = false;
    }
}

static void gc_subtract_closure(Environment *closure, void *ctx) {
    GC *gc = (GC *)ctx;
    if (!gc_is_tracked(gc, closure)) return;
    closure->gc_node.gc_refs--;
}

static void gc_subtract_internal_refs(GC *gc) {
    for (GCNode *node = gc->head.gc_next; node != &gc->head; node = node->gc_next) {
        Environment *env = (Environment *)node;

        // parentはenv_newでretainしていない借用参照なので減算しない。

        for (int i = 0; i < ENV_HASH_SIZE; i++) {
            EnvEntry *entry = env->table[i];
            while (entry != NULL) {
                gc_visit_value_closures(&entry->value, gc_subtract_closure, gc);
                entry = entry->next;
            }
        }
    }
}

static void gc_mark_env(GC *gc, Environment *env);

static void gc_mark_closure(Environment *closure, void *ctx) {
    GC *gc = (GC *)ctx;
    gc_mark_env(gc, closure);
}

static void gc_mark_env(GC *gc, Environment *env) {
    if (!gc_is_tracked(gc, env)) return;
    if (env->gc_node.gc_marked) return;

    env->gc_node.gc_marked = true;
    if (env->parent != NULL) gc_mark_env(gc, env->parent);
    for (int i = 0; i < ENV_HASH_SIZE; i++) {
        EnvEntry *entry = env->table[i];
        while (entry != NULL) {
            gc_visit_value_closures(&entry->value, gc_mark_closure, gc);
            entry = entry->next;
        }
    }
}

static void gc_mark_reachable(GC *gc) {
    for (GCNode *node = gc->head.gc_next; node != &gc->head; node = node->gc_next) {
        Environment *env = (Environment *)node;
        if (env->gc_node.gc_refs > 0) {
            gc_mark_env(gc, env);
        }
    }
}

static int gc_sweep(GC *gc) {
    if (gc->tracked_count <= 0) return 0;

    Environment **unreachable = malloc(sizeof(Environment *) * (size_t)gc->tracked_count);
    if (unreachable == NULL) return 0;

    int unreachable_count = 0;
    for (GCNode *node = gc->head.gc_next; node != &gc->head; node = node->gc_next) {
        Environment *env = (Environment *)node;
        if (!env->gc_node.gc_marked) {
            unreachable[unreachable_count++] = env;
        }
    }

    for (int i = 0; i < unreachable_count; i++) {
        Environment *env = unreachable[i];
        /* 収集中は既にGCロックを保持しているため、再取得しない。 */
        gc_untrack_locked(gc, env);

        for (int j = 0; j < ENV_HASH_SIZE; j++) {
            EnvEntry *entry = env->table[j];
            while (entry != NULL) {
                EnvEntry *next = entry->next;
                free(entry->name);
                gc_clear_function_closures(&entry->value);
                value_free(&entry->value);
                free(entry);
                entry = next;
            }
        }
        free(env);
    }

    free(unreachable);
    return unreachable_count;
}

void gc_init(GC *gc) {
    if (gc == NULL) return;

    pthread_mutex_lock(&g_gc_mutex);
    gc->head.gc_next = &gc->head;
    gc->head.gc_prev = &gc->head;
    gc->head.gc_refs = 0;
    gc->head.gc_marked = false;
    gc->tracked_count = 0;
    gc->threshold = 128;
    gc->collections = 0;
    gc->collected = 0;
    gc->environments_tracked=0;gc->peak_tracked=0;
    pthread_mutex_unlock(&g_gc_mutex);
}

void gc_shutdown(GC *gc) {
    if (gc == NULL) return;

    pthread_mutex_lock(&g_gc_mutex);

    // 残存する追跡中Environmentを全て解放
    GCNode *node = gc->head.gc_next;
    while (node != &gc->head) {
        Environment *env = (Environment *)node;
        node = node->gc_next;

        // リストから外す
        env->gc_node.gc_prev->gc_next = env->gc_node.gc_next;
        env->gc_node.gc_next->gc_prev = env->gc_node.gc_prev;
        env->gc_node.gc_next = NULL;
        env->gc_node.gc_prev = NULL;
        env->gc_node.gc_tracked = false;

        // エントリを解放
        for (int j = 0; j < ENV_HASH_SIZE; j++) {
            EnvEntry *entry = env->table[j];
            while (entry != NULL) {
                EnvEntry *next = entry->next;
                free(entry->name);
                gc_clear_function_closures(&entry->value);
                value_free(&entry->value);
                free(entry);
                entry = next;
            }
        }
        free(env);
    }

    gc->head.gc_next = &gc->head;
    gc->head.gc_prev = &gc->head;
    gc->tracked_count = 0;
    pthread_mutex_unlock(&g_gc_mutex);
}

void gc_track(GC *gc, Environment *env) {
    if (gc == NULL || env == NULL) return;

    pthread_mutex_lock(&g_gc_mutex);
    if (gc_is_tracked(gc, env)) {
        pthread_mutex_unlock(&g_gc_mutex);
        return;
    }

    GCNode *node = &env->gc_node;
    node->gc_next = gc->head.gc_next;
    node->gc_prev = &gc->head;
    gc->head.gc_next->gc_prev = node;
    gc->head.gc_next = node;
    node->gc_refs = 0;
    node->gc_marked = false;
    node->gc_tracked = true;
    gc->tracked_count++;
    gc->environments_tracked++;
    if (gc->tracked_count>gc->peak_tracked) gc->peak_tracked=gc->tracked_count;
    pthread_mutex_unlock(&g_gc_mutex);
}

static void gc_untrack_locked(GC *gc, Environment *env) {
    if (!gc_is_tracked(gc, env)) return;

    GCNode *node = &env->gc_node;
    node->gc_prev->gc_next = node->gc_next;
    node->gc_next->gc_prev = node->gc_prev;
    node->gc_next = NULL;
    node->gc_prev = NULL;
    node->gc_refs = 0;
    node->gc_marked = false;
    node->gc_tracked = false;
    if (gc->tracked_count > 0) {
        gc->tracked_count--;
    }
}

void gc_untrack(GC *gc, Environment *env) {
    if (gc == NULL || env == NULL) return;

    pthread_mutex_lock(&g_gc_mutex);
    gc_untrack_locked(gc, env);
    pthread_mutex_unlock(&g_gc_mutex);
}

// ワーカーが環境を更新している間は追跡のみ行い、走査・回収は後の安全な時点に回す。
static unsigned active_workers;

void gc_worker_enter(void) {
    pthread_mutex_lock(&g_gc_mutex);
    active_workers++;
    pthread_mutex_unlock(&g_gc_mutex);
}

void gc_worker_leave(void) {
    pthread_mutex_lock(&g_gc_mutex);
    active_workers--;
    pthread_mutex_unlock(&g_gc_mutex);
}

static int collect(GC *gc, bool automatic) {
    if (gc == NULL) return 0;

    pthread_mutex_lock(&g_gc_mutex);
    if (active_workers || gc->tracked_count <= 0 ||
        (automatic && gc->tracked_count <= gc->threshold)) {
        pthread_mutex_unlock(&g_gc_mutex);
        return 0;
    }

    gc_update_refs(gc);
    gc_subtract_internal_refs(gc);
    gc_mark_reachable(gc);

    int collected = gc_sweep(gc);
    gc->collections++;
    gc->collected += collected;
    pthread_mutex_unlock(&g_gc_mutex);
    return collected;
}

int gc_collect(GC *gc) { return collect(gc, false); }
void gc_collect_if_needed(GC *gc) { collect(gc, true); }

void gc_stats(GC *gc) {
    if (gc == NULL) return;

    pthread_mutex_lock(&g_gc_mutex);
    printf("[GC] tracked=%d threshold=%d collections=%d collected=%d\n",
           gc->tracked_count, gc->threshold, gc->collections, gc->collected);
    pthread_mutex_unlock(&g_gc_mutex);
}


GCProfile gc_profile_snapshot(GC *gc) {
    GCProfile result={0};
    if (!gc) return result;
    pthread_mutex_lock(&g_gc_mutex);
    result=(GCProfile){gc->tracked_count,gc->peak_tracked,gc->collections,gc->collected,gc->environments_tracked};
    pthread_mutex_unlock(&g_gc_mutex);
    return result;
}
