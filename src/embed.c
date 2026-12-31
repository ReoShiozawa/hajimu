#include "../include/hajimu_embed.h"
#include "tooling.h"
#include "http.h"
#include "evaluator.h"
#include "parser.h"
#include "diag.h"
#include "source_bytes.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

// 解析と実行はGCなどのプロセス共通状態を共有するため、同じ排他で守る。
static atomic_flag runtime_busy=ATOMIC_FLAG_INIT;
static void put(Value *object,const char *key,Value value) {
    dict_set(object,key,value);
    value_free(&value);
}

unsigned int hajimu_embed_abi_version(void) { return HAJIMU_EMBED_ABI_VERSION; }
char *hajimu_embed_analyze(const char *source, const char *filename) {
    if (!source || atomic_flag_test_and_set(&runtime_busy)) return NULL;
    Value analysis=hajimu_analyze_source(source, filename ? filename : "<embed>");
    Value json=json_encode(analysis);
    char *result=json.type==VALUE_STRING ? strdup(json.string.data) : NULL;
    value_free(&json); value_free(&analysis);
    atomic_flag_clear(&runtime_busy);
    return result;
}
void hajimu_embed_free(char *result) { free(result); }

static void capture_runtime(DiagKind kind,int line,int column,int end,const char *message,void *context) {
    (void)end;
    Value item=value_dict();
    put(&item,"message",value_string(message));
    put(&item,"line",value_number(line)); put(&item,"column",value_number(column));
    put(&item,"kind",value_number(kind)); array_push(context,item);value_free(&item);
}
// 関数・外部ハンドル・非有限数などを、正常なJSONのnullと取り違えない。
static bool transferable(Value v) {
    switch (v.type) {
        case VALUE_NULL: case VALUE_BOOL: case VALUE_STRING: return true;
        case VALUE_NUMBER: return isfinite(v.number);
        case VALUE_ARRAY:
            for (int i=0;i<v.array.length;i++) if (!transferable(v.array.elements[i])) return false;
            return true;
        case VALUE_DICT:
            for (int i=0;i<v.dict.length;i++) if (!transferable(v.dict.values[i])) return false;
            return true;
        case VALUE_NUMERIC_ARRAY:
            for (int i=0;i<v.numeric_array.length;i++) if (!isfinite(numeric_array_get(&v,i))) return false;
            return true;
        case VALUE_MATRIX:
            for (int i=0;i<v.matrix.rows;i++) for (int j=0;j<v.matrix.cols;j++)
                if (!isfinite(matrix_get(&v,i,j))) return false;
            return true;
        case VALUE_TENSOR:
            for (int i=0;i<v.tensor->count;i++) if (!isfinite(v.tensor->data[i])) return false;
            return true;
        default: return false;
    }
}

static char *run(const char *source,const char *filename,const char *input_json) {
    if(!source || atomic_flag_test_and_set(&runtime_busy)) return NULL;
    const char *name=filename ? filename : "<embed>";
    Value response=value_dict(),diagnostics=value_array();
    diag_set_sink(capture_runtime,&diagnostics);
    Parser parser;parser_init(&parser,source,name);
    ASTNode *tree=parse_program(&parser);
    bool ok=!parser_had_error(&parser);
    Evaluator *eval=NULL;
    Value input=value_null();
    if (ok && input_json && !json_decode_checked(input_json,-1,&input)) {
        capture_runtime(DIAG_VALUE,0,0,0,"入力データのJSONが不正です",&diagnostics);
        ok=false;
    }
    if(ok) {
        eval=evaluator_new(); eval->source_code=source;eval->current_file=name;
        if (input_json) {
            Value copy=value_copy(input);
            if (!env_define(eval->global,"input_data",copy,true)) { value_free(&copy); ok=false; }
            if (env_define(eval->global,"入力データ",input,true)) input=value_null();
            else ok=false;
            if (!ok) capture_runtime(DIAG_RUNTIME,0,0,0,"入力データを登録できません",&diagnostics);
        }
    }
    value_free(&input);
    if (ok) {
        Value value=evaluator_run(eval,tree);
        ok=!evaluator_had_error(eval);
        if (input_json) {
            if (ok && !transferable(value)) {
                capture_runtime(DIAG_TYPE,0,0,0,"結果をJSONとして返せません",&diagnostics);
                ok=false;
            }
            dict_set(&response,"value",ok ? value : value_null());
        } else {
            char *description=value_to_string(value);
            put(&response,"value",value_string(description ? description : ""));free(description);
        }
        value_free(&value);
    }
    diag_set_sink(NULL,NULL);
    put(&response,"ok",value_bool(ok));put(&response,"diagnostics",diagnostics);
    Value json=json_encode(response);
    char *result=json.type==VALUE_STRING ? strdup(json.string.data) : NULL;
    value_free(&json);value_free(&response);
    if(eval) evaluator_free(eval);
    node_free(tree);parser_free(&parser);diag_set_sink(NULL,NULL);
    atomic_flag_clear(&runtime_busy);
    return result;
}

char *hajimu_embed_run(const char *source,const char *filename) {
    return run(source,filename,NULL);
}

char *hajimu_embed_run_json(const char *source,const char *filename,const char *input_json) {
    return input_json ? run(source,filename,input_json) : NULL;
}


char *hajimu_embed_run_utf8(const unsigned char *source,size_t length,const char *filename) {
    if (!source || length>HAJIMU_HOST_SOURCE_MAX_BYTES) return NULL;
    char *copy=malloc(length+1);
    if (!copy) return NULL;
    memcpy(copy,source,length);copy[length]='\0';
    if (!valid_source_bytes((const unsigned char*)copy,length)) {free(copy);return NULL;}
    char *result=hajimu_embed_run(copy,filename);
    free(copy);
    return result;
}
