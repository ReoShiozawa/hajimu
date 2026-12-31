// 実ネットワークを使わず、受信中の切断とスロット再利用を検査する。
#include "../src/async.c"
#include <assert.h>
#include <signal.h>

static void *receive_one(void *arg) {
    Value result = builtin_ws_receive(1, arg);
    assert(result.type == VALUE_NULL);
    return NULL;
}

static Value delayed(int argc, Value *argv) {
    (void)argc;
    (void)argv;
    abort();
}

static atomic_bool gate;
static atomic_int entered,should_not_run;

static Value blocked_native(int argc,Value *argv) {
    (void)argc;(void)argv;
    atomic_fetch_add(&entered,1);
    while (!atomic_load(&gate)) usleep(100);
    return value_number(87);
}
static Value queued_native(int argc,Value *argv) {
    (void)argc;(void)argv;
    atomic_fetch_add(&should_not_run,1);
    return value_number(12);
}
static bool is_state(Value *result,const char *want) {
    Value status=dict_get(result,"status");
    return status.type==VALUE_STRING && strcmp(status.string.data,want)==0;
}
typedef struct { Value id,result; } Waiter;
static void *wait_task_once(void *raw) {
    Waiter *w=raw;
    w->result=builtin_async_await_result(1,&w->id);
    return NULL;
}
static void test_async_lifecycle(void) {
    Evaluator *eval=evaluator_new();
    Value one=value_number(1);
    assert(builtin_pool_create(1,&one).boolean);
    Value job=value_builtin(blocked_native,"blocked",0,0);
    Value fast=value_builtin(queued_native,"queued",0,0);
    atomic_store(&gate,false);atomic_store(&entered,0);atomic_store(&should_not_run,0);
    Value running=builtin_async_run(1,&job);
    while (!atomic_load(&entered)) usleep(100);
    // 取消したslotを直後に解放して再利用。キュー内の古いjob IDは無視する。
    for (int i=0;i<1000;i++) {
        Value pending=builtin_async_run(1,&fast);
        assert(pending.number>0 && builtin_task_cancel(1,&pending).boolean);
        Value r=builtin_async_await_result(1,&pending);
        assert(is_state(&r,"cancelled"));value_free(&r);
    }
    assert(!atomic_load(&should_not_run));
    // native関数は強制停止しない。取消しても処理が戻るまではtimeout。
    assert(builtin_task_cancel(1,&running).boolean);
    Value poll[]={running,value_number(0)};
    Value r=builtin_async_await_result(2,poll);
    assert(is_state(&r,"timeout"));value_free(&r);
    // 同一taskの同時消費は禁止。他のwaiterがcondを破棄しない。
    Waiter waiter={running,value_null()};
    pthread_t thread;assert(!pthread_create(&thread,NULL,wait_task_once,&waiter));
    bool waiting=false;
    while(!waiting) {
        pthread_mutex_lock(&g_runtime.task_mutex);
        AsyncTask *slot=find_task_locked((int)running.number);
        waiting=slot && slot->waiter_active;
        pthread_mutex_unlock(&g_runtime.task_mutex);
        if(!waiting)usleep(100);
    }
    r=builtin_async_await_result(2,poll);
    assert(is_state(&r,"busy"));value_free(&r);
    atomic_store(&gate,true);
    assert(!pthread_join(thread,NULL));
    assert(is_state(&waiter.result,"cancelled"));value_free(&waiter.result);
    // 古いキューjobが新しいslotを上書きしないことを確認。
    Value current=builtin_async_run(1,&fast);
    r=builtin_async_await_result(1,&current);
    assert(is_state(&r,"completed")&&dict_get(&r,"value").number==12);
    value_free(&r);
    assert(atomic_load(&should_not_run)==1);
    evaluator_free(eval);
    eval=evaluator_new();
    r=builtin_async_await_result(1,&running);
    assert(is_state(&r,"unknown"));value_free(&r);
    Value newer=builtin_async_run(1,&fast);
    assert(newer.number>current.number);
    r=builtin_async_await_result(1,&newer);
    assert(is_state(&r,"completed"));value_free(&r);
    evaluator_free(eval);
    puts("Async cancellation, slot reuse, timeout, waiter ownership, generation passed");
}

int main(void) {
    alarm(30);
    for (int i = 1; i <= 200; i++) {
        int pair[2];
        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        WSConnection *c = &g_ws_connections[0];
        c->used = c->connected = true;
        c->sockfd = pair[0];
        c->id = i;
        assert(!pthread_mutex_init(&c->mutex, NULL));
        Value id = value_number(i);
        pthread_t t;
        assert(!pthread_create(&t, NULL, receive_one, &id));
        for (;;) {
            pthread_mutex_lock(&g_ws_mutex);
            unsigned users = c->users;
            pthread_mutex_unlock(&g_ws_mutex);
            if (users) break;
            usleep(100);
        }
        builtin_ws_close(1, &id);
        assert(!pthread_join(t, NULL));
        assert(!c->used && !c->users);
        close(pair[1]);
    }
    Evaluator *eval = evaluator_new();
    ASTNode *literal = node_string("{1}日本語", 1, 1);
    Value text = evaluate(eval, literal);
    assert(text.type == VALUE_STRING && !strcmp(text.string.data, "1日本語"));
    value_free(&text);
    node_free(literal);
    Value args[] = {value_builtin(delayed, "delayed", 0, 0), value_number(60)};
    assert(builtin_schedule_delay(2, args).number > 0);
    evaluator_free(eval);
    assert(!background_count);
    // 直前の世代のタイマーが次の実行環境で発火しないことを確認する。
    for (int i = 0; i < 50; ++i) {
        eval = evaluator_new();
        for (int j = 0; j < 4; ++j)
            assert(builtin_schedule_delay(2, args).number > 0);
        evaluator_free(eval);
        assert(!background_count && !g_runtime.initialized);
    }
    puts("WS lifecycle and interpolation passed");
    test_async_lifecycle();
}
