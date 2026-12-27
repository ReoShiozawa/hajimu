#include "dev_cli.h"
#include "tooling.h"
#include "evaluator.h"
#include "http.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define TokenType WinTokenType
#include <windows.h>
#undef TokenType
#include <wchar.h>
#else
#include <dirent.h>
#include <spawn.h>
#include <signal.h>
#include <time.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

typedef enum { FORMAT, LINT, TEST } Action;
typedef struct {
    Action action;
    bool check, write, list, fail_fast;
    int timeout, indent;
    const char *filter;
    char **files;
    size_t count, capacity;
} Command;

#ifdef _WIN32
static wchar_t *wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    wchar_t *w = n ? malloc((size_t)n * sizeof(*w)) : NULL;
    if (w) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n);
    return w;
}
#endif

static bool is_source(const char *path, bool tests_only) {
    const char *dot = strrchr(path, '.');
    if (!dot || (strcmp(dot, ".jp") && strcmp(dot, ".haj") && strcmp(dot, ".hajimu"))) return false;
    if (!tests_only) return true;
    size_t n = (size_t)(dot - path);
    return !strncmp(path, "test_", 5) ||
        (n >= 5 && (!strncmp(dot-5, "_test", 5) || !strncmp(dot-5, ".test", 5)));
}

static bool gather(Command *cmd, const char *path, const char *base, int depth);

static bool visit(Command *cmd, const char *dir, const char *name, int depth) {
    if (*name == '.' || !strcmp(name, "hajimu_packages") || !strcmp(name, "node_modules") ||
        !strcmp(name, "build") || !strcmp(name, "dist")) return true;
    size_t n = strlen(dir) + strlen(name) + 2;
    char *path = malloc(n);
    if (!path) return false;
    snprintf(path, n, "%s/%s", dir, name);
    bool ok = gather(cmd, path, name, depth+1);
    free(path);
    return ok;
}

static bool gather(Command *cmd, const char *path, const char *base, int depth) {
    if (depth > 64) return false;
#ifdef _WIN32
    wchar_t *w = wide(path);
    if (!w) return false;
    DWORD attrs = GetFileAttributesW(w);
    if (attrs == INVALID_FILE_ATTRIBUTES || attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
        free(w);
        return depth && attrs != INVALID_FILE_ATTRIBUTES;
    }
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
        size_t n = wcslen(w) + 3;
        wchar_t *pattern = malloc(n * sizeof(*pattern));
        if (!pattern) { free(w); return false; }
        swprintf(pattern, n, L"%ls/*", w);
        free(w);
        WIN32_FIND_DATAW data;
        HANDLE h = FindFirstFileW(pattern, &data);
        free(pattern);
        if (h == INVALID_HANDLE_VALUE) return false;
        bool ok = true;
        do {
            char name[4 * MAX_PATH];
            if (!WideCharToMultiByte(CP_UTF8, 0, data.cFileName, -1, name, sizeof(name), NULL, NULL) ||
                !visit(cmd, path, name, depth)) { ok = false; break; }
        } while (FindNextFileW(h, &data));
        ok = ok && GetLastError() == ERROR_NO_MORE_FILES;
        FindClose(h);
        return ok;
    }
    free(w);
#else
    struct stat st;
    if (lstat(path, &st)) return false;
    if (S_ISDIR(st.st_mode)) {
        DIR *dir = opendir(path);
        if (!dir) return false;
        bool ok = true;
        for (;;) {
            errno = 0;
            struct dirent *entry = readdir(dir);
            if (!entry) { ok = !errno; break; }
            if (!visit(cmd, path, entry->d_name, depth)) { ok = false; break; }
        }
        closedir(dir);
        return ok;
    }
    if (!S_ISREG(st.st_mode)) return depth != 0;
#endif
    if (!is_source(base, depth && cmd->action == TEST)) return depth != 0;
    if (cmd->filter && !strstr(path, cmd->filter)) return true;
    if (cmd->count == cmd->capacity) {
        size_t cap = cmd->capacity ? cmd->capacity * 2 : 16;
        char **p = realloc(cmd->files, cap * sizeof(*p));
        if (!p) return false;
        cmd->files = p;
        cmd->capacity = cap;
    }
    char *copy = strdup(path);
    if (!copy) return false;
    cmd->files[cmd->count++] = copy;
    return true;
}

static int compare_paths(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

// シェルを介さず、テストごとに評価器・GC・終了状態を分離する。
static int test_file(const char *self, const char *path, int timeout) {
    fflush(NULL);
#ifdef _WIN32
    (void)self;
    wchar_t exe[32768];
    DWORD len = GetModuleFileNameW(NULL, exe, 32768);
    wchar_t *file = wide(path);
    if (!file || !len || len >= 32768) { free(file); return 2; }
    size_t n = len + wcslen(file) + 32;
    wchar_t *line = malloc(n * sizeof(*line));
    if (!line) { free(file); return 2; }
    swprintf(line, n, L"\"%ls\" --test-file \"%ls\"", exe, file);
    free(file);
    STARTUPINFOW si = {0};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessW(exe, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    free(line);
    if (!ok) return 2;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, timeout * 1000) == WAIT_OBJECT_0)
        GetExitCodeProcess(pi.hProcess, &code);
    else {
        fprintf(stderr, "%s: タイムアウト（%d秒）\n", path, timeout);
        if (TerminateProcess(pi.hProcess, 1)) WaitForSingleObject(pi.hProcess, INFINITE);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code != 0;
#else
    pid_t pid;
    char *args[] = {(char *)self, "--test-file", (char *)path, NULL};
    int err = posix_spawnp(&pid, self, NULL, NULL, args, environ);
    if (err) { fprintf(stderr, "%s: %s\n", self, strerror(err)); return 2; }
    struct timespec start, now, delay = {0, 10000000};
    int status;
    if (!clock_gettime(CLOCK_MONOTONIC, &start)) {
        for (;;) {
            pid_t rc = waitpid(pid, &status, WNOHANG);
            if (rc == pid) return !WIFEXITED(status) || WEXITSTATUS(status) != 0;
            if (rc < 0 && errno != EINTR) return 2;
            if (clock_gettime(CLOCK_MONOTONIC, &now)) break;
            if (now.tv_sec - start.tv_sec > timeout ||
                (now.tv_sec - start.tv_sec == timeout && now.tv_nsec >= start.tv_nsec)) break;
            nanosleep(&delay, NULL);
        }
    }
    fprintf(stderr, "%s: タイムアウト（%d秒）\n", path, timeout);
    kill(pid, SIGKILL);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return 1;
#endif
}

static char *read_source(const char *path) {
    FILE *file = stdin;
    if (strcmp(path, "-")) {
#ifdef _WIN32
        wchar_t *w = wide(path);
        file = w ? _wfopen(w, L"rb") : NULL;
        free(w);
#else
        file = fopen(path, "rb");
#endif
    }
    if (!file) return NULL;
    size_t size = 0, capacity = 4096;
    char *data = malloc(capacity);
    while (data) {
        int c = getc(file);
        if (c == EOF || !c) {
            if (!c || ferror(file)) { free(data); data = NULL; }
            else data[size] = 0;
            break;
        }
        if (size + 1 == capacity) {
            char *grown = capacity < 16 * 1024 * 1024 ? realloc(data, capacity * 2) : NULL;
            if (!grown) { free(data); data = NULL; break; }
            data = grown;
            capacity *= 2;
        }
        data[size++] = (char)c;
    }
    if (file != stdin) fclose(file);
    return data;
}

// 同じディレクトリで完成させてから入れ替え、途中失敗・外部編集時には原本を残す。
static bool replace_file(const char *path, const char *old, const char *formatted) {
    bool ok = false;
    size_t len = strlen(formatted);
#ifdef _WIN32
    wchar_t *w = wide(path);
    if (!w) return false;
    size_t n = wcslen(w) + 32;
    wchar_t *tmp = malloc(n * sizeof(*tmp));
    if (!tmp) { free(w); return false; }
    swprintf(tmp, n, L"%ls.fmt.%lu", w, GetCurrentProcessId());
    HANDLE file = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written;
        ok = WriteFile(file, formatted, (DWORD)len, &written, NULL) && written == len && FlushFileBuffers(file);
        if (!CloseHandle(file)) ok = false;
        char *current = read_source(path);
        ok = ok && current && !strcmp(current, old) && ReplaceFileW(w, tmp, NULL, 0, NULL, NULL);
        free(current);
        if (!ok) DeleteFileW(tmp);
    }
    free(w);
#else
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1) return false;
    size_t n = strlen(path) + 16;
    char *tmp = malloc(n);
    if (!tmp) return false;
    snprintf(tmp, n, "%s.fmt.XXXXXX", path);
    int fd = mkstemp(tmp);
    if (fd >= 0) {
        FILE *file = fdopen(fd, "wb");
        if (!file) close(fd);
        else {
            ok = fwrite(formatted, 1, len, file) == len && !fflush(file) &&
                 !fchmod(fd, st.st_mode & 0777) && !fsync(fd);
            if (fclose(file)) ok = false;
        }
        char *current = read_source(path);
        ok = ok && current && !strcmp(current, old) && !rename(tmp, path);
        free(current);
        if (!ok) unlink(tmp);
    }
#endif
    free(tmp);
    return ok;
}

static int lint(const char *path, const char *source) {
    Value report = hajimu_analyze_source(source, path);
    bool bad = !dict_get(&report, "valid").boolean;
    const char *groups[] = {"diagnostics", "warnings"};
    for (int g = 0; g < 2; g++) {
        Value issues = dict_get(&report, groups[g]);
        for (int i = 0; i < issues.array.length; i++) {
            Value *d = &issues.array.elements[i];
            fprintf(stderr, "%s:%d:%d: %s %s\n", path, (int)dict_get(d, "line").number,
                    (int)dict_get(d, "column").number,
                    g ? dict_get(d, "code").string.data : "syntax", dict_get(d, "message").string.data);
            bad = true;
        }
    }
    value_free(&report);
    return bad;
}

static int process(const Command *cmd, const char *self, const char *path) {
    if (cmd->list) { puts(path); return 0; }
    if (cmd->action == TEST) {
        printf("RUN  %s\n", path);
        int result = test_file(self, path, cmd->timeout);
        printf("%s %s\n", result ? "FAIL" : "PASS", path);
        return result;
    }
    char *source = read_source(path);
    if (!source) { fprintf(stderr, "%s: ソースを読み込めません\n", path); return 2; }
    int result = 0;
    if (cmd->action == LINT) result = lint(path, source);
    else {
        char *out = hajimu_format(source, path, cmd->indent);
        if (!out) { fprintf(stderr, "%s: 安全に整形できません\n", path); result = 2; }
        else if (!cmd->write && !cmd->check) { if (fputs(out, stdout) == EOF) result = 2; }
        else if (strcmp(source, out)) {
            if (cmd->check) { puts(path); result = 1; }
            else if (!replace_file(path, source, out)) {
                fprintf(stderr, "%s: 保存できません。ファイルの変更や権限を確認してください\n", path);
                result = 2;
            } else puts(path);
        }
        free(out);
    }
    free(source);
    return result;
}

static int usage(int code) {
    fputs("hajimu fmt [--write | --check] [--indent-size 1..8] FILE...   整形（既定は標準出力）\n"
          "hajimu lint [FILE...]                    静的検査（既定は現在のディレクトリ）\n"
          "hajimu test [--list] [--filter TEXT] [--fail-fast] [--timeout 秒] [FILE...]  テスト（既定はtests、各60秒）\n"
          "ディレクトリは再帰的に検索します。fmt と lint では - で標準入力を読みます。\n",
          code ? stderr : stdout);
    return code;
}

int dev_command(int argc, char **argv) {
    if (argc < 2) return -1;
    if (argc==2 && !strcmp(argv[1],"--builtin-api")) {
        Value api=evaluator_builtin_api();
        Value json=json_encode(api);
        int status=json.type!=VALUE_STRING || puts(json.string.data)==EOF;
        value_free(&json);
        value_free(&api);
        return status;
    }
    Command cmd = {.indent = 4, .timeout = 60};
    if (!strcmp(argv[1], "fmt") || !strcmp(argv[1], "整形")) cmd.action = FORMAT;
    else if (!strcmp(argv[1], "lint") || !strcmp(argv[1], "静的検査")) cmd.action = LINT;
    else if (!strcmp(argv[1], "test") || !strcmp(argv[1], "テスト")) cmd.action = TEST;
    else return -1;

    int i = 2;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        if (!strcmp(argv[i], "--")) { i++; break; }
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) return usage(0);
        if (cmd.action == FORMAT && !strcmp(argv[i], "--check")) cmd.check = true;
        else if (cmd.action == FORMAT && !strcmp(argv[i], "--write")) cmd.write = true;
        else if (cmd.action == TEST && !strcmp(argv[i], "--list")) cmd.list = true;
        else if (cmd.action == TEST && !strcmp(argv[i], "--fail-fast")) cmd.fail_fast = true;
        else if (cmd.action == TEST && !strcmp(argv[i], "--filter") && i + 1 < argc) cmd.filter = argv[++i];
        else if ((cmd.action == TEST && !strcmp(argv[i], "--timeout")) ||
                 (cmd.action == FORMAT && !strcmp(argv[i], "--indent-size"))) {
            if (++i == argc) return usage(2);
            char *end;
            long n = strtol(argv[i], &end, 10);
            if (*end || n < 1 || n > (cmd.action == TEST ? 86400 : 8)) return usage(2);
            if (cmd.action == TEST) cmd.timeout = (int)n;
            else cmd.indent = (int)n;
        } else return usage(2);
    }
    if (cmd.write && cmd.check) return usage(2);
    if (i + 1 == argc && !strcmp(argv[i], "-") && cmd.action != TEST && !cmd.write)
        return process(&cmd, argv[0], "-");
    if (i == argc && cmd.action == FORMAT && !cmd.check && !cmd.write) return usage(2);
    int result = 0;
    do {
        const char *path = i == argc ? (cmd.action == TEST ? "tests" : ".") : argv[i];
        if (!gather(&cmd, path, path, 0)) {
            fprintf(stderr, "%s: 対象ファイルを確認してください\n", path);
            result = 2;
            goto cleanup;
        }
    } while (++i < argc);
    if (!cmd.count) { fprintf(stderr, "対象ファイルがありません\n"); result = 2; goto cleanup; }
    if (cmd.action == FORMAT && !cmd.check && !cmd.write && cmd.count > 1) {
        result = usage(2); goto cleanup;
    }
    qsort(cmd.files, cmd.count, sizeof(*cmd.files), compare_paths);
    size_t ran = 0, failed = 0;
    for (size_t j = 0; j < cmd.count; j++) {
        if (j && !strcmp(cmd.files[j], cmd.files[j-1])) continue;
        int rc = process(&cmd, argv[0], cmd.files[j]);
        ran++;
        if (rc) failed++;
        if (rc > result) result = rc;
        if (rc && cmd.fail_fast) break;
    }
    if (cmd.action == TEST && !cmd.list)
        printf("テストファイル: %zu 成功 / %zu 失敗 / %zu 実行\n", ran-failed, failed, ran);
cleanup:
    for (size_t j = 0; j < cmd.count; j++) free(cmd.files[j]);
    free(cmd.files);
    return result;
}
