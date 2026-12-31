#include <emscripten/emscripten.h>
#include <emscripten/heap.h>
#include <stdint.h>
#include <string.h>
#include "source_bytes.h"
#include <stdbool.h>
#include <stdlib.h>

#include "ast.h"
#include "evaluator.h"
#include "parser.h"

#define HAJIMU_WASM_VERSION "1.7.0"

EMSCRIPTEN_KEEPALIVE
int hajimu_run_source(const char *source) {
    if (source == NULL) return 1;

    Parser parser;
    parser_init(&parser, source, "<browser>");
    ASTNode *program = parse_program(&parser);

    if (parser_had_error(&parser)) {
        parser_free(&parser);
        node_free(program);
        return 1;
    }

    Evaluator *eval = evaluator_new();
    eval->current_file = "<browser>";
    eval->source_code = source;

    Value result = evaluator_run(eval, program);
    value_free(&result);

    int exit_code = evaluator_had_error(eval) ? 1 : 0;
    evaluator_free(eval);
    parser_free(&parser);
    node_free(program);

    return exit_code;
}

EMSCRIPTEN_KEEPALIVE
const char *hajimu_version(void) {
    return HAJIMU_WASM_VERSION;
}


// 文字列化によるNUL切詰めを避けるlengthつきhost ABI（version 1）。
// hostが所有するmalloc領域を実行開始時にコピーし、実行中は借用しない。
EMSCRIPTEN_KEEPALIVE
int hajimu_run_source_utf8(const unsigned char *source,size_t length) {
    uintptr_t address=(uintptr_t)source;
    size_t heap=emscripten_get_heap_size();
    if (address==0 || address>heap || length>heap-address || length>HAJIMU_HOST_SOURCE_MAX_BYTES)
        return 2;
    char *copy=malloc(length+1);
    if (!copy) return 2;
    memcpy(copy,source,length);copy[length]='\0';
    if (!valid_source_bytes((const unsigned char*)copy,length)) {free(copy);return 2;}
    int status=hajimu_run_source(copy);
    free(copy);
    return status;
}

EMSCRIPTEN_KEEPALIVE
unsigned int hajimu_wasm_utf8_abi_version(void) { return 1; }
