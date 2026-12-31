/**
 * 日本語プログラミング言語 - 評価器ヘッダー
 * 
 * ASTを評価して実行
 */

#ifndef EVALUATOR_H
#define EVALUATOR_H

#include "ast.h"
#include "value.h"
#include "environment.h"
#include "plugin.h"
#include <stdbool.h>
#include <stdatomic.h>

// =============================================================================
// 定数
// =============================================================================

#define MAX_RECURSION_DEPTH 1000

// =============================================================================
// インポートされたモジュール
// =============================================================================

typedef struct {
    char *source;       // ソースコード
    ASTNode *ast;       // AST
    char *path;
    bool ready, namespaced;
    Value exports;
    uint64_t scope_id; // 直接importの評価スコープの識別子
} ImportedModule;

typedef struct { uint64_t scope_id; char *alias; int module_index; } ImportedBinding;

typedef struct {
    const char *path;
    bool occupied;
} ImportedPathEntry;

typedef struct {
    const ASTNode *node;
    NodeType type;
    int line;
    int column;
    long count;
    double total_ms;
    double max_ms;
} AstProfileEntry;

// =============================================================================
// 評価器構造体
// =============================================================================

typedef struct {
    Environment *global;        // グローバル環境
    Environment *current;       // 現在の環境
    
    // 制御フロー
    bool returning;             // return中
    bool breaking;              // break中
    bool continuing;            // continue中
    Value return_value;         // return値
    const atomic_bool *cancel_requested; // 非同期ユーザー関数の協調取消。借用。
    
    // 例外処理
    bool throwing;              // 例外発生中
    Value exception_value;      // 例外値
    
    // OOP
    Value *current_instance;    // 現在のインスタンス（自分）
    
    // ジェネレータ
    bool in_generator;          // ジェネレータ関数実行中
    Value *generator_target;    // yield値の蓄積先
    
    // デバッグ
    bool debug_mode;            // デバッグモード
    bool step_mode;             // ステップ実行モード
    int last_line;              // 最後に実行した行
    void (*debug_hook)(void *context, void *evaluator, ASTNode *node);
    void *debug_context;
    
    // エラー情報
    bool had_error;
    char error_message[1024];
    int error_line;
    int error_column;
    
    // 再帰深度
    int recursion_depth;
    
    // コールスタック（スタックトレース用）
    struct {
        const char *func_name;
        int line;
        Environment *environment;
        const char *file;
    } call_stack[128];
    int call_stack_depth;

    // AST評価プロファイル
    bool ast_profile_enabled;
    AstProfileEntry *ast_profile_entries;
    int ast_profile_count;
    int ast_profile_capacity;
    
    // インポートされたモジュール
    ImportedModule *imported_modules;
    int imported_count;
    int imported_capacity;
    
    // 現在実行中のファイルパス（インポートの相対パス解決用）
    const char *current_file;

    // ソースコード（エラー表示の行テキスト参照用）
    const char *source_code;
    
    // インポート済みパスのキャッシュ（重複防止）
    char **imported_paths;
    int imported_path_count;
    int imported_path_capacity;
    ImportedPathEntry *imported_path_entries;
    int imported_path_entry_count;
    int imported_path_entry_capacity;
    const char *active_import_paths[128];
    int active_import_depth;
    char *entry_import_path;
    ImportedBinding *imported_bindings;
    int imported_binding_count, imported_binding_capacity;
    
    // C拡張プラグインマネージャ
    PluginManager plugin_manager;

    // ランタイム所有権
    // メイン評価器だけが非同期ランタイムとGC全体の終了処理を担当する。
    // 非同期ワーカー用の評価器はこのフラグを false にして、他スレッドの
    // 実行中に共有ランタイムを片付けないようにする。
    bool owns_runtime_context;
} Evaluator;

// =============================================================================
// 評価器の初期化・解放
// =============================================================================

/**
 * 評価器を作成
 * @return 新しい評価器
 */
Evaluator *evaluator_new(void);

/**
 * 非同期ワーカーやスケジューラ用の評価器を作成
 *
 * 現在のスレッドでは evaluator_current() の対象になりますが、
 * プロセス全体のメイン評価器や共有ランタイムの所有者にはなりません。
 *
 * @return 新しいワーカー用評価器
 */
Evaluator *evaluator_new_detached(void);

/**
 * 評価器を解放
 * @param eval 評価器
 */
void evaluator_free(Evaluator *eval);

/**
 * 現在実行中の評価器を取得
 *
 * 非同期ランタイムやプラグインなど、Evaluator を直接保持しない補助モジュールが
 * 実行中コンテキストを参照するために使用します。
 */
Evaluator *evaluator_current(void);

// =============================================================================
// 評価関数
// =============================================================================

/**
 * プログラムを実行
 * @param eval 評価器
 * @param program プログラムAST
 * @return 最後の評価結果
 */
Value evaluator_run(Evaluator *eval, ASTNode *program);
int evaluator_finish_tests(void);

/**
 * 単一のノードを評価
 * @param eval 評価器
 * @param node ASTノード
 * @return 評価結果
 */
Value evaluate(Evaluator *eval, ASTNode *node);

// =============================================================================
// 組み込み関数の登録
// =============================================================================

/**
 * 組み込み関数を登録
 * @param eval 評価器
 */
void register_builtins(Evaluator *eval);
Value evaluator_builtin_names(void);
Value evaluator_builtin_api(void);
void builtin_runtime_error(const char *format, ...);

// =============================================================================
// エラー処理
// =============================================================================

/**
 * エラーが発生したか
 * @param eval 評価器
 * @return エラーがあればtrue
 */
bool evaluator_had_error(Evaluator *eval);

/**
 * エラーメッセージを取得
 * @param eval 評価器
 * @return エラーメッセージ
 */
const char *evaluator_error_message(Evaluator *eval);

/**
 * エラーをクリア
 * @param eval 評価器
 */
void evaluator_clear_error(Evaluator *eval);

/**
 * デバッグモードを設定
 * @param eval 評価器
 * @param enabled 有効/無効
 */
void evaluator_set_debug_mode(Evaluator *eval, bool enabled);

/**
 * ASTノード単位の評価プロファイルを有効/無効にする
 */
void evaluator_set_ast_profile_enabled(Evaluator *eval, bool enabled);

/**
 * ASTノード単位の評価プロファイルを出力する
 */
void evaluator_print_ast_profile(Evaluator *eval, int limit);
Value evaluator_ast_profile_value(Evaluator *eval,int limit);

/**
 * 実行時エラーを報告
 * @param eval 評価器
 * @param line 行番号
 * @param col  列番号 (0 なら列表示なし)
 * @param format フォーマット文字列
 * @param ... 引数
 */
void runtime_error(Evaluator *eval, int line, int col, const char *format, ...);

#endif // EVALUATOR_H
