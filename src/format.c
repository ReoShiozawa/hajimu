#include "tooling.h"
#include "parser.h"
#include <stdlib.h>
#include <string.h>

typedef struct { char *data; size_t len, capacity; } Buffer;

static bool append(Buffer *b, const char *text, size_t size) {
    if (size > SIZE_MAX - b->len - 1) return false;
    size_t required = b->len + size + 1;
    if (required > b->capacity) {
        size_t cap = required > SIZE_MAX / 2 ? required : required * 2;
        char *next = realloc(b->data, cap);
        if (!next) return false;
        b->data = next;
        b->capacity = cap;
    }
    memcpy(b->data + b->len, text, size);
    b->len += size;
    b->data[b->len] = 0;
    return true;
}

static bool operator_token(TokenType t) {
    return (t >= TOKEN_PLUS && t <= TOKEN_POWER_ASSIGN) || t == TOKEN_PIPE ||
           t == TOKEN_NULL_COALESCE || t == TOKEN_AND || t == TOKEN_OR;
}

static bool unary_position(TokenType t) {
    return t == TOKEN_NEWLINE || t == TOKEN_LPAREN || t == TOKEN_LBRACKET ||
           t == TOKEN_LBRACE || t == TOKEN_COMMA || t == TOKEN_COLON ||
           t == TOKEN_RETURN || operator_token(t);
}

// 比較は文字列をデコードせず元の表記で行い、INDENT/DEDENTも一致させる。
static Token next_token(Lexer *lexer) {
    Token t = lexer_next(lexer);
    if (t.type == TOKEN_STRING) free(t.value.string);
    return t;
}

static bool unchanged_tokens(const char *before, const char *after, const char *path) {
    Lexer a, b;
    lexer_init(&a, before, path);
    lexer_init(&b, after, path);
    for (;;) {
        Token x = next_token(&a), y = next_token(&b);
        if (x.type == TOKEN_ERROR || x.type != y.type) return false;
        if (x.type == TOKEN_EOF) return true;
        if (x.type == TOKEN_INDENT || x.type == TOKEN_DEDENT) continue;
        if (x.length != y.length || memcmp(x.start, y.start, x.length)) return false;
    }
}

static bool parses(const char *source, const char *path) {
    Parser parser;
    parser_init(&parser, source, path);
    ASTNode *program = parse_program(&parser);
    bool ok = !parser_had_error(&parser);
    node_free(program);
    parser_free(&parser);
    return ok;
}

char *hajimu_format(const char *source, const char *path, int width) {
    if (width < 1 || width > 8 || !parses(source, path)) return NULL;
    Lexer lexer;
    lexer_init(&lexer, source, path);
    Buffer b = {0};
    const char *cursor = source;
    TokenType previous = TOKEN_NEWLINE;
    bool unary = false;
    int indent = 0;
    for (;;) {
        Token t = next_token(&lexer);
        if (t.type == TOKEN_EOF) break;
        if (t.type == TOKEN_ERROR) goto fail;
        if (t.type == TOKEN_INDENT) { indent++; continue; }
        if (t.type == TOKEN_DEDENT) { indent--; continue; }
        // 字句間にあるコメント、改行、改行コードをそのまま残す。
        const char *gap = t.start;
        while (gap > cursor && (gap[-1] == ' ' || gap[-1] == '\t')) gap--;
        if (!append(&b, cursor, (size_t)(gap - cursor))) goto fail;
        bool first = gap == source || gap[-1] == '\n';
        bool negative = t.type == TOKEN_MINUS && unary_position(previous);
        if (t.type == TOKEN_NEWLINE) {
            // CRLFのCRは既に出力されている。
        } else if (first) {
            for (int i = 0; i < indent; i++)
                if (!append(&b, "        ", width)) goto fail;
        } else if (t.type != TOKEN_COMMA && t.type != TOKEN_RPAREN &&
                   t.type != TOKEN_RBRACKET && t.type != TOKEN_RBRACE &&
                   previous != TOKEN_LPAREN && previous != TOKEN_LBRACKET &&
                   previous != TOKEN_LBRACE && !unary &&
                   (previous == TOKEN_COMMA || operator_token(previous) ||
                    (!negative && operator_token(t.type)) || gap < t.start)) {
            if (!append(&b, " ", 1)) goto fail;
        }
        if (!append(&b, t.start, t.length)) goto fail;
        cursor = t.start + t.length;
        previous = t.type;
        unary = negative;
    }
    if (!append(&b, cursor, strlen(cursor))) goto fail;
    if (!unchanged_tokens(source, b.data, path) || !parses(b.data, path)) goto fail;
    return b.data;
fail:
    free(b.data);
    return NULL;
}
