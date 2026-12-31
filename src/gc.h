#ifndef GC_H
#define GC_H

#include <stdbool.h>
#include <stdint.h>

struct Environment;

typedef struct GCNode {
    struct GCNode *gc_next;
    struct GCNode *gc_prev;
    int gc_refs;
    bool gc_marked;
    bool gc_tracked;    // GCリストに登録済みかどうか
} GCNode;

typedef struct GC {
    GCNode head;
    int tracked_count;
    int threshold;
    int collections;
    int collected;
    uint64_t environments_tracked;
    int peak_tracked;
} GC;

typedef struct {
    int tracked, peak_tracked, collections, collected;
    uint64_t environments_tracked;
} GCProfile;
extern GC *g_gc;
GCProfile gc_profile_snapshot(GC *gc);

void gc_init(GC *gc);
void gc_shutdown(GC *gc);

void gc_track(GC *gc, struct Environment *env);
void gc_untrack(GC *gc, struct Environment *env);

int gc_collect(GC *gc);
void gc_collect_if_needed(GC *gc);
void gc_worker_enter(void);
void gc_worker_leave(void);
void gc_stats(GC *gc);

#endif // GC_H
