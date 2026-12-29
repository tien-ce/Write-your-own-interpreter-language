#ifndef TI_RUNTIME_VISITOR_H
#define TI_RUNTIME_VISITOR_H

#include "ti_type_ast.h"
#include "ti_type.h"
#include "ti_type_value.h"
#include "ti_runtime_context.h"
#include "ti_type_func.h"
#include "ti_runtime.h"
#include <inttypes.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------- AST Evaluator / Visitor Dispatcher -------------------- */

/**
 * @brief Core AST recursive evaluator and dispatcher.
 * Routes each AST node to its respective statement/expression evaluator.
 *
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to AST node to evaluate.
 * @return Result value_t for expressions, TI_VAL_OK for successful statements, NULL on failure.
 */
value_t *visitor_visit(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/* -------------------- Expression Evaluators -------------------- */

/**
 * @brief Evaluate a binary expression node (+, -, *, /, ==, <, etc.).
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to binary expression AST node.
 * @return Evaluated result value_t.
 */
value_t *eval_binary_expr(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a unary expression node (!, -, +).
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to unary expression AST node.
 * @return Evaluated result value_t.
 */
value_t *eval_unary_expr(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/* -------------------- Statement / Control Flow Evaluators -------------------- */

/**
 * @brief Evaluate an if statement node (including else branch).
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to if statement AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_if_statement(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a while loop statement node.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to while statement AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_while_statement(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a for loop statement node: for (init; condition; step) { body }.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to for statement AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_for_statement(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a try statement node: try { body } catch (error as name) { catch_body }.
 * A runtime error raised in body is cleared and bound to name as an error handle while catch_body runs.
 * A stop request (ti_stop) is never caught.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to try statement AST node.
 * @return TI_VAL_OK on success (body succeeded or the error was caught), NULL on failure.
 */
value_t *eval_try_statement(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a compound statement block node.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to compound AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_compound_statement(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a return statement node and set FLOW_RETURN in context.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to return statement AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_return_statement(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a break statement node and set FLOW_BREAK in context.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to break statement AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_break_statement(context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a continue statement node and set FLOW_CONTINUE in context.
 * @param ctx Pointer to active execution context scope.
 * @param node Pointer to continue statement AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_continue_statement(context_t *ctx, ast_t *node);

/* -------------------- Variable & Identifier Evaluators -------------------- */

/**
 * @brief Evaluate a variable definition node and register into context.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Variable definition AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_variable_definition(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate an import statement (import <module> [as <alias>];) and bind the module in the scope.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Import statement AST node.
 * @return TI_VAL_OK on success, NULL on failure (unknown module, name already defined, out of memory).
 */
value_t *eval_import_statement(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate an assignment statement node.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Assignment AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_assignment(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Look up and evaluate an identifier node.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Identifier AST node.
 * @return Evaluated value_t pointer (deep copy), or NULL after raising a runtime error.
 */
value_t *eval_identifier(ti_runtime_t *rt, context_t *ctx, ast_t *node);
value_t *eval_array_access(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/* -------------------- Literal Evaluators -------------------- */

/**
 * @brief Evaluate a string literal node.
 * @param ctx Pointer to active execution context scope.
 * @param node String literal AST node.
 * @return Newly allocated string value_t.
 */
value_t *eval_string_literal(context_t *ctx, ast_t *node);

/**
 * @brief Evaluate an integer literal node.
 * @param ctx Pointer to active execution context scope.
 * @param node Integer literal AST node.
 * @return Newly allocated integer value_t.
 */
value_t *eval_int_literal(context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a long literal node (a decimal literal that does not fit an int).
 * @param ctx Pointer to active execution context scope.
 * @param node Long literal AST node.
 * @return Newly allocated long value_t.
 */
value_t *eval_long_literal(context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a float literal node.
 * @param ctx Pointer to active execution context scope.
 * @param node Float literal AST node.
 * @return Newly allocated float value_t.
 */
value_t *eval_float_literal(context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a boolean literal node.
 * @param ctx Pointer to active execution context scope.
 * @param node Boolean literal AST node.
 * @return Newly allocated boolean value_t.
 */
value_t *eval_boolean_literal(context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a null literal node.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Null literal AST node.
 * @return Newly allocated VAL_NULL value_t (heap, never the TI_VAL_OK sentinel), or NULL after ti_raise() when out of memory.
 */
value_t *eval_null_literal(ti_runtime_t *rt, context_t *ctx, ast_t *node);

value_t *eval_dict_literal(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a list literal node into a new list value_t.
 * Uses the declared element type when present, otherwise infers it from the first element.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node List literal AST node.
 * @return Newly allocated VAL_LIST value_t, or NULL on interruption or error.
 */
value_t *eval_list_literal(ti_runtime_t *rt, context_t *ctx, ast_t *node);
/**
 * @brief Evaluate a bytes literal node (x"01 02 3F") into a new bytes value_t.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Bytes literal AST node.
 * @return Newly allocated VAL_BYTES value_t, or NULL after raising a runtime error.
 */
value_t *eval_bytes_literal(ti_runtime_t *rt, context_t *ctx, ast_t *node);
/* -------------------- Function Call & Definition Evaluators -------------------- */

/**
 * @brief Evaluate a function call node and dispatch to native builtin or Ti function.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Function call AST node.
 * @return Returned value_t from function callback.
 */
value_t *eval_function_call(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a method call node (object.method(args)) on a handle value.
 * The method is looked up in the receiver's handle type and run like a native function,
 * with the receiver passed as argument 0 (self).
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Method call AST node.
 * @return Returned value_t from the method, or NULL on error (not a handle, empty handle, unknown method).
 */
value_t *eval_method_call(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate an attribute read (object.name) on a handle value.
 * The receiver type's get_attr reads the native object; writes (object.name = value) are handled by
 * eval_assignment.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Attribute AST node.
 * @return New value_t read from the native object, or NULL on error (not a handle, empty or closed handle,
 *         no such attribute, getter failure).
 */
value_t *eval_attribute(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Evaluate a function definition node and register it into the runtime function table.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param node Function definition AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_function_definition(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/**
 * @brief Find a script-defined function by name in the running namespace (built-in natives do not count).
 * Used to turn a bare function name into a function value.
 * @param rt Pointer to active runtime instance.
 * @param name Function identifier name.
 * @return The function (stays valid until the runtime is destroyed), or NULL if none has that name.
 */
function_t *user_function_find(ti_runtime_t *rt, const char *name);

#ifdef __cplusplus
}
#endif

#endif /* !TI_RUNTIME_VISITOR_H */
