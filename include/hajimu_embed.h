#ifndef HAJIMU_EMBED_H
#define HAJIMU_EMBED_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define HAJIMU_EMBED_ABI_VERSION 1
/* UTF-8ソースを実行せず解析する。返値はJSON。NULLは不正引数・割当失敗・使用中。 */
char *hajimu_embed_analyze(const char *source, const char *filename);
/* 解析・実行は同時呼び出しを拒否してNULLを返す。標準出力はホストのstdoutへ流れる。 */
char *hajimu_embed_run(const char *source, const char *filename);
/* UTF-8バイト列版。最大16MiB、NUL・不正UTF-8・使用中等はNULL。引数は借用しない。 */
char *hajimu_embed_run_utf8(const unsigned char *source,size_t length,const char *filename);
/* UTF-8 JSONを入力データ / input_data に束縛。結果のvalueもJSON値として返す。 */
char *hajimu_embed_run_json(const char *source, const char *filename, const char *input_json);
/* 解析結果の返値を、確保したランタイムと同じアロケーターで解放する。 */
void hajimu_embed_free(char *result);
unsigned int hajimu_embed_abi_version(void);
#ifdef __cplusplus
}
#endif
#endif
