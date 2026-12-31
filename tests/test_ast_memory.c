#define _DARWIN_C_SOURCE 1
#include "parser.h"
#include <assert.h>
#include <stdio.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
#endif

static void parse_and_free(void) {
    const char *source =
        "関数 f(a = -1, b = \"default\", c = 真):\n 戻す a\n終わり\n"
        "変数 g = 関数(a = [1, 2], b = {\"key\": \"value\"}):\n 戻す b\n終わり\n";
    Parser parser;
    parser_init(&parser, source, "<ast-memory>");
    ASTNode *program = parse_program(&parser);
    assert(program != NULL && !parser_had_error(&parser));
    node_free(program);
    parser_free(&parser);
}

int main(void) {
    Parser empty;
    empty.current = (Token){ .type = TOKEN_NEWLINE, .length = 1 };
    parser_init(&empty, "", "<empty-expression>");
    assert(empty.current.type == TOKEN_EOF && empty.previous.type == TOKEN_EOF);
    parser_free(&empty);
    for (int i = 0; i < 100; i++) parse_and_free();
#ifdef __APPLE__
    malloc_statistics_t before = {0}, after = {0};
    malloc_zone_statistics(NULL, &before);
#endif
    for (int i = 0; i < 5000; i++) parse_and_free();
#ifdef __APPLE__
    malloc_zone_statistics(NULL, &after);
    assert(after.size_in_use <= before.size_in_use + 128 * 1024);
#endif
    puts("AST default parameter lifetime passed: 5000 parse/free cycles");
    return 0;
}
