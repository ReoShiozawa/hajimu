/* ネイティブ版とWASM版で共有するJSON変換。HTTP通信には依存しない。 */
#include "http.h"
#include "array_grow.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <limits.h>
#include <locale.h>

#define JSON_STRING_INITIAL_CAPACITY 64
#define JSON_MAX_DEPTH 64
#define JSON_STRICT_MAX_BYTES (8 * 1024 * 1024)
#define JSON_STRICT_MAX_VALUES 100000

// =============================================================================
// JSON パーサー
// =============================================================================

// JSON パーサーの状態
typedef struct {
    const char *input;
    int pos;
    int length;
    bool error;
    int depth;
    int max_depth;
    bool strict;
    int remaining_values;       // キーを除く値の予算。配列・辞書自身も1個と数える。
    const char *reason;         // 詳細のない文法エラーは、公開APIで syntax に統一する。
    int error_offset;
} JsonParser;

static void json_reject(JsonParser *p, const char *reason, int offset) {
    p->error = true;
    p->reason = reason;
    p->error_offset = offset;
}

// JSONのエスケープを解く前に、バイト列がUnicodeのスカラー値だけを表すか確かめる。
// 過長形式・孤立した継続バイト・サロゲートの直接符号化・U+10FFFF超過も拒む。
static int json_bad_utf8(const char *input, int length) {
    const unsigned char *s = (const unsigned char *)input;
    for (int i = 0; i < length;) {
        unsigned int first = s[i];
        if (first < 0x80) { i++; continue; }
        int count = first >= 0xc2 && first <= 0xdf ? 2 :
                    first >= 0xe0 && first <= 0xef ? 3 :
                    first >= 0xf0 && first <= 0xf4 ? 4 : 0;
        if (!count || length - i < count) return i;
        for (int j = 1; j < count; j++) {
            if ((s[i+j] & 0xc0) != 0x80) return i+j;
        }
        if ((first == 0xe0 && s[i+1] < 0xa0) || (first == 0xed && s[i+1] >= 0xa0) ||
            (first == 0xf0 && s[i+1] < 0x90) || (first == 0xf4 && s[i+1] >= 0x90)) return i;
        i += count;
    }
    return -1;
}

static bool json_hex_quad(JsonParser *p, unsigned int *out) {
    unsigned int result = 0;
    for (int i = 0; i < 4; i++) {
        if (p->pos == p->length) return false;
        unsigned char c = (unsigned char)p->input[p->pos];
        int n = c >= '0' && c <= '9' ? c-'0' : c >= 'A' && c <= 'F' ? c-'A'+10 :
                c >= 'a' && c <= 'f' ? c-'a'+10 : -1;
        if (n < 0) return false;
        result = result * 16 + (unsigned int)n;
        p->pos++;
    }
    *out = result;
    return true;
}

static void json_skip_whitespace(JsonParser *p) {
    while (p->pos < p->length) {
        char c = p->input[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            p->pos++;
        } else {
            break;
        }
    }
}

static char json_peek(JsonParser *p) {
    if (p->pos >= p->length) return '\0';
    return p->input[p->pos];
}

static char json_advance(JsonParser *p) {
    if (p->pos >= p->length) return '\0';
    return p->input[p->pos++];
}

static bool json_match(JsonParser *p, char expected) {
    json_skip_whitespace(p);
    if (p->pos < p->length && p->input[p->pos] == expected) {
        p->pos++;
        return true;
    }
    return false;
}

// 前方宣言
static Value json_parse_value(JsonParser *p);

static Value json_parse_string(JsonParser *p) {
    if (json_advance(p) != '"') return value_null();

    // 文字列バッファ
    int capacity = JSON_STRING_INITIAL_CAPACITY;
    int length = 0;
    char *buffer = malloc(capacity);
    if (buffer == NULL) {
        p->error = true;
        return value_null();
    }

    while (p->pos < p->length) {
        char c = json_advance(p);

        if (c == '"') {
            // 文字列終了
            buffer[length] = '\0';
            Value result = value_string_n(buffer, length);
            if (result.type != VALUE_STRING) json_reject(p, "memory", p->pos);
            free(buffer);
            return result;
        }

        if (c == '\\') {
            // エスケープシーケンス
            c = json_advance(p);
            switch (c) {
                case '"':  c = '"';  break;
                case '\\': c = '\\'; break;
                case '/':  c = '/';  break;
                case 'b':  c = '\b'; break;
                case 'f':  c = '\f'; break;
                case 'n':  c = '\n'; break;
                case 'r':  c = '\r'; break;
                case 't':  c = '\t'; break;
                case 'u': {
                    unsigned int cp;
                    int escape = p->pos - 2;
                    if (!json_hex_quad(p, &cp)) {
                        json_reject(p, "syntax", p->pos);
                        free(buffer);
                        return value_null();
                    }
                    if (p->strict && cp >= 0xd800 && cp <= 0xdfff) {
                        // strictではUTF-16の上位・下位ペアをUnicodeスカラー1個に戻す。
                        unsigned int low;
                        if (cp > 0xdbff || p->length - p->pos < 2 ||
                            p->input[p->pos] != '\\' || p->input[p->pos+1] != 'u') {
                            json_reject(p, "surrogate", escape);
                            free(buffer);
                            return value_null();
                        }
                        p->pos += 2;
                        if (!json_hex_quad(p, &low) || low < 0xdc00 || low > 0xdfff) {
                            json_reject(p, "surrogate", escape);
                            free(buffer);
                            return value_null();
                        }
                        cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                    }
                    int n = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
                    ARRAY_GROW(buffer, length + n, capacity, char,
                               json_reject(p, "memory", p->pos); free(buffer); return value_null());
                    if (n == 4) buffer[length++] = (char)(0xf0 | (cp >> 18));
                    if (n == 3) buffer[length++] = (char)(0xe0 | (cp >> 12));
                    if (n == 2) buffer[length++] = (char)(0xc0 | (cp >> 6));
                    if (n >= 4) buffer[length++] = (char)(0x80 | ((cp >> 12) & 0x3f));
                    if (n >= 3) buffer[length++] = (char)(0x80 | ((cp >> 6) & 0x3f));
                    buffer[length++] = n == 1 ? (char)cp : (char)(0x80 | (cp & 0x3f));
                    continue;
                }
                default:
                    free(buffer);
                    p->error = true;
                    return value_null();
            }
        } else if ((unsigned char)c < 0x20) {
            free(buffer);
            p->error = true;
            return value_null();
        }

        if (length + 1 >= capacity) {
            ARRAY_GROW(buffer, length + 1, capacity, char, json_reject(p, "memory", p->pos); free(buffer); return value_null());
        }
        buffer[length++] = c;
    }

    free(buffer);
    p->error = true;
    return value_null();
}

static Value json_parse_number(JsonParser *p) {
    int start = p->pos;

    if (p->pos < p->length && p->input[p->pos] == '-') p->pos++;

    int digit_start = p->pos;
    while (p->pos < p->length && isdigit((unsigned char)p->input[p->pos])) p->pos++;
    if (p->strict && p->pos - digit_start > 1 && p->input[digit_start] == '0') {
        json_reject(p, "syntax", digit_start + 1);
        return value_null();
    }
    if (p->pos == digit_start) {
        p->error = true;
        return value_null();
    }

    if (p->pos < p->length && p->input[p->pos] == '.') {
        p->pos++;
        int frac_start = p->pos;
        while (p->pos < p->length && isdigit((unsigned char)p->input[p->pos])) p->pos++;
        if (p->pos == frac_start) {
            p->error = true;
            return value_null();
        }
    }

    // 指数部
    if (p->pos < p->length && (p->input[p->pos] == 'e' || p->input[p->pos] == 'E')) {
        p->pos++;
        if (p->pos < p->length && (p->input[p->pos] == '+' || p->input[p->pos] == '-')) p->pos++;
        int exp_start = p->pos;
        while (p->pos < p->length && isdigit((unsigned char)p->input[p->pos])) p->pos++;
        if (p->pos == exp_start) {
            p->error = true;
            return value_null();
        }
    }

    size_t number_length = (size_t)(p->pos - start);
    const char *decimal=localeconv()->decimal_point;
    size_t point_len=decimal && *decimal ? strlen(decimal) : 1;
    char *numstr = malloc(number_length + point_len);
    if (numstr == NULL) {
        p->error = true;
        return value_null();
    }
    memcpy(numstr, p->input + start, number_length);
    numstr[number_length] = '\0';
    char *point=strchr(numstr,'.');
    if (point && decimal && *decimal && strcmp(decimal,".")) {
        memmove(point+point_len,point+1,strlen(point+1)+1);
        memcpy(point,decimal,point_len);
    }
    char *end=NULL;
    double value = strtod(numstr,&end);
    if (!isfinite(value)) json_reject(p, "number_range", start);
    else if (*end) p->error = true;
    free(numstr);

    return value_number(value);
}

static Value json_parse_array(JsonParser *p) {
    json_advance(p); // '['
    json_skip_whitespace(p);

    Value array = value_array();

    if (json_peek(p) == ']') {
        json_advance(p);
        return array;
    }

    while (1) {
        json_skip_whitespace(p);
        Value elem = json_parse_value(p);
        if (p->error) {
            value_free(&array);
            return value_null();
        }
        array_push(&array, elem);
        value_free(&elem);

        json_skip_whitespace(p);
        if (json_peek(p) == ',') {
            json_advance(p);
        } else {
            break;
        }
    }

    json_skip_whitespace(p);
    if (!json_match(p, ']')) {
        value_free(&array);
        p->error = true;
        return value_null();
    }

    return array;
}

static Value json_parse_object(JsonParser *p) {
    json_advance(p); // '{'
    json_skip_whitespace(p);

    Value dict = value_dict();

    if (json_peek(p) == '}') {
        json_advance(p);
        return dict;
    }

    while (1) {
        json_skip_whitespace(p);

        // キー（文字列）
        int key_start = p->pos;
        Value key = json_parse_string(p);
        if (key.type != VALUE_STRING) {
            value_free(&key);
            value_free(&dict);
            p->error = true;
            return value_null();
        }

        json_skip_whitespace(p);
        // 辞書キーはNUL終端のため、厳密モードでは短縮せず明示的に拒否する。
        bool nul = p->strict && memchr(key.string.data, 0, (size_t)key.string.byte_length) != NULL;
        if (p->strict && (nul || dict_has(&dict, key.string.data))) {
            json_reject(p, nul ? "nul_key" : "duplicate_key", key_start);
            value_free(&key);
            value_free(&dict);
            return value_null();
        }
        if (!json_match(p, ':')) {
            value_free(&key);
            value_free(&dict);
            p->error = true;
            return value_null();
        }
        json_skip_whitespace(p);

        // 値
        Value val = json_parse_value(p);
        if (p->error) {
            value_free(&key);
            value_free(&val);
            value_free(&dict);
            return value_null();
        }
        if (!dict_set(&dict, key.string.data, val)) json_reject(p, "memory", p->pos);

        value_free(&key);
        value_free(&val);
        if (p->error) { value_free(&dict); return value_null(); }

        json_skip_whitespace(p);
        if (json_peek(p) == ',') {
            json_advance(p);
        } else {
            break;
        }
    }

    json_skip_whitespace(p);
    if (!json_match(p, '}')) {
        value_free(&dict);
        p->error = true;
        return value_null();
    }

    return dict;
}

static Value json_parse_value(JsonParser *p) {
    json_skip_whitespace(p);

    if (p->strict && p->remaining_values-- == 0) {
        json_reject(p, "value_limit", p->pos);
        return value_null();
    }
    char c = json_peek(p);

    if (c == '"') {
        return json_parse_string(p);
    } else if (c == '{' || c == '[') {
        if (p->depth >= p->max_depth) {
            json_reject(p, "depth_limit", p->pos);
            return value_null();
        }
        p->depth++;
        Value result = c == '{' ? json_parse_object(p) : json_parse_array(p);
        p->depth--;
        return result;
    } else if (c == 't') {
        // true
        if (p->pos + 4 <= p->length && strncmp(p->input + p->pos, "true", 4) == 0) {
            p->pos += 4;
            return value_bool(true);
        }
    } else if (c == 'f') {
        // false
        if (p->pos + 5 <= p->length && strncmp(p->input + p->pos, "false", 5) == 0) {
            p->pos += 5;
            return value_bool(false);
        }
    } else if (c == 'n') {
        // null
        if (p->pos + 4 <= p->length && strncmp(p->input + p->pos, "null", 4) == 0) {
            p->pos += 4;
            return value_null();
        }
    } else if (c == '-' || isdigit((unsigned char)c)) {
        return json_parse_number(p);
    }

    p->error = true;
    return value_null();
}

// =============================================================================
// JSON エンコーダー
// =============================================================================

// 動的文字列バッファ
typedef struct {
    char *data;
    int length;
    int capacity;
    int depth;
    bool failed;
} StringBuffer;

static void sb_init(StringBuffer *sb) {
    sb->capacity = 128;
    sb->length = 0;
    sb->depth = 0;
    sb->failed = false;
    sb->data = malloc(sb->capacity);
    if (sb->data == NULL) {
        sb->capacity = 0;
        sb->failed = true;
        return;
    }
    sb->data[0] = '\0';
}

static void sb_append(StringBuffer *sb, const char *str, int len) {
    if (sb->failed) return;
    if (len < 0 || len > INT_MAX - sb->length - 1) {
        sb->failed = true;
        return;
    }
    while (sb->length + len + 1 >= sb->capacity) {
        ARRAY_GROW(sb->data, sb->length + len + 1, sb->capacity, char, sb->failed = true; return);
    }
    memcpy(sb->data + sb->length, str, len);
    sb->length += len;
    sb->data[sb->length] = '\0';
}

static void sb_append_str(StringBuffer *sb, const char *str) {
    sb_append(sb, str, (int)strlen(str));
}

static void sb_append_char(StringBuffer *sb, char c) {
    sb_append(sb, &c, 1);
}

static void json_encode_value(StringBuffer *sb, Value v);

// 15桁で往復できない実数に限り17桁を使う。JSONの小数点は常にピリオド。
static void json_number(StringBuffer *sb,double n) {
    if (!isfinite(n)) { sb_append_str(sb,"null"); return; }
    char text[64];
    if (trunc(n)==n && fabs(n)<1e15) snprintf(text,sizeof(text),"%.0f",n);
    else {
        snprintf(text,sizeof(text),"%.15g",n);
        if (strtod(text,NULL)!=n) snprintf(text,sizeof(text),"%.17g",n);
        const char *point=localeconv()->decimal_point;
        if (point && *point && strcmp(point,".")) {
            char *at=strstr(text,point);
            if (at) {
                size_t len=strlen(point);
                memmove(at+1,at+len,strlen(at+len)+1);
                *at='.';
            }
        }
    }
    sb_append_str(sb,text);
}

static void json_tensor(StringBuffer *sb, const Tensor *t, int axis, int *offset) {
    sb_append_char(sb,'[');
    for (int i=0; i<t->shape[axis]; i++) {
        if (i) sb_append_char(sb,',');
        if (axis+1<t->rank) json_tensor(sb,t,axis+1,offset);
        else json_number(sb,t->data[(*offset)++]);
    }
    sb_append_char(sb,']');
}

static void json_encode_string(StringBuffer *sb, const char *s, int len) {
    sb_append_char(sb, '"');

    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"':  sb_append_str(sb, "\\\""); break;
            case '\\': sb_append_str(sb, "\\\\"); break;
            case '\b': sb_append_str(sb, "\\b");  break;
            case '\f': sb_append_str(sb, "\\f");  break;
            case '\n': sb_append_str(sb, "\\n");  break;
            case '\r': sb_append_str(sb, "\\r");  break;
            case '\t': sb_append_str(sb, "\\t");  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    sb_append_str(sb, buf);
                } else {
                    sb_append_char(sb, (char)c);
                }
                break;
        }
    }

    sb_append_char(sb, '"');
}

static void json_encode_value(StringBuffer *sb, Value v) {
    if (sb->failed) return;
    bool container = v.type == VALUE_ARRAY || v.type == VALUE_DICT;
    int extra = v.type==VALUE_TENSOR ? v.tensor->rank : v.type==VALUE_MATRIX ? 2 :
                (container || v.type==VALUE_NUMERIC_ARRAY ? 1 : 0);
    if (sb->depth + extra > JSON_MAX_DEPTH) {
        sb->failed = true;
        return;
    }
    if (container) sb->depth++;
    switch (v.type) {
        case VALUE_NULL:
            sb_append_str(sb, "null");
            break;

        case VALUE_BOOL:
            sb_append_str(sb, v.boolean ? "true" : "false");
            break;

        case VALUE_NUMBER:
            json_number(sb,v.number);
            break;

        case VALUE_STRING:
            json_encode_string(sb, v.string.data, v.string.byte_length);
            break;

        case VALUE_ARRAY:
            sb_append_char(sb, '[');
            for (int i = 0; i < v.array.length; i++) {
                if (i > 0) sb_append_char(sb, ',');
                json_encode_value(sb, v.array.elements[i]);
            }
            sb_append_char(sb, ']');
            break;

        case VALUE_NUMERIC_ARRAY:
            sb_append_char(sb, '[');
            for (int i = 0; i < v.numeric_array.length; i++) {
                if (i > 0) sb_append_char(sb, ',');
                json_number(sb,numeric_array_get(&v,i));
            }
            sb_append_char(sb, ']');
            break;

        case VALUE_TENSOR: {
            int offset=0;
            json_tensor(sb,v.tensor,0,&offset);
            break;
        }
        case VALUE_MATRIX:
            sb_append_char(sb, '[');
            for (int r = 0; r < v.matrix.rows; r++) {
                if (r > 0) sb_append_char(sb, ',');
                sb_append_char(sb, '[');
                for (int c = 0; c < v.matrix.cols; c++) {
                    if (c > 0) sb_append_char(sb, ',');
                    json_number(sb,matrix_get(&v,r,c));
                }
                sb_append_char(sb, ']');
            }
            sb_append_char(sb, ']');
            break;

        case VALUE_DICT:
            sb_append_char(sb, '{');
            for (int i = 0; i < v.dict.length; i++) {
                if (i > 0) sb_append_char(sb, ',');
                json_encode_string(sb, v.dict.keys[i], (int)strlen(v.dict.keys[i]));
                sb_append_char(sb, ':');
                json_encode_value(sb, v.dict.values[i]);
            }
            sb_append_char(sb, '}');
            break;

        default:
            sb_append_str(sb, "null");
            break;
    }
    if (container) sb->depth--;
}

// =============================================================================
// JSON 公開API
// =============================================================================

Value json_encode(Value v) {
    StringBuffer sb;
    sb_init(&sb);
    json_encode_value(&sb, v);
    Value result = sb.failed ? value_null() : value_string_n(sb.data, sb.length);
    free(sb.data);
    return result;
}

bool json_decode_checked(const char *json, int length, Value *out) {
    if (out != NULL) *out = value_null();
    if (json == NULL) return false;
    if (length < 0) {
        size_t size = strlen(json);
        if (size > INT_MAX) return false;
        length = (int)size;
    }
    JsonParser parser = {.max_depth = JSON_MAX_DEPTH};
    parser.input = json;
    parser.pos = 0;
    parser.length = length;
    parser.error = false;
    parser.depth = 0;
    Value result = json_parse_value(&parser);
    json_skip_whitespace(&parser);
    if (parser.error || parser.pos != parser.length) {
        value_free(&result);
        if (out != NULL) *out = value_null();
        return false;
    }
    if (out != NULL) {
        *out = result;
    } else {
        value_free(&result);
    }
    return true;
}

Value json_decode(const char *json, int length) {
    Value result = value_null();
    if (!json_decode_checked(json, length, &result)) {
        return value_null();
    }
    return result;
}

// =============================================================================
// JSON 組み込み関数
// =============================================================================

Value builtin_json_encode(int argc, Value *argv) {
    (void)argc;
    return json_encode(argv[0]);
}

Value builtin_json_decode(int argc, Value *argv) {
    (void)argc;
    if (argv[0].type != VALUE_STRING) return value_null();
    return json_decode(argv[0].string.data, argv[0].string.byte_length);
}

// 既存のJSON解析は互換性のため変更せず、厳密版では「正しいnull」と失敗を区別する。
static Value strict_result(Value value, const char *error, int offset) {
    Value result = value_dict();
    Value code = error ? value_string(error) : value_null();
    dict_set(&result, "ok", value_bool(error == NULL));
    dict_set(&result, "value", value);
    dict_set(&result, "error", code);
    dict_set(&result, "offset", error ? value_number(offset) : value_null());
    value_free(&code);
    return result;
}

static bool strict_limits(int argc, Value *argv, int limits[3]) {
    if (argc < 1 || argc > 4 || argv[0].type != VALUE_STRING) return false;
    limits[0] = JSON_STRICT_MAX_BYTES;
    limits[1] = JSON_STRICT_MAX_VALUES;
    limits[2] = JSON_MAX_DEPTH;
    for (int i = 1; i < argc; i++) {
        if (argv[i].type != VALUE_NUMBER || !isfinite(argv[i].number) ||
            argv[i].number < 0 || argv[i].number > limits[i-1] ||
            argv[i].number != floor(argv[i].number)) return false;
        limits[i-1] = (int)argv[i].number;
    }
    return true;
}

static Value strict_parse(const char *input, int length, const int limits[3]) {
    if (length > limits[0]) return strict_result(value_null(), "byte_limit", limits[0]);
    int bad = json_bad_utf8(input, length);
    if (bad >= 0) return strict_result(value_null(), "utf8", bad);

    JsonParser p = {.input = input, .length = length, .strict = true,
                    .max_depth = limits[2], .remaining_values = limits[1]};
    Value v = json_parse_value(&p);
    if (!p.error) json_skip_whitespace(&p);
    bool ok = !p.error && p.pos == p.length;
    Value result = strict_result(ok ? v : value_null(),
                                 ok ? NULL : p.reason ? p.reason : "syntax",
                                 p.reason ? p.error_offset : p.pos);
    value_free(&v);
    return result;
}

Value builtin_json_decode_strict(int argc, Value *argv) {
    int limits[3];
    if (!strict_limits(argc, argv, limits)) return strict_result(value_null(), "argument", 0);
    return strict_parse(argv[0].string.data, argv[0].string.byte_length, limits);
}

// ファイルを通常の文字列読込に通すとNUL以降のデータが消えることがある。
// こちらはバイナリで上限+1バイトまでしか読み込まず、実際の長さを検査器に渡す。
Value builtin_read_json_strict(int argc, Value *argv) {
    int limits[3];
    if (!strict_limits(argc, argv, limits) ||
        memchr(argv[0].string.data, 0, (size_t)argv[0].string.byte_length))
        return strict_result(value_null(), "argument", 0);
    FILE *file = fopen(argv[0].string.data, "rb");
    if (!file) return strict_result(value_null(), "io", 0);
    const int cap = limits[0] + 1;
    int used = 0, allocated = 0;
    char *buffer = NULL;
    const char *error = NULL;
    while (used < cap) {
        if (used == allocated) {
            int next = allocated ? allocated * 2 : 8192;
            if (next > cap) next = cap;
            char *grown = realloc(buffer, (size_t)next);
            if (!grown) { error = "memory"; break; }
            buffer = grown;
            allocated = next;
        }
        size_t n = fread(buffer + used, 1, (size_t)(allocated - used), file);
        used += (int)n;
        if (ferror(file)) { error = "io"; break; }
        if (feof(file)) break;
    }
    fclose(file);
    Value result = error ? strict_result(value_null(), error, used) : strict_parse(buffer, used, limits);
    free(buffer);
    return result;
}
