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
}
