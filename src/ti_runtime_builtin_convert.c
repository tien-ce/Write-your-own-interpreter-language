#include "include/ti_runtime_builtin.h"
#include "ti_runtime_builtin_text.h"
#include "include/ti_type_value_dict.h"
#include "include/ti_type_value_list.h"
#include "include/ti_type_value_bytes.h"
#include "include/tracked_memory.h"
#include "include/debug.h"
#include "TienInterpreter.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------- Constants -------------------- */

/* Longest conversion specification format accepts; it is copied into a char[FORMAT_SPEC_MAX_LEN + 1] */
#define FORMAT_SPEC_MAX_LEN 31

/* -------------------- Static Types -------------------- */

/**
 * @brief One conversion specification found in a format string: % [0] [width] [.precision] conversion.
 * Flag, width and precision are not stored: they stay inside the text [start, start + length)
 * and are applied by vsnprintf when that text is used as the format.
 */
typedef struct {
    const char *start;      /* Points at the '%' inside the format string */
    int         length;     /* Length of the whole specification, e.g. "%.1f" is 4 */
    char        conversion; /* Final character: d i u x X o c f e g s % */
} format_spec_t;

/* -------------------- Static Function Prototypes -------------------- */

/* Helpers */
static ti_status_t parse_int_text(const char *text, int base, int *out);
static ti_status_t parse_float_text(const char *text, float *out);
static ti_status_t convert_to_int(const value_t *src, int base, int *out);
static ti_status_t convert_to_float(const value_t *src, float *out);
static ti_status_t convert_to_bool(const value_t *src, bool *out);
static void raise_conversion_error(ti_handle_t handle, const char *name, const value_t *src, ti_status_t status);
static bool format_parse_spec(const char *at, format_spec_t *spec);
static ti_status_t format_append_spec(ti_text_buffer_t *text, const format_spec_t *spec, const value_t *value);

/* Built-ins */
static value_t *builtin_to_int(ti_handle_t handle, value_t **argv, int argc);
static value_t *builtin_to_float(ti_handle_t handle, value_t **argv, int argc);
static value_t *builtin_to_bool(ti_handle_t handle, value_t **argv, int argc);
static value_t *builtin_to_string(ti_handle_t handle, value_t **argv, int argc);
static value_t *builtin_format(ti_handle_t handle, value_t **argv, int argc);

/* -------------------- Static Variables -------------------- */

/* One argument of any type: VAL_ANY keeps the type open while the runtime still checks the count */
static const param_t s_any_param[] = { { VAL_ANY, "value", VAL_NULL, NULL } };

/* to_int stays variadic (-1) only because of the optional base: to_int(value) or to_int(text, base).
 * format is variadic: format(fmt, value...), the count and types are checked against fmt */
static const ti_builtin_def_t s_defs[] = {
    { "to_string", VAL_STRING, s_any_param, 1,  builtin_to_string },
    { "to_float",  VAL_FLOAT,  s_any_param, 1,  builtin_to_float  },
    { "to_bool",   VAL_BOOL,   s_any_param, 1,  builtin_to_bool   },
    { "to_int",    VAL_INT,    NULL,        -1, builtin_to_int    },
    { "format",    VAL_STRING, NULL,        -1, builtin_format    },
};

/* -------------------- Static Helper Functions -------------------- */

/**
 * @brief Parse a whole string as an int in the given base.
 * Leading and trailing whitespace is allowed; any other leftover character is an error.
 * @param text NUL-terminated text.
 * @param base Numeric base 2..36.
 * @param out Receives the value on success.
 * @return TI_OK, TI_ERR_INVALID_VALUE (not a number) or TI_ERR_VALUE_OUT_OF_RANGE (does not fit an int).
 */
static ti_status_t parse_int_text(const char *text, int base, int *out)
{
    if (text == NULL) {
        return TI_ERR_INVALID_VALUE;
    }

    /* strtol reports overflow through errno, so clear it first */
    errno = 0;
    char *end = NULL;
    long parsed = strtol(text, &end, base);

    /* Nothing was consumed: the text does not start with a number */
    if (end == text) {
        return TI_ERR_INVALID_VALUE;
    }

    /* Only whitespace may follow the number */
    while (isspace((unsigned char)*end)) {
        end++;
    }
    if (*end != '\0') {
        return TI_ERR_INVALID_VALUE;
    }

    /* long may be wider than int, so range-check explicitly */
    if (errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX) {
        return TI_ERR_VALUE_OUT_OF_RANGE;
    }
    *out = (int)parsed;
    return TI_OK;
}

/**
 * @brief Parse a whole string as a finite float.
 * @param text NUL-terminated text.
 * @param out Receives the value on success.
 * @return TI_OK, TI_ERR_INVALID_VALUE (not a number, or "nan"/"inf") or TI_ERR_VALUE_OUT_OF_RANGE.
 */
static ti_status_t parse_float_text(const char *text, float *out)
{
    if (text == NULL) {
        return TI_ERR_INVALID_VALUE;
    }

    errno = 0;
    char *end = NULL;
    float parsed = strtof(text, &end);
    if (end == text) {
        return TI_ERR_INVALID_VALUE;
    }
    while (isspace((unsigned char)*end)) {
        end++;
    }
    if (*end != '\0') {
        return TI_ERR_INVALID_VALUE;
    }

    /* Overflow gives +-inf with ERANGE; the literal text "nan" or "inf" is rejected as well */
    if (errno == ERANGE) {
        return TI_ERR_VALUE_OUT_OF_RANGE;
    }
    if (!isfinite(parsed)) {
        return TI_ERR_INVALID_VALUE;
    }
    *out = parsed;
    return TI_OK;
}

/**
 * @brief Convert a value to an int (the conversion behind to_int).
 * A float is truncated toward zero, exactly like a C cast; values that do not fit are an error
 * (in C they would be undefined behaviour).
 * @param src Value to convert.
 * @param base Base used when src is a string (2..36).
 * @param out Receives the int on success.
 * @return TI_OK, TI_ERR_TYPE_MISMATCH, TI_ERR_INVALID_VALUE or TI_ERR_VALUE_OUT_OF_RANGE.
 */
static ti_status_t convert_to_int(const value_t *src, int base, int *out)
{
    switch (src->type) {
    case VAL_INT:
        *out = src->int_val;
        return TI_OK;

    case VAL_FLOAT:
        /* The negated comparison also rejects NaN. 2147483648.0f is exactly representable. */
        if (!(src->float_val >= -2147483648.0f && src->float_val < 2147483648.0f)) {
            return TI_ERR_VALUE_OUT_OF_RANGE;
        }
        *out = (int)src->float_val; /* truncation toward zero: 3.9 -> 3, -3.9 -> -3 */
        return TI_OK;

    case VAL_BOOL:
        *out = src->bool_val ? 1 : 0;
        return TI_OK;

    case VAL_STRING:
        return parse_int_text(src->string_val, base, out);

    default:
        return TI_ERR_TYPE_MISMATCH;
    }
}

/**
 * @brief Convert a value to a float (the conversion behind to_float).
 * @param src Value to convert.
 * @param out Receives the float on success.
 * @return TI_OK, TI_ERR_TYPE_MISMATCH, TI_ERR_INVALID_VALUE or TI_ERR_VALUE_OUT_OF_RANGE.
 */
static ti_status_t convert_to_float(const value_t *src, float *out)
{
    switch (src->type) {
    case VAL_INT:
        *out = (float)src->int_val;
        return TI_OK;

    case VAL_FLOAT:
        *out = src->float_val;
        return TI_OK;

    case VAL_BOOL:
        *out = src->bool_val ? 1.0f : 0.0f;
        return TI_OK;

    case VAL_STRING:
        return parse_float_text(src->string_val, out);

    default:
        return TI_ERR_TYPE_MISMATCH;
    }
}

/**
 * @brief Convert a value to a bool (the conversion behind to_bool).
 * Numbers are true when non-zero. Strings must be exactly "true" or "false": the language is
 * strictly typed, so there is no "non-empty means true" rule.
 * @param src Value to convert.
 * @param out Receives the bool on success.
 * @return TI_OK, TI_ERR_TYPE_MISMATCH or TI_ERR_INVALID_VALUE.
 */
static ti_status_t convert_to_bool(const value_t *src, bool *out)
{
    switch (src->type) {
    case VAL_BOOL:
        *out = src->bool_val;
        return TI_OK;

    case VAL_INT:
        *out = (src->int_val != 0);
        return TI_OK;

    case VAL_FLOAT:
        *out = (src->float_val != 0.0f);
        return TI_OK;

    case VAL_STRING:
        if (src->string_val != NULL && strcmp(src->string_val, "true") == 0) {
            *out = true;
            return TI_OK;
        }
        if (src->string_val != NULL && strcmp(src->string_val, "false") == 0) {
            *out = false;
            return TI_OK;
        }
        return TI_ERR_INVALID_VALUE;

    default:
        return TI_ERR_TYPE_MISMATCH;
    }
}

/**
 * @brief Raise a conversion error from a to_* built-in, naming the offending value.
 * @param handle Calling runtime handle.
 * @param name Built-in name for the message (e.g. "to_int").
 * @param src The value that could not be converted.
 * @param status Why it failed.
 */
static void raise_conversion_error(ti_handle_t handle, const char *name, const value_t *src, ti_status_t status)
{
    if (src->type == VAL_STRING) {
        /* Show (a prefix of) the text so the user can see what failed to parse */
        ti_raise_error(handle, status, "%s cannot convert \"%.32s\": %s", name,
                       src->string_val != NULL ? src->string_val : "", ti_err_to_str(status));
    } else {
        ti_raise_error(handle, status, "%s cannot convert %s: %s", name,
                       val_type_to_str(src->type), ti_err_to_str(status));
    }
}

/**
 * @brief Parse one conversion specification: % [0] [width] [.precision] conversion.
 * @param at Points at the '%' that starts the specification.
 * @param spec Receives start, length and conversion; on failure they mark the text scanned (for the error message).
 * @return true if valid; false if the text ends before the conversion, the conversion is not
 *         supported, "%%" has anything between its two '%', or it is longer than FORMAT_SPEC_MAX_LEN.
 */
static bool format_parse_spec(const char *at, format_spec_t *spec)
{
    const char *p = at + 1;

    /* Flag: only '0' (zero padding) is supported */
    if (*p == '0') {
        p++;
    }

    /* Width: any number of digits */
    while (isdigit((unsigned char)*p)) {
        p++;
    }

    /* Precision: '.' then any number of digits ("%.f" is valid, precision 0) */
    if (*p == '.') {
        p++;
        while (isdigit((unsigned char)*p)) {
            p++;
        }
    }

    /* Mark the text scanned so far (conversion included) even on failure, for the caller's error message */
    char conversion = *p;
    spec->start = at;
    spec->length = (int)(p - at) + (conversion != '\0' ? 1 : 0);
    spec->conversion = conversion;

    /* Conversion: the text ending here leaves the specification cut off */
    if (conversion == '\0') {
        return false;
    }

    /* Any other character in this position (another flag, a length modifier, '*', a second '.') is rejected */
    if (strchr("diuxXocfegs%", conversion) == NULL) {
        return false;
    }

    /* "%%" must be written exactly, with nothing between the two '%' */
    if (conversion == '%' && p != at + 1) {
        return false;
    }

    /* The text must fit the char[FORMAT_SPEC_MAX_LEN + 1] it is copied into before formatting */
    if (spec->length > FORMAT_SPEC_MAX_LEN) {
        return false;
    }

    return true;
}

/**
 * @brief Append one value formatted by one conversion specification (vsnprintf through ti_text_append).
 * @param text Text buffer to append to.
 * @param spec A specification accepted by format_parse_spec.
 * @param value The value it formats (unused, may be NULL, for "%%").
 * @return TI_OK, TI_ERR_TYPE_MISMATCH (value does not suit the conversion), TI_ERR_NO_MEMORY or TI_ERR_INTERNAL.
 */
static ti_status_t format_append_spec(ti_text_buffer_t *text, const format_spec_t *spec, const value_t *value)
{
    /* The specification sits in the middle of the format string: copy it out so vsnprintf sees where it ends */
    char spec_text[FORMAT_SPEC_MAX_LEN + 1];
    memcpy(spec_text, spec->start, (size_t)spec->length);
    spec_text[spec->length] = '\0';

    /* The conversion decides which C type goes into the variadic call: it must match exactly */
    switch (spec->conversion) {
    case '%':
        /* "%%" writes one '%' and takes no value */
        return ti_text_append(text, "%%");

    case 'd':
    case 'i':
    case 'c':
        if (value->type != VAL_INT) {
            return TI_ERR_TYPE_MISMATCH;
        }
        return ti_text_append(text, spec_text, value->int_val);

    case 'u':
    case 'x':
    case 'X':
    case 'o':
        /* These read an unsigned int: cast so a negative int is printed as its two's complement, not UB */
        if (value->type != VAL_INT) {
            return TI_ERR_TYPE_MISMATCH;
        }
        return ti_text_append(text, spec_text, (unsigned int)value->int_val);

    case 'f':
    case 'e':
    case 'g':
        /* These read a double: a float is promoted, an int is accepted and converted */
        if (value->type == VAL_FLOAT) {
            return ti_text_append(text, spec_text, (double)value->float_val);
        }
        if (value->type == VAL_INT) {
            return ti_text_append(text, spec_text, (double)value->int_val);
        }
        return TI_ERR_TYPE_MISMATCH;

    case 's':
        if (value->type != VAL_STRING) {
            return TI_ERR_TYPE_MISMATCH;
        }
        return ti_text_append(text, spec_text, value->string_val != NULL ? value->string_val : "");

    default:
        /* format_parse_spec only accepts the conversions above */
        return TI_ERR_INTERNAL;
    }
}

/* -------------------- Static Built-in Functions -------------------- */

/**
 * @brief Built-in to_int(value [, base]): converts a value to an int.
 * A float is truncated toward zero like a C cast (to_int(3.9) is 3, to_int(-3.9) is -3).
 * The optional base (2..36) applies to strings: to_int("FF", 16) is 255.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values.
 * @param argc Number of arguments passed (1 or 2).
 * @return Newly allocated int value, or NULL after raising an error.
 */
static value_t *builtin_to_int(ti_handle_t handle, value_t **argv, int argc)
{
    if (argc < 1 || argc > 2) {
        ti_raise_error(handle, TI_ERR_INVALID_ARG, "to_int expects 1 or 2 arguments, but received %d", argc);
        return NULL;
    }

    /* The base is optional, must be an int, and only means something for strings */
    int base = 10;
    if (argc == 2) {
        if (argv[1]->type != VAL_INT || argv[0]->type != VAL_STRING) {
            ti_raise_error(handle, TI_ERR_TYPE_MISMATCH, "to_int(value, base): base is an int and needs a string value");
            return NULL;
        }
        base = argv[1]->int_val;
        if (base < 2 || base > 36) {
            ti_raise_error(handle, TI_ERR_VALUE_OUT_OF_RANGE, "to_int: base must be 2..36, got %d", base);
            return NULL;
        }
    }

    int converted = 0;
    ti_status_t status = convert_to_int(argv[0], base, &converted);
    if (status != TI_OK) {
        raise_conversion_error(handle, "to_int", argv[0], status);
        return NULL;
    }

    value_t *result = val_new_int(converted);
    if (result == NULL) {
        ti_raise_error(handle, TI_ERR_NO_MEMORY, "to_int: cannot allocate the result");
    }
    return result;
}

/**
 * @brief Built-in to_float(value): converts a value to a float.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (exactly one).
 * @param argc Number of arguments passed.
 * @return Newly allocated float value, or NULL after raising an error.
 */
static value_t *builtin_to_float(ti_handle_t handle, value_t **argv, int argc)
{
    if (argc != 1) {
        ti_raise_error(handle, TI_ERR_INVALID_ARG, "to_float expects 1 argument, but received %d", argc);
        return NULL;
    }

    float converted = 0.0f;
    ti_status_t status = convert_to_float(argv[0], &converted);
    if (status != TI_OK) {
        raise_conversion_error(handle, "to_float", argv[0], status);
        return NULL;
    }

    value_t *result = val_new_float(converted);
    if (result == NULL) {
        ti_raise_error(handle, TI_ERR_NO_MEMORY, "to_float: cannot allocate the result");
    }
    return result;
}

/**
 * @brief Built-in to_bool(value): converts a number or "true"/"false" text to a bool.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (exactly one).
 * @param argc Number of arguments passed.
 * @return Newly allocated bool value, or NULL after raising an error.
 */
static value_t *builtin_to_bool(ti_handle_t handle, value_t **argv, int argc)
{
    if (argc != 1) {
        ti_raise_error(handle, TI_ERR_INVALID_ARG, "to_bool expects 1 argument, but received %d", argc);
        return NULL;
    }

    bool converted = false;
    ti_status_t status = convert_to_bool(argv[0], &converted);
    if (status != TI_OK) {
        raise_conversion_error(handle, "to_bool", argv[0], status);
        return NULL;
    }

    value_t *result = val_new_bool(converted);
    if (result == NULL) {
        ti_raise_error(handle, TI_ERR_NO_MEMORY, "to_bool: cannot allocate the result");
    }
    return result;
}

/**
 * @brief Built-in to_string(value): converts any value to its text form.
 * Usage in a Ti script: string s = to_string(42);
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (exactly one, of any type).
 * @param argc Number of arguments passed.
 * @return Newly allocated string value, or NULL after raising an error.
 */
static value_t *builtin_to_string(ti_handle_t handle, value_t **argv, int argc)
{
    /* The VAL_ANY signature already enforces one argument; this guards direct calls from C */
    if (argc != 1) {
        ti_raise_error(handle, TI_ERR_INVALID_ARG, "to_string expects 1 argument, but received %d", argc);
        return NULL;
    }

    ti_text_buffer_t text = { NULL, 0, 0 };
    value_t *result = NULL;

    /* Render into the growable buffer, then hand the text to a new string value */
    ti_status_t status = ti_text_append_value(&text, argv[0]);
    if (status == TI_OK) {
        result = val_new_string(text.data != NULL ? text.data : "");
        if (result == NULL) {
            status = TI_ERR_NO_MEMORY;
        }
    }

    if (status != TI_OK) {
        ti_raise_error(handle, status, "to_string cannot convert %s: %s",
                       val_type_to_str(argv[0]->type), ti_err_to_str(status));
    }

    /* The buffer is only a temporary; the string value owns its own copy */
    ti_raw_free(text.data);
    return result;
}

/**
 * @brief Built-in format(fmt, value...): builds a string from a printf-style format.
 * Usage in a Ti script: string s = format("t=%.1f id=%02X", t, id);
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values: the format string, then one value per specification.
 * @param argc Number of arguments passed.
 * @return Newly allocated string value, or NULL after raising an error.
 */
static value_t *builtin_format(ti_handle_t handle, value_t **argv, int argc)
{
    /* The first argument is the format string */
    if (argc < 1 || argv[0]->type != VAL_STRING) {
        ti_raise_error(handle, TI_ERR_TYPE_MISMATCH, "format expects a format string as its first argument");
        return NULL;
    }
    const char *fmt = (argv[0]->string_val != NULL) ? argv[0]->string_val : "";
    format_spec_t spec;

    /* Pass 1: check every specification and count the ones that take a value; nothing is written yet */
    int count = 0;
    for (const char *p = strchr(fmt, '%'); p != NULL; p = strchr(p + spec.length, '%')) {
        if (!format_parse_spec(p, &spec)) {
            /* spec marks the text scanned; cap it so an overlong one does not flood the message */
            int shown = (spec.length < FORMAT_SPEC_MAX_LEN) ? spec.length : FORMAT_SPEC_MAX_LEN;
            ti_raise_error(handle, TI_ERR_INVALID_VALUE, "format: invalid specifier \"%.*s\" at position %d",
                           shown, spec.start, (int)(p - fmt));
            return NULL;
        }
        if (spec.conversion != '%') {
            count++;
        }
    }

    /* Every specification needs exactly one value, and every value needs a specification */
    if (count != argc - 1) {
        ti_raise_error(handle, TI_ERR_INVALID_ARG, "format: %d specifier(s) need %d value(s), but received %d",
                       count, count, argc - 1);
        return NULL;
    }

    /* Pass 2: the same walk again, now writing plain text and formatted values into one buffer */
    ti_text_buffer_t text = { NULL, 0, 0 };
    const char *cursor = fmt;
    int arg = 1;
    while (true) {
        const char *p = strchr(cursor, '%');

        /* No more specifications: write the tail [cursor, end) and stop */
        if (p == NULL) {
            if (ti_text_append_raw(&text, cursor, strlen(cursor)) != TI_OK) {
                ti_raw_free(text.data);
                ti_raise_error(handle, TI_ERR_NO_MEMORY, "format: out of memory");
                return NULL;
            }
            break;
        }

        /* Plain text before the specification: [cursor, p) */
        if (ti_text_append_raw(&text, cursor, (size_t)(p - cursor)) != TI_OK) {
            ti_raw_free(text.data);
            ti_raise_error(handle, TI_ERR_NO_MEMORY, "format: out of memory");
            return NULL;
        }

        /* Pass 1 accepted this text, so parsing it again gives the same valid specification */
        (void)format_parse_spec(p, &spec);

        /* Pair the specification with its value ("%%" takes none) and write it */
        value_t *value = (spec.conversion == '%') ? NULL : argv[arg];
        ti_status_t status = format_append_spec(&text, &spec, value);
        if (status != TI_OK) {
            ti_raw_free(text.data);
            if (status == TI_ERR_TYPE_MISMATCH) {
                ti_raise_error(handle, status, "format: \"%.*s\" cannot format value %d (%s)",
                               spec.length, spec.start, arg, val_type_to_str(value->type));
            } else {
                ti_raise_error(handle, status, "format: cannot write value %d with \"%.*s\": %s",
                               arg, spec.length, spec.start, ti_err_to_str(status));
            }
            return NULL;
        }
        if (value != NULL) {
            arg++;
        }

        /* Continue right after the specification */
        cursor = p + spec.length;
    }

    /* Hand the buffer to the string value instead of copying it (the tail append made data non-NULL) */
    value_t *result = ti_native_check_alloc(handle, val_init(VAL_STRING), "format");
    if (result == NULL) {
        ti_raw_free(text.data);
        return NULL;
    }
    result->string_val = text.data;
    return result;
}

/* -------------------- Public Functions -------------------- */

/* Register to_string, to_int, to_float, to_bool, format */
void ti_runtime_builtin_convert_register(void)
{
    ti_register_builtin_table(s_defs, (int)(sizeof(s_defs) / sizeof(s_defs[0])));
}
