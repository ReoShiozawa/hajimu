/**
 * 日本語プログラミング言語 - 非同期・並列・スケジューラモジュール実装
 * 
 * v1.2: スレッドプール、条件変数待機、Promise チェーン、
 *       rwlock、セマフォ、アトミックカウンター、チャネル select 等を追加
 *
 * pthread ベースの非同期処理、並列実行、スケジューラ機能
 * WebSocket はシステムソケットベース
 */

#include "async.h"
#include "evaluator.h"
#include "environment.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <math.h>

/* ── プラットフォーム依存ヘッダー ─────────────────────────── */
#ifdef _WIN32
#  include "win_compat.h"   /* Winsock2 + usleep + gettimeofday + close→closesocket */
#else
#  include <unistd.h>
#  include <sys/time.h>
#  include <sys/socket.h>
#  include <netinet/in.h>
#  include <netdb.h>
#  include <arpa/inet.h>
#  include <fcntl.h>
   /* SSL/TLS用（wssサポート: macOS のみ） */
#  ifdef __APPLE__
#    include <Security/Security.h>
#    include <Security/SecureTransport.h>
#  endif
#endif

// =============================================================================
// グローバル状態
// =============================================================================

// Evaluatorの世代が変わっても古いtask IDが新しいslotを指さない。
static int next_process_task_id=1;
// task_mutexで保護。pool切替・終了中の投入を拒む。
static bool pool_accepting;
static AsyncRuntime g_runtime;
// schedule_mutex で開始・終了と停止要求を直列化する。
static pthread_cond_t background_changed = PTHREAD_COND_INITIALIZER;
static unsigned background_count;
static bool stopping;

static void background_done(void) {
    pthread_mutex_lock(&g_runtime.schedule_mutex);
    background_count--;
    pthread_cond_broadcast(&background_changed);
    pthread_mutex_unlock(&g_runtime.schedule_mutex);
}

// 非同期タスク実行用の評価器を取得
static Evaluator *get_async_evaluator(void) {
    return evaluator_current();
}

// =============================================================================
// WebSocket 構造体（内部）
// =============================================================================

#define MAX_WS_CONNECTIONS 32

typedef struct {
    int id;
    int sockfd;
    bool connected;
    bool closing;
    unsigned users;
    bool used;
    bool is_ssl;
    char host[256];
    int port;
    pthread_mutex_t mutex;
} WSConnection;

static WSConnection g_ws_connections[MAX_WS_CONNECTIONS];
static int g_next_ws_id = 1;
static pthread_mutex_t g_ws_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ws_idle = PTHREAD_COND_INITIALIZER;

// 接続表のロック中に参照を取得し、通信中は他の接続を待たせない。
static WSConnection *ws_acquire(int id) {
    pthread_mutex_lock(&g_ws_mutex);
    for (int i = 0; i < MAX_WS_CONNECTIONS; i++) {
        WSConnection *c = &g_ws_connections[i];
        if (!c->used || c->id != id || !c->connected) continue;
        c->users++;
        pthread_mutex_unlock(&g_ws_mutex);
        pthread_mutex_lock(&c->mutex);
        pthread_mutex_lock(&g_ws_mutex);
        if (c->connected) {
            pthread_mutex_unlock(&g_ws_mutex);
            return c;
        }
        pthread_mutex_unlock(&c->mutex);
        if (--c->users == 0) pthread_cond_broadcast(&ws_idle);
        break;
    }
    pthread_mutex_unlock(&g_ws_mutex);
    return NULL;
}

static void ws_release(WSConnection *c, bool peer_closed) {
    pthread_mutex_lock(&g_ws_mutex);
    if (peer_closed) c->connected = false;
    pthread_mutex_unlock(&c->mutex);
    if (--c->users == 0) pthread_cond_broadcast(&ws_idle);
    pthread_mutex_unlock(&g_ws_mutex);
}

// 呼び出し側が g_ws_mutex を保持する。待機中も used は解除しない。
static void ws_close_locked(WSConnection *c, bool notify) {
    if (!c->used || c->closing) return;
    c->closing = true;
    if (notify && c->connected && !c->users) {
        const unsigned char frame[] = {0x88, 0x80, 0, 0, 0, 0};
        send(c->sockfd, (const char *)frame, sizeof(frame), 0);
    }
    c->connected = false;
    if (c->users) {
#ifdef _WIN32
        shutdown(c->sockfd, SD_BOTH);
#else
        shutdown(c->sockfd, SHUT_RDWR);
#endif
        while (c->users) pthread_cond_wait(&ws_idle, &g_ws_mutex);
    }
    close(c->sockfd);
    pthread_mutex_destroy(&c->mutex);
    c->used = c->closing = false;
}

// =============================================================================
// スレッドプール - 内部実装
// =============================================================================

static int task_index_for_id(int task_id) {
    return ((unsigned int)task_id * 2654435761u) & (ASYNC_TASK_INDEX_SIZE - 1);
}

static void task_index_insert_locked(AsyncTask *task) {
    int index = task_index_for_id(task->id);
    int tombstone = -1;

    for (int probe = 0; probe < ASYNC_TASK_INDEX_SIZE; probe++) {
        AsyncTaskIndexEntry *entry = &g_runtime.task_index[index];
        if (!entry->occupied) {
            if (entry->deleted && tombstone < 0) tombstone = index;
            if (!entry->deleted) {
                AsyncTaskIndexEntry *target = tombstone >= 0 ? &g_runtime.task_index[tombstone] : entry;
                target->task_id = task->id;
                target->task = task;
                target->occupied = true;
                target->deleted = false;
                return;
            }
        } else if (entry->task_id == task->id) {
            entry->task = task;
            return;
        }
        index = (index + 1) & (ASYNC_TASK_INDEX_SIZE - 1);
    }

    if (tombstone >= 0) {
        AsyncTaskIndexEntry *target = &g_runtime.task_index[tombstone];
        target->task_id = task->id;
        target->task = task;
        target->occupied = true;
        target->deleted = false;
    }
}

static void task_index_remove_locked(int task_id) {
    int index = task_index_for_id(task_id);
    for (int probe = 0; probe < ASYNC_TASK_INDEX_SIZE; probe++) {
        AsyncTaskIndexEntry *entry = &g_runtime.task_index[index];
        if (!entry->occupied && !entry->deleted) return;
        if (entry->occupied && entry->task_id == task_id) {
            entry->task = NULL;
            entry->occupied = false;
            entry->deleted = true;
            return;
        }
        index = (index + 1) & (ASYNC_TASK_INDEX_SIZE - 1);
    }
}

// タスクスロットを ID で検索する（task_mutex をロックした状態で呼ぶ）
static AsyncTask *find_task_locked(int task_id) {
    int index = task_index_for_id(task_id);
    for (int probe = 0; probe < ASYNC_TASK_INDEX_SIZE; probe++) {
        AsyncTaskIndexEntry *entry = &g_runtime.task_index[index];
        if (!entry->occupied && !entry->deleted) return NULL;
        if (entry->occupied && entry->task_id == task_id) {
            return (entry->task != NULL && entry->task->used) ? entry->task : NULL;
        }
        index = (index + 1) & (ASYNC_TASK_INDEX_SIZE - 1);
    }
    return NULL;
}

// タスクを1つ実行する共通ロジック
static void execute_task(AsyncTask *task,const atomic_bool *cancel) {
    Evaluator *eval = get_async_evaluator();
    if (eval == NULL) {
        task->status = TASK_FAILED;
        snprintf(task->error_message, sizeof(task->error_message), "評価器が利用できません");
        return;
    }
    
    task->status = TASK_RUNNING;
    if (atomic_load(cancel)) { task->status=TASK_CANCELLED; return; }
    
    if (task->function.type == VALUE_BUILTIN) {
        // 実行時診断をメイン評価器に書き込まず、このタスクに隔離する。
        Evaluator *thread_eval=evaluator_new_detached();
        thread_eval->cancel_requested=cancel;
        task->result = task->function.builtin.fn(task->arg_count, task->args);
        task->status = thread_eval->had_error?TASK_FAILED:TASK_COMPLETED;
        if (thread_eval->had_error) {
            snprintf(task->error_message,sizeof(task->error_message),"%s",thread_eval->error_message);
            value_free(&task->result);task->result=value_null();
        }
        evaluator_free(thread_eval);
    } else if (task->function.type == VALUE_FUNCTION) {
        Evaluator *thread_eval = evaluator_new_detached();
        thread_eval->cancel_requested=cancel;
        
        ASTNode *def = task->function.function.definition;
        Parameter *params;
        ASTNode *body;
        int param_count;
        
        if (def->type == NODE_LAMBDA) {
            params = def->lambda.params;
            body = def->lambda.body;
            param_count = def->lambda.param_count;
        } else {
            params = def->function.params;
            body = def->function.body;
            param_count = def->function.param_count;
        }
        
        Environment *local = env_new(task->function.function.closure);
        for (int i = 0; i < param_count && i < task->arg_count; i++) {
            env_define(local, params[i].name, value_copy(task->args[i]), false);
        }
        
        Environment *prev = thread_eval->current;
        thread_eval->current = local;
        
        Value result = evaluate(thread_eval, body);
        
        if (thread_eval->returning) {
            value_free(&result);
            result = value_copy(thread_eval->return_value);
            value_free(&thread_eval->return_value);
            thread_eval->return_value = value_null();
            thread_eval->returning = false;
        }
        
        thread_eval->current = prev;
        
        if (thread_eval->had_error || thread_eval->throwing) {
            task->status = TASK_FAILED;
            if (thread_eval->throwing) {
                char *message=value_to_string(thread_eval->exception_value);
                snprintf(task->error_message,sizeof(task->error_message),"%s",message?message:"例外");
                free(message);
                value_free(&thread_eval->exception_value);
                thread_eval->exception_value=value_null();
            } else {
                snprintf(task->error_message, sizeof(task->error_message),
                         "%s", thread_eval->error_message);
            }
            value_free(&result);
            task->result = value_null();
        } else {
            task->result = result;
            task->status = TASK_COMPLETED;
        }
        
        env_release(local);
        evaluator_free(thread_eval);
    } else {
        task->status = TASK_FAILED;
        snprintf(task->error_message, sizeof(task->error_message), "呼び出し可能ではありません");
    }
}

static bool thread_pool_submit(int task_id);

// task_mutexを保持して呼ぶ。条件変数通知とslot解放に隙間を作らない。
static void signal_task_completion(AsyncTask *task) {
    pthread_mutex_lock(&task->completion_mutex);
    task->completion_signaled = true;
    pthread_cond_broadcast(&task->completion_cond);
    pthread_mutex_unlock(&task->completion_mutex);
}

static bool task_terminal(TaskStatus s) {
    return s==TASK_COMPLETED || s==TASK_FAILED || s==TASK_CANCELLED;
}

// コールバックをロック内で実行しない。後続タスクに処理を移してキューへ投入。
// callbackが適合しない場合は値・失敗・取消をそのまま次に伝播する。
static void complete_task_locked(AsyncTask *task) {
    while (task && task_terminal(task->status)) {
        signal_task_completion(task);
        AsyncTask *next=find_task_locked(task->chain_next_id);
        if (!next || next->status!=TASK_PENDING || next->function.type!=VALUE_NULL) return;
        Value *callback=task->status==TASK_COMPLETED?&task->then_fn:
                        task->status==TASK_FAILED?&task->catch_fn:NULL;
        if (callback && callback->type!=VALUE_NULL) {
            next->args=malloc(sizeof(Value));
            if (next->args) {
                next->args[0]=task->status==TASK_COMPLETED?value_copy(task->result):value_string(task->error_message);
                next->arg_count=1;
                next->function=value_copy(*callback);
                if (thread_pool_submit(next->id)) return;
            }
            next->status=TASK_FAILED;
            snprintf(next->error_message,sizeof(next->error_message),"非同期キューの上限またはメモリ不足");
        } else {
            next->status=task->status;
            next->result=value_copy(task->result);
            snprintf(next->error_message,sizeof(next->error_message),"%s",task->error_message);
        }
        task=next; // 深いチェーンでもC再帰を使わない
    }
}

static void run_claimed_task(AsyncTask *source) {
    // sourceはRUNNINGのため、完了するまでwaiterもcancelもこれを解放しない。
    AsyncTask computed={0};
    computed.function=source->function;
    computed.args=source->args;
    computed.arg_count=source->arg_count;
    computed.result=value_null();
    execute_task(&computed,&source->cancel_requested);

    pthread_mutex_lock(&g_runtime.task_mutex);
    if (atomic_load(&source->cancel_requested)) {
        source->status=TASK_CANCELLED;
        value_free(&computed.result);
        snprintf(source->error_message,sizeof(source->error_message),"キャンセルされました");
    } else {
        source->result=computed.result;
        source->status=computed.status;
        snprintf(source->error_message,sizeof(source->error_message),"%s",computed.error_message);
    }
    complete_task_locked(source);
    pthread_mutex_unlock(&g_runtime.task_mutex);
}

// スレッドプール ワーカー関数
static void *pool_worker_thread(void *arg) {
    (void)arg;
    ThreadPool *pool = &g_runtime.pool;
    
    while (1) {
        pthread_mutex_lock(&pool->queue_mutex);
        
        // キューにジョブが来るまで待機
        while (pool->queue_count == 0 && !pool->shutdown) {
            pthread_cond_wait(&pool->queue_not_empty, &pool->queue_mutex);
        }
        
        if (pool->shutdown && pool->queue_count == 0) {
            pthread_mutex_unlock(&pool->queue_mutex);
            break;
        }
        
        // ジョブを取り出す
        PoolJob job = pool->queue[pool->queue_head];
        pool->queue_head = (pool->queue_head + 1) % pool->queue_capacity;
        pool->queue_count--;
        
        pthread_cond_signal(&pool->queue_not_full);
        pthread_mutex_unlock(&pool->queue_mutex);
        
        // タスクを実行
        pthread_mutex_lock(&g_runtime.task_mutex);
        AsyncTask *task = find_task_locked(job.task_id);
        if (task && task->status==TASK_PENDING) task->status=TASK_RUNNING;
        else task=NULL;
        pthread_mutex_unlock(&g_runtime.task_mutex);
        
        if (task) {
            run_claimed_task(task);
            
            pthread_mutex_lock(&pool->queue_mutex);
            pool->completed_jobs++;
            pthread_mutex_unlock(&pool->queue_mutex);
        }
    }
    
    return NULL;
}

// スレッドプールを初期化
static void thread_pool_init(int num_threads) {
    ThreadPool *pool = &g_runtime.pool;
    if (pool->initialized) return;
    
    if (num_threads <= 0) num_threads = THREAD_POOL_DEFAULT_SIZE;
    if (num_threads > THREAD_POOL_MAX_SIZE) num_threads = THREAD_POOL_MAX_SIZE;
    
    pool->thread_count=0;
    pool->threads=calloc((size_t)num_threads,sizeof(pthread_t));
    pool->queue_capacity=THREAD_POOL_QUEUE_SIZE;
    pool->queue=calloc((size_t)pool->queue_capacity,sizeof(PoolJob));
    pool->queue_head=pool->queue_tail=pool->queue_count=0;
    pool->shutdown=false;
    pool->total_jobs=pool->completed_jobs=0;
    if (!pool->threads || !pool->queue) goto cleanup;
    if (pthread_mutex_init(&pool->queue_mutex,NULL)!=0) goto cleanup;
    if (pthread_cond_init(&pool->queue_not_empty,NULL)!=0) goto mutex_cleanup;
    if (pthread_cond_init(&pool->queue_not_full,NULL)!=0) goto first_cond_cleanup;
    for (int i=0;i<num_threads;i++) {
        if (pthread_create(&pool->threads[i],NULL,pool_worker_thread,NULL)!=0) break;
        pool->thread_count++;
    }
    if (pool->thread_count>0) {pool->initialized=true;return;}
    pthread_cond_destroy(&pool->queue_not_full);
first_cond_cleanup:
    pthread_cond_destroy(&pool->queue_not_empty);
mutex_cleanup:
    pthread_mutex_destroy(&pool->queue_mutex);
cleanup:
    free(pool->threads);free(pool->queue);pool->threads=NULL;pool->queue=NULL;
}

// スレッドプールにジョブを投入
static bool thread_pool_submit(int task_id) {
    ThreadPool *pool=&g_runtime.pool;
    if (!pool_accepting || !pool->initialized) return false;
    pthread_mutex_lock(&pool->queue_mutex);
    if (pool->queue_count >= pool->queue_capacity || pool->shutdown) {
        pthread_mutex_unlock(&pool->queue_mutex);
        return false;
    }
    pool->queue[pool->queue_tail].task_id = task_id;
    pool->queue_tail = (pool->queue_tail + 1) % pool->queue_capacity;
    pool->queue_count++;
    pool->total_jobs++;
    
    pthread_cond_signal(&pool->queue_not_empty);
    pthread_mutex_unlock(&pool->queue_mutex);
    
    return true;
}

// スレッドプールをシャットダウン
static void thread_pool_shutdown(void) {
    ThreadPool *pool = &g_runtime.pool;
    if (!pool->initialized) return;
    
    pthread_mutex_lock(&pool->queue_mutex);
    pool->shutdown = true;
    pthread_cond_broadcast(&pool->queue_not_empty);
    pthread_mutex_unlock(&pool->queue_mutex);
    
    for (int i = 0; i < pool->thread_count; i++) {
        pthread_join(pool->threads[i], NULL);
    }
    
    free(pool->threads);
    free(pool->queue);
    pthread_mutex_destroy(&pool->queue_mutex);
    pthread_cond_destroy(&pool->queue_not_empty);
    pthread_cond_destroy(&pool->queue_not_full);
    
    pool->initialized = false;
}

// =============================================================================
// 初期化・解放
// =============================================================================

void async_runtime_init(void) {
    if (g_runtime.initialized) return;
    
    memset(&g_runtime, 0, sizeof(AsyncRuntime));
    stopping = false;
    
    pthread_mutex_init(&g_runtime.task_mutex, NULL);
    pthread_mutex_init(&g_runtime.channel_mutex, NULL);
    pthread_mutex_init(&g_runtime.schedule_mutex, NULL);
    pthread_mutex_init(&g_runtime.mutex_mgr_mutex, NULL);
    pthread_mutex_init(&g_runtime.rwlock_mgr_mutex, NULL);
    pthread_mutex_init(&g_runtime.semaphore_mgr_mutex, NULL);
    pthread_mutex_init(&g_runtime.atomic_mgr_mutex, NULL);
    
    g_runtime.next_task_id = 1;
    g_runtime.next_channel_id = 1;
    g_runtime.next_schedule_id = 1;
    g_runtime.next_mutex_id = 0;
    g_runtime.next_rwlock_id = 0;
    g_runtime.next_semaphore_id = 0;
    g_runtime.next_atomic_id = 0;
    
    // WebSocket接続の初期化
    memset(g_ws_connections, 0, sizeof(g_ws_connections));
    
    g_runtime.initialized = true;
    pool_accepting=true;
    
    // デフォルトでスレッドプールを起動
    thread_pool_init(THREAD_POOL_DEFAULT_SIZE);
}

void async_runtime_cleanup(void) {
    if (!g_runtime.initialized) return;
    
    // スケジュールタスクを全停止
    pthread_mutex_lock(&g_runtime.schedule_mutex);
    stopping = true;
    for (int i = 0; i < MAX_SCHEDULED_TASKS; i++) {
        if (g_runtime.scheduled[i].used && g_runtime.scheduled[i].active) {
            g_runtime.scheduled[i].active = false;
        }
    }
    pthread_cond_broadcast(&background_changed);
    pthread_mutex_unlock(&g_runtime.schedule_mutex);
    pthread_mutex_lock(&g_ws_mutex);
    for (int i = 0; i < MAX_WS_CONNECTIONS; i++)
        ws_close_locked(&g_ws_connections[i], false);
    pthread_mutex_unlock(&g_ws_mutex);
    pthread_mutex_lock(&g_runtime.task_mutex);
    pool_accepting=false;
    for (int i=0;i<MAX_ASYNC_TASKS;i++) if (g_runtime.tasks[i].used && !task_terminal(g_runtime.tasks[i].status)) {
        AsyncTask *task=&g_runtime.tasks[i];
        atomic_store(&task->cancel_requested,true);
        if (task->status==TASK_PENDING) {
            task->status=TASK_CANCELLED;
            snprintf(task->error_message,sizeof(task->error_message),"実行環境を終了します");
            complete_task_locked(task);
        }
    }
    pthread_mutex_unlock(&g_runtime.task_mutex);
    thread_pool_shutdown();
    pthread_mutex_lock(&g_runtime.schedule_mutex);
    while (background_count)
        pthread_cond_wait(&background_changed, &g_runtime.schedule_mutex);
    pthread_mutex_unlock(&g_runtime.schedule_mutex);
    for (int i = 0; i < MAX_SCHEDULED_TASKS; i++) {
        if (g_runtime.scheduled[i].used)
            value_free(&g_runtime.scheduled[i].function);
    }
    
    // 非同期タスクをクリーンアップ
    pthread_mutex_lock(&g_runtime.task_mutex);
    for (int i = 0; i < MAX_ASYNC_TASKS; i++) {
        if (g_runtime.tasks[i].used) {
            AsyncTask *task = &g_runtime.tasks[i];
            if (task->args) {
                for (int j = 0; j < task->arg_count; j++) {
                    value_free(&task->args[j]);
                }
                free(task->args);
            }
            value_free(&task->result);
            value_free(&task->function);
            if (task->then_fn.type != VALUE_NULL) value_free(&task->then_fn);
            if (task->catch_fn.type != VALUE_NULL) value_free(&task->catch_fn);
            pthread_mutex_destroy(&task->completion_mutex);
            pthread_cond_destroy(&task->completion_cond);
            task_index_remove_locked(task->id);
            task->used = false;
        }
    }
    pthread_mutex_unlock(&g_runtime.task_mutex);
    
    // チャネルをクリーンアップ
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (g_runtime.channels[i].used) {
            g_runtime.channels[i].closed = true;
            pthread_cond_broadcast(&g_runtime.channels[i].not_empty);
            pthread_cond_broadcast(&g_runtime.channels[i].not_full);
            if (g_runtime.channels[i].buffer) {
                free(g_runtime.channels[i].buffer);
            }
            pthread_mutex_destroy(&g_runtime.channels[i].mutex);
            pthread_cond_destroy(&g_runtime.channels[i].not_empty);
            pthread_cond_destroy(&g_runtime.channels[i].not_full);
        }
    }
    
    // WebSocket接続を閉じる
    pthread_mutex_lock(&g_ws_mutex);
    for (int i = 0; i < MAX_WS_CONNECTIONS; i++) {
        ws_close_locked(&g_ws_connections[i], false);
    }
    pthread_mutex_unlock(&g_ws_mutex);
    
    // ユーザーミューテックスを破棄
    for (int i = 0; i < MAX_USER_MUTEXES; i++) {
        if (g_runtime.user_mutex_used[i]) {
            pthread_mutex_destroy(&g_runtime.user_mutexes[i]);
        }
    }
    
    // 読み書きロックを破棄
    for (int i = 0; i < MAX_USER_RWLOCKS; i++) {
        if (g_runtime.rwlocks[i].used) {
            pthread_rwlock_destroy(&g_runtime.rwlocks[i].lock);
        }
    }
    
    // セマフォを破棄
    for (int i = 0; i < MAX_USER_SEMAPHORES; i++) {
        if (g_runtime.semaphores[i].used) {
            pthread_mutex_destroy(&g_runtime.semaphores[i].mutex);
            pthread_cond_destroy(&g_runtime.semaphores[i].cond);
        }
    }
    
    // アトミックカウンターを破棄
    for (int i = 0; i < MAX_ATOMIC_COUNTERS; i++) {
        if (g_runtime.atomics[i].used) {
            pthread_mutex_destroy(&g_runtime.atomics[i].mutex);
        }
    }
    
    pthread_mutex_destroy(&g_runtime.task_mutex);
    pthread_mutex_destroy(&g_runtime.channel_mutex);
    pthread_mutex_destroy(&g_runtime.schedule_mutex);
    pthread_mutex_destroy(&g_runtime.mutex_mgr_mutex);
    pthread_mutex_destroy(&g_runtime.rwlock_mgr_mutex);
    pthread_mutex_destroy(&g_runtime.semaphore_mgr_mutex);
    pthread_mutex_destroy(&g_runtime.atomic_mgr_mutex);
    
    g_runtime.initialized = false;
}

// =============================================================================
// スレッドプール - 組み込み関数
// =============================================================================

// プール作成(ワーカー数) → 真偽
Value builtin_pool_create(int argc, Value *argv) {
    int num=THREAD_POOL_DEFAULT_SIZE;
    if (argc>0) {
        if (argv[0].type!=VALUE_NUMBER || !isfinite(argv[0].number) ||
            floor(argv[0].number)!=argv[0].number ||
            argv[0].number<1 || argv[0].number>THREAD_POOL_MAX_SIZE) return value_bool(false);
        num=(int)argv[0].number;
    }
    if (!g_runtime.initialized) async_runtime_init();
    pthread_mutex_lock(&g_runtime.task_mutex);
    if (!pool_accepting) {pthread_mutex_unlock(&g_runtime.task_mutex);return value_bool(false);}
    for (int i=0;i<MAX_ASYNC_TASKS;i++) {
        if (g_runtime.tasks[i].used && !task_terminal(g_runtime.tasks[i].status)) {
            pthread_mutex_unlock(&g_runtime.task_mutex);return value_bool(false);
        }
    }
    pool_accepting=false;
    pthread_mutex_unlock(&g_runtime.task_mutex);
    thread_pool_shutdown();
    thread_pool_init(num);
    pthread_mutex_lock(&g_runtime.task_mutex);pool_accepting=true;pthread_mutex_unlock(&g_runtime.task_mutex);
    return value_bool(g_runtime.pool.initialized);
}

// プール情報() → 辞書
Value builtin_pool_stats(int argc, Value *argv) {
    (void)argc; (void)argv;
    
    Value dict = value_dict();
    ThreadPool *pool = &g_runtime.pool;
    
    bool locked=g_runtime.initialized;
    if (locked) pthread_mutex_lock(&g_runtime.task_mutex);
    if (!locked || !pool_accepting || !pool->initialized) {
        if (locked) pthread_mutex_unlock(&g_runtime.task_mutex);
        dict_set(&dict, "ワーカー数", value_number(0));
        dict_set(&dict, "キュー待ち", value_number(0));
        dict_set(&dict, "完了数", value_number(0));
        dict_set(&dict, "総数", value_number(0));
        return dict;
    }
    
    pthread_mutex_lock(&pool->queue_mutex);
    pthread_mutex_unlock(&g_runtime.task_mutex);
    dict_set(&dict, "ワーカー数", value_number(pool->thread_count));
    dict_set(&dict, "キュー待ち", value_number(pool->queue_count));
    dict_set(&dict, "完了数", value_number((double)pool->completed_jobs));
    dict_set(&dict, "総数", value_number((double)pool->total_jobs));
    pthread_mutex_unlock(&pool->queue_mutex);
    
    return dict;
}

// =============================================================================
// 非同期処理 - 組み込み関数
// =============================================================================

static int checked_task_id(Value v) {
    if (v.type!=VALUE_NUMBER || !isfinite(v.number) || v.number<1 ||
        v.number>INT_MAX || floor(v.number)!=v.number) return -1;
    return (int)v.number;
}

static AsyncTask *new_task_locked(void) {
    if (next_process_task_id==INT_MAX) return NULL;
    for (int i=0;i<MAX_ASYNC_TASKS;i++) if (!g_runtime.tasks[i].used) {
        AsyncTask *task=&g_runtime.tasks[i];
        memset(task,0,sizeof(*task));
        task->id=next_process_task_id++;
        task->status=TASK_PENDING;
        task->function=task->result=task->then_fn=task->catch_fn=value_null();
        task->chain_next_id=-1;
        atomic_init(&task->cancel_requested,false);
        if (pthread_mutex_init(&task->completion_mutex,NULL)!=0) return NULL;
        pthread_condattr_t attr;
        if (pthread_condattr_init(&attr)!=0) { pthread_mutex_destroy(&task->completion_mutex); return NULL; }
#if !defined(__APPLE__) && !defined(_WIN32) && !defined(HAJIMU_WASM)
        if (pthread_condattr_setclock(&attr,CLOCK_MONOTONIC)!=0) {
            pthread_condattr_destroy(&attr); pthread_mutex_destroy(&task->completion_mutex); return NULL;
        }
#endif
        int rc=pthread_cond_init(&task->completion_cond,&attr);
        pthread_condattr_destroy(&attr);
        if (rc!=0) { pthread_mutex_destroy(&task->completion_mutex);return NULL; }
        task->used=true;
        task_index_insert_locked(task);
        return task;
    }
    return NULL;
}

// 非同期実行(関数, [引数...]) → タスクID
Value builtin_async_run(int argc, Value *argv) {
    if (argc < 1) return value_null();
    if (argv[0].type != VALUE_FUNCTION && argv[0].type != VALUE_BUILTIN) {
        return value_null();
    }
    
    if (!g_runtime.initialized) async_runtime_init();
    
    pthread_mutex_lock(&g_runtime.task_mutex);
    if (!pool_accepting) {pthread_mutex_unlock(&g_runtime.task_mutex);return value_number(-1);}

    AsyncTask *task=new_task_locked();
    if (!task) { pthread_mutex_unlock(&g_runtime.task_mutex);return value_number(-1); }
    task->function=value_copy(argv[0]);
    if (argc>1) {
        task->args=malloc((size_t)(argc-1)*sizeof(Value));
        if (task->args) {
            task->arg_count=argc-1;
            for (int i=0;i<task->arg_count;i++) task->args[i]=value_copy(argv[i+1]);
        }
    }
    int task_id=task->id;
    if ((argc>1&&!task->args) || !thread_pool_submit(task_id)) {
        task->status=TASK_FAILED;
        snprintf(task->error_message,sizeof(task->error_message),"非同期キューの上限またはメモリ不足");
        complete_task_locked(task);
    }
    pthread_mutex_unlock(&g_runtime.task_mutex);
    return value_number(task_id);
}

// 待機(タスクID, タイムアウト秒=-1) → 結果値
static Value await_reply(bool report,const char *status,Value value,const char *error) {
    if (!report) return value;
    Value reply=value_dict();
    Value state=value_string(status),detail=error&&*error?value_string(error):value_null();
    dict_set(&reply,"status",state);
    dict_set(&reply,"value",value);
    dict_set(&reply,"error",detail);
    value_free(&state);value_free(&detail);value_free(&value);
    return reply;
}

static void release_task_locked(AsyncTask *task) {
    if (task->args) {
        for (int i=0;i<task->arg_count;i++) value_free(&task->args[i]);
        free(task->args);
        task->args=NULL;
    }
    value_free(&task->result);value_free(&task->function);
    value_free(&task->then_fn);value_free(&task->catch_fn);
    pthread_mutex_destroy(&task->completion_mutex);pthread_cond_destroy(&task->completion_cond);
    task_index_remove_locked(task->id);task->used=false;
}

static Value await_task_common(int argc,Value *argv,bool report) {
    int task_id=argc>=1?checked_task_id(argv[0]):-1;
    if (task_id<0) return await_reply(report,"argument",value_null(),"無効なタスクID");
    double timeout=argc==2 && argv[1].type==VALUE_NUMBER?argv[1].number:-1;
    if ((argc==2 && argv[1].type!=VALUE_NUMBER) || !isfinite(timeout) ||
        timeout < -1 || timeout>86400 || (timeout<0 && timeout!=-1))
        return await_reply(report,"argument",value_null(),"タイムアウト範囲外");
    if (!g_runtime.initialized) return await_reply(report,"unknown",value_null(),NULL);
    pthread_mutex_lock(&g_runtime.task_mutex);
    AsyncTask *task=find_task_locked(task_id);
    if (!task || task->waiter_active) {
        const char *state=task?"busy":"unknown";
        pthread_mutex_unlock(&g_runtime.task_mutex);
        return await_reply(report,state,value_null(),NULL);
    }
    task->waiter_active=true;
    pthread_mutex_unlock(&g_runtime.task_mutex);
    pthread_mutex_lock(&task->completion_mutex);
    struct timespec deadline={0};
#if defined(__APPLE__) || (!defined(_WIN32) && !defined(HAJIMU_WASM))
    clock_gettime(CLOCK_MONOTONIC,&deadline);
#else
    clock_gettime(CLOCK_REALTIME,&deadline);
#endif
    if (timeout>=0) {
        deadline.tv_sec+=(long)timeout;
        deadline.tv_nsec+=(long)((timeout-floor(timeout))*1e9);
        if (deadline.tv_nsec>=1000000000) {deadline.tv_sec++;deadline.tv_nsec-=1000000000;}
    }
    int rc=0;
    while (!task->completion_signaled) {
        if (timeout<0) rc=pthread_cond_wait(&task->completion_cond,&task->completion_mutex);
        else {
#if defined(__APPLE__)
            struct timespec now,remaining;
            clock_gettime(CLOCK_MONOTONIC,&now);
            remaining.tv_sec=deadline.tv_sec-now.tv_sec;
            remaining.tv_nsec=deadline.tv_nsec-now.tv_nsec;
            if (remaining.tv_nsec<0) {remaining.tv_sec--;remaining.tv_nsec+=1000000000;}
            if (remaining.tv_sec<0) rc=ETIMEDOUT;
            else rc=pthread_cond_timedwait_relative_np(&task->completion_cond,&task->completion_mutex,&remaining);
#else
            rc=pthread_cond_timedwait(&task->completion_cond,&task->completion_mutex,&deadline);
#endif
        }
        if (rc!=0) break;
    }
    bool completed=task->completion_signaled;
    pthread_mutex_unlock(&task->completion_mutex);
    pthread_mutex_lock(&g_runtime.task_mutex);
    if (!completed) {
        task->waiter_active=false;
        pthread_mutex_unlock(&g_runtime.task_mutex);
        return await_reply(report,rc==ETIMEDOUT?"timeout":"failed",value_null(),rc==ETIMEDOUT?NULL:"待機失敗");
    }
    Value result=value_copy(task->result);
    const char *state=task->status==TASK_COMPLETED?"completed":task->status==TASK_CANCELLED?"cancelled":"failed";
    char detail[sizeof(task->error_message)];
    memcpy(detail,task->error_message,sizeof(detail));
    release_task_locked(task);
    pthread_mutex_unlock(&g_runtime.task_mutex);
    return await_reply(report,state,result,detail);
}

Value builtin_async_await(int argc,Value *argv) {return await_task_common(argc,argv,false);}
Value builtin_async_await_result(int argc,Value *argv) {return await_task_common(argc,argv,true);}

// 待機全(タスクID配列) → 結果配列
Value builtin_async_await_all(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_ARRAY) return value_null();
    
    Value results = value_array_with_capacity(argv[0].array.length);
    
    for (int i = 0; i < argv[0].array.length; i++) {
        Value id_val = argv[0].array.elements[i];
        Value result = builtin_async_await(1, &id_val);
        array_push(&results, result);
        value_free(&result);
    }
    
    return results;
}

// タスク状態(タスクID) → 状態文字列
Value builtin_task_status(int argc, Value *argv) {
    int task_id=argc>=1?checked_task_id(argv[0]):-1;
    if (task_id<0 || !g_runtime.initialized) return value_string("不明");
    
    pthread_mutex_lock(&g_runtime.task_mutex);
    AsyncTask *task = find_task_locked(task_id);
    if (task != NULL) {
        const char *status;
        switch (task->status) {
            case TASK_PENDING:   status = "待機中"; break;
            case TASK_RUNNING:   status = "実行中"; break;
            case TASK_COMPLETED: status = "完了"; break;
            case TASK_FAILED:    status = "失敗"; break;
            case TASK_CANCELLED: status = "取消"; break;
            default:             status = "不明"; break;
        }
        pthread_mutex_unlock(&g_runtime.task_mutex);
        return value_string(status);
    }
    pthread_mutex_unlock(&g_runtime.task_mutex);
    
    return value_string("不明");
}

// 競争待機(タスクID配列) → 辞書{番号, 結果}
Value builtin_async_race(int argc, Value *argv) {
    if (argc<1 || argv[0].type!=VALUE_ARRAY || !g_runtime.initialized) return value_null();
    int count=argv[0].array.length;
    while (true) {
        bool available=false;
        pthread_mutex_lock(&g_runtime.task_mutex);
        for (int i=0;i<count;i++) {
            int id=checked_task_id(argv[0].array.elements[i]);
            AsyncTask *task=id<0?NULL:find_task_locked(id);
            if (task && !task->waiter_active) {
                available=true;
                if (task_terminal(task->status)) {
                    Value result=value_copy(task->result);
                    release_task_locked(task);
                    pthread_mutex_unlock(&g_runtime.task_mutex);
                    Value dict=value_dict();
                    dict_set(&dict,"番号",value_number(i));
                    dict_set(&dict,"結果",result);
                    value_free(&result);
                    return dict;
                }
            }
        }
        pthread_mutex_unlock(&g_runtime.task_mutex);
        if (!available) return value_null();
        usleep(500);
    }
}

// タスクキャンセル(タスクID) → 真偽
Value builtin_task_cancel(int argc, Value *argv) {
    int id=argc>=1?checked_task_id(argv[0]):-1;
    if (id<0 || !g_runtime.initialized) return value_bool(false);
    pthread_mutex_lock(&g_runtime.task_mutex);
    AsyncTask *task=find_task_locked(id);
    if (!task || task_terminal(task->status)) {pthread_mutex_unlock(&g_runtime.task_mutex);return value_bool(false);}
    atomic_store(&task->cancel_requested,true);
    if (task->status==TASK_PENDING) {
        task->status=TASK_CANCELLED;
        snprintf(task->error_message,sizeof(task->error_message),"キャンセルされました");
        complete_task_locked(task);
    }
    pthread_mutex_unlock(&g_runtime.task_mutex);
    return value_bool(true);
}

// 1つのsourceは1つの後続先を持つ。実行開始済みの後続先にはcallbackを上書きしない。
static Value register_continuation(int argc,Value *argv,bool success) {
    int id=argc>=2?checked_task_id(argv[0]):-1;
    if (id<0 || !g_runtime.initialized || (argv[1].type!=VALUE_FUNCTION&&argv[1].type!=VALUE_BUILTIN))
        return value_number(-1);
    pthread_mutex_lock(&g_runtime.task_mutex);
    AsyncTask *source=find_task_locked(id);
    if (!source) {pthread_mutex_unlock(&g_runtime.task_mutex);return value_number(-1);}
    AsyncTask *next=source->chain_next_id>=0?find_task_locked(source->chain_next_id):NULL;
    if (source->chain_next_id<0) {
        next=new_task_locked();
        if (next) source->chain_next_id=next->id;
    }
    if (!next || next->status!=TASK_PENDING || next->function.type!=VALUE_NULL) {
        pthread_mutex_unlock(&g_runtime.task_mutex);return value_number(-1);
    }
    Value *callback=success?&source->then_fn:&source->catch_fn;
    value_free(callback);*callback=value_copy(argv[1]);
    int next_id=next->id;
    if (task_terminal(source->status)) complete_task_locked(source);
    pthread_mutex_unlock(&g_runtime.task_mutex);
    return value_number(next_id);
}
Value builtin_then(int argc,Value *argv){return register_continuation(argc,argv,true);}
Value builtin_catch(int argc,Value *argv){return register_continuation(argc,argv,false);}

// =============================================================================
// 並列処理 - 組み込み関数
// =============================================================================

// 並列実行(関数配列) → 結果配列
Value builtin_parallel_run(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_ARRAY) return value_null();
    
    if (!g_runtime.initialized) async_runtime_init();
    
    int count = argv[0].array.length;
    if (count == 0) return value_array();
    
    // 全関数を非同期実行
    Value task_ids = value_array_with_capacity(count);
    
    for (int i = 0; i < count; i++) {
        Value func = argv[0].array.elements[i];
        if (func.type != VALUE_FUNCTION && func.type != VALUE_BUILTIN) {
            array_push(&task_ids, value_number(-1));
            continue;
        }
        Value id = builtin_async_run(1, &func);
        array_push(&task_ids, id);
    }
    
    // 全タスクの完了を待機
    Value results = builtin_async_await_all(1, &task_ids);
    
    value_free(&task_ids);
    return results;
}

// 並列マップ(配列, 関数) → 結果配列
Value builtin_parallel_map(int argc, Value *argv) {
    if (argc < 2) return value_null();
    if (argv[0].type != VALUE_ARRAY) return value_null();
    if (argv[1].type != VALUE_FUNCTION && argv[1].type != VALUE_BUILTIN) return value_null();
    
    if (!g_runtime.initialized) async_runtime_init();
    
    int count = argv[0].array.length;
    if (count == 0) return value_array();
    
    Value task_ids = value_array_with_capacity(count);
    
    for (int i = 0; i < count; i++) {
        Value args[2] = { value_copy(argv[1]), value_copy(argv[0].array.elements[i]) };
        Value id = builtin_async_run(2, args);
        array_push(&task_ids, id);
        value_free(&args[0]);
        value_free(&args[1]);
    }
    
    Value results = builtin_async_await_all(1, &task_ids);
    value_free(&task_ids);
    return results;
}

// 排他作成() → ミューテックスID
Value builtin_mutex_create(int argc, Value *argv) {
    (void)argc;
    (void)argv;
    
    if (!g_runtime.initialized) async_runtime_init();
    
    pthread_mutex_lock(&g_runtime.mutex_mgr_mutex);
    
    int slot = -1;
    for (int i = 0; i < MAX_USER_MUTEXES; i++) {
        if (!g_runtime.user_mutex_used[i]) {
            slot = i;
            break;
        }
    }
    
    if (slot < 0) {
        pthread_mutex_unlock(&g_runtime.mutex_mgr_mutex);
        return value_number(-1);
    }
    
    pthread_mutex_init(&g_runtime.user_mutexes[slot], NULL);
    g_runtime.user_mutex_used[slot] = true;
    
    pthread_mutex_unlock(&g_runtime.mutex_mgr_mutex);
    
    return value_number(slot);
}

// 排他実行(ミューテックスID, 関数) → 結果
Value builtin_mutex_exec(int argc, Value *argv) {
    if (argc < 2) return value_null();
    if (argv[0].type != VALUE_NUMBER) return value_null();
    if (argv[1].type != VALUE_FUNCTION && argv[1].type != VALUE_BUILTIN) return value_null();
    
    int mutex_id = (int)argv[0].number;
    if (mutex_id < 0 || mutex_id >= MAX_USER_MUTEXES || !g_runtime.user_mutex_used[mutex_id]) {
        return value_null();
    }
    
    pthread_mutex_lock(&g_runtime.user_mutexes[mutex_id]);
    
    Value result;
    if (argv[1].type == VALUE_BUILTIN) {
        result = argv[1].builtin.fn(0, NULL);
    } else {
        Value id = builtin_async_run(1, &argv[1]);
        result = builtin_async_await(1, &id);
    }
    
    pthread_mutex_unlock(&g_runtime.user_mutexes[mutex_id]);
    
    return result;
}

// =============================================================================
// 読み書きロック - 組み込み関数
// =============================================================================

// 読書ロック作成() → ロックID
Value builtin_rwlock_create(int argc, Value *argv) {
    (void)argc; (void)argv;
    
    if (!g_runtime.initialized) async_runtime_init();
    
    pthread_mutex_lock(&g_runtime.rwlock_mgr_mutex);
    
    int slot = -1;
    for (int i = 0; i < MAX_USER_RWLOCKS; i++) {
        if (!g_runtime.rwlocks[i].used) {
            slot = i;
            break;
        }
    }
    
    if (slot < 0) {
        pthread_mutex_unlock(&g_runtime.rwlock_mgr_mutex);
        return value_number(-1);
    }
    
    pthread_rwlock_init(&g_runtime.rwlocks[slot].lock, NULL);
    g_runtime.rwlocks[slot].used = true;
    
    pthread_mutex_unlock(&g_runtime.rwlock_mgr_mutex);
    
    return value_number(slot);
}

// 読取実行(ロックID, 関数) → 結果
Value builtin_rwlock_read(int argc, Value *argv) {
    if (argc < 2 || argv[0].type != VALUE_NUMBER) return value_null();
    if (argv[1].type != VALUE_FUNCTION && argv[1].type != VALUE_BUILTIN) return value_null();
    
    int lock_id = (int)argv[0].number;
    if (lock_id < 0 || lock_id >= MAX_USER_RWLOCKS || !g_runtime.rwlocks[lock_id].used) {
        return value_null();
    }
    
    pthread_rwlock_rdlock(&g_runtime.rwlocks[lock_id].lock);
    
    Value result;
    if (argv[1].type == VALUE_BUILTIN) {
        result = argv[1].builtin.fn(0, NULL);
    } else {
        Value id = builtin_async_run(1, &argv[1]);
        result = builtin_async_await(1, &id);
    }
    
    pthread_rwlock_unlock(&g_runtime.rwlocks[lock_id].lock);
    
    return result;
}

// 書込実行(ロックID, 関数) → 結果
Value builtin_rwlock_write(int argc, Value *argv) {
    if (argc < 2 || argv[0].type != VALUE_NUMBER) return value_null();
    if (argv[1].type != VALUE_FUNCTION && argv[1].type != VALUE_BUILTIN) return value_null();
    
    int lock_id = (int)argv[0].number;
    if (lock_id < 0 || lock_id >= MAX_USER_RWLOCKS || !g_runtime.rwlocks[lock_id].used) {
        return value_null();
    }
    
    pthread_rwlock_wrlock(&g_runtime.rwlocks[lock_id].lock);
    
    Value result;
    if (argv[1].type == VALUE_BUILTIN) {
        result = argv[1].builtin.fn(0, NULL);
    } else {
        Value id = builtin_async_run(1, &argv[1]);
        result = builtin_async_await(1, &id);
    }
    
    pthread_rwlock_unlock(&g_runtime.rwlocks[lock_id].lock);
    
    return result;
}

// =============================================================================
// セマフォ - 組み込み関数
// =============================================================================

// セマフォ作成(上限数) → セマフォID
Value builtin_semaphore_create(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_number(-1);
    
    if (!g_runtime.initialized) async_runtime_init();
    
    int max_count = (int)argv[0].number;
    if (max_count < 1) max_count = 1;
    
    pthread_mutex_lock(&g_runtime.semaphore_mgr_mutex);
    
    int slot = -1;
    for (int i = 0; i < MAX_USER_SEMAPHORES; i++) {
        if (!g_runtime.semaphores[i].used) {
            slot = i;
            break;
        }
    }
    
    if (slot < 0) {
        pthread_mutex_unlock(&g_runtime.semaphore_mgr_mutex);
        return value_number(-1);
    }
    
    UserSemaphore *sem = &g_runtime.semaphores[slot];
    pthread_mutex_init(&sem->mutex, NULL);
    pthread_cond_init(&sem->cond, NULL);
    sem->count = max_count;
    sem->max_count = max_count;
    sem->used = true;
    
    pthread_mutex_unlock(&g_runtime.semaphore_mgr_mutex);
    
    return value_number(slot);
}

// セマフォ獲得(セマフォID) → 真偽
Value builtin_semaphore_acquire(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_bool(false);
    
    int sem_id = (int)argv[0].number;
    if (sem_id < 0 || sem_id >= MAX_USER_SEMAPHORES || !g_runtime.semaphores[sem_id].used) {
        return value_bool(false);
    }
    
    UserSemaphore *sem = &g_runtime.semaphores[sem_id];
    
    pthread_mutex_lock(&sem->mutex);
    while (sem->count <= 0) {
        pthread_cond_wait(&sem->cond, &sem->mutex);
    }
    sem->count--;
    pthread_mutex_unlock(&sem->mutex);
    
    return value_bool(true);
}

// セマフォ解放(セマフォID) → 真偽
Value builtin_semaphore_release(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_bool(false);
    
    int sem_id = (int)argv[0].number;
    if (sem_id < 0 || sem_id >= MAX_USER_SEMAPHORES || !g_runtime.semaphores[sem_id].used) {
        return value_bool(false);
    }
    
    UserSemaphore *sem = &g_runtime.semaphores[sem_id];
    
    pthread_mutex_lock(&sem->mutex);
    if (sem->count < sem->max_count) {
        sem->count++;
        pthread_cond_signal(&sem->cond);
    }
    pthread_mutex_unlock(&sem->mutex);
    
    return value_bool(true);
}

// セマフォ実行(セマフォID, 関数) → 結果
Value builtin_semaphore_exec(int argc, Value *argv) {
    if (argc < 2 || argv[0].type != VALUE_NUMBER) return value_null();
    if (argv[1].type != VALUE_FUNCTION && argv[1].type != VALUE_BUILTIN) return value_null();
    
    // 獲得
    builtin_semaphore_acquire(1, &argv[0]);
    
    Value result;
    if (argv[1].type == VALUE_BUILTIN) {
        result = argv[1].builtin.fn(0, NULL);
    } else {
        Value id = builtin_async_run(1, &argv[1]);
        result = builtin_async_await(1, &id);
    }
    
    // 解放
    builtin_semaphore_release(1, &argv[0]);
    
    return result;
}

// =============================================================================
// アトミックカウンター - 組み込み関数
// =============================================================================

// カウンター作成(初期値=0) → カウンターID
Value builtin_atomic_create(int argc, Value *argv) {
    if (!g_runtime.initialized) async_runtime_init();
    
    long long initial = 0;
    if (argc > 0 && argv[0].type == VALUE_NUMBER) {
        initial = (long long)argv[0].number;
    }
    
    pthread_mutex_lock(&g_runtime.atomic_mgr_mutex);
    
    int slot = -1;
    for (int i = 0; i < MAX_ATOMIC_COUNTERS; i++) {
        if (!g_runtime.atomics[i].used) {
            slot = i;
            break;
        }
    }
    
    if (slot < 0) {
        pthread_mutex_unlock(&g_runtime.atomic_mgr_mutex);
        return value_number(-1);
    }
    
    AtomicCounter *ac = &g_runtime.atomics[slot];
    ac->value = initial;
    pthread_mutex_init(&ac->mutex, NULL);
    ac->used = true;
    
    pthread_mutex_unlock(&g_runtime.atomic_mgr_mutex);
    
    return value_number(slot);
}

// カウンター加算(カウンターID, 加算値=1) → 加算後の値
Value builtin_atomic_add(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_null();
    
    int id = (int)argv[0].number;
    if (id < 0 || id >= MAX_ATOMIC_COUNTERS || !g_runtime.atomics[id].used) {
        return value_null();
    }
    
    long long delta = 1;
    if (argc > 1 && argv[1].type == VALUE_NUMBER) {
        delta = (long long)argv[1].number;
    }
    
    AtomicCounter *ac = &g_runtime.atomics[id];
    pthread_mutex_lock(&ac->mutex);
    ac->value += delta;
    long long new_val = ac->value;
    pthread_mutex_unlock(&ac->mutex);
    
    return value_number((double)new_val);
}

// カウンター取得(カウンターID) → 値
Value builtin_atomic_get(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_null();
    
    int id = (int)argv[0].number;
    if (id < 0 || id >= MAX_ATOMIC_COUNTERS || !g_runtime.atomics[id].used) {
        return value_null();
    }
    
    AtomicCounter *ac = &g_runtime.atomics[id];
    pthread_mutex_lock(&ac->mutex);
    long long val = ac->value;
    pthread_mutex_unlock(&ac->mutex);
    
    return value_number((double)val);
}

// カウンター設定(カウンターID, 値) → 古い値
Value builtin_atomic_set(int argc, Value *argv) {
    if (argc < 2 || argv[0].type != VALUE_NUMBER || argv[1].type != VALUE_NUMBER) return value_null();
    
    int id = (int)argv[0].number;
    if (id < 0 || id >= MAX_ATOMIC_COUNTERS || !g_runtime.atomics[id].used) {
        return value_null();
    }
    
    AtomicCounter *ac = &g_runtime.atomics[id];
    pthread_mutex_lock(&ac->mutex);
    long long old_val = ac->value;
    ac->value = (long long)argv[1].number;
    pthread_mutex_unlock(&ac->mutex);
    
    return value_number((double)old_val);
}

// =============================================================================
// チャネル - 組み込み関数
// =============================================================================

// チャネル作成(容量=1) → チャネルID
Value builtin_channel_create(int argc, Value *argv) {
    if (!g_runtime.initialized) async_runtime_init();
    
    int capacity = 1;
    if (argc > 0 && argv[0].type == VALUE_NUMBER) {
        capacity = (int)argv[0].number;
        if (capacity < 1) capacity = 1;
        if (capacity > 4096) capacity = 4096;
    }
    
    pthread_mutex_lock(&g_runtime.channel_mutex);
    
    int slot = -1;
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (!g_runtime.channels[i].used) {
            slot = i;
            break;
        }
    }
    
    if (slot < 0) {
        pthread_mutex_unlock(&g_runtime.channel_mutex);
        return value_number(-1);
    }
    
    Channel *ch = &g_runtime.channels[slot];
    memset(ch, 0, sizeof(Channel));
    ch->id = g_runtime.next_channel_id++;
    ch->capacity = capacity;
    ch->buffer = calloc(capacity, sizeof(Value));
    ch->count = 0;
    ch->head = 0;
    ch->tail = 0;
    ch->closed = false;
    ch->used = true;
    
    pthread_mutex_init(&ch->mutex, NULL);
    pthread_cond_init(&ch->not_empty, NULL);
    pthread_cond_init(&ch->not_full, NULL);
    
    int ch_id = ch->id;
    pthread_mutex_unlock(&g_runtime.channel_mutex);
    
    return value_number(ch_id);
}

// チャネルをIDから検索するヘルパー
static Channel *find_channel(int ch_id) {
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (g_runtime.channels[i].used && g_runtime.channels[i].id == ch_id) {
            return &g_runtime.channels[i];
        }
    }
    return NULL;
}

// チャネル送信(チャネルID, 値) → 真偽
Value builtin_channel_send(int argc, Value *argv) {
    if (argc < 2 || argv[0].type != VALUE_NUMBER) return value_bool(false);
    
    int ch_id = (int)argv[0].number;
    Channel *ch = find_channel(ch_id);
    
    if (ch == NULL || ch->closed) return value_bool(false);
    
    pthread_mutex_lock(&ch->mutex);
    
    // バッファが満杯なら待機
    while (ch->count >= ch->capacity && !ch->closed) {
        pthread_cond_wait(&ch->not_full, &ch->mutex);
    }
    
    if (ch->closed) {
        pthread_mutex_unlock(&ch->mutex);
        return value_bool(false);
    }
    
    // 値をバッファに追加
    ch->buffer[ch->tail] = value_copy(argv[1]);
    ch->tail = (ch->tail + 1) % ch->capacity;
    ch->count++;
    
    pthread_cond_signal(&ch->not_empty);
    pthread_mutex_unlock(&ch->mutex);
    
    return value_bool(true);
}

// チャネル受信(チャネルID) → 値
Value builtin_channel_receive(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_null();
    
    int ch_id = (int)argv[0].number;
    Channel *ch = find_channel(ch_id);
    
    if (ch == NULL) return value_null();
    
    pthread_mutex_lock(&ch->mutex);
    
    // バッファが空なら待機
    while (ch->count == 0 && !ch->closed) {
        pthread_cond_wait(&ch->not_empty, &ch->mutex);
    }
    
    if (ch->count == 0) {
        pthread_mutex_unlock(&ch->mutex);
        return value_null();  // closed かつ空
    }
    
    // 値を取り出す
    Value result = ch->buffer[ch->head];
    ch->head = (ch->head + 1) % ch->capacity;
    ch->count--;
    
    pthread_cond_signal(&ch->not_full);
    pthread_mutex_unlock(&ch->mutex);
    
    return result;
}

// チャネル閉じる(チャネルID)
Value builtin_channel_close(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_null();
    
    int ch_id = (int)argv[0].number;
    Channel *ch = find_channel(ch_id);
    
    if (ch) {
        pthread_mutex_lock(&ch->mutex);
        ch->closed = true;
        pthread_cond_broadcast(&ch->not_empty);
        pthread_cond_broadcast(&ch->not_full);
        pthread_mutex_unlock(&ch->mutex);
    }
    
    return value_null();
}

// チャネル試送信(チャネルID, 値) → 真偽（非ブロッキング）
Value builtin_channel_try_send(int argc, Value *argv) {
    if (argc < 2 || argv[0].type != VALUE_NUMBER) return value_bool(false);
    
    int ch_id = (int)argv[0].number;
    Channel *ch = find_channel(ch_id);
    
    if (ch == NULL || ch->closed) return value_bool(false);
    
    pthread_mutex_lock(&ch->mutex);
    
    if (ch->count >= ch->capacity || ch->closed) {
        pthread_mutex_unlock(&ch->mutex);
        return value_bool(false);
    }
    
    ch->buffer[ch->tail] = value_copy(argv[1]);
    ch->tail = (ch->tail + 1) % ch->capacity;
    ch->count++;
    
    pthread_cond_signal(&ch->not_empty);
    pthread_mutex_unlock(&ch->mutex);
    
    return value_bool(true);
}

// チャネル試受信(チャネルID) → 辞書{成功, 値}（非ブロッキング）
Value builtin_channel_try_receive(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) {
        Value d = value_dict();
        dict_set(&d, "成功", value_bool(false));
        dict_set(&d, "値", value_null());
        return d;
    }
    
    int ch_id = (int)argv[0].number;
    Channel *ch = find_channel(ch_id);
    
    Value dict = value_dict();
    
    if (ch == NULL) {
        dict_set(&dict, "成功", value_bool(false));
        dict_set(&dict, "値", value_null());
        return dict;
    }
    
    pthread_mutex_lock(&ch->mutex);
    
    if (ch->count == 0) {
        pthread_mutex_unlock(&ch->mutex);
        dict_set(&dict, "成功", value_bool(false));
        dict_set(&dict, "値", value_null());
        return dict;
    }
    
    Value result = ch->buffer[ch->head];
    ch->head = (ch->head + 1) % ch->capacity;
    ch->count--;
    
    pthread_cond_signal(&ch->not_full);
    pthread_mutex_unlock(&ch->mutex);
    
    dict_set(&dict, "成功", value_bool(true));
    dict_set(&dict, "値", result);
    return dict;
}

// チャネル残量(チャネルID) → 数値
Value builtin_channel_count(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_number(0);
    
    int ch_id = (int)argv[0].number;
    Channel *ch = find_channel(ch_id);
    
    if (ch == NULL) return value_number(0);
    
    pthread_mutex_lock(&ch->mutex);
    int count = ch->count;
    pthread_mutex_unlock(&ch->mutex);
    
    return value_number(count);
}

// チャネル選択(チャネルID配列, タイムアウト秒=-1) → 辞書{番号, 値}
Value builtin_channel_select(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_ARRAY) return value_null();
    
    int ch_count = argv[0].array.length;
    if (ch_count <= 0 || (size_t)ch_count > SIZE_MAX / sizeof(Channel *)) return value_null();
    
    double timeout_sec = -1.0;
    if (argc > 1 && argv[1].type == VALUE_NUMBER) {
        timeout_sec = argv[1].number;
    }
    
    struct timespec deadline;
    bool has_deadline = (timeout_sec >= 0);
    if (has_deadline) {
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_sec += (long)timeout_sec;
        deadline.tv_nsec += (long)((timeout_sec - (long)timeout_sec) * 1000000000);
        if (deadline.tv_nsec >= 1000000000) {
            deadline.tv_sec++;
            deadline.tv_nsec -= 1000000000;
        }
    }
    
    // チャネル配列を取得
    Channel **channels = malloc(sizeof(Channel *) * ch_count);
    if (!channels) return value_null();
    for (int i = 0; i < ch_count; i++) {
        int cid = (int)argv[0].array.elements[i].number;
        channels[i] = find_channel(cid);
    }
    
    // ラウンドロビンで各チャネルをポーリング
    while (1) {
        for (int i = 0; i < ch_count; i++) {
            Channel *ch = channels[i];
            if (!ch) continue;
            
            pthread_mutex_lock(&ch->mutex);
            if (ch->closed) { pthread_mutex_unlock(&ch->mutex); continue; }
            if (ch->count > 0) {
                Value result = ch->buffer[ch->head];
                ch->head = (ch->head + 1) % ch->capacity;
                ch->count--;
                pthread_cond_signal(&ch->not_full);
                pthread_mutex_unlock(&ch->mutex);
                
                Value dict = value_dict();
                dict_set(&dict, "番号", value_number(i));
                dict_set(&dict, "値", result);
                free(channels);
                return dict;
            }
            pthread_mutex_unlock(&ch->mutex);
        }
        
        // タイムアウトチェック
        if (has_deadline) {
            struct timespec now;
            clock_gettime(CLOCK_REALTIME, &now);
            if (now.tv_sec > deadline.tv_sec ||
                (now.tv_sec == deadline.tv_sec && now.tv_nsec >= deadline.tv_nsec)) {
                free(channels);
                return value_null();
            }
        }
        
        // 全チャネルが閉じていればnull
        bool all_closed = true;
        for (int i = 0; i < ch_count; i++) {
            if (channels[i] && !channels[i]->closed) {
                all_closed = false;
                break;
            }
        }
        if (all_closed) {
            free(channels);
            return value_null();
        }
        
        usleep(500);  // 0.5ms スリープ
    }
}

// =============================================================================
// スケジューラ - 内部ヘルパー
// =============================================================================

static bool schedule_wait(ScheduledTask *task, double seconds) {
    pthread_mutex_lock(&g_runtime.schedule_mutex);
    if (seconds > 0 && seconds <= 2147483647) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += (long)seconds;
        until.tv_nsec += (long)((seconds - (long)seconds) * 1e9);
        if (until.tv_nsec >= 1000000000) {
            until.tv_sec++;
            until.tv_nsec -= 1000000000;
        }
        while (task->active && !stopping) {
            int rc = pthread_cond_timedwait(&background_changed, &g_runtime.schedule_mutex, &until);
            if (rc == ETIMEDOUT) break;
            if (rc) task->active = false;
        }
    }
    bool active = task->active && !stopping && seconds >= 0 && seconds <= 2147483647;
    pthread_mutex_unlock(&g_runtime.schedule_mutex);
    return active;
}

static void *schedule_task_runner(void *arg) {
    ScheduledTask *task = (ScheduledTask *)arg;
    double delay = task->delay_sec;
    while (schedule_wait(task, delay)) {
        
        // 関数を実行
        if (task->function.type == VALUE_BUILTIN) {
            task->function.builtin.fn(0, NULL);
        } else if (task->function.type == VALUE_FUNCTION) {
            Evaluator *thread_eval = evaluator_new_detached();
            
            ASTNode *def = task->function.function.definition;
            ASTNode *body;
            
            if (def->type == NODE_LAMBDA) {
                body = def->lambda.body;
            } else {
                body = def->function.body;
            }
            
            Environment *local = env_new(task->function.function.closure);
            Environment *prev = thread_eval->current;
            thread_eval->current = local;
            
            evaluate(thread_eval, body);
            
            if (thread_eval->returning) {
                thread_eval->returning = false;
            }
            
            thread_eval->current = prev;
            env_release(local);
            evaluator_free(thread_eval);
        }
        
        if (!task->repeat) break;
        delay = task->interval_sec;
    }
    pthread_mutex_lock(&g_runtime.schedule_mutex);
    task->active = false;
    pthread_mutex_unlock(&g_runtime.schedule_mutex);
    background_done();
    return NULL;
}

static int start_schedule_locked(ScheduledTask *task) {
    if (stopping || pthread_create(&task->thread, NULL, schedule_task_runner, task)) {
        task->used = task->active = false;
        value_free(&task->function);
        return -1;
    }
    background_count++;
    pthread_detach(task->thread);
    return task->id;
}

// =============================================================================
// スケジューラ - 組み込み関数
// =============================================================================

// 定期実行(関数, 間隔秒) → スケジュールID
Value builtin_schedule_interval(int argc, Value *argv) {
    if (argc < 2) return value_number(-1);
    if (argv[0].type != VALUE_FUNCTION && argv[0].type != VALUE_BUILTIN) return value_number(-1);
    if (argv[1].type != VALUE_NUMBER) return value_number(-1);
    
    if (!g_runtime.initialized) async_runtime_init();
    
    pthread_mutex_lock(&g_runtime.schedule_mutex);
    
    int slot = -1;
    for (int i = 0; i < MAX_SCHEDULED_TASKS; i++) {
        if (!g_runtime.scheduled[i].used) {
            slot = i;
            break;
        }
    }
    
    if (slot < 0) {
        pthread_mutex_unlock(&g_runtime.schedule_mutex);
        return value_number(-1);
    }
    
    ScheduledTask *task = &g_runtime.scheduled[slot];
    memset(task, 0, sizeof(ScheduledTask));
    task->id = g_runtime.next_schedule_id++;
    task->function = value_copy(argv[0]);
    task->interval_sec = argv[1].number;
    task->delay_sec = 0;
    task->repeat = true;
    task->active = true;
    task->used = true;
    
    int task_id = start_schedule_locked(task);
    
    pthread_mutex_unlock(&g_runtime.schedule_mutex);
    
    return value_number(task_id);
}

// 遅延実行(関数, 遅延秒) → スケジュールID
Value builtin_schedule_delay(int argc, Value *argv) {
    if (argc < 2) return value_number(-1);
    if (argv[0].type != VALUE_FUNCTION && argv[0].type != VALUE_BUILTIN) return value_number(-1);
    if (argv[1].type != VALUE_NUMBER) return value_number(-1);
    
    if (!g_runtime.initialized) async_runtime_init();
    
    pthread_mutex_lock(&g_runtime.schedule_mutex);
    
    int slot = -1;
    for (int i = 0; i < MAX_SCHEDULED_TASKS; i++) {
        if (!g_runtime.scheduled[i].used) {
            slot = i;
            break;
        }
    }
    
    if (slot < 0) {
        pthread_mutex_unlock(&g_runtime.schedule_mutex);
        return value_number(-1);
    }
    
    ScheduledTask *task = &g_runtime.scheduled[slot];
    memset(task, 0, sizeof(ScheduledTask));
    task->id = g_runtime.next_schedule_id++;
    task->function = value_copy(argv[0]);
    task->interval_sec = 0;
    task->delay_sec = argv[1].number;
    task->repeat = false;
    task->active = true;
    task->used = true;
    
    int task_id = start_schedule_locked(task);
    
    pthread_mutex_unlock(&g_runtime.schedule_mutex);
    
    return value_number(task_id);
}

// スケジュール停止(スケジュールID)
Value builtin_schedule_stop(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_null();
    
    int sched_id = (int)argv[0].number;
    
    pthread_mutex_lock(&g_runtime.schedule_mutex);
    for (int i = 0; i < MAX_SCHEDULED_TASKS; i++) {
        if (g_runtime.scheduled[i].used && g_runtime.scheduled[i].id == sched_id) {
            g_runtime.scheduled[i].active = false;
            pthread_cond_broadcast(&background_changed);
            break;
        }
    }
    pthread_mutex_unlock(&g_runtime.schedule_mutex);
    
    return value_null();
}

// 全スケジュール停止()
Value builtin_schedule_stop_all(int argc, Value *argv) {
    (void)argc;
    (void)argv;
    
    pthread_mutex_lock(&g_runtime.schedule_mutex);
    for (int i = 0; i < MAX_SCHEDULED_TASKS; i++) {
        if (g_runtime.scheduled[i].used) {
            g_runtime.scheduled[i].active = false;
        }
    }
    pthread_cond_broadcast(&background_changed);
    pthread_mutex_unlock(&g_runtime.schedule_mutex);
    
    return value_null();
}

// =============================================================================
// WebSocket - 内部ヘルパー
// =============================================================================

// URL解析: ws://host:port/path → host, port, path
static bool parse_ws_url(const char *url, char *host, int *port, char *path, bool *use_ssl) {
    *use_ssl = false;
    *port = 80;
    
    const char *p = url;
    
    if (strncmp(p, "wss://", 6) == 0) {
        *use_ssl = true;
        *port = 443;
        p += 6;
    } else if (strncmp(p, "ws://", 5) == 0) {
        p += 5;
    } else {
        return false;
    }
    
    // ホスト名を取得
    const char *host_start = p;
    while (*p && *p != ':' && *p != '/' && *p != '?') p++;
    int host_len = (int)(p - host_start);
    if (host_len >= 255) return false;
    memcpy(host, host_start, host_len);
    host[host_len] = '\0';
    
    // ポート番号
    if (*p == ':') {
        p++;
        *port = atoi(p);
        while (*p && *p != '/') p++;
    }
    
    // パス
    if (*p == '/') {
        strncpy(path, p, 1023);
        path[1023] = '\0';
    } else {
        strcpy(path, "/");
    }
    
    return true;
}

// Base64エンコード（WebSocketハンドシェイク用）
static const char b64_table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void base64_encode(const unsigned char *input, int length, char *output) {
    int i, j = 0;
    for (i = 0; i < length - 2; i += 3) {
        output[j++] = b64_table[(input[i] >> 2) & 0x3F];
        output[j++] = b64_table[((input[i] & 0x3) << 4) | ((input[i+1] >> 4) & 0xF)];
        output[j++] = b64_table[((input[i+1] & 0xF) << 2) | ((input[i+2] >> 6) & 0x3)];
        output[j++] = b64_table[input[i+2] & 0x3F];
    }
    if (i < length) {
        output[j++] = b64_table[(input[i] >> 2) & 0x3F];
        if (i + 1 < length) {
            output[j++] = b64_table[((input[i] & 0x3) << 4) | ((input[i+1] >> 4) & 0xF)];
            output[j++] = b64_table[(input[i+1] & 0xF) << 2];
        } else {
            output[j++] = b64_table[(input[i] & 0x3) << 4];
            output[j++] = '=';
        }
        output[j++] = '=';
    }
    output[j] = '\0';
}

// ランダムなWebSocketキーを生成
static void generate_ws_key(char *key) {
    unsigned char random_bytes[16];
    for (int i = 0; i < 16; i++) {
        random_bytes[i] = rand() & 0xFF;
    }
    base64_encode(random_bytes, 16, key);
}

// WebSocketハンドシェイク
static bool ws_handshake(int sockfd, const char *host, int port, const char *path) {
    char key[32];
    generate_ws_key(key);
    
    char request[2048];
    snprintf(request, sizeof(request),
        "GET %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: %s\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "\r\n",
        path, host, port, key);
    
    if (send(sockfd, request, strlen(request), 0) < 0) {
        return false;
    }
    
    // レスポンスを読み取り
    char response[4096];
    int total = 0;
    while (total < (int)sizeof(response) - 1) {
        int n = (int)recv(sockfd, response + total, sizeof(response) - 1 - total, 0);
        if (n <= 0) break;
        total += n;
        response[total] = '\0';
        if (strstr(response, "\r\n\r\n")) break;
    }
    
    // 101 Switching Protocols を確認
    if (strstr(response, "101") == NULL) {
        return false;
    }
    
    return true;
}

// WebSocketフレーム送信
static bool ws_send_frame(int sockfd, const char *data, int len) {
    int frame_size = 14 + len;  // ヘッダー最大10 + マスク4 + データ
    unsigned char *frame = malloc(frame_size);
    if (!frame) return false;
    int offset = 0;
    
    // FIN + TEXT opcode
    frame[offset++] = 0x81;
    
    // マスクビット + ペイロード長
    if (len <= 125) {
        frame[offset++] = 0x80 | len;
    } else if (len <= 65535) {
        frame[offset++] = 0x80 | 126;
        frame[offset++] = (len >> 8) & 0xFF;
        frame[offset++] = len & 0xFF;
    } else {
        frame[offset++] = 0x80 | 127;
        for (int i = 7; i >= 0; i--) {
            frame[offset++] = (len >> (8 * i)) & 0xFF;
        }
    }
    
    // マスクキー（ランダム）
    unsigned char mask[4];
    for (int i = 0; i < 4; i++) {
        mask[i] = rand() & 0xFF;
    }
    memcpy(frame + offset, mask, 4);
    offset += 4;
    
    // マスク済みデータ
    for (int i = 0; i < len; i++) {
        frame[offset++] = data[i] ^ mask[i % 4];
    }
    
    int sent = 0;
    while (sent < offset) {
        int n = (int)send(sockfd, (const char *)(frame + sent), offset - sent, 0);
        if (n <= 0) { free(frame); return false; }
        sent += n;
    }
    
    free(frame);
    return true;
}

// WebSocketフレーム受信
static int ws_recv_frame(int sockfd, char *buffer, int buf_size, double timeout_sec) {
    // タイムアウト設定
    struct timeval tv;
    tv.tv_sec = (long)timeout_sec;
    tv.tv_usec = (long)((timeout_sec - (long)timeout_sec) * 1000000);
#ifdef _WIN32
    setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
#else
    setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
    
    unsigned char header[2];
    int n = (int)recv(sockfd, (char *)header, 2, 0);
    if (n <= 0) return -1;
    
    // opcode確認
    int opcode = header[0] & 0x0F;
    if (opcode == 0x8) return -2;  // Close frame
    
    bool masked = (header[1] & 0x80) != 0;
    int payload_len = header[1] & 0x7F;
    
    if (payload_len == 126) {
        unsigned char len16[2];
        if (recv(sockfd, (char *)len16, 2, 0) != 2) return -1;
        payload_len = (len16[0] << 8) | len16[1];
    } else if (payload_len == 127) {
        unsigned char len64[8];
        if (recv(sockfd, (char *)len64, 8, 0) != 8) return -1;
        payload_len = 0;
        for (int i = 0; i < 8; i++) {
            payload_len = (payload_len << 8) | len64[i];
        }
    }
    
    if (payload_len >= buf_size) payload_len = buf_size - 1;
    
    // マスクキー
    unsigned char mask[4] = {0};
    if (masked) {
        if (recv(sockfd, (char *)mask, 4, 0) != 4) return -1;
    }
    
    // ペイロード
    int received = 0;
    while (received < payload_len) {
        n = (int)recv(sockfd, buffer + received, payload_len - received, 0);
        if (n <= 0) break;
        received += n;
    }
    
    // アンマスク
    if (masked) {
        for (int i = 0; i < received; i++) {
            buffer[i] ^= mask[i % 4];
        }
    }
    
    buffer[received] = '\0';
    return received;
}

// =============================================================================
// WebSocket - 組み込み関数
// =============================================================================

// WS接続(URL) → 接続ID
Value builtin_ws_connect(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_STRING) return value_number(-1);
    
    if (!g_runtime.initialized) async_runtime_init();
    
    char host[256] = {0};
    int port = 80;
    char path[1024] = {0};
    bool use_ssl = false;
    
    if (!parse_ws_url(argv[0].string.data, host, &port, path, &use_ssl)) {
        return value_number(-1);
    }
    
    // SSL/TLSは現在未サポート（ws://のみ）
    if (use_ssl) {
        fprintf(stderr, "警告: wss:// は現在未サポートです。ws:// を使用してください。\n");
        return value_number(-1);
    }
    
    // ソケット作成
    struct hostent *he = gethostbyname(host);
    if (he == NULL) return value_number(-1);
    
    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0) return value_number(-1);
    
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    memcpy(&addr.sin_addr, he->h_addr_list[0], he->h_length);
    
    if (connect(sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(sockfd);
        return value_number(-1);
    }
    
    // WebSocketハンドシェイク
    if (!ws_handshake(sockfd, host, port, path)) {
        close(sockfd);
        return value_number(-1);
    }
    
    // 接続を保存
    pthread_mutex_lock(&g_ws_mutex);
    
    int slot = -1;
    for (int i = 0; i < MAX_WS_CONNECTIONS; i++) {
        if (!g_ws_connections[i].used) {
            slot = i;
            break;
        }
    }
    
    if (slot < 0) {
        close(sockfd);
        pthread_mutex_unlock(&g_ws_mutex);
        return value_number(-1);
    }
    
    g_ws_connections[slot].id = g_next_ws_id++;
    g_ws_connections[slot].sockfd = sockfd;
    g_ws_connections[slot].connected = true;
    g_ws_connections[slot].used = true;
    g_ws_connections[slot].is_ssl = false;
    snprintf(g_ws_connections[slot].host, sizeof(g_ws_connections[slot].host),
             "%s", host);
    g_ws_connections[slot].port = port;
    if (pthread_mutex_init(&g_ws_connections[slot].mutex, NULL) != 0) {
        g_ws_connections[slot].used = false;
        close(sockfd);
        pthread_mutex_unlock(&g_ws_mutex);
        return value_number(-1);
    }
    
    int ws_id = g_ws_connections[slot].id;
    pthread_mutex_unlock(&g_ws_mutex);
    
    return value_number(ws_id);
}

// WS送信(接続ID, メッセージ) → 真偽
Value builtin_ws_send(int argc, Value *argv) {
    if (argc < 2 || argv[0].type != VALUE_NUMBER || argv[1].type != VALUE_STRING) {
        return value_bool(false);
    }
    
    int ws_id = (int)argv[0].number;
    
    WSConnection *conn = ws_acquire(ws_id);
    if (!conn) return value_bool(false);
    bool result = ws_send_frame(conn->sockfd, argv[1].string.data, argv[1].string.byte_length);
    ws_release(conn, false);
    
    return value_bool(result);
}

// WS受信(接続ID, タイムアウト秒=5) → メッセージ文字列
Value builtin_ws_receive(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_null();
    
    int ws_id = (int)argv[0].number;
    double timeout = 5.0;
    if (argc > 1 && argv[1].type == VALUE_NUMBER) {
        timeout = argv[1].number;
    }
    
    WSConnection *conn = ws_acquire(ws_id);
    if (!conn) return value_null();
    char buffer[65536];
    int len = ws_recv_frame(conn->sockfd, buffer, sizeof(buffer), timeout);
    ws_release(conn, len == -2);
    if (len < 0) return value_null();
    
    return value_string(buffer);
}

// WS切断(接続ID)
Value builtin_ws_close(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_null();
    
    int ws_id = (int)argv[0].number;
    
    pthread_mutex_lock(&g_ws_mutex);
    for (int i = 0; i < MAX_WS_CONNECTIONS; i++) {
        if (g_ws_connections[i].used && g_ws_connections[i].id == ws_id) {
            ws_close_locked(&g_ws_connections[i], true);
            break;
        }
    }
    pthread_mutex_unlock(&g_ws_mutex);
    
    return value_null();
}

// WS状態(接続ID) → "接続中"/"切断"
Value builtin_ws_status(int argc, Value *argv) {
    if (argc < 1 || argv[0].type != VALUE_NUMBER) return value_string("不明");
    
    int ws_id = (int)argv[0].number;
    
    pthread_mutex_lock(&g_ws_mutex);
    for (int i = 0; i < MAX_WS_CONNECTIONS; i++) {
        if (g_ws_connections[i].used && g_ws_connections[i].id == ws_id) {
            bool connected = g_ws_connections[i].connected;
            pthread_mutex_unlock(&g_ws_mutex);
            return value_string(connected ? "接続中" : "切断");
        }
    }
    pthread_mutex_unlock(&g_ws_mutex);
    
    return value_string("不明");
}
