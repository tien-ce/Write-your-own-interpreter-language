#include "include/debug.h"
#include "include/ti_runtime_builtin.h"
#include "include/ti_type_value_bytes.h"
#include "include/tracked_memory.h"
#include "TienInterpreter.h"
#include <stdint.h>
#include <string.h>

/* -------------------- Static Function Prototypes -------------------- */

static value_t *builtin_bytes_to_string(ti_handle_t handle, value_t **argv, int argc);
static value_t *builtin_string_to_bytes(ti_handle_t handle, value_t **argv, int argc);

static value_t *bytes_method_len(ti_handle_t handle, value_t **argv, int argc);
static value_t *bytes_method_push(ti_handle_t handle, value_t **argv, int argc);
static value_t *bytes_method_append(ti_handle_t handle, value_t **argv, int argc);
static value_t *bytes_method_sub(ti_handle_t handle, value_t **argv, int argc);
static value_t *bytes_method_clear(ti_handle_t handle, value_t **argv, int argc);

/* -------------------- Static Variables -------------------- */

static const param_t s_bytes_param[]  = { { VAL_BYTES,  "data", VAL_NULL, NULL } };
static const param_t s_string_param[] = { { VAL_STRING, "text", VAL_NULL, NULL } };

/* Global converter functions, registered by ti_runtime_builtin_bytes_register */
static const ti_builtin_def_t s_defs[] = {
    { "bytes_to_string", VAL_STRING, s_bytes_param,  1, builtin_bytes_to_string },
    { "string_to_bytes", VAL_BYTES,  s_string_param, 1, builtin_string_to_bytes },
};

/* Every method receives the bytes as argument 0 (self); push, append and clear change it in place */
static const param_t s_self[]       = { PARAM_BYTES("self") };
static const param_t s_self_byte[]  = { PARAM_BYTES("self"), PARAM_INT("byte") };
static const param_t s_self_other[] = { PARAM_BYTES("self"), PARAM_BYTES("other") };
static const param_t s_self_range[] = { PARAM_BYTES("self"), PARAM_INT("from"), PARAM_INT("to") };

/* Methods called as b.name(...); param_count includes self (not global functions).
 * to_text is the same native as bytes_to_string: one argument (the bytes) in both cases. */
static const ti_builtin_def_t s_bytes_methods[] = {
    { "len",     VAL_INT,    s_self,       1, bytes_method_len        },
    { "push",    VAL_VOID,   s_self_byte,  2, bytes_method_push       },
    { "append",  VAL_VOID,   s_self_other, 2, bytes_method_append     },
    { "sub",     VAL_BYTES,  s_self_range, 3, bytes_method_sub        },
    { "clear",   VAL_VOID,   s_self,       1, bytes_method_clear      },
    { "to_text", VAL_STRING, s_self,       1, builtin_bytes_to_string },
};

/* -------------------- Static Converter Functions -------------------- */

/**
 * @brief Built-in bytes_to_string(bytes), also the method b.to_text(): copies the raw bytes into a string value.
 * Usage in a Ti script: string s = bytes_to_string(rx); or string s = rx.to_text();
 * The bytes are not changed, only reinterpreted as characters. A 0x00 inside the data stays in
 * the buffer; functions that read the string as text stop at it.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (one bytes value).
 * @param argc Number of arguments passed.
 * @return Newly allocated string value, or NULL after raising an error.
 */
static value_t *builtin_bytes_to_string(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    const uint8_t *data = val_bytes_data(argv[0]);
    int length = val_bytes_len(argv[0]);

    /* One extra byte for the terminator the string type requires */
    value_t *result = val_init(VAL_STRING);
    char *text = (result != NULL) ? (char *)ti_raw_malloc((size_t)length + 1) : NULL;
    if (text == NULL) {
        val_free(result);
        ti_raise_error(handle, TI_ERR_NO_MEMORY, "bytes_to_string: cannot allocate %d byte(s)", length + 1);
        return NULL;
    }

    /* Raw copy (data may be NULL only for an empty buffer), then terminate */
    if (length > 0) {
        memcpy(text, data, (size_t)length);
    }
    text[length] = '\0';
    result->string_val = text;
    return result;
}

/**
 * @brief Built-in string_to_bytes(string): copies the characters (without the terminator) into bytes.
 * Usage in a Ti script: bytes tx = string_to_bytes("AT\r\n");
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (one string value).
 * @param argc Number of arguments passed.
 * @return Newly allocated bytes value, or NULL after raising an error.
 */
static value_t *builtin_string_to_bytes(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    const char *text = argv[0]->string_val != NULL ? argv[0]->string_val : "";
    size_t length = strlen(text);

    if (length > TI_MAX_BYTES_LEN) {
        ti_raise_error(handle, TI_ERR_LIMIT_EXCEEDED, "string_to_bytes: %zu byte(s) exceeds the limit of %d",
                       length, TI_MAX_BYTES_LEN);
        return NULL;
    }

    value_t *result = val_new_bytes((const uint8_t *)text, (int)length);
    if (result == NULL) {
        ti_raise_error(handle, TI_ERR_NO_MEMORY, "string_to_bytes: cannot allocate %zu byte(s)", length);
    }
    return result;
}

/* -------------------- Static Method Functions -------------------- */

/**
 * @brief Method b.len(): get the number of bytes.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New int value, or NULL after raising an error.
 */
static value_t *bytes_method_len(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    return ti_native_check_alloc(handle, val_new_int(val_bytes_len(argv[0])), "bytes.len");
}

/**
 * @brief Method b.push(byte): append one byte (0..255) to the bytes.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, byte).
 * @param argc Number of arguments passed.
 * @return New void value, or NULL after raising an error.
 */
static value_t *bytes_method_push(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    bytes_t *bytes = argv[0]->bytes_val;
    int byte = argv[1]->int_val;

    /* Allocate the result first, so a failure leaves the bytes unchanged */
    value_t *result = ti_native_check_alloc(handle, val_new_void(), "bytes.push");
    if (result == NULL) {
        return NULL;
    }

    /* val_bytes_push checks the range before growing, so a bad byte costs no allocation */
    ti_status_t status = val_bytes_push(bytes, byte);
    if (status == TI_ERR_VALUE_OUT_OF_RANGE) {
        val_free(result);
        ti_raise_error(handle, status, "bytes.push: %d is not a byte (0..255)", byte);
        return NULL;
    }
    if (status != TI_OK) {
        val_free(result);
        ti_raise_error(handle, status, "bytes.push: cannot add a byte to bytes of length %d: %s",
                       val_bytes_len(argv[0]), ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/**
 * @brief Method b.append(other): append every byte of other to the bytes (other may be b itself).
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, other).
 * @param argc Number of arguments passed.
 * @return New void value, or NULL after raising an error.
 */
static value_t *bytes_method_append(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    bytes_t *bytes = argv[0]->bytes_val;
    int self_length = val_bytes_len(argv[0]);
    int other_length = val_bytes_len(argv[1]);

    /* Allocate the result first, so a failure leaves the bytes unchanged */
    value_t *result = ti_native_check_alloc(handle, val_new_void(), "bytes.append");
    if (result == NULL) {
        return NULL;
    }

    /* other may share the buffer of self (b.append(b)): val_bytes_append re-reads it after growing */
    ti_status_t status = val_bytes_append(bytes, val_bytes_data(argv[1]), other_length);
    if (status != TI_OK) {
        val_free(result);
        ti_raise_error(handle, status, "bytes.append: cannot add %d byte(s) to bytes of length %d (limit %d): %s",
                       other_length, self_length, TI_MAX_BYTES_LEN, ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/**
 * @brief Method b.sub(from, to): get a new bytes value of the bytes in [from, to).
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, from, to).
 * @param argc Number of arguments passed.
 * @return New bytes value (self is unchanged), or NULL after raising an error.
 */
static value_t *bytes_method_sub(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    int from = argv[1]->int_val;
    int to = argv[2]->int_val;
    value_t *result = NULL;

    /* val_bytes_slice checks 0 <= from <= to <= len and copies the range into a new buffer */
    ti_status_t status = val_bytes_slice(argv[0]->bytes_val, from, to, &result);
    if (status == TI_ERR_INDEX_OUT_OF_RANGE) {
        ti_raise_error(handle, status, "bytes.sub: range [%d, %d) is outside bytes of length %d",
                       from, to, val_bytes_len(argv[0]));
        return NULL;
    }
    if (status != TI_OK) {
        ti_raise_error(handle, status, "bytes.sub: %s", ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/**
 * @brief Method b.clear(): remove every byte and keep the allocated capacity.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New void value, or NULL after raising an error.
 */
static value_t *bytes_method_clear(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    /* Allocate the result first, so a failure leaves the bytes unchanged */
    value_t *result = ti_native_check_alloc(handle, val_new_void(), "bytes.clear");
    if (result == NULL) {
        return NULL;
    }

    ti_status_t status = val_bytes_clear(argv[0]->bytes_val);
    if (status != TI_OK) {
        val_free(result);
        ti_raise_error(handle, status, "bytes.clear: %s", ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/* -------------------- Public Functions -------------------- */

/* Register bytes_to_string, string_to_bytes */
void ti_runtime_builtin_bytes_register(void)
{
    ti_register_builtin_table(s_defs, (int)(sizeof(s_defs) / sizeof(s_defs[0])));
}

/* Find a bytes method by name */
const ti_builtin_def_t *ti_runtime_builtin_bytes_find_method(const char *name)
{
    int count = (int)(sizeof(s_bytes_methods) / sizeof(s_bytes_methods[0]));

    /* Bytes have only a few methods: a linear scan needs no RAM */
    for (int i = 0; i < count; i++) {
        if (strcmp(s_bytes_methods[i].name, name) == 0) {
            return &s_bytes_methods[i];
        }
    }
    return NULL;
}
