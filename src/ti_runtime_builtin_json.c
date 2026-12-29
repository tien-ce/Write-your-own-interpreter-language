#include "include/ti_runtime_builtin.h"
#include "include/ti_type_value_dict.h"
#include "include/ti_type_value_list.h"
#include "include/tracked_memory.h"
#include "include/debug.h"
#include "ti_runtime_builtin_text.h"
#include "TienInterpreter.h"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------- Constants -------------------- */

/* Longest error reason kept by the parser (the position is added when the error is raised) */
#define JSON_MESSAGE_SIZE 96

/* -------------------- Static Types -------------------- */

/* Parser state: one left-to-right pass over the text; the first error stops it */
typedef struct {
    const char *text;                        /* Whole input text */
    const char *at;                          /* Next character to read */
    ti_status_t kind;                        /* TI_OK until the first error */
    int         position;                    /* Offset of the first error in text */
    char        message[JSON_MESSAGE_SIZE];  /* Reason of the first error */
} json_parser_t;

/* -------------------- Static Function Prototypes -------------------- */

/* Helpers */
static void json_fail(json_parser_t *p, ti_status_t kind, const char *fmt, ...);
static void json_skip_space(json_parser_t *p);
static const char *json_type_name(val_type_t type);
static bool json_append_utf8(json_parser_t *p, ti_text_buffer_t *text, unsigned long code);
static bool json_read_hex4(json_parser_t *p, unsigned long *out);
static bool json_parse_escape(json_parser_t *p, ti_text_buffer_t *text);
static bool json_parse_string_text(json_parser_t *p, ti_text_buffer_t *text);
static value_t *json_parse_string(json_parser_t *p);
static value_t *json_parse_number(json_parser_t *p);
static value_t *json_parse_literal(json_parser_t *p);
static bool json_list_add(json_parser_t *p, value_t *list, value_t *item, const char *item_at);
static value_t *json_parse_array(json_parser_t *p, int depth);
static value_t *json_parse_object(json_parser_t *p, int depth);
static value_t *json_parse_value(json_parser_t *p, int depth);

/* Built-ins */
static value_t *builtin_from_json(ti_handle_t handle, value_t **argv, int argc);

/* -------------------- Static Variables -------------------- */

static const param_t s_from_json_params[] = { PARAM_STRING("json") };

/* The result type depends on the text (dict, list or a scalar), so the declared return type is VAL_ANY */
static const ti_builtin_def_t s_defs[] = {
    { "from_json", VAL_ANY, s_from_json_params, 1, builtin_from_json },
};

/* -------------------- Static Helper Functions -------------------- */

/**
 * @brief Record the first error and its position; later errors are ignored.
 * @param p Parser state.
 * @param kind Error kind reported to the script.
 * @param fmt printf-style reason.
 */
static void json_fail(json_parser_t *p, ti_status_t kind, const char *fmt, ...)
{
    if (p->kind != TI_OK) {
        return;
    }
    p->kind = kind;
    p->position = (int)(p->at - p->text);

    va_list args;
    va_start(args, fmt);
    vsnprintf(p->message, sizeof(p->message), fmt, args);
    va_end(args);
}

/**
 * @brief Skip JSON whitespace (space, tab, newline, carriage return).
 * @param p Parser state.
 */
static void json_skip_space(json_parser_t *p)
{
    while (*p->at == ' ' || *p->at == '\t' || *p->at == '\n' || *p->at == '\r') {
        p->at++;
    }
}

/**
 * @brief Name of a TI type as JSON calls it, for error messages.
 * @param type Value type.
 * @return Static name.
 */
static const char *json_type_name(val_type_t type)
{
    switch (type) {
    case VAL_INT:    return "int";
    case VAL_LONG:   return "long";
    case VAL_FLOAT:  return "float";
    case VAL_STRING: return "string";
    case VAL_BOOL:   return "bool";
    case VAL_DICT:   return "object";
    case VAL_LIST:   return "array";
    case VAL_NULL:   return "null";
    default:         return "value";
    }
}

/**
 * @brief Append one Unicode code point encoded as UTF-8.
 * @param p Parser state (receives the out-of-memory error).
 * @param text Buffer to append to.
 * @param code Code point (1..0x10FFFF).
 * @return true on success.
 */
static bool json_append_utf8(json_parser_t *p, ti_text_buffer_t *text, unsigned long code)
{
    char bytes[4];
    size_t count;

    /* Step 1: 1 to 4 bytes depending on the size of the code point */
    if (code < 0x80) {
        bytes[0] = (char)code;
        count = 1;
    } else if (code < 0x800) {
        bytes[0] = (char)(0xC0 | (code >> 6));
        bytes[1] = (char)(0x80 | (code & 0x3F));
        count = 2;
    } else if (code < 0x10000) {
        bytes[0] = (char)(0xE0 | (code >> 12));
        bytes[1] = (char)(0x80 | ((code >> 6) & 0x3F));
        bytes[2] = (char)(0x80 | (code & 0x3F));
        count = 3;
    } else {
        bytes[0] = (char)(0xF0 | (code >> 18));
        bytes[1] = (char)(0x80 | ((code >> 12) & 0x3F));
        bytes[2] = (char)(0x80 | ((code >> 6) & 0x3F));
        bytes[3] = (char)(0x80 | (code & 0x3F));
        count = 4;
    }

    /* Step 2: append them */
    if (ti_text_append_raw(text, bytes, count) != TI_OK) {
        json_fail(p, TI_ERR_NO_MEMORY, "out of memory");
        return false;
    }
    return true;
}

/**
 * @brief Read the 4 hex digits of a \u escape.
 * @param p Parser state, at the first digit; moved past the 4 digits on success.
 * @param out Receives the value (0..0xFFFF).
 * @return true on success.
 */
static bool json_read_hex4(json_parser_t *p, unsigned long *out)
{
    unsigned long value = 0;
    for (int i = 0; i < 4; i++) {
        char c = *p->at;
        int digit;
        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        } else {
            json_fail(p, TI_ERR_INVALID_VALUE, "\\u needs 4 hex digits");
            return false;
        }
        value = value * 16 + (unsigned long)digit;
        p->at++;
    }
    *out = value;
    return true;
}

/**
 * @brief Decode one escape sequence into the buffer.
 * @param p Parser state, at the backslash; moved past the escape on success.
 * @param text Buffer to append to.
 * @return true on success.
 */
static bool json_parse_escape(json_parser_t *p, ti_text_buffer_t *text)
{
    /* Step 1: one-character escapes */
    const char *escape_at = p->at;
    p->at++;
    char c = *p->at;
    char plain;
    switch (c) {
    case '"':  plain = '"';  break;
    case '\\': plain = '\\'; break;
    case '/':  plain = '/';  break;
    case 'b':  plain = '\b'; break;
    case 'f':  plain = '\f'; break;
    case 'n':  plain = '\n'; break;
    case 'r':  plain = '\r'; break;
    case 't':  plain = '\t'; break;
    case 'u':  plain = '\0'; break;
    default:
        json_fail(p, TI_ERR_INVALID_VALUE, "unknown escape '\\%c'", (c != '\0') ? c : '0');
        return false;
    }
    p->at++;
    if (c != 'u') {
        return json_append_utf8(p, text, (unsigned char)plain);
    }

    /* Step 2: \uXXXX, where a high surrogate must be followed by a \u low surrogate */
    unsigned long code;
    if (!json_read_hex4(p, &code)) {
        return false;
    }
    if (code >= 0xD800 && code <= 0xDBFF) {
        unsigned long low;
        if (p->at[0] != '\\' || p->at[1] != 'u') {
            p->at = escape_at;
            json_fail(p, TI_ERR_INVALID_VALUE, "high surrogate \\u%04lX without a low surrogate", code);
            return false;
        }
        p->at += 2;
        if (!json_read_hex4(p, &low)) {
            return false;
        }
        if (low < 0xDC00 || low > 0xDFFF) {
            p->at = escape_at;
            json_fail(p, TI_ERR_INVALID_VALUE, "high surrogate \\u%04lX without a low surrogate", code);
            return false;
        }
        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
    } else if (code >= 0xDC00 && code <= 0xDFFF) {
        p->at = escape_at;
        json_fail(p, TI_ERR_INVALID_VALUE, "low surrogate \\u%04lX without a high surrogate", code);
        return false;
    }

    /* Step 3: a TI string ends at the first NUL, so \u0000 would silently cut it */
    if (code == 0) {
        p->at = escape_at;
        json_fail(p, TI_ERR_INVALID_VALUE, "\\u0000 cannot be stored in a string");
        return false;
    }
    return json_append_utf8(p, text, code);
}

/**
 * @brief Decode a JSON string literal into a buffer (used for values and keys).
 * @param p Parser state, at the opening quote; moved past the closing quote on success.
 * @param text Empty buffer receiving the decoded text (the caller frees it).
 * @return true on success.
 */
static bool json_parse_string_text(json_parser_t *p, ti_text_buffer_t *text)
{
    p->at++;
    for (;;) {
        /* Step 1: copy the run of plain characters up to a quote, a backslash or the end */
        const char *run = p->at;
        while (*p->at != '"' && *p->at != '\\' && *p->at != '\0' && (unsigned char)*p->at >= 0x20) {
            p->at++;
        }
        if (p->at > run && ti_text_append_raw(text, run, (size_t)(p->at - run)) != TI_OK) {
            json_fail(p, TI_ERR_NO_MEMORY, "out of memory");
            return false;
        }

        /* Step 2: what stopped the run */
        char c = *p->at;
        if (c == '"') {
            p->at++;
            return true;
        }
        if (c == '\0') {
            json_fail(p, TI_ERR_INVALID_VALUE, "missing closing quote");
            return false;
        }
        if (c != '\\') {
            json_fail(p, TI_ERR_INVALID_VALUE, "control character 0x%02X in a string", (unsigned char)c);
            return false;
        }
        if (!json_parse_escape(p, text)) {
            return false;
        }
    }
}

/**
 * @brief Parse a JSON string value.
 * @param p Parser state, at the opening quote.
 * @return New VAL_STRING, or NULL after json_fail.
 */
static value_t *json_parse_string(json_parser_t *p)
{
    ti_text_buffer_t text = { NULL, 0, 0 };
    if (!json_parse_string_text(p, &text)) {
        ti_raw_free(text.data);
        return NULL;
    }

    /* "" never appended anything, so it has no buffer to hand over */
    if (text.data == NULL) {
        value_t *empty = val_new_string("");
        if (empty == NULL) {
            json_fail(p, TI_ERR_NO_MEMORY, "out of memory");
        }
        return empty;
    }

    /* Hand the buffer to the value without a copy */
    value_t *value = val_init(VAL_STRING);
    if (value == NULL) {
        ti_raw_free(text.data);
        json_fail(p, TI_ERR_NO_MEMORY, "out of memory");
        return NULL;
    }
    value->string_val = text.data;
    return value;
}

/**
 * @brief Parse a JSON number: an int without '.' or exponent (a long when it does not fit an int), otherwise a float.
 * @param p Parser state, at '-' or a digit.
 * @return New VAL_INT, VAL_LONG or VAL_FLOAT, or NULL after json_fail.
 */
static value_t *json_parse_number(json_parser_t *p)
{
    /* Step 1: check the JSON grammar -?(0|[1-9][0-9]*)(.[0-9]+)?([eE][+-]?[0-9]+)? */
    const char *start = p->at;
    const char *q = start;
    bool is_float = false;
    if (*q == '-') {
        q++;
    }
    if (*q == '0') {
        q++;
    } else if (*q >= '1' && *q <= '9') {
        while (*q >= '0' && *q <= '9') {
            q++;
        }
    } else {
        json_fail(p, TI_ERR_INVALID_VALUE, "invalid number");
        return NULL;
    }
    if (*q == '.') {
        is_float = true;
        q++;
        if (!(*q >= '0' && *q <= '9')) {
            p->at = q;
            json_fail(p, TI_ERR_INVALID_VALUE, "expected a digit after '.'");
            return NULL;
        }
        while (*q >= '0' && *q <= '9') {
            q++;
        }
    }
    if (*q == 'e' || *q == 'E') {
        is_float = true;
        q++;
        if (*q == '+' || *q == '-') {
            q++;
        }
        if (!(*q >= '0' && *q <= '9')) {
            p->at = q;
            json_fail(p, TI_ERR_INVALID_VALUE, "expected a digit in the exponent");
            return NULL;
        }
        while (*q >= '0' && *q <= '9') {
            q++;
        }
    }

    /* Step 2: convert; the grammar was checked, so strtoll / strtof stop exactly at q */
    value_t *value;
    errno = 0;
    if (is_float) {
        float number = strtof(start, NULL);
        if (!isfinite(number)) {
            json_fail(p, TI_ERR_VALUE_OUT_OF_RANGE, "number %.*s does not fit a float", (int)(q - start), start);
            return NULL;
        }
        value = val_new_float(number);
    } else {
        /* Without TI_ENABLE_LONG a ti_long_t is as wide as an int, so a larger number stops here */
        long long number = strtoll(start, NULL, 10);
        if (errno == ERANGE || (ti_long_t)number != number) {
            json_fail(p, TI_ERR_VALUE_OUT_OF_RANGE, "number %.*s does not fit %s", (int)(q - start), start, TI_ENABLE_LONG ? "a long" : "an int");
            return NULL;
        }
        value = (number < INT_MIN || number > INT_MAX) ? val_new_long((ti_long_t)number) : val_new_int((int)number);
    }
    if (value == NULL) {
        json_fail(p, TI_ERR_NO_MEMORY, "out of memory");
        return NULL;
    }
    p->at = q;
    return value;
}

/**
 * @brief Parse true, false or null.
 * @param p Parser state, at the first letter.
 * @return New VAL_BOOL or VAL_NULL, or NULL after json_fail.
 */
static value_t *json_parse_literal(json_parser_t *p)
{
    value_t *value = NULL;
    size_t length = 0;
    if (strncmp(p->at, "true", 4) == 0) {
        value = val_new_bool(true);
        length = 4;
    } else if (strncmp(p->at, "false", 5) == 0) {
        value = val_new_bool(false);
        length = 5;
    } else if (strncmp(p->at, "null", 4) == 0) {
        value = val_new_null();
        length = 4;
    } else {
        json_fail(p, TI_ERR_INVALID_VALUE, "unexpected character '%c'", *p->at);
        return NULL;
    }
    if (value == NULL) {
        json_fail(p, TI_ERR_NO_MEMORY, "out of memory");
        return NULL;
    }
    p->at += length;
    return value;
}

/**
 * @brief Append an element to a list being built, enforcing one element type (ints widen to float).
 * @param p Parser state (receives the error).
 * @param list List value under construction (its element type is the first element's type).
 * @param item Element, always taken over (freed on failure).
 * @param item_at Where the element starts, for the error position.
 * @return true on success.
 */
static bool json_list_add(json_parser_t *p, value_t *list, value_t *item, const char *item_at)
{
    list_t *items = list->list_val;

    /* Step 1: a list cannot hold null */
    if (item->type == VAL_NULL) {
        val_free(item);
        p->at = item_at;
        json_fail(p, TI_ERR_INVALID_VALUE, "an array cannot contain null");
        return false;
    }

    /* Step 2: numbers mix into float: widen the new int, or widen the ints already stored */
    if (items->elem_type == VAL_FLOAT && item->type == VAL_INT) {
        item->float_val = (float)item->int_val;
        item->type = VAL_FLOAT;
    } else if (items->elem_type == VAL_INT && item->type == VAL_FLOAT) {
        for (int i = 0; i < items->count; i++) {
            items->items[i].float_val = (float)items->items[i].int_val;
            items->items[i].type = VAL_FLOAT;
        }
        items->elem_type = VAL_FLOAT;
    }

    /* Step 3: any other mix is an error */
    if (item->type != items->elem_type) {
        p->at = item_at;
        json_fail(p, TI_ERR_INVALID_VALUE, "an array of %s cannot contain %s",
                  json_type_name(items->elem_type), json_type_name(item->type));
        val_free(item);
        return false;
    }

    /* Step 4: the tree is new, so no deep copy is needed */
    ti_status_t status = val_list_push_raw(items, item);
    if (status != TI_OK) {
        p->at = item_at;
        if (status == TI_ERR_LIMIT_EXCEEDED) {
            json_fail(p, status, "an array has more than %d elements", TI_MAX_LIST_ITEMS);
        } else {
            json_fail(p, status, "%s", ti_err_to_str(status));
        }
        return false;
    }
    return true;
}

/**
 * @brief Parse a JSON array into a list whose element type is taken from the elements.
 * @param p Parser state, at '['.
 * @param depth Number of containers around this one.
 * @return New VAL_LIST, or NULL after json_fail.
 */
static value_t *json_parse_array(json_parser_t *p, int depth)
{
    /* Step 1: the language limit on nesting also bounds the recursion */
    if (depth + 1 > TI_MAX_CONTAINER_DEPTH) {
        json_fail(p, TI_ERR_LIMIT_EXCEEDED, "more than %d nested containers", TI_MAX_CONTAINER_DEPTH);
        return NULL;
    }
    const char *open_at = p->at;
    p->at++;
    json_skip_space(p);

    /* Step 2: [] gives no element type, and every TI list needs one */
    if (*p->at == ']') {
        p->at = open_at;
        json_fail(p, TI_ERR_INVALID_VALUE, "an empty array has no element type");
        return NULL;
    }

    /* Step 3: elements separated by ',' up to ']'; the first one fixes the list type */
    value_t *list = NULL;
    for (;;) {
        json_skip_space(p);
        const char *item_at = p->at;
        value_t *item = json_parse_value(p, depth + 1);
        if (item == NULL) {
            val_free(list);
            return NULL;
        }
        if (list == NULL) {
            /* No list can hold these; a long after the first element is rejected by json_list_add */
            if (item->type == VAL_NULL || item->type == VAL_LONG) {
                p->at = item_at;
                json_fail(p, TI_ERR_INVALID_VALUE, "an array cannot contain %s", json_type_name(item->type));
                val_free(item);
                return NULL;
            }
            list = val_new_list(item->type);
            if (list == NULL) {
                val_free(item);
                json_fail(p, TI_ERR_NO_MEMORY, "out of memory");
                return NULL;
            }
        }
        if (!json_list_add(p, list, item, item_at)) {
            val_free(list);
            return NULL;
        }

        json_skip_space(p);
        if (*p->at == ',') {
            p->at++;
            continue;
        }
        if (*p->at == ']') {
            p->at++;
            return list;
        }
        json_fail(p, TI_ERR_INVALID_VALUE, "expected ',' or ']'");
        val_free(list);
        return NULL;
    }
}

/**
 * @brief Parse a JSON object into a dict (a repeated key keeps the last value).
 * @param p Parser state, at '{'.
 * @param depth Number of containers around this one.
 * @return New VAL_DICT, or NULL after json_fail.
 */
static value_t *json_parse_object(json_parser_t *p, int depth)
{
    /* Step 1: the language limit on nesting also bounds the recursion */
    if (depth + 1 > TI_MAX_CONTAINER_DEPTH) {
        json_fail(p, TI_ERR_LIMIT_EXCEEDED, "more than %d nested containers", TI_MAX_CONTAINER_DEPTH);
        return NULL;
    }
    value_t *dict = val_new_dict();
    if (dict == NULL) {
        json_fail(p, TI_ERR_NO_MEMORY, "out of memory");
        return NULL;
    }
    p->at++;
    json_skip_space(p);
    if (*p->at == '}') {
        p->at++;
        return dict;
    }

    /* Step 2: "key": value pairs separated by ',' up to '}' */
    int key_count = 0;
    for (;;) {
        json_skip_space(p);
        if (*p->at != '"') {
            json_fail(p, TI_ERR_INVALID_VALUE, "expected a string key");
            val_free(dict);
            return NULL;
        }
        const char *key_at = p->at;
        ti_text_buffer_t key = { NULL, 0, 0 };
        if (!json_parse_string_text(p, &key)) {
            ti_raw_free(key.data);
            val_free(dict);
            return NULL;
        }
        const char *key_text = (key.data != NULL) ? key.data : "";

        json_skip_space(p);
        if (*p->at != ':') {
            json_fail(p, TI_ERR_INVALID_VALUE, "expected ':' after a key");
            ti_raw_free(key.data);
            val_free(dict);
            return NULL;
        }
        p->at++;
        json_skip_space(p);
        value_t *item = json_parse_value(p, depth + 1);
        if (item == NULL) {
            ti_raw_free(key.data);
            val_free(dict);
            return NULL;
        }

        /* Step 3: a repeated key is replaced (its old value may have another type), a new one is counted */
        if (val_dict_has_key(dict->dict_val, key_text)) {
            (void)val_dict_remove(dict->dict_val, key_text);
        } else if (++key_count > TI_MAX_LIST_ITEMS) {
            p->at = key_at;
            json_fail(p, TI_ERR_LIMIT_EXCEEDED, "an object has more than %d keys", TI_MAX_LIST_ITEMS);
            val_free(item);
            ti_raw_free(key.data);
            val_free(dict);
            return NULL;
        }
        ti_status_t status = val_dict_set_raw(dict->dict_val, key_text, item);
        ti_raw_free(key.data);
        if (status != TI_OK) {
            json_fail(p, status, "%s", ti_err_to_str(status));
            val_free(dict);
            return NULL;
        }

        json_skip_space(p);
        if (*p->at == ',') {
            p->at++;
            continue;
        }
        if (*p->at == '}') {
            p->at++;
            return dict;
        }
        json_fail(p, TI_ERR_INVALID_VALUE, "expected ',' or '}'");
        val_free(dict);
        return NULL;
    }
}

/**
 * @brief Parse any JSON value at the cursor.
 * @param p Parser state, at the first character of the value (whitespace already skipped).
 * @param depth Number of containers around this value.
 * @return New value, or NULL after json_fail.
 */
static value_t *json_parse_value(json_parser_t *p, int depth)
{
    char c = *p->at;
    if (c == '{') {
        return json_parse_object(p, depth);
    }
    if (c == '[') {
        return json_parse_array(p, depth);
    }
    if (c == '"') {
        return json_parse_string(p);
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return json_parse_number(p);
    }
    if (c == '\0') {
        json_fail(p, TI_ERR_INVALID_VALUE, "unexpected end of text");
        return NULL;
    }
    return json_parse_literal(p);
}

/* -------------------- Static Built-in Functions -------------------- */

/**
 * @brief from_json(json): parse JSON text into TI values (object -> dict, array -> list, ...).
 * @param handle Calling runtime handle, used to raise errors.
 * @param argv argv[0] is the JSON text (a string, checked by the parameter table).
 * @param argc Number of arguments (always 1).
 * @return New value, or NULL after raising an error.
 */
static value_t *builtin_from_json(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    const char *text = (argv[0]->string_val != NULL) ? argv[0]->string_val : "";

    /* Step 1: one value, surrounded only by whitespace */
    json_parser_t parser = { text, text, TI_OK, 0, { '\0' } };
    json_skip_space(&parser);
    value_t *result = json_parse_value(&parser, 0);
    if (result != NULL) {
        json_skip_space(&parser);
        if (*parser.at != '\0') {
            json_fail(&parser, TI_ERR_INVALID_VALUE, "unexpected text after the value");
            val_free(result);
            result = NULL;
        }
    }

    /* Step 2: report the first error with its position in the text */
    if (result == NULL) {
        ti_raise_error(handle, parser.kind, "from_json: %s at position %d", parser.message, parser.position);
    }
    return result;
}

/* -------------------- Public Functions -------------------- */

/* Register from_json */
void ti_runtime_builtin_json_register(void)
{
    ti_register_builtin_table(s_defs, (int)(sizeof(s_defs) / sizeof(s_defs[0])));
}
