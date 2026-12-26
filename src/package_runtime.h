#pragma once
// package.c からのみ取り込む。実行する引数はビルド時の固定表に限定する。
#if defined(_WIN32)
#include <process.h>
#elif !defined(HAJIMU_WASM)
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
#endif

static const struct RuntimeEntry {
    const char *name, *mac, *linux_deps, *windows;
} runtime_entries[] = {
#include "package_runtime.inc"
};

static const struct RuntimeEntry *runtime_find(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof(runtime_entries)/sizeof(runtime_entries[0]); i++)
        if (!strcmp(runtime_entries[i].name, name)) return &runtime_entries[i];
    return NULL;
}

bool package_runtime_known(const char *name) {
    return runtime_find(name) != NULL;
}

#ifdef __linux__
static bool runtime_is_ubuntu(void) {
    FILE *f = fopen("/etc/os-release", "r");
    if (!f) return false;
    bool ubuntu = false, version = false;
    char line[256];
    while (fgets(line,sizeof(line),f)) {
        line[strcspn(line,"\r\n")] = 0;
        if (!strcmp(line,"ID=ubuntu")) ubuntu = true;
        if (!strcmp(line,"VERSION_ID=\"24.04\"") || !strcmp(line,"VERSION_ID=24.04")) version = true;
    }
    fclose(f);
    return ubuntu && version;
}
#endif

int package_runtime(const char *name, bool install) {
    const struct RuntimeEntry *entry = runtime_find(name);
    if (!entry) {
        fprintf(stderr,"実行環境の定義がありません。公式パッケージ名を指定してください。\n");
        return 1;
    }
#if defined(HAJIMU_WASM) || (!defined(__APPLE__) && !defined(__linux__) && !defined(_WIN32))
    (void)install;
    fprintf(stderr,"このOSでは実行環境の導入に対応していません。\n");
    return 1;
#else
#ifdef __APPLE__
    char *args[32] = {"brew","install"};
    const char *deps = entry->mac;
    size_t count = 2;
#elif defined(_WIN32)
    char *args[32] = {"pacman","-S","--needed"};
    const char *deps = entry->windows;
    size_t count = 3;
#else
    char *args[32] = {"apt-get","install"};
    const char *deps = entry->linux_deps;
    size_t count = 2;
#endif
    if (!*deps) {
        puts("追加の導入コマンドなし");
        return 0;
    }
    char buf[1024], *state = NULL;
    if (strlen(deps) >= sizeof(buf)) return 1;
    strcpy(buf,deps);
    for (char *p = strtok_r(buf," ",&state); p; p = strtok_r(NULL," ",&state)) {
        if (count >= sizeof(args)/sizeof(args[0])-1) return 1;
        args[count++] = p;
    }
    for (size_t i=0; i<count; ++i) printf("%s%s", i?" ":"",args[i]);
    puts("");
    if (!install) return 0;
    fflush(stdout);
#ifdef _WIN32
    const char *system_name = getenv("MSYSTEM");
    if (!system_name || strcmp(system_name,"UCRT64")) {
        fprintf(stderr,"MSYS2 UCRT64から実行してください。\n");
        return 1;
    }
    // 作業フォルダーにある同名ファイルを自動的に起動しない。
    const char *path = getenv("PATH");
    char exe[MAX_PATH];
    DWORD n = path && *path ? SearchPathA(path,"pacman.exe",NULL,MAX_PATH,exe,NULL) : 0;
    if (n && n<MAX_PATH && _spawnv(_P_WAIT,exe,(const char *const *)args)==0) return 0;
#else
#ifdef __linux__
    if (!runtime_is_ubuntu()) {
        fprintf(stderr,"自動導入はUbuntu 24.04用です。\n");
        return 1;
    }
#endif
    pid_t child;
    int status;
    if (posix_spawnp(&child,args[0],NULL,NULL,args,environ)==0) {
        pid_t done;
        do { done=waitpid(child,&status,0); } while(done<0 && errno==EINTR);
        if (done==child && WIFEXITED(status) && WEXITSTATUS(status)==0) return 0;
    }
#endif
    fprintf(stderr,"実行環境の導入に失敗しました。パッケージマネージャーと権限を確認してください。\n");
    return 1;
#endif
}
