/**
 * 日本語プログラミング言語 - メインプログラム
 * 
 * エントリポイントとREPL
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <locale.h>
#include <time.h>
#ifndef _WIN32
#include <sys/resource.h>
#endif

/* Windows: コンソール UTF-8 設定を main() 决と履行するための最小ヘッダー。
 * windows.h 内の winnt.h が TokenType を enum 値として定義しており lexer.h の
 * typedef enum と衝突するため、マクロガードで保護してからインクルードする。 */
#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  define TokenType _winnt_TokenType_collision_guard_
#  include <windows.h>   /* SetConsoleOutputCP, SetConsoleMode, GetStdHandle */
#  undef TokenType
#  include <shellapi.h>  /* CommandLineToArgvW */
#  include <io.h>        /* _setmode, _fileno */
#  include <fcntl.h>    /* _O_BINARY */
#endif
#include "lexer.h"
#include "parser.h"
#include "ast.h"
#include "evaluator.h"
#include "package.h"
#include "bytecode.h"
#include "tooling.h"
#include "debug_protocol.h"
#include "dev_cli.h"
#include "app_bundle.h"
#include "gc.h"
#include "http.h"
static bool test_file_mode;

static bool debug_protocol_mode;
static bool profile_json_mode;

// =============================================================================
// バージョン情報
// =============================================================================

#define VERSION "1.6.0"
#define AUTHOR "Reo Shiozawa"

// =============================================================================
// ファイル読み込み
// =============================================================================

static double profile_now_ms(void) {
#ifdef _WIN32
    LARGE_INTEGER ticks,freq;
    if (QueryPerformanceFrequency(&freq) && QueryPerformanceCounter(&ticks) && freq.QuadPart>0)
        return (double)ticks.QuadPart*1000.0/(double)freq.QuadPart;
#else
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)==0)
        return (double)t.tv_sec*1000.0+(double)t.tv_nsec/1e6;
#endif
    return ((double)clock() * 1000.0) / (double)CLOCKS_PER_SEC;
}

static double cpu_ms(void) {
    return ((double)clock()*1000.0)/(double)CLOCKS_PER_SEC;
}

static Value peak_rss_bytes(void) {
#ifndef _WIN32
    struct rusage u;
    if (getrusage(RUSAGE_SELF,&u)==0) {
#if defined(__APPLE__)
        return value_number((double)u.ru_maxrss);
#else
        return value_number((double)u.ru_maxrss*1024.0);
#endif
    }
#endif
    // 対応していないOS・取得失敗は0と混同しない。
    return value_null();
}

static void emit_machine_profile(int exit_code,double read_ms,double parse_ms,double exec_ms,
                                  double cleanup_ms,double wall_ms,double cpu,
                                  GCProfile stats,Value ast) {
    if (!profile_json_mode) return;
    Value out=value_dict(),gc=value_dict();
    dict_set(&out,"schema_version",value_number(1));
    dict_set(&out,"exit_code",value_number(exit_code));
    dict_set(&out,"read_ms",value_number(read_ms));
    dict_set(&out,"parse_ms",value_number(parse_ms));
    dict_set(&out,"execute_ms",value_number(exec_ms));
    dict_set(&out,"cleanup_ms",value_number(cleanup_ms));
    dict_set(&out,"wall_total_ms",value_number(wall_ms));
    dict_set(&out,"cpu_total_ms",value_number(cpu));
    dict_set(&out,"process_peak_rss_bytes",peak_rss_bytes());
    dict_set(&gc,"environments_tracked",value_number((double)stats.environments_tracked));
    dict_set(&gc,"peak_live_environments",value_number(stats.peak_tracked));
    dict_set(&gc,"live_after_cleanup",value_number(stats.tracked));
    dict_set(&gc,"collections",value_number(stats.collections));
    dict_set(&gc,"collected_environments",value_number(stats.collected));
    dict_set(&out,"gc",gc);value_free(&gc);
    dict_set(&out,"ast_top",ast);
    Value text=json_encode(out);
    if(text.type==VALUE_STRING) fprintf(stderr,"HAJIMU_PROFILE %s\n",text.string.data);
    value_free(&text);value_free(&out);
}

static char *read_file(const char *path) {
#ifdef _WIN32
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    wchar_t *w = len ? malloc((size_t)len * sizeof(*w)) : NULL;
    FILE *file = w && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, len)
        ? _wfopen(w, L"rb") : NULL;
    free(w);
#else
    FILE *file = fopen(path, "rb");
#endif
    if (file == NULL) {
        fprintf(stderr, "エラー: ファイルを開けません: %s\n", path);
        return NULL;
    }
    
    // ファイルサイズを取得
    long length = fseek(file, 0L, SEEK_END) ? -1 : ftell(file);
    if (length < 0 || fseek(file, 0L, SEEK_SET)) {
        fprintf(stderr, "エラー: ファイルサイズを取得できません: %s\n", path);
        fclose(file);
        return NULL;
    }
    size_t file_size = (size_t)length;
    
    // バッファを確保
    char *buffer = malloc(file_size + 1);
    if (buffer == NULL) {
        fprintf(stderr, "エラー: メモリを確保できません\n");
        fclose(file);
        return NULL;
    }
    
    // ファイルを読み込む
    size_t bytes_read = fread(buffer, 1, file_size, file);
    if (bytes_read < file_size || memchr(buffer,0,bytes_read)) {
        fprintf(stderr, "エラー: ファイルを読み込めません: %s\n", path);
        free(buffer);
        fclose(file);
        return NULL;
    }
    
    buffer[bytes_read] = '\0';
    fclose(file);
    
    return buffer;
}

static char *read_program_source(const char *path) {
    if (hjpb_is_bytecode_file(path)) {
        HjpbMeta meta = {0};
        char *source = NULL;
        size_t source_len = 0;
        if (!hjpb_decode(path, &meta, &source, &source_len)) {
            fprintf(stderr, "エラー: バイトコードを読み込めません: %s\n", path);
            return NULL;
        }
        (void)source_len;
        return source;
    }

    return read_file(path);
}

// =============================================================================
// ファイル実行
// =============================================================================

static int run_file(const char *path, bool debug_mode, bool profile_mode, bool profile_ast_mode, int script_argc, char **script_argv) {
    double total_start_ms = profile_now_ms();
    double cpu_start=cpu_ms();
    double read_start_ms = total_start_ms;
    char *source = read_program_source(path);
    if (source == NULL) {
        double elapsed=profile_now_ms()-total_start_ms;
        emit_machine_profile(1,elapsed,0,0,0,elapsed,cpu_ms()-cpu_start,(GCProfile){0},value_null());
        return 1;
    }
    double read_end_ms = profile_now_ms();
    
    // パース
    double parse_start_ms = profile_now_ms();
    Parser parser;
    parser_init(&parser, source, path);
    
    ASTNode *program = parse_program(&parser);
    double parse_end_ms = profile_now_ms();
    
    if (parser_had_error(&parser)) {
        parser_free(&parser);
        node_free(program);
        free(source);
        if (profile_mode) {
            fprintf(stderr, "プロファイル: 読込 %.3f ms, パース %.3f ms, 実行 0.000 ms, 合計 %.3f ms\n",
                    read_end_ms - read_start_ms,
                    parse_end_ms - parse_start_ms,
                    profile_now_ms() - total_start_ms);
        }
        double end=profile_now_ms();
        emit_machine_profile(1,read_end_ms-read_start_ms,parse_end_ms-parse_start_ms,0,
                             end-parse_end_ms,end-total_start_ms,cpu_ms()-cpu_start,(GCProfile){0},value_null());
        return 1;
    }
    
    // デバッグ: ASTを表示
    #ifdef DEBUG
    printf("=== AST ===\n");
    ast_print(program, 0);
    printf("===========\n\n");
    #endif
    
    // 実行
    Evaluator *eval = evaluator_new();
    
    // 現在のファイルパスを設定（インポートの相対パス解決用）
    eval->current_file = path;
    
    // ソースコードを設定（エラー表示の行テキスト参照用）
    eval->source_code = source;
    
    // コマンドライン引数を「引数」変数として設定
    Value args_array = value_array_with_capacity(script_argc > 0 ? script_argc : 1);
    for (int i = 0; i < script_argc; i++) {
        Value argument=value_string(script_argv[i]);
        array_push(&args_array, argument);
        value_free(&argument);
    }
    env_define(eval->global, "引数", args_array, true);
    
    // デバッグモードを設定
    if (debug_protocol_mode) hajimu_debug_attach(eval);
    if (debug_mode) {
        evaluator_set_debug_mode(eval, true);
        printf("=== デバッグモード ===\n");
        printf("Enter: 次のステップ / 'v': 変数表示 / 'c': 継続実行\n\n");
    }
    if (profile_ast_mode) {
        evaluator_set_ast_profile_enabled(eval, true);
    }
    
    double eval_start_ms = profile_now_ms();
    Value result = evaluator_run(eval, program);
    double eval_end_ms = profile_now_ms();
    value_free(&result);  // 評価結果を所有したまま終了しない
    
    int exit_code = evaluator_had_error(eval) ? 1 : 0;
    if (test_file_mode && !exit_code) exit_code = evaluator_finish_tests();

    if (profile_ast_mode && !profile_json_mode) evaluator_print_ast_profile(eval,20);
    Value ast_summary=profile_json_mode&&profile_ast_mode?evaluator_ast_profile_value(eval,20):value_null();
    double cleanup_start=profile_now_ms();

    // クリーンアップ
    evaluator_free(eval);
    parser_free(&parser);
    node_free(program);
    free(source);
    double end=profile_now_ms();
    emit_machine_profile(exit_code,read_end_ms-read_start_ms,parse_end_ms-parse_start_ms,
                         eval_end_ms-eval_start_ms,end-cleanup_start,end-total_start_ms,
                         cpu_ms()-cpu_start,gc_profile_snapshot(g_gc),ast_summary);
    value_free(&ast_summary);

    if (profile_mode) {
        fprintf(stderr, "プロファイル: 読込 %.3f ms, パース %.3f ms, 実行 %.3f ms, 合計 %.3f ms\n",
                read_end_ms - read_start_ms,
                parse_end_ms - parse_start_ms,
                eval_end_ms - eval_start_ms,
                profile_now_ms() - total_start_ms);
    }
    
    return exit_code;
}

// =============================================================================
// REPL
// =============================================================================

// REPL ヒストリ
#define REPL_HISTORY_MAX 100
static char *repl_history[REPL_HISTORY_MAX];
static int repl_history_count = 0;

static void repl_history_add(const char *line) {
    if (repl_history_count > 0 && 
        strcmp(repl_history[repl_history_count - 1], line) == 0) {
        return;  // 直前と同じならスキップ
    }
    if (repl_history_count >= REPL_HISTORY_MAX) {
        free(repl_history[0]);
        memmove(repl_history, repl_history + 1, (REPL_HISTORY_MAX - 1) * sizeof(char *));
        repl_history_count--;
    }
    char *history_line = strdup(line);
    if (history_line == NULL) {
        return;
    }
    repl_history[repl_history_count++] = history_line;
}

static void repl_history_free(void) {
    for (int i = 0; i < repl_history_count; i++) {
        free(repl_history[i]);
    }
    repl_history_count = 0;
}

// 行が複数行ブロックの開始かどうかを判定
static bool needs_continuation(const char *line) {
    // ブロック開始キーワードの出現をカウント
    const char *keywords[] = {
        "関数 ", "もし ", "繰り返す",
        "条件 ", "各 ", "試行:", "型 ", "列挙 ",
        "照合 ", "生成関数 ", NULL
    };
    const char *english_keywords[] = {
        "function ", "fn ", "if ", "for ",
        "while ", "each ", "try:", "class ", "type ",
        "enum ", "match ", "generator ", "generator_function ", NULL
    };
    const char *end_keywords[] = {"終わり", "end", NULL};
    
    int open_count = 0;
    int close_count = 0;
    
    // 各行をチェック
    const char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;

        // 終わり/endをカウント
        for (int i = 0; end_keywords[i] != NULL; i++) {
            if (strncmp(p, end_keywords[i], strlen(end_keywords[i])) == 0) {
                close_count++;
                break;
            }
        }
        
        // 開始キーワードをカウント
        for (int i = 0; keywords[i] != NULL; i++) {
            if (strncmp(p, keywords[i], strlen(keywords[i])) == 0) {
                open_count++;
                break;
            }
        }
        for (int i = 0; english_keywords[i] != NULL; i++) {
            if (strncmp(p, english_keywords[i], strlen(english_keywords[i])) == 0) {
                open_count++;
                break;
            }
        }
        
        // 次の行に進む
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
    }
    
    return open_count > close_count;
}

static void run_repl(void) {
    printf("日本語プログラミング言語 v%s\n", VERSION);
    printf("作者: %s\n", AUTHOR);
    printf("終了するには「終了」と入力してください。\n");
    printf("複数行入力: 「関数」「もし」/ function, if 等の後、「終わり」/ end まで継続入力\n\n");
    
    Evaluator *eval = evaluator_new();
    char line[4096];
    char multiline_buffer[16384];
    bool in_multiline = false;
    
    while (true) {
        if (in_multiline) {
            printf("... ");
        } else {
            printf(">>> ");
        }
        fflush(stdout);
        
        if (fgets(line, sizeof(line), stdin) == NULL) {
            printf("\n");
            break;
        }
        
        // 改行を削除（CRLF 対応: \r\n どちらも除去）
        size_t len = strlen(line);
        if (len > 0 && line[len - 1] == '\n') {
            line[--len] = '\0';
        }
        if (len > 0 && line[len - 1] == '\r') {
            line[--len] = '\0';
        }
        
        // 空行はスキップ（複数行中でなければ）
        if (len == 0 && !in_multiline) continue;
        
        // 終了コマンド（複数行中でなければ）
        if (!in_multiline && 
            (strcmp(line, "終了") == 0 || 
             strcmp(line, "exit") == 0 ||
             strcmp(line, "quit") == 0)) {
            break;
        }
        
        // ヘルプコマンド
        if (!in_multiline && 
            (strcmp(line, "ヘルプ") == 0 || strcmp(line, "help") == 0)) {
            printf("\n使用可能なコマンド:\n");
            printf("  終了, exit, quit  - REPLを終了\n");
            printf("  ヘルプ, help      - このヘルプを表示\n");
            printf("  クリア, clear     - 画面をクリア\n");
            printf("  履歴, history     - 入力履歴を表示\n");
            printf("\n複数行入力:\n");
            printf("  「関数」「もし」や function, if 等のブロック開始で自動的に複数行モードに入ります。\n");
            printf("  「終わり」または end で対応するブロックを閉じると実行されます。\n");
            printf("\n");
            continue;
        }
        
        // クリアコマンド
        if (!in_multiline && 
            (strcmp(line, "クリア") == 0 || strcmp(line, "clear") == 0)) {
            printf("\033[2J\033[H");
            continue;
        }
        
        // 履歴表示
        if (!in_multiline && 
            (strcmp(line, "履歴") == 0 || strcmp(line, "history") == 0)) {
            printf("\n入力履歴:\n");
            for (int i = 0; i < repl_history_count; i++) {
                printf("  %d: %s\n", i + 1, repl_history[i]);
            }
            printf("\n");
            continue;
        }
        
        // 複数行バッファに追加
        if (in_multiline) {
            size_t buf_len = strlen(multiline_buffer);
            snprintf(multiline_buffer + buf_len, sizeof(multiline_buffer) - buf_len, "\n%s", line);
        } else {
            strncpy(multiline_buffer, line, sizeof(multiline_buffer) - 1);
            multiline_buffer[sizeof(multiline_buffer) - 1] = '\0';
        }
        
        // 複数行の継続が必要かチェック
        if (needs_continuation(multiline_buffer)) {
            in_multiline = true;
            continue;
        }
        
        in_multiline = false;
        char *input = multiline_buffer;
        
        // ヒストリに追加
        repl_history_add(input);
        
        // パースと実行
        Parser parser;
        parser_init(&parser, input, "<repl>");
        
        // 文キーワードで始まるかどうかを判定
        bool is_statement = false;
        {
            const char *stmt_prefixes[] = {
                "変数 ", "定数 ", "関数 ", "もし ", "繰り返す", "条件 ",
                "各 ", "試行:", "型 ", "列挙 ", "照合 ", "表示(",
                "取り込む", "投げる", "戻す ", "生成関数 ", "@",
                "var ", "let ", "const ", "function ", "fn ", "if ",
                "for ", "while ", "each ", "try:", "class ", "type ",
                "enum ", "match ", "print(", "import ", "use ",
                "throw ", "raise ", "return ", "generator ",
                "generator_function ",
                NULL
            };
            for (int i = 0; stmt_prefixes[i] != NULL; i++) {
                if (strncmp(input, stmt_prefixes[i], strlen(stmt_prefixes[i])) == 0) {
                    is_statement = true;
                    break;
                }
            }
            // 代入文の検出: 識別子の後に = がある
            if (!is_statement) {
                const char *eq = strstr(input, " = ");
                if (eq != NULL && strstr(input, "==") == NULL) {
                    is_statement = true;
                }
            }
        }
        
        if (!is_statement) {
            // 式として評価を試みる
            ASTNode *expr = parse_expression(&parser);
            
            if (!parser_had_error(&parser)) {
                // 式文としてラップ
                ASTNode *program = node_program(1, 1);
                ASTNode *stmt = node_expr_stmt(expr, 1, 1);
                block_add_statement(program, stmt);
                
                evaluator_clear_error(eval);
                Value result = evaluator_run(eval, program);
                
                if (!evaluator_had_error(eval) && result.type != VALUE_NULL) {
                    printf("\033[36m=> ");  // シアン色
                    value_print(result);
                    printf("\033[0m\n");    // リセット
                }
                
                node_free(program);
                parser_free(&parser);
                continue;
            }
            // 式パース失敗 → 文として再パース
            parser_free(&parser);
            parser_init(&parser, input, "<repl>");
        }
        
        // 文としてパース
        ASTNode *program = parse_program(&parser);
        
        if (!parser_had_error(&parser)) {
            evaluator_clear_error(eval);
            evaluator_run(eval, program);
        }
        
        node_free(program);
        parser_free(&parser);
    }
    
    repl_history_free();
    evaluator_free(eval);
    printf("さようなら！\n");
}

// =============================================================================
// 使用方法の表示
// =============================================================================

static void print_usage(const char *program_name) {
    printf("使用方法: %s [オプション] [ファイル]\n", program_name);
    printf("\n");
    printf("オプション:\n");
    printf("  -h, --help     このヘルプを表示\n");
    printf("  -v, --version  バージョン情報を表示\n");
    printf("  -d, --debug    デバッグモードで実行\n");
    printf("  -p, --profile  読み込み・パース・実行時間を表示\n");
    printf("      --profile-ast  ASTノード単位の評価時間を表示\n");
    printf("      --profile-json  実測時間・CPU・メモリ統計をJSONで標準エラーに出力\n");
    printf("  -t, --tokens   トークンを表示\n");
    printf("  -a, --ast      ASTを表示\n");
    printf("\n");
    printf("バイトコード (.hjp) 操作:\n");
    printf("  %s 構築 <ソース> [出力.hjp]       .jp/.haj/.hajimu をクロスプラットフォーム .hjp にコンパイル\n", program_name);
    printf("  %s 情報 <ファイル.hjp>            .hjp の内容、メタデータを表示\n", program_name);
    printf("\n");
    printf("開発ツール:\n");
    printf("  hajimu fmt [--check|--write] FILE   整形\n");
    printf("  hajimu build --app FILE DIR [素材...]  起動用アプリを新規フォルダに作成\n");
    printf("  hajimu lint [PATH...]              静的検査\n");
    printf("  hajimu test [--list] [PATH...]     テスト実行\n\n");
    printf("パッケージ管理:\n");
    printf("  hajimu audit              依存とレジストリのセキュリティ最低版を照合\n");
    printf("  %s パッケージ 初期化                  プロジェクトを初期化 (hajimu.json作成)\n", program_name);
    printf("  %s パッケージ 追加 <ユーザー/リポ>    パッケージをインストール\n", program_name);
    printf("  %s パッケージ 削除 <パッケージ名>     パッケージを削除\n", program_name);
    printf("  %s パッケージ 一覧                    インストール済みパッケージ一覧\n", program_name);
    printf("  %s パッケージ インストール             全依存パッケージをインストール\n", program_name);
    printf("  %s パッケージ 更新 [パッケージ名]       lockを更新して安全に入れ替え\n", program_name);
    printf("  %s パッケージ 検索 [語句]               公式レジストリを検索\n", program_name);
    printf("  %s パッケージ 検証 [hajimu.json]        マニフェストを検証\n", program_name);
    printf("  %s パッケージ 監査                      lockfileと導入状態を監査\n", program_name);
    printf("\n");
    printf("デュアルモードパッケージシステム:\n");
    printf("  スクリプトパッケージ: hajimu.json の \"entry\": \"main.jp\" → 純粋 .jp で動作\n");
    printf("  バイトコードパッケージ: \"entry\": \"main.hjp\" → HJPB バイトコード (macOS/Win/Linux 共通)\n");
    printf("  ネイティブビルド: 内容を確認し、--allow-scriptsを付けた場合だけ実行\n");
    printf("\n");
    printf("ファイルを指定しない場合、REPLモードで起動します。\n");
}

static void print_version(void) {
    printf("日本語プログラミング言語 v%s\n", VERSION);
    printf("作者: %s\n", AUTHOR);
}

// =============================================================================
// トークン表示
// =============================================================================

static void show_tokens(const char *source, const char *filename) {
    Lexer lexer;
    lexer_init(&lexer, source, filename);
    
    printf("=== トークン ===\n");
    
    Token token;
    while ((token = lexer_next(&lexer)).type != TOKEN_EOF) {
        char buffer[256];
        token_to_string(token, buffer, sizeof(buffer));
        printf("[%3d:%2d] %s\n", token.line, token.column, buffer);
        
        if (token.type == TOKEN_ERROR) break;
    }
    
    printf("================\n");
}

// =============================================================================
// AST表示
// =============================================================================

static void show_ast(const char *source, const char *filename) {
    Parser parser;
    parser_init(&parser, source, filename);
    
    ASTNode *program = parse_program(&parser);
    
    if (!parser_had_error(&parser)) {
        printf("=== AST ===\n");
        ast_print(program, 0);
        printf("===========\n");
    }
    
    node_free(program);
    parser_free(&parser);
}

// =============================================================================
// 構築コマンド: .jp/.haj/.hajimu → .hjp バイトコードコンパイル
// =============================================================================

/**
 * nihongo 構築 <入力ソース> [出力.hjp]
 *
 * .jp / .haj / .hajimu ファイルを HJPB バイトコード .hjp にパックする。
 * まずパースして構文エラーを検出してから書き出す。
 * 出力先を省略した場合は入力の拡張子を .hjp に変えたファイルを作成する。
 */
static int cmd_build(const char *input_source, const char *output_hjp_arg, bool app, int count, char **resources) {
    /* ── 出力パスを決定 ── */
    char out_path[1024];
    if (output_hjp_arg != NULL) {
        snprintf(out_path, sizeof(out_path), "%s", output_hjp_arg);
    } else {
        /* 入力拡張子を .hjp に置換 */
        snprintf(out_path, sizeof(out_path), "%s", input_source);
        char *dot = strrchr(out_path, '.');
        if (dot && (strcmp(dot, ".jp") == 0 ||
                    strcmp(dot, ".haj") == 0 ||
                    strcmp(dot, ".hajimu") == 0)) {
            ptrdiff_t base_len = dot - out_path;
            snprintf(out_path + base_len, sizeof(out_path) - base_len, ".hjp");
        } else {
            /* 既知のソース拡張子でない場合は末尾に .hjp を付加 */
            strncat(out_path, ".hjp", sizeof(out_path) - strlen(out_path) - 1);
        }
    }

    /* ── ソースを読み込む ── */
    char *source = read_file(input_source);
    if (!source) return 1;
    size_t nr = strlen(source);

    /* ── 構文チェック（パース） ── */
    Parser parser;
    parser_init(&parser, source, input_source);
    ASTNode *program = parse_program(&parser);
    bool had_error = parser_had_error(&parser);
    parser_free(&parser);
    node_free(program);

    if (had_error) {
        fprintf(stderr, "構築失敗: '%s' に構文エラーがあります\n", input_source);
        free(source);
        return 1;
    }

    if (app) {
        int status = app_build(source,output_hjp_arg,count,resources);
        free(source);
        return status;
    }

    /* ── メタデータを組み立てる ── */
    HjpbMeta meta = {0};
    /* 名前: 入力ファイルのベース名 (拡張子なし) */
    const char *base = strrchr(input_source, '/');
#ifdef _WIN32
    const char *base2 = strrchr(input_source, '\\');
    if (base2 > base) base = base2;
#endif
    base = base ? base + 1 : input_source;
    snprintf(meta.name, sizeof(meta.name), "%s", base);
    char *edot = strrchr(meta.name, '.');
    if (edot) *edot = '\0';
    snprintf(meta.version, sizeof(meta.version), "0.0.0");

    /* ── HJPB ファイルを書き出す ── */
    if (!hjpb_encode(out_path, &meta, source, (size_t)nr)) {
        fprintf(stderr, "構築失敗: '%s' への書き込みに失敗しました\n", out_path);
        free(source);
        return 1;
    }
    free(source);

    printf("構築完了: %s → %s\n", input_source, out_path);
    printf("  形式: HJPB v%d.%d (クロスプラットフォームバイトコード)\n",
           HJPB_VERSION_MAJOR, HJPB_VERSION_MINOR);
    return 0;
}

// =============================================================================
// メイン関数
// =============================================================================

int main(int argc, char *argv[]) {
#ifdef _WIN32
    /* コンソールを UTF-8 モードに切り替えて文字化けを防ぐ。
     * 1) SetConsoleOutputCP で Win32 コンソールを UTF-8 に設定。
     * 2) _setmode(_O_BINARY) で C ランタイムの文字コード変換を完全に無効化。
     *    これをしないと setlocale("") が CP932 ロケールを選択し
     *    UTF-8 バイト列を Shift-JIS に変換して文字化けが起きる。 */
    SetConsoleOutputCP(65001);   /* CP_UTF8 */
    SetConsoleCP(65001);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    /* stdin もバイナリモードに切り替え: コンソールCP=65001 なので
     * fgets がそのまま UTF-8 バイト列を返すようになる。
     * テキストモードの CRLF→LF 変換は不要（REPL 側で \r を除去）。 */
    _setmode(_fileno(stdin), _O_BINARY);
    /* ENABLE_VIRTUAL_TERMINAL_PROCESSING (0x0004): ANSIエスケープシーケンスを有効化 */
    HANDLE _hout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (_hout != INVALID_HANDLE_VALUE) {
        DWORD _mode = 0;
        if (GetConsoleMode(_hout, &_mode))
            SetConsoleMode(_hout, _mode | 0x0004);
    }
    HANDLE _herr = GetStdHandle(STD_ERROR_HANDLE);
    if (_herr != INVALID_HANDLE_VALUE) {
        DWORD _mode = 0;
        if (GetConsoleMode(_herr, &_mode))
            SetConsoleMode(_herr, _mode | 0x0004);
    }
    /* ---------------------------------------------------------------
     * argv を UTF-8 に変換する（最重要）
     *
     * Windows では argv[] はシステムの ANSI コードページ（日本語環境では
     * CP932 = Shift-JIS）でエンコードされている。そのため
     *   strcmp(argv[1], "パッケージ")  ← UTF-8 リテラル
     * が日本語入力と一致しない。
     * GetCommandLineW → CommandLineToArgvW で UTF-16 引数を取得し、
     * WideCharToMultiByte(CP_UTF8) で UTF-8 に変換してから argc/argv を
     * 置き換える。これにより hajimu パッケージ 追加 ... が正しく動作する。
     * --------------------------------------------------------------- */
    {
        int _wargc = 0;
        WCHAR **_wargv = CommandLineToArgvW(GetCommandLineW(), &_wargc);
        if (_wargv && _wargc > 0) {
            char **_u8argv = (char **)malloc(sizeof(char *) * (_wargc + 1));
            if (_u8argv) {
                for (int _i = 0; _i < _wargc; _i++) {
                    int _need = WideCharToMultiByte(CP_UTF8, 0,
                                    _wargv[_i], -1, NULL, 0, NULL, NULL);
                    _u8argv[_i] = (char *)malloc(_need ? _need : 1);
                    if (_u8argv[_i]) {
                        WideCharToMultiByte(CP_UTF8, 0,
                            _wargv[_i], -1, _u8argv[_i], _need, NULL, NULL);
                    } else {
                        _u8argv[_i] = (char *)""; /* フォールバック */
                    }
                }
                _u8argv[_wargc] = NULL;
                argc = _wargc;
                argv = _u8argv;
            }
            LocalFree(_wargv);
        }
    }
#endif
    /* Windows: WSAStartup は http.c / async.c 内の constructor 関数で自動実行済み */

    // ロケール設定（日本語出力のため）
#ifdef _WIN32
    /* Windows では setlocale("") が CP932 を選んで UTF-8 バイトを壊すため
     * 代わりに ".UTF-8" を指定する（MinGW-w64 GCC 12+ / UCRT でサポート）。
     * 古いランタイムでは失敗する場合があるが _O_BINARY で対処済みなので問題ない。 */
    setlocale(LC_ALL, ".UTF-8");
#else
    setlocale(LC_ALL, "");
#endif
    
#ifdef HAJIMU_APP_HOST
    if (app_enter_directory()) return 1;
    if (!hjpb_is_bytecode_file("main.hjp")) {
        fprintf(stderr,"main.hjp が見つからないか破損しています。\n");
        return 1;
    }
    return run_file("main.hjp",false,false,false,argc-1,argv+1);
#endif
    if (argc == 3 && !strcmp(argv[1], "--test-file")) {
        test_file_mode = true;
        return run_file(argv[2], false, false, false, 0, NULL);
    }
    int dev_status = dev_command(argc, argv);
    if (dev_status >= 0) return dev_status;
    if (argc >= 2 && strcmp(argv[1], "--analyze") == 0) {
        return hajimu_analyze_stdin(argc >= 3 ? argv[2] : "<stdin>");
    }
    if (argc == 3 && strcmp(argv[1], "--debug-protocol") == 0) {
        debug_protocol_mode = true;
        return run_file(argv[2], false, false, false, 0, NULL);
    }

    // パッケージ管理サブコマンド
    if (argc == 2 && (!strcmp(argv[1], "audit") || !strcmp(argv[1], "監査")))
        return package_audit(true);
    if (argc >= 2 && (strcmp(argv[1], "パッケージ") == 0 || strcmp(argv[1], "pkg") == 0)) {
        if (argc < 3 || !strcmp(argv[2], "--help") || !strcmp(argv[2], "help") || !strcmp(argv[2], "-h")) {
            printf("使用方法: %s パッケージ <コマンド> [引数]\n", argv[0]);
            printf("例: hajimu pkg init → hajimu pkg search gui → hajimu pkg info hajimu_gui → hajimu pkg add hajimu_gui\n");
            printf("\nコマンド:\n");
            printf("  初期化 (init)              プロジェクトを初期化\n");
            printf("  追加 (add) <名前または取得元> 依存に追加して導入\n");
            printf("  追加 (add) <名前> --with-runtime  OSの実行時依存も導入\n");
            printf("  実行環境 (runtime) <名前> [--install]  依存コマンドを表示または実行\n");
            printf("  詳細 (info) <名前>         登録版・取得元・導入方法を表示\n");
            printf("  更新確認 (outdated)        直接依存の固定版と登録版を比較\n");
            printf("  依存関係 (tree)            ローカルの依存経路と競合を表示\n");
            printf("  更新 (update) [名前] --dry-run  導入せずに更新候補と制約を確認\n");
            printf("  削除 (remove) <名前>       パッケージを削除\n");
            printf("  一覧 (list)                インストール済み一覧\n");
            printf("  インストール (install)     全依存をインストール\n");
            printf("  更新 (update) [名前]       lockを更新して安全に入れ替え\n");
            printf("  検索 (search) [語句]       公式レジストリを検索\n");
            printf("  検証 (validate) [ファイル] マニフェストを検証\n");
            printf("  監査 (audit)               lockfileと導入状態を監査\n");
            printf("\nビルドが必要なパッケージには --allow-scripts を明示してください。\n");
            return argc < 3 ? 1 : 0;
        }

        const char *arg = NULL;
        const char *subcmd = argv[2];
        bool runtime_cmd = !strcmp(subcmd,"runtime") || !strcmp(subcmd,"実行環境");
        bool install_runtime = false;
        bool dry_run = false;
        for (int i = 3; i < argc; i++) {
            if (!install_runtime && ((runtime_cmd && !strcmp(argv[i],"--install")) ||
                ((!strcmp(subcmd,"add") || !strcmp(subcmd,"追加")) && !strcmp(argv[i],"--with-runtime")))) {
                install_runtime = true;
            } else if (!dry_run && !strcmp(argv[i],"--dry-run") &&
                       (!strcmp(subcmd,"update") || !strcmp(subcmd,"更新"))) {
                dry_run = true;
            } else if (strcmp(argv[i], "--allow-scripts") == 0 &&
                (!strcmp(subcmd,"add") || !strcmp(subcmd,"追加") ||
                 !strcmp(subcmd,"install") || !strcmp(subcmd,"インストール") ||
                 !strcmp(subcmd,"update") || !strcmp(subcmd,"更新"))) {
                package_set_allow_scripts(true);
            } else if (argv[i][0] == '-' || arg) {
                fprintf(stderr, "引数を確認してください: %s (hajimu pkg --help)\n", argv[i]);
                return 1;
            } else {
                arg = argv[i];
            }
        }
        if (runtime_cmd) return package_runtime(arg, install_runtime);
        if (arg && (!strcmp(subcmd,"init") || !strcmp(subcmd,"初期化") ||
                    !strcmp(subcmd,"list") || !strcmp(subcmd,"一覧") ||
                    !strcmp(subcmd,"audit") || !strcmp(subcmd,"監査") ||
                    !strcmp(subcmd,"tree") || !strcmp(subcmd,"依存関係") ||
                    !strcmp(subcmd,"outdated") || !strcmp(subcmd,"更新確認"))) {
            fprintf(stderr, "%s に引数は不要です (hajimu pkg --help)\n", subcmd);
            return 1;
        }
        
        if (strcmp(subcmd, "初期化") == 0 || strcmp(subcmd, "init") == 0) {
            return package_init();
        } else if (strcmp(subcmd, "追加") == 0 || strcmp(subcmd, "add") == 0) {
            if (!arg) {
                fprintf(stderr, "エラー: パッケージ名またはリポジトリURLを指定してください\n");
                fprintf(stderr, "  例: %s パッケージ 追加 ユーザー名/リポジトリ名\n", argv[0]);
                return 1;
            }
            if (install_runtime && !package_runtime_known(arg)) {
                fprintf(stderr, "--with-runtime は対応する公式パッケージ名で指定してください。\n");
                return 1;
            }
            int result = package_install(arg);
            if (!result && install_runtime && package_runtime(arg, true)) {
                fprintf(stderr, "パッケージは導入済みです。再試行: hajimu pkg runtime %s --install\n", arg);
                return 1;
            }
            return result;
        } else if (strcmp(subcmd, "削除") == 0 || strcmp(subcmd, "remove") == 0) {
            if (!arg) {
                fprintf(stderr, "エラー: パッケージ名を指定してください\n");
                return 1;
            }
            return package_remove(arg);
        } else if (strcmp(subcmd, "一覧") == 0 || strcmp(subcmd, "list") == 0) {
            return package_list();
        } else if (strcmp(subcmd, "インストール") == 0 || strcmp(subcmd, "install") == 0) {
            return arg ? package_install(arg) : package_install_all();
        } else if (!strcmp(subcmd, "詳細") || !strcmp(subcmd, "info")) {
            return package_info(arg);
        } else if (!strcmp(subcmd, "更新確認") || !strcmp(subcmd, "outdated")) {
            return package_outdated();
        } else if (strcmp(subcmd, "検索") == 0 || strcmp(subcmd, "search") == 0) {
            return package_search(arg ? arg : "");
        } else if (strcmp(subcmd, "更新") == 0 || strcmp(subcmd, "update") == 0) {
            return dry_run ? package_preview_update(arg) : package_update(arg);
        } else if (!strcmp(subcmd,"tree") || !strcmp(subcmd,"依存関係")) {
            return package_tree();
        } else if (strcmp(subcmd, "検証") == 0 || strcmp(subcmd, "validate") == 0) {
            return package_validate(arg);
        } else if (strcmp(subcmd, "監査") == 0 || strcmp(subcmd, "audit") == 0) {
            return package_audit(false);
        } else {
            fprintf(stderr, "未知のパッケージコマンド: %s\n", subcmd);
            return 1;
        }
    }

    // 構築コマンド: nihongo 構築 <入力ソース> [出力.hjp]
    if (argc >= 3 && (strcmp(argv[1], "構築") == 0 || strcmp(argv[1], "build") == 0)) {
        if (!strcmp(argv[2],"--app") || !strcmp(argv[2],"--exe")) {
            if (argc<5) { fprintf(stderr,"hajimu build --app FILE DIR [素材...]\n"); return 2; }
            return cmd_build(argv[3],argv[4],true,argc-5,argv+5);
        }
        if (argc>4) return 2;
        return cmd_build(argv[2],argc==4 ? argv[3] : NULL,false,0,NULL);
    }
    // 省略形: nihongo 構築 <入力ソース>
    if (argc == 2 && (strcmp(argv[1], "構築") == 0 || strcmp(argv[1], "build") == 0)) {
        fprintf(stderr, "使用方法: %s 構築 <入力ソース> [出力.hjp]\n", argv[0]);
        return 1;
    }

    // 情報コマンド: nihongo 情報 <file.hjp>
    if (argc >= 3 && (strcmp(argv[1], "情報") == 0 || strcmp(argv[1], "info") == 0)) {
        hjpb_print_info(argv[2]);
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "情報") == 0 || strcmp(argv[1], "info") == 0)) {
        fprintf(stderr, "使用方法: %s 情報 <ファイル.hjp>\n", argv[0]);
        return 1;
    }

    // オプション
    bool show_help = false;
    bool show_ver = false;
    bool debug_mode = false;
    bool profile_mode = false;
    bool profile_ast_mode = false;
    bool show_tok = false;
    bool show_tree = false;
    const char *filename = NULL;
    
    // 引数解析
    int filename_index = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            show_help = true;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            show_ver = true;
        } else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--debug") == 0) {
            debug_mode = true;
        } else if (strcmp(argv[i], "-p") == 0 || strcmp(argv[i], "--profile") == 0) {
            profile_mode = true;
        } else if (strcmp(argv[i], "--profile-ast") == 0) {
            profile_ast_mode = true;
        } else if (strcmp(argv[i], "--profile-json") == 0) {
            profile_json_mode = true;
        } else if (strcmp(argv[i], "-t") == 0 || strcmp(argv[i], "--tokens") == 0) {
            show_tok = true;
        } else if (strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "--ast") == 0) {
            show_tree = true;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "未知のオプション: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        } else {
            filename = argv[i];
            filename_index = i;
            break;  // ファイル名以降はスクリプト引数として扱う
        }
    }
    
    // ヘルプ表示
    if (show_help) {
        print_usage(argv[0]);
        return 0;
    }
    
    // バージョン表示
    if (show_ver) {
        print_version();
        return 0;
    }
    
    // ファイル指定がある場合
    if (filename != NULL) {
        // 通常実行はrun_fileで一度だけ読む。表示モードの前処理に限り別途読む。
        if (show_tok || show_tree) {
            char *source=read_program_source(filename);
            if (!source) return 1;
            if (show_tok) show_tokens(source,filename);
            if (show_tree) show_ast(source,filename);
            free(source);
            if (!debug_mode) return 0;
        }

        // 実行
        int script_argc = 0;
        char **script_argv = NULL;
        if (filename_index >= 0 && filename_index + 1 < argc) {
            script_argc = argc - filename_index - 1;
            script_argv = &argv[filename_index + 1];
        }
        return run_file(filename, debug_mode, profile_mode, profile_ast_mode, script_argc, script_argv);
    }
    
    // REPLモード
    run_repl();
    return 0;
}
