#include "include/debug.h"
#include "include/ti_runtime_builtin.h"
#include "include/ti_type_value_bytes.h"
#include "include/ti_type_value_list.h"
#include "include/tracked_memory.h"
#include "TienInterpreter.h"
#include <stdbool.h>
#include <string.h>

/* -------------------- Static Function Prototypes -------------------- */

static value_t *string_method_len(ti_handle_t handle, value_t **argv, int argc);
static value_t *string_method_trim(ti_handle_t handle, value_t **argv, int argc);
static value_t *string_method_find(ti_handle_t handle, value_t **argv, int argc);
static value_t *string_method_sub(ti_handle_t handle, value_t **argv, int argc);
static value_t *string_method_split(ti_handle_t handle, value_t **argv, int argc);
static value_t *string_method_to_bytes(ti_handle_t handle, value_t **argv, int argc);

static bool string_is_space(char c);
static value_t *string_new_slice(ti_handle_t handle, const char *start, size_t length,
                                 const char *what);

/* -------------------- Static Variables -------------------- */

/* Every method receives the string as argument 0 (self); strings never change in place */
static const param_t s_self[]       = { PARAM_STRING("self") };
static const param_t s_self_text[]  = { PARAM_STRING("self"), PARAM_STRING("text") };
static const param_t s_self_range[] = { PARAM_STRING("self"), PARAM_INT("from"), PARAM_INT("to") };
static const param_t s_self_sep[]   = { PARAM_STRING("self"), PARAM_STRING("sep") };

/* Methods called as s.name(...); param_count includes self */
static const ti_builtin_def_t s_string_methods[] = {
    { "len",      VAL_INT,    s_self,       1, string_method_len      },
    { "trim",     VAL_STRING, s_self,       1, string_method_trim     },
    { "find",     VAL_INT,    s_self_text,  2, string_method_find     },
    { "sub",      VAL_STRING, s_self_range, 3, string_method_sub      },
    { "split",    VAL_LIST,   s_self_sep,   2, string_method_split    },
    { "to_bytes", VAL_BYTES,  s_self,       1, string_method_to_bytes },
};

/* -------------------- Static Helper Functions -------------------- */

/**
 * @brief Check whether c is ASCII whitespace; isspace() is avoided because it depends on the
 * locale and is undefined for a negative char (UTF-8 bytes from 0x80).
 * @param c Character to check.
 * @return true for ' ', '\t', '\n', '\v', '\f' and '\r'.
 */
static bool string_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

/**
 * @brief Create a new string value holding a copy of length bytes from start.
 * @param handle Calling runtime handle, used to report errors.
 * @param start First byte to copy (may point inside another string).
 * @param length Number of bytes to copy; 0 gives an empty string.
 * @param what Method name used in the out of memory message (e.g. "string.sub").
 * @return New string value, or NULL after raising TI_ERR_NO_MEMORY.
 */
static value_t *string_new_slice(ti_handle_t handle, const char *start, size_t length,
                                 const char *what)
{
    /* Step 1: the empty value first; val_init zeroes it, so val_free is safe without a buffer */
    value_t *result = ti_native_check_alloc(handle, val_init(VAL_STRING), what);
    if (result == NULL) {
        return NULL;
    }

    /* Step 2: one buffer of the exact size, attached to the value (no second copy) */
    char *buffer = (char *)ti_raw_malloc(length + 1);
    if (buffer == NULL) {
        val_free(result);
        ti_raise_error(handle, TI_ERR_NO_MEMORY, "%s: out of memory", what);
        return NULL;
    }

    /* Step 3: copy the bytes and terminate them */
    memcpy(buffer, start, length);
    buffer[length] = '\0';
    result->string_val = buffer;
    return result;
}

/* -------------------- Static Method Functions -------------------- */

/**
 * @brief Method s.len(): get the length in bytes (not UTF-8 characters).
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New int value, or NULL after raising an error.
 */
static value_t *string_method_len(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    /* An empty string may have no buffer: its length is 0 */
    const char *text = argv[0]->string_val != NULL ? argv[0]->string_val : "";
    return ti_native_check_alloc(handle, val_new_int((int)strlen(text)), "string.len");
}

/**
 * @brief Method s.trim(): get a new string without the whitespace at both ends.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New string value (self is unchanged), or NULL after raising an error.
 */
static value_t *string_method_trim(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    const char *text = argv[0]->string_val != NULL ? argv[0]->string_val : "";
    size_t start = 0;
    size_t end = strlen(text);

    /* Step 1: skip the leading whitespace */
    while (start < end && string_is_space(text[start])) {
        start++;
    }

    /* Step 2: skip the trailing whitespace; stopping at start makes an all-whitespace string empty */
    while (end > start && string_is_space(text[end - 1])) {
        end--;
    }

    /* Step 3: copy only the kept part */
    return string_new_slice(handle, text + start, end - start, "string.trim");
}

/**
 * @brief Method s.find(text): get the byte index of the first occurrence of text.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, text).
 * @param argc Number of arguments passed.
 * @return New int value (-1 when not found, 0 for an empty text), or NULL after raising an error.
 */
static value_t *string_method_find(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    const char *text = argv[0]->string_val != NULL ? argv[0]->string_val : "";
    const char *needle = argv[1]->string_val != NULL ? argv[1]->string_val : "";

    /* strstr returns the first match (text itself for an empty needle), or NULL */
    const char *match = strstr(text, needle);
    int index = match != NULL ? (int)(match - text) : -1;
    return ti_native_check_alloc(handle, val_new_int(index), "string.find");
}

/**
 * @brief Method s.sub(from, to): get a new string of the bytes in [from, to).
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, from, to).
 * @param argc Number of arguments passed.
 * @return New string value (self is unchanged), or NULL after raising an error.
 */
static value_t *string_method_sub(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    const char *text = argv[0]->string_val != NULL ? argv[0]->string_val : "";
    size_t length = strlen(text);
    int from = argv[1]->int_val;
    int to = argv[2]->int_val;

    /* Step 1: 0 <= from <= to <= len; from == to gives an empty string */
    if (from < 0 || to < from || (size_t)to > length) {
        ti_raise_error(handle, TI_ERR_INDEX_OUT_OF_RANGE,
                       "string.sub: range [%d, %d) is outside string of length %d",
                       from, to, (int)length);
        return NULL;
    }

    /* Step 2: copy the bytes of the range */
    return string_new_slice(handle, text + from, (size_t)(to - from), "string.sub");
}

/**
 * @brief Method s.split(sep): get a new list string of the parts between every occurrence of sep.
 * Empty parts are kept, so the list always has (occurrences of sep + 1) elements.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, sep).
 * @param argc Number of arguments passed.
 * @return New list string value (self is unchanged), or NULL after raising an error.
 */
static value_t *string_method_split(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    const char *text = argv[0]->string_val != NULL ? argv[0]->string_val : "";
    const char *sep = argv[1]->string_val != NULL ? argv[1]->string_val : "";
    size_t sep_length = strlen(sep);

    /* Step 1: an empty sep matches at every position, so cursor would never move: reject it */
    if (sep_length == 0) {
        ti_raise_error(handle, TI_ERR_INVALID_ARG, "string.split: sep must not be empty");
        return NULL;
    }

    /* Step 2: the result list; VAL_STRING is a valid element type, so NULL means out of memory */
    value_t *result = ti_native_check_alloc(handle, val_new_list(VAL_STRING), "string.split");
    if (result == NULL) {
        return NULL;
    }

    /*
     * Step 3: walk the text with a cursor at the start of the current part.
     *   text = "a,,b", sep = ","
     *   cursor -> "a,,b"  match at 1 -> part "a"   cursor -> ",b"
     *   cursor -> ",b"    match at 0 -> part ""    cursor -> "b"
     *   cursor -> "b"     no match   -> last part "b", then the loop stops
     * Each strstr starts where the previous one stopped, so every byte is scanned once.
     */
    const char *cursor = text;
    for (;;) {
        const char *match = strstr(cursor, sep);

        /* Step 3a: the part ends at the next sep, or at the end of the text for the last part */
        bool is_last = (match == NULL);
        size_t part_length = is_last ? strlen(cursor) : (size_t)(match - cursor);

        /* Step 3b: copy the part into its own string value (it may be empty) */
        value_t *part = string_new_slice(handle, cursor, part_length, "string.split");
        if (part == NULL) {
            val_free(result);
            return NULL;
        }

        /* Step 3c: val_list_push owns part from here, even when it fails (it frees part then) */
        ti_status_t status = val_list_push(result->list_val, part);
        if (status != TI_OK) {
            /* Read the count before the list is freed; it is the index of the part that failed */
            int index = val_list_count(result->list_val);
            val_free(result);
            ti_raise_error(handle, status, "string.split: cannot add part %d: %s",
                           index, ti_err_to_str(status));
            return NULL;
        }

        /* Step 3d: stop after the last part; otherwise skip the whole sep (it may be several bytes) */
        if (is_last) {
            break;
        }
        cursor = match + sep_length;
    }
    return result;
}

/**
 * @brief Method s.to_bytes(): get a new bytes value holding the characters, without the terminator.
 * Same result as the global string_to_bytes(s).
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New bytes value (self is unchanged), or NULL after raising an error.
 */
static value_t *string_method_to_bytes(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    const char *text = argv[0]->string_val != NULL ? argv[0]->string_val : "";
    size_t length = strlen(text);

    /* Step 1: bytes are limited to TI_MAX_BYTES_LEN, a string is not */
    if (length > TI_MAX_BYTES_LEN) {
        ti_raise_error(handle, TI_ERR_LIMIT_EXCEEDED, "string.to_bytes: %d byte(s) exceeds the limit of %d",
                       (int)length, TI_MAX_BYTES_LEN);
        return NULL;
    }

    /* Step 2: the length is valid now, so a NULL copy can only mean out of memory */
    return ti_native_check_alloc(handle, val_new_bytes((const uint8_t *)text, (int)length),
                                 "string.to_bytes");
}

/* -------------------- Public Functions -------------------- */

/* Find a string method by name */
const ti_builtin_def_t *ti_runtime_builtin_string_find_method(const char *name)
{
    int count = (int)(sizeof(s_string_methods) / sizeof(s_string_methods[0]));

    /* Strings have only a few methods: a linear scan needs no RAM */
    for (int i = 0; i < count; i++) {
        if (strcmp(s_string_methods[i].name, name) == 0) {
            return &s_string_methods[i];
        }
    }
    return NULL;
}
