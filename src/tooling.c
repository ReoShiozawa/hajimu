#include "tooling.h"
#include "parser.h"
#include "diag.h"
#include "http.h"
#include "evaluator.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// コンテナー側へ複製した後、呼び出し元が渡した一時値を解放する。
static void put(Value *object, const char *key, Value value) {
    dict_set(object, key, value);
    value_free(&value);
}
static void push(Value *array, Value value) {
    array_push(array, value);
    value_free(&value);
}

static void capture(DiagKind kind, int line, int column, int end, const char *message, void *context) {
    Value diagnostic = value_dict();
    put(&diagnostic, "message", value_string(message));
    put(&diagnostic, "kind", value_number(kind));
    put(&diagnostic, "line", value_number(line));
    put(&diagnostic, "column", value_number(column));
    put(&diagnostic, "endColumn", value_number(end + 1));
    push(context, diagnostic);
}

static _Thread_local int scope_end;
static int last_line(ASTNode *n) {
    if (!n) return 0;
    int last=n->location.line;
#define MAX_NODE(child) do { int end=last_line(child); if(end>last) last=end; } while(0)
    switch(n->type) {
        case NODE_BLOCK: case NODE_PROGRAM:
            for(int i=0;i<n->block.count;i++) { MAX_NODE(n->block.statements[i]); }
            break;
        case NODE_IF: MAX_NODE(n->if_stmt.then_branch); MAX_NODE(n->if_stmt.else_branch); break;
        case NODE_WHILE: MAX_NODE(n->while_stmt.body); break;
        case NODE_FOR: MAX_NODE(n->for_stmt.body); break;
        case NODE_FOREACH: MAX_NODE(n->foreach_stmt.body); break;
        case NODE_FUNCTION_DEF: MAX_NODE(n->function.body); break;
        case NODE_TRY: MAX_NODE(n->try_stmt.try_block); MAX_NODE(n->try_stmt.catch_block); MAX_NODE(n->try_stmt.finally_block); break;
        default: break;
    }
#undef MAX_NODE
    return last;
}
static const char *literal_type(const ASTNode *n) {
    if (!n) return NULL;
    switch (n->type) {
        case NODE_NUMBER: return "number";
        case NODE_STRING: return "string";
        case NODE_BOOL: return "bool";
        case NODE_ARRAY: return "array";
        case NODE_DICT: return "dict";
        case NODE_NULL: return "null";
        case NODE_LAMBDA: return "function";
        default: return NULL;
    }
}

static void symbol(Value *symbols, const char *name, const char *kind, ASTNode *node, int scope) {
    if (!name || !node) return;
    Value item = value_dict();
    put(&item, "name", value_string(name));
    put(&item, "kind", value_string(kind));
    put(&item, "line", value_number(node->location.line));
    put(&item, "column", value_number(node->location.column));
    put(&item, "scope", value_number(scope));
    put(&item, "scopeEnd", value_number(scope_end));
    if (node->type==NODE_IMPORT && node->import_stmt.module_path)
        put(&item,"module",value_string(node->import_stmt.module_path));
    if (node->type==NODE_VAR_DECL) {
        const char *initial=literal_type(node->var_decl.initializer);
        if (initial) put(&item,"initialType",value_string(initial));
    }
    push(symbols, item);
}

static void warning(Value *warnings, ASTNode *node, const char *code, const char *message) {
    Value item = value_dict();
    put(&item, "code", value_string(code));
    put(&item, "message", value_string(message));
    put(&item, "line", value_number(node->location.line));
    put(&item, "column", value_number(node->location.column));
    put(&item, "endColumn", value_number(node->location.column + 1));
    push(warnings, item);
}

static void check_parameters(ASTNode *node, Parameter *params, int count, Value *warnings) {
    for (int i = 1; i < count; i++) {
        for (int j = 0; j < i; j++) {
            if (params[i].name && params[j].name && !strcmp(params[i].name, params[j].name)) {
                warning(warnings, node, "HJ102", "同じ名前の引数が複数あります。別の名前を付けてください。");
                break;
            }
        }
    }
}

// 解析だけで確定できる呼び出しだけを公開し、プラグインをロードしない。
static void record_call(ASTNode *call, Value *calls) {
    ASTNode *fn = call->call.callee;
    if (!fn) return;
    for (int i=0; i<call->call.arg_count; i++) {
        ASTNode *arg=call->call.arguments[i];
        if (!arg || (arg->type==NODE_UNARY && arg->unary.operator==TOKEN_SPREAD)) return;
    }
    ASTNode *receiver=NULL;
    const char *name=NULL;
    if (fn->type==NODE_IDENTIFIER) name=fn->string_value;
    else if (fn->type==NODE_MEMBER) {
        receiver=fn->member.object;
        name=fn->member.member_name;
    } else if (fn->type==NODE_INDEX && fn->index.index && fn->index.index->type==NODE_STRING) {
        receiver=fn->index.array;
        name=fn->index.index->string_value;
    }
    if (!name || (receiver && receiver->type!=NODE_IDENTIFIER)) return;
    Value item=value_dict();
    put(&item,"name",value_string(name));
    if (receiver) put(&item,"receiver",value_string(receiver->string_value));
    put(&item,"line",value_number(call->location.line));
    put(&item,"column",value_number(call->location.column));
    put(&item,"count",value_number(call->call.arg_count));
    push(calls,item);
}

static void walk(ASTNode *n, Value *symbols, int scope, Value *warnings, Value *calls) {
    if (!n) return;
    int previous_end=scope_end;
#define W(child) walk((child), symbols, scope, warnings, calls)
    switch (n->type) {
        case NODE_PROGRAM: case NODE_BLOCK: case NODE_ARRAY: {
            bool stopped = false, reported = false;
            for (int i = 0; i < n->block.count; i++) {
                ASTNode *child = n->block.statements[i];
                if (!child) continue;
                if (stopped && !reported) {
                    warning(warnings, child, "HJ101", "直前の文で処理が終了するため、この文は実行されません。");
                    reported = true;
                }
                W(child);
                if (n->type == NODE_BLOCK && (child->type == NODE_RETURN || child->type == NODE_THROW ||
                    child->type == NODE_BREAK || child->type == NODE_CONTINUE)) stopped = true;
            }
            break;
        }
        case NODE_FUNCTION_DEF:
            check_parameters(n, n->function.params, n->function.param_count, warnings);
            symbol(symbols, n->function.name, "function", n, scope);
            scope = n->location.line;
            scope_end=last_line(n->function.body);
            for (int i = 0; i < n->function.param_count; i++) {
                symbol(symbols, n->function.params[i].name, "parameter", n, scope);
                W(n->function.params[i].default_value);
            }
            W(n->function.body); break;
        case NODE_METHOD_DEF:
            check_parameters(n, n->method.params, n->method.param_count, warnings);
            symbol(symbols, n->method.name, "method", n, scope);
            scope = n->location.line;
            scope_end=last_line(n->method.body);
            for (int i = 0; i < n->method.param_count; i++) symbol(symbols, n->method.params[i].name, "parameter", n, scope);
            W(n->method.body); break;
        case NODE_CLASS_DEF:
            symbol(symbols, n->class_def.name, "class", n, scope);
            W(n->class_def.init_method);
            for (int i = 0; i < n->class_def.method_count; i++) W(n->class_def.methods[i]);
            for (int i = 0; i < n->class_def.static_method_count; i++) W(n->class_def.static_methods[i]);
            break;
        case NODE_LAMBDA:
            check_parameters(n, n->lambda.params, n->lambda.param_count, warnings);
            scope = n->location.line;
            scope_end = last_line(n->lambda.body);
            for (int i=0; i<n->lambda.param_count; i++)
                symbol(symbols, n->lambda.params[i].name, "parameter", n, scope);
            W(n->lambda.body);
            break;
        case NODE_DICT:
            for (int i=0; i<n->dict.count; i++) {
                for (int j=0; j<i; j++) {
                    if (n->dict.keys[i] && n->dict.keys[j] && !strcmp(n->dict.keys[i], n->dict.keys[j])) {
                        warning(warnings, n, "HJ103", "辞書のキーが重複しています。後の値で上書きされます。");
                        break;
                    }
                }
                W(n->dict.values[i]);
            }
            break;
        case NODE_CALL:
            record_call(n,calls);
            W(n->call.callee);
            for (int i=0; i<n->call.arg_count; i++) W(n->call.arguments[i]);
            break;
        case NODE_EXPR_STMT: W(n->expr_stmt.expression); break;
        case NODE_ASSIGN: W(n->assign.target); W(n->assign.value); break;
        case NODE_BINARY: W(n->binary.left); W(n->binary.right); break;
        case NODE_UNARY: W(n->unary.operand); break;
        case NODE_INDEX: W(n->index.array); W(n->index.index); break;
        case NODE_RETURN: W(n->return_stmt.value); break;
        case NODE_VAR_DECL: symbol(symbols, n->var_decl.name, "variable", n, scope); W(n->var_decl.initializer); break;
        case NODE_FOR: symbol(symbols, n->for_stmt.var_name, "variable", n, scope); W(n->for_stmt.start); W(n->for_stmt.end); W(n->for_stmt.body); break;
        case NODE_FOREACH: symbol(symbols, n->foreach_stmt.var_name, "variable", n, scope); symbol(symbols, n->foreach_stmt.value_name, "variable", n, scope); W(n->foreach_stmt.iterable); W(n->foreach_stmt.body); break;
        case NODE_IF: W(n->if_stmt.condition); W(n->if_stmt.then_branch); W(n->if_stmt.else_branch); break;
        case NODE_WHILE: W(n->while_stmt.condition); W(n->while_stmt.body); break;
        case NODE_TRY: symbol(symbols, n->try_stmt.catch_var, "variable", n, scope); W(n->try_stmt.try_block); W(n->try_stmt.catch_block); W(n->try_stmt.finally_block); break;
        case NODE_SWITCH: W(n->switch_stmt.target); for (int i=0;i<n->switch_stmt.case_count;i++) { W(n->switch_stmt.case_values[i]); W(n->switch_stmt.case_bodies[i]); } W(n->switch_stmt.default_body); break;
        case NODE_IMPORT: symbol(symbols, n->import_stmt.alias, "module", n, scope); break;
        default: break;
    }
#undef W
    scope_end=previous_end;
}

Value hajimu_analyze_source(const char *source, const char *filename) {
    Value result = value_dict(), diagnostics = value_array(), symbols = value_array(), tokens = value_array(), lexemes = value_array();
    diag_set_sink(capture, &diagnostics);
    Parser parser;
    parser_init(&parser, source, filename);
    ASTNode *program = parse_program(&parser);
    scope_end=last_line(program);
    bool valid = !parser_had_error(&parser);
    Value warnings = value_array(), calls=value_array();
    walk(program, &symbols, 0, &warnings, &calls);
    node_free(program);
    parser_free(&parser);
    diag_set_sink(NULL, NULL);

    Lexer lexer;
    lexer_init(&lexer, source, filename);
    Token token;
    TokenType previous_type=TOKEN_EOF;
    do {
        token = lexer_next(&lexer);
        if (token.type != TOKEN_EOF && token.type != TOKEN_NEWLINE && token.type != TOKEN_INDENT && token.type != TOKEN_DEDENT) {
            push(&lexemes, value_string_n(token.start, token.length));
        }
        if (token.type == TOKEN_IDENTIFIER) {
            Value item = value_dict();
            put(&item, "name", value_string_n(token.start, token.length));
            put(&item, "line", value_number(token.line));
            put(&item, "column", value_number(token.column));
            put(&item, "member", value_bool(previous_type==TOKEN_DOT));
            push(&tokens, item);
        }
        if (token.type == TOKEN_STRING) free(token.value.string);
        previous_type=token.type;
    } while (token.type != TOKEN_EOF);
    put(&result, "valid", value_bool(valid));
    put(&result, "diagnostics", diagnostics);
    put(&result, "warnings", warnings);
    put(&result, "calls", calls);
    put(&result, "symbols", symbols);
    put(&result, "identifiers", tokens);
    put(&result, "lexemes", lexemes);
    put(&result, "builtins", evaluator_builtin_names());
    return result;
}

int hajimu_analyze_stdin(const char *filename) {
    size_t length = 0, capacity = 4096;
    char *source = malloc(capacity);
    if (!source) return 1;
    int ch;
    while ((ch = getchar()) != EOF) {
        if (length + 1 >= capacity) {
            if (capacity >= 16 * 1024 * 1024) { free(source); return 1; }
            capacity *= 2;
            char *next = realloc(source, capacity);
            if (!next) { free(source); return 1; }
            source = next;
        }
        source[length++] = (char)ch;
    }
    source[length] = '\0';
    Value result = hajimu_analyze_source(source, filename);
    Value encoded = json_encode(result);
    puts(encoded.string.data);
    value_free(&encoded); value_free(&result); free(source);
    return 0;
}
