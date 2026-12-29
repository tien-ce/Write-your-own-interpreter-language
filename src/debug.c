#include "include/debug.h"
#include "include/ti_build_token.h"
#include "include/ti_type_ast.h"

/* -------------------- Public Functions -------------------- */

/* Convert token type to readable debug string */
const char *token_type_to_str(int type)
{
    switch (type) {
    case TOKEN_ID:        return "TOKEN_ID";
    case TOKEN_INT:       return "TOKEN_INT";
    case TOKEN_FLOAT:     return "TOKEN_FLOAT";
    case TOKEN_STRING:    return "TOKEN_STRING";
    case TOKEN_BOOL:      return "TOKEN_BOOL";
    case TOKEN_BYTES:     return "TOKEN_BYTES";
    case TOKEN_KW_VOID:   return "TOKEN_KW_VOID";
    case TOKEN_KW_INT:    return "TOKEN_KW_INT";
    case TOKEN_KW_LONG:   return "TOKEN_KW_LONG";
    case TOKEN_KW_FLOAT:  return "TOKEN_KW_FLOAT";
    case TOKEN_KW_STRING: return "TOKEN_KW_STRING";
    case TOKEN_KW_BOOL:   return "TOKEN_KW_BOOL";
    case TOKEN_KW_LIST:   return "TOKEN_KW_LIST";
    case TOKEN_KW_BYTES:  return "TOKEN_KW_BYTES";
    case TOKEN_KW_HANDLE: return "TOKEN_KW_HANDLE";
    case TOKEN_KW_FUNC:   return "TOKEN_KW_FUNC";
    case TOKEN_KW_IF:     return "TOKEN_KW_IF";
    case TOKEN_KW_ELSE:   return "TOKEN_KW_ELSE";
    case TOKEN_KW_WHILE:  return "TOKEN_KW_WHILE";
    case TOKEN_KW_FOR:    return "TOKEN_KW_FOR";
    case TOKEN_KW_RETURN: return "TOKEN_KW_RETURN";
    case TOKEN_KW_BREAK:  return "TOKEN_KW_BREAK";
    case TOKEN_KW_CONTINUE: return "TOKEN_KW_CONTINUE";
    case TOKEN_KW_TRY:    return "TOKEN_KW_TRY";
    case TOKEN_KW_CATCH:  return "TOKEN_KW_CATCH";
    case TOKEN_KW_NULL:   return "TOKEN_KW_NULL";
    case TOKEN_EQUALS:    return "TOKEN_EQUALS";
    case TOKEN_DEQUALS:   return "TOKEN_DEQUALS";
    case TOKEN_NOT:       return "TOKEN_NOT";
    case TOKEN_NOT_EQUALS: return "TOKEN_NOT_EQUALS";
    case TOKEN_AND:       return "TOKEN_AND";
    case TOKEN_LOGIC_AND: return "TOKEN_LOGIC_AND";
    case TOKEN_OR:        return "TOKEN_OR";
    case TOKEN_LOGIC_OR:  return "TOKEN_LOGIC_OR";
    case TOKEN_XOR:       return "TOKEN_XOR";
    case TOKEN_TILDE:     return "TOKEN_TILDE";
    case TOKEN_SHL:       return "TOKEN_SHL";
    case TOKEN_SHR:       return "TOKEN_SHR";
    case TOKEN_PLUS:      return "TOKEN_PLUS";
    case TOKEN_MINUS:     return "TOKEN_MINUS";
    case TOKEN_STAR:      return "TOKEN_STAR";
    case TOKEN_PERCENT:   return "TOKEN_PERCENT";
    case TOKEN_SLASH:     return "TOKEN_SLASH";
    case TOKEN_PLUS_EQUALS:  return "TOKEN_PLUS_EQUALS";
    case TOKEN_MINUS_EQUALS: return "TOKEN_MINUS_EQUALS";
    case TOKEN_STAR_EQUALS:  return "TOKEN_STAR_EQUALS";
    case TOKEN_SLASH_EQUALS: return "TOKEN_SLASH_EQUALS";
    case TOKEN_PERCENT_EQUALS: return "TOKEN_PERCENT_EQUALS";
    case TOKEN_PLUS_PLUS:    return "TOKEN_PLUS_PLUS";
    case TOKEN_MINUS_MINUS:  return "TOKEN_MINUS_MINUS";
    case TOKEN_SEMI:      return "TOKEN_SEMI";
    case TOKEN_LPAREN:    return "TOKEN_LPAREN";
    case TOKEN_RPAREN:    return "TOKEN_RPAREN";
    case TOKEN_LBRACE:    return "TOKEN_LBRACE";
    case TOKEN_RBRACE:    return "TOKEN_RBRACE";
    case TOKEN_LBRACKET:  return "TOKEN_LBRACKET";
    case TOKEN_RBRACKET:  return "TOKEN_RBRACKET";
    case TOKEN_COMMA:     return "TOKEN_COMMA";
    case TOKEN_LT:        return "TOKEN_LT";
    case TOKEN_LTE:       return "TOKEN_LTE";
    case TOKEN_GT:        return "TOKEN_GT";
    case TOKEN_GTE:       return "TOKEN_GTE";
    case TOKEN_EOF:       return "TOKEN_EOF";
    default:              return "TOKEN_UNKNOWN";
    }
}

/* Convert AST node type to readable string */
const char *ast_type_to_str(int type)
{
    switch (type) {
    case AST_INT_LITERAL:         return "AST_INT_LITERAL";
    case AST_LONG_LITERAL:        return "AST_LONG_LITERAL";
    case AST_FLOAT_LITERAL:       return "AST_FLOAT_LITERAL";
    case AST_STRING_LITERAL:      return "AST_STRING_LITERAL";
    case AST_BOOLEAN:             return "AST_BOOLEAN";
    case AST_NULL:                return "AST_NULL";
    case AST_LIST_LITERAL:        return "AST_LIST_LITERAL";
    case AST_IDENTIFIER:          return "AST_IDENTIFIER";
    case AST_BINARY_EXPR:         return "AST_BINARY_EXPR";
    case AST_UNARY_EXPR:          return "AST_UNARY_EXPR";
    case AST_FUNCTION_CALL:       return "AST_FUNCTION_CALL";
    case AST_FUNCTION_DEFINITION: return "AST_FUNCTION_DEFINITION";
    case AST_PARAM:               return "AST_PARAM";
    case AST_ARRAY_ACCESS:        return "AST_ARRAY_ACCESS";
    case AST_COMPOUND:            return "AST_COMPOUND";
    case AST_IF_STATEMENT:        return "AST_IF_STATEMENT";
    case AST_WHILE_STATEMENT:     return "AST_WHILE_STATEMENT";
    case AST_FOR_STATEMENT:       return "AST_FOR_STATEMENT";
    case AST_TRY_STATEMENT:       return "AST_TRY_STATEMENT";
    case AST_RETURN_STATEMENT:    return "AST_RETURN_STATEMENT";
    case AST_BREAK_STATEMENT:     return "AST_BREAK_STATEMENT";
    case AST_CONTINUE_STATEMENT:  return "AST_CONTINUE_STATEMENT";
    case AST_VARIABLE_DEFINITION: return "AST_VARIABLE_DEFINITION";
    case AST_ASSIGNMENT:          return "AST_ASSIGNMENT";
    case AST_PROGRAM:             return "AST_PROGRAM";
    default:                      return "AST_UNKNOWN";
    }
}

/* Convert binary operator enum to string symbol */
const char *binary_op_to_str(int op)
{
    switch (op) {
    case OP_ADD:         return "+";
    case OP_SUB:         return "-";
    case OP_MUL:         return "*";
    case OP_DIV:         return "/";
    case OP_MOD:         return "%";
    case OP_DEQ:         return "==";
    case OP_NEQ:         return "!=";
    case OP_LT:          return "<";
    case OP_GT:          return ">";
    case OP_LTE:         return "<=";
    case OP_GTE:         return ">=";
    case OP_LOGICAL_AND: return "&&";
    case OP_LOGICAL_OR:  return "||";
    case OP_BIT_AND:     return "&";
    case OP_BIT_OR:      return "|";
    case OP_BIT_XOR:     return "^";
    case OP_SHL:         return "<<";
    case OP_SHR:         return ">>";
    default:             return "?";
    }
}

/* Convert unary operator enum to string symbol */
const char *unary_op_to_str(int op)
{
    switch (op) {
    case OP_NOT:  return "!";
    case OP_NEG:  return "-";
    case OP_POS:  return "+";
    case OP_BNOT: return "~";
    default:      return "?";
    }
}

/* Convert value/variable type enum to type keyword string */
const char *val_type_to_str(val_type_t type)
{
    switch (type) {
    case VAL_NULL:   return "null";
    case VAL_INT:    return "int";
    case VAL_LONG:   return "long";
    case VAL_FLOAT:  return "float";
    case VAL_STRING: return "string";
    case VAL_BOOL:   return "bool";
    case VAL_VOID:   return "void";
    case VAL_DICT:   return "dict";
    case VAL_LIST:   return "list";
    case VAL_BYTES:  return "bytes";
    case VAL_HANDLE: return "handle";
    case VAL_MODULE: return "module";
    case VAL_FUNC:   return "func";
    case VAL_ANY:    return "any";
    default:         return "?";
    }
}

/* Convert legacy variable type enum to type keyword string */
const char *var_type_to_str(int type)
{
    return val_type_to_str((val_type_t)type);
}

/* Convert a status/error code to a short human-readable message */
const char *ti_err_to_str(ti_status_t status)
{
    switch (status) {
    case TI_OK:                    return "ok";
    case TI_ERR_INVALID_ARG:       return "invalid argument";
    case TI_ERR_NO_MEMORY:         return "out of memory";
    case TI_ERR_STALE_HANDLE:      return "stale runtime handle";
    case TI_ERR_QUEUE_FULL:        return "event queue full";
    case TI_ERR_INTERRUPTED:       return "interrupted";
    case TI_ERR_TYPE_MISMATCH:     return "type mismatch";
    case TI_ERR_INDEX_OUT_OF_RANGE: return "index out of range";
    case TI_ERR_VALUE_OUT_OF_RANGE: return "value out of range";
    case TI_ERR_INVALID_VALUE:     return "invalid value";
    case TI_ERR_KEY_NOT_FOUND:     return "key not found";
    case TI_ERR_LIMIT_EXCEEDED:    return "limit exceeded";
    case TI_ERR_UNDEFINED:         return "undefined name";
    case TI_ERR_DIV_ZERO:          return "division by zero";
    case TI_ERR_INTERNAL:          return "internal error";
    case TI_ERR_RUNTIME:           return "runtime error";
    case TI_ERR_TIMEOUT:           return "timeout";
    case TI_ERR_READ_ONLY:         return "read-only";
    case TI_ERR_SYNTAX:            return "syntax error";
    default:                       return "unknown error";
    }
}
