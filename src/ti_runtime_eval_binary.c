#include "include/ti_runtime_visitor.h"
#include "include/tracked_memory.h"
#include "include/debug.h"
#include "TienInterpreter.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------- Static Function Prototypes -------------------- */

static value_t *binary_add(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_sub(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_mul(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_div(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_mod(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_equal(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_not_equal(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_greater(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_less(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_greater_equal(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_less_equal(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_logical_and(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_logical_or(ti_runtime_t *rt, value_t *left, value_t *right, int line);
static value_t *binary_bitwise(ti_runtime_t *rt, int op, value_t *left, value_t *right, int line);
static value_t *binary_mixed_number(ti_runtime_t *rt, int op, value_t *left, value_t *right, int line);

/* -------------------- Static Operator Functions -------------------- */

/**
 * @brief Evaluate binary addition for integers, longs, floats, or strings (concatenation).
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated addition result value_t.
 */
static value_t *binary_add(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary add");
        return NULL;
    }

    /* Initialize result value container matching the left operand type */
    value_t *value = val_init(left->type);
    switch (left->type) {
    case VAL_INT:
        /* Evaluate integer addition; a result outside int is an error, never a silent wrap */
        if (__builtin_add_overflow(left->int_val, right->int_val, &value->int_val)) {
            ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Integer overflow in '+': %d + %d", left->int_val, right->int_val);
            val_free(value);
            return NULL;
        }
        break;
    case VAL_LONG:
        /* Same rule as int: a result outside long is an error */
        if (__builtin_add_overflow(left->long_val, right->long_val, &value->long_val)) {
            ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Long overflow in '+': %lld + %lld", (long long)left->long_val, (long long)right->long_val);
            val_free(value);
            return NULL;
        }
        break;
    case VAL_FLOAT:
        /* Evaluate floating-point addition */
        value->float_val = left->float_val + right->float_val;
        break;
    case VAL_STRING: {
        /* String concatenation: calculate combined length including null terminator,
         * allocate raw memory buffer via ti_raw_calloc, and concatenate operands */
        const char *s_left = left->string_val ? left->string_val : "";
        const char *s_right = right->string_val ? right->string_val : "";
        int length = strlen(s_left) + strlen(s_right) + 1;
        value->string_val = ti_raw_calloc(1, sizeof(char) * length);
        strcat(value->string_val, s_left);
        strcat(value->string_val, s_right);
        break;
    }
    case VAL_BYTES: {
        /* Concatenation builds its own result, so drop the preallocated shell first */
        val_free(value);
        value_t *joined = NULL;
        ti_status_t status = val_bytes_concat(left->bytes_val, right->bytes_val, &joined);
        if (status != TI_OK) {
            ti_raise(rt, status, line, "Cannot concatenate bytes: %s", ti_err_to_str(status));
        }
        return joined;
    }
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary add", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate binary subtraction for integers, longs or floats.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated subtraction result value_t.
 */
static value_t *binary_sub(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary sub");
        return NULL;
    }

    /* Initialize result value container matching the left operand type */
    value_t *value = val_init(left->type);
    switch (left->type) {
    case VAL_INT:
        /* Evaluate integer subtraction; a result outside int is an error, never a silent wrap */
        if (__builtin_sub_overflow(left->int_val, right->int_val, &value->int_val)) {
            ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Integer overflow in '-': %d - %d", left->int_val, right->int_val);
            val_free(value);
            return NULL;
        }
        break;
    case VAL_LONG:
        /* Same rule as int: a result outside long is an error */
        if (__builtin_sub_overflow(left->long_val, right->long_val, &value->long_val)) {
            ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Long overflow in '-': %lld - %lld", (long long)left->long_val, (long long)right->long_val);
            val_free(value);
            return NULL;
        }
        break;
    case VAL_FLOAT:
        /* Evaluate floating-point subtraction */
        value->float_val = left->float_val - right->float_val;
        break;
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary sub", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate binary multiplication for integers, longs or floats.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated multiplication result value_t.
 */
static value_t *binary_mul(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary mul");
        return NULL;
    }

    /* Initialize result value container matching the left operand type */
    value_t *value = val_init(left->type);
    switch (left->type) {
    case VAL_INT:
        /* Evaluate integer multiplication; a result outside int is an error, never a silent wrap */
        if (__builtin_mul_overflow(left->int_val, right->int_val, &value->int_val)) {
            ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Integer overflow in '*': %d * %d", left->int_val, right->int_val);
            val_free(value);
            return NULL;
        }
        break;
    case VAL_LONG:
        /* Same rule as int: a result outside long is an error */
        if (__builtin_mul_overflow(left->long_val, right->long_val, &value->long_val)) {
            ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Long overflow in '*': %lld * %lld", (long long)left->long_val, (long long)right->long_val);
            val_free(value);
            return NULL;
        }
        break;
    case VAL_FLOAT:
        /* Evaluate floating-point multiplication */
        value->float_val = left->float_val * right->float_val;
        break;
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary mul", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate binary division for integers, longs or floats (with division-by-zero check).
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated division result value_t.
 */
static value_t *binary_div(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary div");
        return NULL;
    }

    /* Initialize result value container matching the left operand type */
    value_t *value = val_init(left->type);
    switch (left->type) {
    case VAL_INT:
        /* Guard against integer division by zero */
        if (right->int_val == 0) {
            ti_raise(rt, TI_ERR_DIV_ZERO, line, "Division by zero error");
            val_free(value);
            return NULL;
        }
        /* INT_MIN / -1 is the only quotient outside int; the CPU's divide instruction traps on it (SIGFPE) */
        if (left->int_val == INT_MIN && right->int_val == -1) {
            ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Integer overflow in '/': %d / -1", left->int_val);
            val_free(value);
            return NULL;
        }
        /* Evaluate integer division */
        value->int_val = left->int_val / right->int_val;
        break;
    case VAL_LONG:
        /* Guard against division by zero */
        if (right->long_val == 0) {
            ti_raise(rt, TI_ERR_DIV_ZERO, line, "Division by zero error");
            val_free(value);
            return NULL;
        }
        /* x / -1 is -x: it never reaches the divide instruction, which traps on the smallest long */
        if (right->long_val == -1) {
            if (__builtin_sub_overflow((ti_long_t)0, left->long_val, &value->long_val)) {
                ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Long overflow in '/': %lld / -1", (long long)left->long_val);
                val_free(value);
                return NULL;
            }
            break;
        }
        /* Evaluate long division */
        value->long_val = left->long_val / right->long_val;
        break;
    case VAL_FLOAT:
        /* Guard against floating-point division by zero */
        if (right->float_val == 0.0f) {
            ti_raise(rt, TI_ERR_DIV_ZERO, line, "Division by zero error");
            val_free(value);
            return NULL;
        }
        /* Evaluate floating-point division */
        value->float_val = left->float_val / right->float_val;
        break;
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary div", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate the integer remainder (%), with the sign of the left operand as in C (-7 % 3 is -1).
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value (same type as left: checked by the caller).
 * @param line Source line number for error reporting.
 * @return Newly allocated int or long value_t (the type of the operands), or NULL after ti_raise().
 */
static value_t *binary_mod(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary mod");
        return NULL;
    }

    /* long: same guards as the int code below */
    if (left->type == VAL_LONG) {
        if (right->long_val == 0) {
            ti_raise(rt, TI_ERR_DIV_ZERO, line, "Modulo by zero error");
            return NULL;
        }
        return val_new_long(right->long_val == -1 ? 0 : left->long_val % right->long_val);
    }

    /* The remainder is not defined for any other type */
    if (left->type != VAL_INT) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Operator '%%' only supports int operands, got %s and %s",
                 val_type_to_str(left->type), val_type_to_str(right->type));
        return NULL;
    }

    /* Same guard as division: a zero divisor would trap the CPU */
    if (right->int_val == 0) {
        ti_raise(rt, TI_ERR_DIV_ZERO, line, "Modulo by zero error");
        return NULL;
    }

    /* INT_MIN % -1 overflows in C (it traps on some CPUs); any x % -1 is 0 */
    if (right->int_val == -1) {
        return val_new_int(0);
    }
    return val_new_int(left->int_val % right->int_val);
}

/**
 * @brief Evaluate equality comparison (==) between two values.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated boolean value_t.
 */
static value_t *binary_equal(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary equal");
        return NULL;
    }

    /* Initialize boolean result value */
    value_t *value = val_init(VAL_BOOL);
    switch (left->type) {
    case VAL_INT:
        /* Compare integer values */
        value->bool_val = (left->int_val == right->int_val);
        break;
    case VAL_LONG:
        /* Compare long values */
        value->bool_val = (left->long_val == right->long_val);
        break;
    case VAL_FLOAT:
        /* Compare floating-point values */
        value->bool_val = (left->float_val == right->float_val);
        break;
    case VAL_STRING: {
        /* Compare string contents lexicographically using strcmp */
        const char *s_left = left->string_val ? left->string_val : "";
        const char *s_right = right->string_val ? right->string_val : "";
        value->bool_val = (strcmp(s_left, s_right) == 0);
        break;
    }
    case VAL_BOOL:
        /* Compare boolean states */
        value->bool_val = (left->bool_val == right->bool_val);
        break;
    case VAL_FUNC:
        /* Identity: equal when both point to the same function, or are both empty ('func f;') */
        value->bool_val = (left->func_val == right->func_val);
        break;
    case VAL_HANDLE:
        /* Identity: equal when both share the same native object wrapper, or are both empty ('handle h;') */
        value->bool_val = (left->handle_val == right->handle_val);
        break;
    case VAL_MODULE:
        /* Identity: one static table per module, so the same module has the same address */
        value->bool_val = (left->module_val == right->module_val);
        break;
    case VAL_BYTES:
        /* Equal length and content */
        value->bool_val = val_bytes_equal(left->bytes_val, right->bytes_val);
        break;
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary equal", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate equality comparison (==) between two values.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated boolean value_t.
 */
static value_t *binary_not_equal(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary equal");
        return NULL;
    }

    /* Initialize boolean result value */
    value_t *value = val_init(VAL_BOOL);
    switch (left->type) {
    case VAL_INT:
        /* Compare integer values */
        value->bool_val = (left->int_val != right->int_val);
        break;
    case VAL_LONG:
        /* Compare long values */
        value->bool_val = (left->long_val != right->long_val);
        break;
    case VAL_FLOAT:
        /* Compare floating-point values */
        value->bool_val = (left->float_val != right->float_val);
        break;
    case VAL_STRING: {
        /* Compare string contents lexicographically using strcmp */
        const char *s_left = left->string_val ? left->string_val : "";
        const char *s_right = right->string_val ? right->string_val : "";
        value->bool_val = (strcmp(s_left, s_right) != 0);
        break;
    }
    case VAL_BOOL:
        /* Compare boolean states */
        value->bool_val = (left->bool_val != right->bool_val);
        break;
    case VAL_FUNC:
        /* Negation of identity equality */
        value->bool_val = (left->func_val != right->func_val);
        break;
    case VAL_HANDLE:
        /* Negation of identity equality */
        value->bool_val = (left->handle_val != right->handle_val);
        break;
    case VAL_MODULE:
        /* Negation of identity equality */
        value->bool_val = (left->module_val != right->module_val);
        break;
    case VAL_BYTES:
        /* Different length or content */
        value->bool_val = !val_bytes_equal(left->bytes_val, right->bytes_val);
        break;
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary not equal", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate greater-than comparison (>) between two values.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated boolean value_t.
 */
static value_t *binary_greater(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary greater");
        return NULL;
    }

    /* Initialize boolean result value */
    value_t *value = val_init(VAL_BOOL);
    switch (left->type) {
    case VAL_INT:
        /* Compare integer values */
        value->bool_val = (left->int_val > right->int_val);
        break;
    case VAL_LONG:
        /* Compare long values */
        value->bool_val = (left->long_val > right->long_val);
        break;
    case VAL_FLOAT:
        /* Compare floating-point values */
        value->bool_val = (left->float_val > right->float_val);
        break;
    case VAL_STRING: {
        /* Compare string contents lexicographically */
        const char *s_left = left->string_val ? left->string_val : "";
        const char *s_right = right->string_val ? right->string_val : "";
        value->bool_val = (strcmp(s_left, s_right) > 0);
        break;
    }
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary greater", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate less-than comparison (<) between two values.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated boolean value_t.
 */
static value_t *binary_less(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary less");
        return NULL;
    }

    /* Initialize boolean result value */
    value_t *value = val_init(VAL_BOOL);
    switch (left->type) {
    case VAL_INT:
        /* Compare integer values */
        value->bool_val = (left->int_val < right->int_val);
        break;
    case VAL_LONG:
        /* Compare long values */
        value->bool_val = (left->long_val < right->long_val);
        break;
    case VAL_FLOAT:
        /* Compare floating-point values */
        value->bool_val = (left->float_val < right->float_val);
        break;
    case VAL_STRING: {
        /* Compare string contents lexicographically */
        const char *s_left = left->string_val ? left->string_val : "";
        const char *s_right = right->string_val ? right->string_val : "";
        value->bool_val = (strcmp(s_left, s_right) < 0);
        break;
    }
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary less", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate greater-than-or-equal comparison (>=) between two values.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated boolean value_t.
 */
static value_t *binary_greater_equal(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary greater equal");
        return NULL;
    }

    /* Initialize boolean result value */
    value_t *value = val_init(VAL_BOOL);
    switch (left->type) {
    case VAL_INT:
        /* Compare integer values */
        value->bool_val = (left->int_val >= right->int_val);
        break;
    case VAL_LONG:
        /* Compare long values */
        value->bool_val = (left->long_val >= right->long_val);
        break;
    case VAL_FLOAT:
        /* Compare floating-point values */
        value->bool_val = (left->float_val >= right->float_val);
        break;
    case VAL_STRING: {
        /* Compare string contents lexicographically */
        const char *s_left = left->string_val ? left->string_val : "";
        const char *s_right = right->string_val ? right->string_val : "";
        value->bool_val = (strcmp(s_left, s_right) >= 0);
        break;
    }
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary greater equal", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate less-than-or-equal comparison (<=) between two values.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated boolean value_t.
 */
static value_t *binary_less_equal(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null; halt execution on runtime error */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary less equal");
        return NULL;
    }

    /* Initialize boolean result value */
    value_t *value = val_init(VAL_BOOL);
    switch (left->type) {
    case VAL_INT:
        /* Compare integer values */
        value->bool_val = (left->int_val <= right->int_val);
        break;
    case VAL_LONG:
        /* Compare long values */
        value->bool_val = (left->long_val <= right->long_val);
        break;
    case VAL_FLOAT:
        /* Compare floating-point values */
        value->bool_val = (left->float_val <= right->float_val);
        break;
    case VAL_STRING: {
        /* Compare string contents lexicographically */
        const char *s_left = left->string_val ? left->string_val : "";
        const char *s_right = right->string_val ? right->string_val : "";
        value->bool_val = (strcmp(s_left, s_right) <= 0);
        break;
    }
    default:
        /* Handle unsupported operand types and signal fatal error */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Unexpected operands %s, %s in binary less equal", val_type_to_str(left->type), val_type_to_str(right->type));
        val_free(value);
        return NULL;
    }
    return value;
}

/**
 * @brief Evaluate binary logical AND (&&) between two boolean values.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated boolean value_t.
 */
static value_t *binary_logical_and(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary logical and");
        return NULL;
    }
    /* Enforce boolean operand types for logical operations */
    if (left->type != VAL_BOOL || right->type != VAL_BOOL) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Logical AND expects bool operands, got %s and %s", val_type_to_str(left->type), val_type_to_str(right->type));
        return NULL;
    }

    /* Initialize boolean result and evaluate logical AND */
    value_t *value = val_init(VAL_BOOL);
    value->bool_val = (left->bool_val && right->bool_val);
    return value;
}

/**
 * @brief Evaluate binary logical OR (||) between two boolean values.
 * @param rt Pointer to active runtime instance.
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated boolean value_t.
 */
static value_t *binary_logical_or(ti_runtime_t *rt, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary logical or");
        return NULL;
    }
    /* Enforce boolean operand types for logical operations */
    if (left->type != VAL_BOOL || right->type != VAL_BOOL) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Logical OR expects bool operands, got %s and %s", val_type_to_str(left->type), val_type_to_str(right->type));
        return NULL;
    }

    /* Initialize boolean result and evaluate logical OR */
    value_t *value = val_init(VAL_BOOL);
    value->bool_val = (left->bool_val || right->bool_val);
    return value;
}

/**
 * @brief Evaluate a bitwise or shift operator (&, |, ^, <<, >>); int or long operands only.
 * The result has the type of the operands, so it is not limited to a byte: a range check happens only when
 * the value is stored somewhere narrower (e.g. a bytes element), never per operator.
 * @param rt Pointer to active runtime instance.
 * @param op Operator (OP_BIT_AND, OP_BIT_OR, OP_BIT_XOR, OP_SHL or OP_SHR).
 * @param left Left operand value.
 * @param right Right operand value.
 * @param line Source line number for error reporting.
 * @return Newly allocated int or long value_t, or NULL after raising an error.
 */
static value_t *binary_bitwise(ti_runtime_t *rt, int op, value_t *left, value_t *right, int line)
{
    /* Validate operands are non-null */
    if (left == NULL || right == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Invalid operands in binary '%s'", binary_op_to_str(op));
        return NULL;
    }
    /* long: same operators as the int code below, on 64 bits */
    if (left->type == VAL_LONG && right->type == VAL_LONG) {
        int64_t a = left->long_val;
        int64_t b = right->long_val;

        switch (op) {
        case OP_BIT_AND:
            return val_new_long(a & b);
        case OP_BIT_OR:
            return val_new_long(a | b);
        case OP_BIT_XOR:
            return val_new_long(a ^ b);
        case OP_SHL:
        case OP_SHR:
            if (b < 0 || b > 63) {
                ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Shift count %lld out of range (0..63)", (long long)b);
                return NULL;
            }
            if (op == OP_SHL) {
                return val_new_long((ti_long_t)((uint64_t)a << b));
            }
            return val_new_long(a >= 0 ? (a >> b) : ~(~a >> b));
        default:
            ti_raise(rt, TI_ERR_INTERNAL, line, "Unknown bitwise operator: %d", op);
            return NULL;
        }
    }

    /* Bitwise operators are not defined for any other type (bool uses && and ||) */
    if (left->type != VAL_INT || right->type != VAL_INT) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Operator '%s' only supports int operands, got %s and %s",
                 binary_op_to_str(op), val_type_to_str(left->type), val_type_to_str(right->type));
        return NULL;
    }

    int l = left->int_val;
    int r = right->int_val;

    switch (op) {
    case OP_BIT_AND:
        return val_new_int(l & r);
    case OP_BIT_OR:
        return val_new_int(l | r);
    case OP_BIT_XOR:
        return val_new_int(l ^ r);
    case OP_SHL:
    case OP_SHR:
        /* A shift by a negative count or by the type width or more is undefined in C: reject it */
        if (r < 0 || r > 31) {
            ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, line, "Shift count %d out of range (0..31)", r);
            return NULL;
        }
        if (op == OP_SHL) {
            /* Shift as unsigned so bits shifted past the sign bit wrap instead of being undefined */
            return val_new_int((int)((uint32_t)l << r));
        }
        /* Arithmetic shift right: the sign bit is copied in (written without relying on >> of negatives) */
        return val_new_int(l >= 0 ? (l >> r) : ~(~l >> r));
    default:
        ti_raise(rt, TI_ERR_INTERNAL, line, "Unknown bitwise operator: %d", op);
        return NULL;
    }
}

/**
 * @brief Evaluate + - * / or a comparison between one int or long and one float operand (in either order).
 * Works in double, which holds every int and every float exactly, and a long exactly up to 2^53:
 * comparisons are exact in that range and arithmetic is rounded to float only once, when the result is stored.
 * @param rt Pointer to active runtime instance.
 * @param op Operator; any other one (%, bitwise, logical) raises a type mismatch.
 * @param left Left operand value (VAL_INT, VAL_LONG or VAL_FLOAT).
 * @param right Right operand value (VAL_FLOAT when left is a whole number, otherwise VAL_INT or VAL_LONG).
 * @param line Source line number for error reporting.
 * @return New float value_t (arithmetic) or bool value_t (comparison), or NULL after raising an error.
 */
static value_t *binary_mixed_number(ti_runtime_t *rt, int op, value_t *left, value_t *right, int line)
{
    double l = (left->type == VAL_INT)  ? (double)left->int_val
             : (left->type == VAL_LONG) ? (double)left->long_val
                                        : (double)left->float_val;
    double r = (right->type == VAL_INT)  ? (double)right->int_val
             : (right->type == VAL_LONG) ? (double)right->long_val
                                         : (double)right->float_val;
    value_t *value = NULL;

    switch (op) {
    /* Arithmetic: the result is always a float */
    case OP_ADD: value = val_new_float((float)(l + r)); break;
    case OP_SUB: value = val_new_float((float)(l - r)); break;
    case OP_MUL: value = val_new_float((float)(l * r)); break;
    case OP_DIV:
        /* Same rule as int / int and float / float */
        if (r == 0.0) {
            ti_raise(rt, TI_ERR_DIV_ZERO, line, "Division by zero error");
            return NULL;
        }
        value = val_new_float((float)(l / r));
        break;

    /* Comparison: exact, nothing is rounded to float */
    case OP_DEQ: value = val_new_bool(l == r); break;
    case OP_NEQ: value = val_new_bool(l != r); break;
    case OP_GT:  value = val_new_bool(l > r);  break;
    case OP_LT:  value = val_new_bool(l < r);  break;
    case OP_GTE: value = val_new_bool(l >= r); break;
    case OP_LTE: value = val_new_bool(l <= r); break;

    /* Every other operator keeps the strict rule */
    default:
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, line, "Type mismatch in binary expression: %s and %s", val_type_to_str(left->type), val_type_to_str(right->type));
        return NULL;
    }

    if (value == NULL) {
        ti_raise(rt, TI_ERR_NO_MEMORY, line, "Cannot allocate binary result");
    }
    return value;
}

/* -------------------- Public Expression Evaluators -------------------- */

/* Evaluate a binary expression node (+, -, *, /, ==, <, etc.) */
value_t *eval_binary_expr(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    value_t *result = NULL;
    value_t *left = NULL;
    value_t *right = NULL;

    /* Evaluate the left operand; NULL means it already failed, so the right one must not run */
    left = visitor_visit(rt, ctx, node->value.binary_expr.left);
    if (left == NULL) {
        goto out;
    }

    right = visitor_visit(rt, ctx, node->value.binary_expr.right);
    if (right == NULL) {
        goto out;
    }

    /* null compares with every type and is only equal to null; every other operator rejects it below */
    int op = node->value.binary_expr.op;
    if ((op == OP_DEQ || op == OP_NEQ) && (left->type == VAL_NULL || right->type == VAL_NULL)) {
        bool both_null = (left->type == right->type);
        result = val_new_bool((op == OP_DEQ) ? both_null : !both_null);
        if (result == NULL) {
            ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate comparison result");
        }
        goto out;
    }

    /* int or long with float: computed together, nothing else mixes with a float */
    bool left_whole = (left->type == VAL_INT || left->type == VAL_LONG);
    bool right_whole = (right->type == VAL_INT || right->type == VAL_LONG);
    if ((left_whole && right->type == VAL_FLOAT) || (left->type == VAL_FLOAT && right_whole)) {
        result = binary_mixed_number(rt, op, left, right, node->line);
        goto out;
    }

    /* int with long: the int side becomes a long (operands are copies, so the script's variable keeps its type) */
    val_widen_to(left, right->type);
    val_widen_to(right, left->type);

    /* Enforce type symmetry between left and right operands */
    if (left->type != right->type) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Type mismatch in binary expression: %s and %s", val_type_to_str(left->type), val_type_to_str(right->type));
        goto out;
    }

    /* Dispatch operator evaluation to the corresponding handler */
    switch (op) {
    case OP_ADD:
        result = binary_add(rt, left, right, node->line);
        break;
    case OP_SUB:
        result = binary_sub(rt, left, right, node->line);
        break;
    case OP_MUL:
        result = binary_mul(rt, left, right, node->line);
        break;
    case OP_DIV:
        result = binary_div(rt, left, right, node->line);
        break;
    case OP_MOD:
        result = binary_mod(rt, left, right, node->line);
        break;
    case OP_DEQ:
        result = binary_equal(rt, left, right, node->line);
        break;
    case OP_NEQ:
        result = binary_not_equal(rt, left, right, node->line);
        break;
    case OP_GT:
        result = binary_greater(rt, left, right, node->line);
        break;
    case OP_LT:
        result = binary_less(rt, left, right, node->line);
        break;
    case OP_GTE:
        result = binary_greater_equal(rt, left, right, node->line);
        break;
    case OP_LTE:
        result = binary_less_equal(rt, left, right, node->line);
        break;
    case OP_LOGICAL_AND:
        result = binary_logical_and(rt, left, right, node->line);
        break;
    case OP_LOGICAL_OR:
        result = binary_logical_or(rt, left, right, node->line);
        break;
    case OP_BIT_AND:
    case OP_BIT_OR:
    case OP_BIT_XOR:
    case OP_SHL:
    case OP_SHR:
        result = binary_bitwise(rt, node->value.binary_expr.op, left, right, node->line);
        break;
    default:
        ti_raise(rt, TI_ERR_INTERNAL, node->line, "Unknown operator: %d", node->value.binary_expr.op);
        break;
    }

out:
    /* Single cleanup point: operands are temporaries, val_free(NULL) is a no-op */
    val_free(right);
    val_free(left);
    return result;
}

/* Evaluate a unary expression node (!, -, +) */
value_t *eval_unary_expr(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    value_t *result = NULL;
    value_t *operand = NULL;

    /* Recursively evaluate the operand expression */
    operand = visitor_visit(rt, ctx, node->value.unary_expr.operand);
    if (operand == NULL) {
        goto out;
    }

    /* Dispatch unary operator evaluation (each operator rejects types it does not support, null included) */
    switch (node->value.unary_expr.op) {
    case OP_POS:
        /* Unary plus: preserve integer, long or float value */
        if (operand->type == VAL_INT) {
            result = val_new_int(+operand->int_val);
        } else if (operand->type == VAL_LONG) {
            result = val_new_long(+operand->long_val);
        } else if (operand->type == VAL_FLOAT) {
            result = val_new_float(+operand->float_val);
        } else {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Unary '+' only supports int and float, got type %s", val_type_to_str(operand->type));
        }
        break;

    case OP_NEG:
        /* Unary minus: negate integer, long or float value; -INT_MIN does not fit an int */
        if (operand->type == VAL_INT && operand->int_val == INT_MIN) {
            ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, node->line, "Integer overflow in '-': -(%d)", operand->int_val);
        } else if (operand->type == VAL_INT) {
            result = val_new_int(-operand->int_val);
        } else if (operand->type == VAL_LONG) {
            /* The smallest long is the only one with no positive counterpart */
            ti_long_t negated = 0;
            if (__builtin_sub_overflow((ti_long_t)0, operand->long_val, &negated)) {
                ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, node->line, "Long overflow in '-': -(%lld)", (long long)operand->long_val);
            } else {
                result = val_new_long(negated);
            }
        } else if (operand->type == VAL_FLOAT) {
            result = val_new_float(-operand->float_val);
        } else {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Unary '-' only supports int and float, got type %s", val_type_to_str(operand->type));
        }
        break;

    case OP_NOT:
        /* Logical negation: invert boolean state */
        if (operand->type == VAL_BOOL) {
            result = val_new_bool(!operand->bool_val);
        } else {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Unary '!' only supports bool, got type %s", val_type_to_str(operand->type));
        }
        break;

    case OP_BNOT:
        /* Bitwise complement: int or long */
        if (operand->type == VAL_INT) {
            result = val_new_int(~operand->int_val);
        } else if (operand->type == VAL_LONG) {
            result = val_new_long(~operand->long_val);
        } else {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Unary '~' only supports int, got type %s", val_type_to_str(operand->type));
        }
        break;

    default:
        ti_raise(rt, TI_ERR_INTERNAL, node->line, "Unknown unary operator: %d", node->value.unary_expr.op);
        break;
    }

out:
    /* Single cleanup point for the operand temporary */
    val_free(operand);
    return result;
}
