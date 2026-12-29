#include "include/ti_build_parser.h"
#include "include/ti_type_ast.h"
#include "include/ti_build_lexer.h"
#include "include/ti_build_token.h"
#include "include/tracked_memory.h"
#include "TienInterpreter.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------- Static Function Prototypes -------------------- */

static int token_type_to_op(parser_t *parser, int token_type);
static type_spec_t parser_parse_type(parser_t *parser);
static int parser_hex_digit(char c);
static char *parser_take_identifier(parser_t *parser);
static void parser_eat(parser_t *parser, int expected_type);
static void parser_eat_word(parser_t *parser, const char *word);
static ast_t *parser_parse_statement(parser_t *parser);
static ast_t *parser_parse_statements(parser_t *parser);
static ast_t *parser_parse_main_program(parser_t *parser);
static ast_t *parser_parse_definition(parser_t *parser);
static ast_t *parser_parse_param(parser_t *parser);
static ast_t *parser_parse_function_definition(parser_t *parser, type_spec_t type, char *name);
static ast_t *parser_parse_variable_definition(parser_t *parser, type_spec_t type, char *name);
static ast_t *parser_parse_variable_declaration(parser_t *parser, type_spec_t type, char *name);
static val_type_t parser_parse_list_element_type(parser_t *parser);
static ast_t *parser_parse_list_literal(parser_t *parser);
static ast_t *parser_parse_assignment(parser_t *parser, ast_t *target);
static ast_t *parser_parse_assignment_expr(parser_t *parser, ast_t *target);
static bool parser_is_update_token(int token_type);
static ast_t *parser_parse_for_statement(parser_t *parser);
static ast_t *parser_parse_try_statement(parser_t *parser);
static void *parser_check_alloc(parser_t *parser, void *ptr);
static void parser_parse_args(parser_t *parser, ast_t ***args, int *arg_count);
static ast_t *parser_parse_function_call(parser_t *parser, char *func_name);
static ast_t *parser_parse_member_access(parser_t *parser, ast_t *node);
static ast_t *parser_parse_while_statement(parser_t *parser);
static ast_t *parser_parse_if_statement(parser_t *parser);
static ast_t *parser_parse_return_statement(parser_t *parser);
static ast_t *parser_parse_break_statement(parser_t *parser);
static ast_t *parser_parse_continue_statement(parser_t *parser);
static ast_t *parser_parse_import_statement(parser_t *parser);
static ast_t *parser_parse_expr(parser_t *parser);
static ast_t *parser_parse_comparison(parser_t *parser);
static ast_t *parser_parse_bit_or(parser_t *parser);
static ast_t *parser_parse_bit_xor(parser_t *parser);
static ast_t *parser_parse_bit_and(parser_t *parser);
static ast_t *parser_parse_shift(parser_t *parser);
static ast_t *parser_parse_additive(parser_t *parser);
static ast_t *parser_parse_term(parser_t *parser);
static ast_t *parser_parse_primary(parser_t *parser);

/* -------------------- Static Functions -------------------- */

/**
 * @brief Convert token type to binary operator enum.
 * @param token_type Token type enum value.
 * @return Corresponding binary operator enum value.
 */
static int token_type_to_op(parser_t *parser, int token_type)
{
    switch (token_type) {
    case TOKEN_PLUS:        return OP_ADD;
    case TOKEN_MINUS:       return OP_SUB;
    case TOKEN_STAR:        return OP_MUL;
    case TOKEN_PERCENT:     return OP_MOD;
    case TOKEN_SLASH:       return OP_DIV;
    case TOKEN_DEQUALS:     return OP_DEQ;
    case TOKEN_NOT_EQUALS:  return OP_NEQ;
    case TOKEN_LT:          return OP_LT;
    case TOKEN_GT:          return OP_GT;
    case TOKEN_LTE:         return OP_LTE;
    case TOKEN_GTE:         return OP_GTE;
    case TOKEN_LOGIC_AND:   return OP_LOGICAL_AND;
    case TOKEN_LOGIC_OR:    return OP_LOGICAL_OR;
    case TOKEN_AND:         return OP_BIT_AND;
    case TOKEN_OR:          return OP_BIT_OR;
    case TOKEN_XOR:         return OP_BIT_XOR;
    case TOKEN_SHL:         return OP_SHL;
    case TOKEN_SHR:         return OP_SHR;
    default:
        ti_log("[Parser Error] Unknown operator token %s at " TI_BUILD_AT_FMT "\n",
               token_to_str(token_type), TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        ti_log_line(parser->lexer->line);
        lexer_abort(parser->lexer);
        return -1;
    }
}

 /**
* @brief Convert one hex digit character to its value.
* @param c Character already validated by the lexer as a hex digit.
* @return Value 0..15.
*/
static int parser_hex_digit(char c)
{
  if (c >= '0' && c <= '9') {
      return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
      return c - 'a' + 10;
  }
  return c - 'A' + 10;
}
    
/**
 * @brief Parse a type specifier: a type keyword, or 'list <elem_type>' for lists.
 * @param parser Pointer to parser.
 * @return The parsed type (element_type is VAL_NULL unless the type is VAL_LIST).
 */
/* <type> | list <elem_type> */
static type_spec_t parser_parse_type(parser_t *parser)
{
    type_spec_t spec = { VAL_NULL, VAL_NULL };

    /* Map the keyword to its value type */
    switch (parser->current_token->type) {
    case TOKEN_KW_INT:    spec.type = VAL_INT;    break;
    case TOKEN_KW_LONG:   spec.type = VAL_LONG;   break;
    case TOKEN_KW_FLOAT:  spec.type = VAL_FLOAT;  break;
    case TOKEN_KW_STRING: spec.type = VAL_STRING; break;
    case TOKEN_KW_BOOL:   spec.type = VAL_BOOL;   break;
    case TOKEN_KW_VOID:   spec.type = VAL_VOID;   break;
    case TOKEN_KW_DICT:   spec.type = VAL_DICT;   break;
    case TOKEN_KW_LIST:   spec.type = VAL_LIST;   break;
    case TOKEN_KW_BYTES:  spec.type = VAL_BYTES;  break;
    case TOKEN_KW_HANDLE: spec.type = VAL_HANDLE; break;
    case TOKEN_KW_FUNC:   spec.type = VAL_FUNC;   break;
    default:
        ti_log("[Parser Error] Unexpected type %s, at " TI_BUILD_AT_FMT "\n",
               token_to_str(parser->current_token->type), TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        ti_log_line(parser->lexer->line);
        lexer_abort(parser->lexer);
        return spec;
    }
    parser_eat(parser, parser->current_token->type); // Eat <type>

    /* 'list' carries its element type as a second keyword */
    if (spec.type == VAL_LIST) {
        spec.element_type = parser_parse_list_element_type(parser);
    }
    return spec;
}

/**
 * @brief Consume an identifier token and take ownership of its name string.
 * @param parser Pointer to parser.
 * @return The identifier name (owned by the caller, normally handed to an AST node).
 */
static char *parser_take_identifier(parser_t *parser)
{
    /* Move the string out of the token so parser_eat does not free it */
    char *name = parser->current_token->value;
    parser->current_token->value = NULL;
    parser_eat(parser, TOKEN_ID); // Eat <identifier>
    return name;
}

/**
 * @brief Parse a single typed function parameter.
 * @param parser Pointer to parser.
 * @return AST parameter node.
 */
/* <type> <param_name> */
static ast_t *parser_parse_param(parser_t *parser)
{
    type_spec_t type = parser_parse_type(parser);

    /* A parameter must hold a value, so void is rejected */
    if (type.type == VAL_VOID) {
        ti_log("[Parser Error] Parameter cannot have type void, at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        ti_log_line(parser->lexer->line);
        lexer_abort(parser->lexer);
    }
    char *param_name = parser_take_identifier(parser);

    /* Construct AST parameter node */
    ast_t *param_node = ast_init(parser->alloc_list, AST_PARAM, parser->lexer->line_num);
    param_node->value.param.param_type = type.type;
    param_node->value.param.element_type = type.element_type;
    param_node->value.param.param_name = param_name;
    return param_node;
}

/**
 * @brief Parse the rest of a function definition after '<return_type> <func_name>'.
 * @param parser Pointer to parser (current token is '(').
 * @param type Declared return type.
 * @param name Function name (ownership passes to the AST node).
 * @return AST function definition node.
 */
/* (<type> param1, <type> param2, ...) { <compound> } */
static ast_t *parser_parse_function_definition(parser_t *parser, type_spec_t type, char *name)
{
    parser_eat(parser, TOKEN_LPAREN); // Eat '('
    ast_t **params = NULL;
    int param_count = 0;

    /* Parse parameter list: <type> param1, <type> param2, ... */
    if (parser->current_token->type != TOKEN_RPAREN) {
        params = tracked_calloc(parser->alloc_list, 1, sizeof(struct AST_STRUCT *));
        ast_t *param_node = parser_parse_param(parser);
        params[param_count] = param_node;
        param_count++;

        while (parser->current_token->type == TOKEN_COMMA) {
            parser_eat(parser, TOKEN_COMMA); // Eat ','
            params = tracked_realloc(parser->alloc_list, params, (param_count + 1) * sizeof(struct AST_STRUCT *));
            ast_t *next_param_node = parser_parse_param(parser);
            params[param_count] = next_param_node;
            param_count++;
        }
    }
    parser_eat(parser, TOKEN_RPAREN); // Eat ')'

    /* Parse function body compound block */
    ast_t *statements = parser_parse_statements(parser); // Parse '{' ... '}' compound body

    /* Construct AST function definition node */
    ast_t *func_def_node = ast_init(parser->alloc_list, AST_FUNCTION_DEFINITION, parser->lexer->line_num);
    func_def_node->value.function_definition.return_type = type.type;
    func_def_node->value.function_definition.return_element_type = type.element_type;
    func_def_node->value.function_definition.func_name = name;
    func_def_node->value.function_definition.param_count = param_count;
    func_def_node->value.function_definition.params = params;
    func_def_node->value.function_definition.body = statements;
    return func_def_node;
}

/**
 * @brief Parse a definition: '<type> <identifier>' followed by '(' (function), '[', '=' or ';' (variable).
 * @param parser Pointer to parser.
 * @return AST definition node.
 */
static ast_t *parser_parse_definition(parser_t *parser)
{
    /* The common prefix is parsed once, so no lookahead is needed to tell the two forms apart */
    type_spec_t type = parser_parse_type(parser);
    char *name = parser_take_identifier(parser);

    switch (parser->current_token->type) {
    case TOKEN_LPAREN:
        return parser_parse_function_definition(parser, type, name);
    case TOKEN_EQUALS:
    case TOKEN_LBRACKET: /* sized list declaration */
    case TOKEN_SEMI:     /* declaration without initializer */
        return parser_parse_variable_definition(parser, type, name);
    default:
        ti_log("[Parser Error] Unexpected token %s in definition at " TI_BUILD_AT_FMT "\n",
               token_to_str(parser->current_token->type), TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        ti_log_line(parser->lexer->line);
        lexer_abort(parser->lexer);
        return NULL;
    }
}

/**
 * @brief Consume expected token type or trigger fatal syntax error.
 * @param parser Parser instance.
 * @param expected_type Expected token type enum.
 */
static void parser_eat(parser_t *parser, int expected_type)
{
    /* Verify token matches expectation, advance lexer, and free consumed token */
    if ((int)parser->current_token->type == expected_type) {
        token_t *old_token = parser->current_token;
        parser->current_token = lexer_get_next_token(parser->lexer);
        if (old_token->value != NULL) {
            tracked_free(parser->alloc_list, old_token->value); // Free the value of old token
            old_token->value = NULL;
        }
        tracked_free(parser->alloc_list, old_token);
        old_token = NULL;
    } else {
        /* Format and log syntax error with offending source line */
        ti_log("[Parser Error] Unexpected token %s ('%s') at " TI_BUILD_AT_FMT "\n",
               token_to_str(parser->current_token->type),
               parser->current_token->value ? parser->current_token->value : "<eof>",
               TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        ti_log_line(parser->lexer->line);
        ti_log("Expected token %s, but received %s\n",
               token_to_str(expected_type),
               token_to_str(parser->current_token->type));
        lexer_abort(parser->lexer);
    }
}

/**
 * @brief Consume an identifier token whose text must be exactly @p word (a contextual word such as 'as').
 * @param parser Pointer to parser.
 * @param word Required identifier text.
 */
static void parser_eat_word(parser_t *parser, const char *word)
{
    /* The word is not a keyword, so it arrives as TOKEN_ID and only its text is checked */
    if (parser->current_token->type == TOKEN_ID && strcmp(parser->current_token->value, word) == 0) {
        parser_eat(parser, TOKEN_ID); // Eat <word>
        return;
    }

    /* Any other token: report the word that was expected */
    ti_log("[Parser Error] Unexpected token %s ('%s') at " TI_BUILD_AT_FMT "\n",
           token_to_str(parser->current_token->type),
           parser->current_token->value ? parser->current_token->value : "<eof>",
           TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
    ti_log_line(parser->lexer->line);
    ti_log("Expected '%s', but received %s\n", word, token_to_str(parser->current_token->type));
    lexer_abort(parser->lexer);
}

/**
 * @brief Parse a single statement.
 * @param parser Pointer to parser.
 * @return AST node for parsed statement.
 */
static ast_t *parser_parse_statement(parser_t *parser)
{
    switch (parser->current_token->type) {
    case TOKEN_KW_INT:
    case TOKEN_KW_LONG:
    case TOKEN_KW_FLOAT:
    case TOKEN_KW_STRING:
    case TOKEN_KW_BOOL:
    case TOKEN_KW_VOID:
    case TOKEN_KW_DICT:
    case TOKEN_KW_LIST:
    case TOKEN_KW_BYTES:
    case TOKEN_KW_HANDLE:
    case TOKEN_KW_FUNC:
        return parser_parse_definition(parser);
    case TOKEN_ID: {
        /* Parse expression starting with identifier; distinguish assignment from call */
        ast_t *expr = parser_parse_expr(parser);
        if (parser_is_update_token(parser->current_token->type)) {
            return parser_parse_assignment(parser, expr);
        }
        /* Consume terminating semicolon for expression statement */
        parser_eat(parser, TOKEN_SEMI);
        return expr;
    }
    case TOKEN_KW_FOR:
        return parser_parse_for_statement(parser);
    case TOKEN_KW_WHILE:
        return parser_parse_while_statement(parser);
    case TOKEN_KW_IF:
        return parser_parse_if_statement(parser);
    case TOKEN_KW_RETURN:
        return parser_parse_return_statement(parser);
    case TOKEN_KW_BREAK:
        return parser_parse_break_statement(parser);
    case TOKEN_KW_CONTINUE:
        return parser_parse_continue_statement(parser);
    case TOKEN_KW_IMPORT:
        return parser_parse_import_statement(parser);
    case TOKEN_KW_TRY:
        return parser_parse_try_statement(parser);
    default:
        ti_log("[Parser Error] Unexpected statement starting with %s ('%s') at " TI_BUILD_AT_FMT "\n",
               token_to_str(parser->current_token->type),
               parser->current_token->value ? parser->current_token->value : "",
               TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        ti_log_line(parser->lexer->line);
        lexer_abort(parser->lexer);
        return NULL;
    }
}

/**
 * @brief Parse a compound block of statements enclosed in braces { ... }.
 * @param parser Pointer to parser.
 * @return AST compound node.
 */
static ast_t *parser_parse_statements(parser_t *parser)
{
    /* Consume opening brace and initialize compound statement node */
    parser_eat(parser, TOKEN_LBRACE);
    ast_t *compound = ast_init(parser->alloc_list, AST_COMPOUND, parser->lexer->line_num);
    compound->value.compound.statements = NULL;
    compound->value.compound.statement_count = 0;

    /* Parse statements sequentially until closing brace */
    while (parser->current_token->type != TOKEN_RBRACE) {
        ast_t *statement = parser_parse_statement(parser);
        int count = compound->value.compound.statement_count;
        if (compound->value.compound.statements == NULL) {
            compound->value.compound.statements = tracked_calloc(parser->alloc_list, 1, sizeof(struct AST_STRUCT *));
        } else {
            compound->value.compound.statements = tracked_realloc(
                parser->alloc_list,
                compound->value.compound.statements,
                (count + 1) * sizeof(struct AST_STRUCT *)
            );
        }
        compound->value.compound.statements[count] = statement;
        compound->value.compound.statement_count += 1;
    }
    parser_eat(parser, TOKEN_RBRACE);
    return compound;
}

/**
 * @brief Parse top-level program statements until EOF.
 * @param parser Pointer to parser.
 * @return Root compound AST node.
 */
static ast_t *parser_parse_main_program(parser_t *parser)
{
    /* Initialize root compound container for the program */
    ast_t *compound = ast_init(parser->alloc_list, AST_COMPOUND, parser->lexer->line_num);
    compound->value.compound.statements = NULL;
    compound->value.compound.statement_count = 0;

    /* Parse top-level statements until end of input stream */
    while (parser->current_token->type != TOKEN_EOF) {
        ast_t *statement = parser_parse_statement(parser);
        int count = compound->value.compound.statement_count;
        if (compound->value.compound.statements == NULL) {
            compound->value.compound.statements = tracked_calloc(parser->alloc_list, 1, sizeof(struct AST_STRUCT *));
        } else {
            compound->value.compound.statements = tracked_realloc(
                parser->alloc_list,
                compound->value.compound.statements,
                (count + 1) * sizeof(struct AST_STRUCT *)
            );
        }
        compound->value.compound.statements[count] = statement;
        compound->value.compound.statement_count += 1;
    }
    return compound;
}

/**
 * @brief Parse logical expressions (||, &&).
 * @param parser Pointer to parser.
 * @return AST expression node.
 */
static ast_t *parser_parse_expr(parser_t *parser)
{
    /* Parse higher precedence comparison expression first */
    ast_t *left = parser_parse_comparison(parser);

    /* Left-associatively chain logical AND/OR operations */
    while (parser->current_token->type == TOKEN_LOGIC_AND ||
           parser->current_token->type == TOKEN_LOGIC_OR) {
        int op = parser->current_token->type;
        parser_eat(parser, op);
        ast_t *right = parser_parse_comparison(parser);
        ast_t *binary_node = ast_init(parser->alloc_list, AST_BINARY_EXPR, parser->lexer->line_num);
        binary_node->value.binary_expr.op = token_type_to_op(parser, op);
        binary_node->value.binary_expr.left = left;
        binary_node->value.binary_expr.right = right;
        left = binary_node;
    }
    return left;
}

/**
 * @brief Parse one left-associative binary level: operand (op operand)*.
 * @param parser Pointer to parser.
 * @param token_a First operator token accepted at this level.
 * @param token_b Second operator token accepted at this level (or -1).
 * @param next Parser function for the next higher precedence level.
 * @return AST expression node.
 */
static ast_t *parser_parse_binary_level(parser_t *parser, int token_a, int token_b,
                                        ast_t *(*next)(parser_t *))
{
    ast_t *left = next(parser);

    while ((int)parser->current_token->type == token_a || (int)parser->current_token->type == token_b) {
        int op = parser->current_token->type;
        parser_eat(parser, op);
        ast_t *right = next(parser);
        ast_t *binary_node = ast_init(parser->alloc_list, AST_BINARY_EXPR, parser->lexer->line_num);
        binary_node->value.binary_expr.op = token_type_to_op(parser, op);
        binary_node->value.binary_expr.left = left;
        binary_node->value.binary_expr.right = right;
        left = binary_node;
    }
    return left;
}

/**
 * @brief Parse bitwise OR expressions (|), lower than ^ and &, higher than comparison.
 * @param parser Pointer to parser.
 * @return AST expression node.
 */
static ast_t *parser_parse_bit_or(parser_t *parser)
{
    return parser_parse_binary_level(parser, TOKEN_OR, -1, parser_parse_bit_xor);
}

/**
 * @brief Parse bitwise XOR expressions (^).
 * @param parser Pointer to parser.
 * @return AST expression node.
 */
static ast_t *parser_parse_bit_xor(parser_t *parser)
{
    return parser_parse_binary_level(parser, TOKEN_XOR, -1, parser_parse_bit_and);
}

/**
 * @brief Parse bitwise AND expressions (&).
 * @param parser Pointer to parser.
 * @return AST expression node.
 */
static ast_t *parser_parse_bit_and(parser_t *parser)
{
    return parser_parse_binary_level(parser, TOKEN_AND, -1, parser_parse_shift);
}

/**
 * @brief Parse shift expressions (<<, >>), lower than additive.
 * @param parser Pointer to parser.
 * @return AST expression node.
 */
static ast_t *parser_parse_shift(parser_t *parser)
{
    return parser_parse_binary_level(parser, TOKEN_SHL, TOKEN_SHR, parser_parse_additive);
}

/**
 * @brief Parse comparison expressions (==, !=, <, <=, >, >=).
 * @param parser Pointer to parser.
 * @return AST expression node.
 */
static ast_t *parser_parse_comparison(parser_t *parser)
{
    /* Parse higher precedence bitwise expression first (so "x & 0x80 == 0x80" means "(x & 0x80) == 0x80") */
    ast_t *left = parser_parse_bit_or(parser);

    /* Left-associatively chain comparison operations */
    while (parser->current_token->type == TOKEN_DEQUALS ||
           parser->current_token->type == TOKEN_NOT_EQUALS ||
           parser->current_token->type == TOKEN_LT ||
           parser->current_token->type == TOKEN_LTE ||
           parser->current_token->type == TOKEN_GT ||
           parser->current_token->type == TOKEN_GTE) {
        int op = parser->current_token->type;
        parser_eat(parser, op);
        ast_t *right = parser_parse_bit_or(parser);
        ast_t *binary_node = ast_init(parser->alloc_list, AST_BINARY_EXPR, parser->lexer->line_num);
        binary_node->value.binary_expr.op = token_type_to_op(parser, op);
        binary_node->value.binary_expr.left = left;
        binary_node->value.binary_expr.right = right;
        left = binary_node;
    }
    return left;
}

/**
 * @brief Parse additive expressions (+, -).
 * @param parser Pointer to parser.
 * @return AST expression node.
 */
static ast_t *parser_parse_additive(parser_t *parser)
{
    /* Parse higher precedence multiplicative term first */
    ast_t *left = parser_parse_term(parser);

    /* Left-associatively chain addition and subtraction operations */
    while (parser->current_token->type == TOKEN_PLUS ||
           parser->current_token->type == TOKEN_MINUS) {
        int op = parser->current_token->type;
        parser_eat(parser, op);
        ast_t *right = parser_parse_term(parser);
        ast_t *binary_node = ast_init(parser->alloc_list, AST_BINARY_EXPR, parser->lexer->line_num);
        binary_node->value.binary_expr.op = token_type_to_op(parser, op);
        binary_node->value.binary_expr.left = left;
        binary_node->value.binary_expr.right = right;
        left = binary_node;
    }
    return left;
}

/**
 * @brief Parse multiplicative expressions (*, /, %).
 * @param parser Pointer to parser.
 * @return AST expression node.
 */
static ast_t *parser_parse_term(parser_t *parser)
{
    /* Parse highest precedence primary atom first */
    ast_t *left = parser_parse_primary(parser);

    /* Left-associatively chain multiplication, division and remainder operations (same precedence, as in C) */
    while (parser->current_token->type == TOKEN_STAR ||
           parser->current_token->type == TOKEN_SLASH ||
           parser->current_token->type == TOKEN_PERCENT) {
        int op = parser->current_token->type;
        parser_eat(parser, op);
        ast_t *right = parser_parse_primary(parser);
        ast_t *binary_node = ast_init(parser->alloc_list, AST_BINARY_EXPR, parser->lexer->line_num);
        binary_node->value.binary_expr.op = token_type_to_op(parser, op);
        binary_node->value.binary_expr.left = left;
        binary_node->value.binary_expr.right = right;
        left = binary_node;
    }
    return left;
}

/**
 * @brief Parse primary expressions (literals, identifiers, groupings, function calls).
 * @param parser Pointer to parser.
 * @return AST expression node.
 */
static ast_t *parser_parse_primary(parser_t *parser)
{
    switch (parser->current_token->type) {
    case TOKEN_INT: {
        /* Parse integer literal and convert string representation to integer value */
        ast_t *int_node = ast_init(parser->alloc_list, AST_INT_LITERAL, parser->lexer->line_num);
        const char *text = parser->current_token->value;
        if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
            /* Hex literal (lexer limits it to 8 digits): wraps like C, so 0xFFFFFFFF is -1 */
            int_node->value.int_value = (int)(uint32_t)strtoul(text + 2, NULL, 16);
        } else {
            /* Decimal literal: always positive here (a '-' before it is a unary operator applied later),
             * so it must fit 0..the largest ti_long_t; past 64 bits strtoll saturates and sets ERANGE */
            errno = 0;
            long long value = strtoll(text, NULL, 10);
            if (errno == ERANGE || (ti_long_t)value != value) { // If long is not enabled, (ti_long_t)value will be int_32 != long litteral
                ti_log("[Parser Error] Integer literal %s does not fit %s at " TI_BUILD_AT_FMT "\n",
                       text, TI_ENABLE_LONG ? "a long" : "an int", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
                ti_log_line(parser->lexer->line);
                lexer_abort(parser->lexer);
            }
            if (value > INT_MAX) {
                /* Too big for an int: the literal is a long */
                int_node->type = AST_LONG_LITERAL;
                int_node->value.long_value = (ti_long_t)value;
            } else {
                int_node->value.int_value = (int)value;
            }
        }
        parser_eat(parser, TOKEN_INT);
        return int_node;
    }
    case TOKEN_FLOAT: {
        /* Parse floating-point literal and convert string representation to double */
        ast_t *float_node = ast_init(parser->alloc_list, AST_FLOAT_LITERAL, parser->lexer->line_num);
        float_node->value.float_value = atof(parser->current_token->value);
        parser_eat(parser, TOKEN_FLOAT);
        return float_node;
    }
    case TOKEN_STRING: {
        /* Parse string literal; transfer ownership of allocated string buffer to AST */
        ast_t *string_node = ast_init(parser->alloc_list, AST_STRING_LITERAL, parser->lexer->line_num);
        string_node->value.string_value = parser->current_token->value;
        parser->current_token->value = NULL; // Change the owner to ast instead of token
        parser_eat(parser, TOKEN_STRING);
        return string_node;
    }
    case TOKEN_BOOL: {
        /* Parse boolean literal (true/false) */
        ast_t *bool_node = ast_init(parser->alloc_list, AST_BOOLEAN, parser->lexer->line_num);
        if (strcmp(parser->current_token->value, "true") == 0 || 
            strcmp(parser->current_token->value, "1") == 0) {
            bool_node->value.bool_value = 1;
        } else {
            bool_node->value.bool_value = 0;
        } 
        parser_eat(parser, TOKEN_BOOL);
        return bool_node;
    }
    case TOKEN_KW_NULL: {
        /* Parse null literal: a leaf with no payload */
        ast_t *null_node = ast_init(parser->alloc_list, AST_NULL, parser->lexer->line_num);
        parser_eat(parser, TOKEN_KW_NULL);
        return null_node;
    }
    case TOKEN_NOT:
    case TOKEN_TILDE:
    case TOKEN_PLUS:
    case TOKEN_MINUS: {
        /* Parse unary prefix operator (!, ~, +, -) and recursively evaluate primary operand */
        int token_type = parser->current_token->type;
        parser_eat(parser, token_type);

        ast_t *unary_node = ast_init(parser->alloc_list, AST_UNARY_EXPR, parser->lexer->line_num);
        if (token_type == TOKEN_NOT) {
            unary_node->value.unary_expr.op = OP_NOT;
        } else if (token_type == TOKEN_TILDE) {
            unary_node->value.unary_expr.op = OP_BNOT;
        } else if (token_type == TOKEN_PLUS) {
            unary_node->value.unary_expr.op = OP_POS;
        } else if (token_type == TOKEN_MINUS) {
            unary_node->value.unary_expr.op = OP_NEG;
        }

        unary_node->value.unary_expr.operand = parser_parse_primary(parser);
        return unary_node;
    }    
    case TOKEN_ID: {
        /* Disambiguate identifier reference between function call, array index, or variable */
        char *id_name = parser->current_token->value;
        parser->current_token->value = NULL; // Change the owner to ast instead of token
        parser_eat(parser, TOKEN_ID);

        ast_t *node = NULL;
        if (parser->current_token->type == TOKEN_LPAREN) {
            /* Function call: id(...) */
            node = parser_parse_function_call(parser, id_name);
        } else {
            /* Simple identifier variable reference */
            node = ast_init(parser->alloc_list, AST_IDENTIFIER, parser->lexer->line_num);
            node->value.identifier = id_name;
        }

        /* Subscripts of the node just parsed, each applied to the result of the previous: s[0], s[0]["k"], f()[1] */
        while (parser->current_token->type == TOKEN_LBRACKET) {
            parser_eat(parser, TOKEN_LBRACKET);
            ast_t *index_expr = parser_parse_expr(parser);
            parser_eat(parser, TOKEN_RBRACKET);
            ast_t *access = ast_init(parser->alloc_list, AST_ARRAY_ACCESS, parser->lexer->line_num);
            access->value.array_access.object = node;
            access->value.array_access.index_expr = index_expr;
            node = access;
        }

        /* Members of the node just parsed: dev.read(), f().info(), arr[0].baud */
        if (parser->current_token->type == TOKEN_DOT) {
            node = parser_parse_member_access(parser, node);
        }
        return node;
    }
    case TOKEN_LBRACE: {
        /* Parse Dictionary Literal: { "key": value, ... } */
        parser_eat(parser, TOKEN_LBRACE); // Eat '{'
        
        char **keys = NULL;
        ast_t **values = NULL;
        int pair_count = 0;
        
        /* Loop until we hit the closing brace */
        while (parser->current_token->type != TOKEN_RBRACE) {
            /* 1. Strict Validation: Key MUST be a string literal */
            if (parser->current_token->type != TOKEN_STRING) {
                ti_log("[Parser Error] Dictionary key must be a string literal at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
                ti_log_line(parser->lexer->line);
                lexer_abort(parser->lexer);
            }
            
            /* Extract string and transfer ownership to AST */
            char *key_str = parser->current_token->value;
            parser->current_token->value = NULL;
            parser_eat(parser, TOKEN_STRING);
            
            /* 2. Strict Validation: Expect Colon ':' */
            if (parser->current_token->type != TOKEN_COLON) {
                ti_log("[Parser Error] Expected ':' after dictionary key at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
                ti_log_line(parser->lexer->line);
                lexer_abort(parser->lexer);
            }
            parser_eat(parser, TOKEN_COLON);
            
            /* 3. Allow complex expression instead of only litteral value*/
            /* Parse the expresion value into an AST node */
            ast_t *val_node = parser_parse_expr(parser);
            
            /* 4. Store the pair dynamically */
            keys = tracked_realloc(parser->alloc_list, keys, (pair_count + 1) * sizeof(char *));
            values = tracked_realloc(parser->alloc_list, values, (pair_count + 1) * sizeof(ast_t *));
            keys[pair_count] = key_str;
            values[pair_count] = val_node;
            pair_count++;
            
            /* Handle optional comma separator */
            if (parser->current_token->type == TOKEN_COMMA) {
                parser_eat(parser, TOKEN_COMMA);
            } else if (parser->current_token->type != TOKEN_RBRACE) {
                /* If not a comma and not a right brace, it's a syntax error */
                ti_log("[Parser Error] Expected ',' or '}' in dictionary literal at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
                ti_log_line(parser->lexer->line);
                lexer_abort(parser->lexer);
            }
        }
        parser_eat(parser, TOKEN_RBRACE); // Eat '}'
        
        /* Construct and return the AST_DICT_LITERAL node */
        ast_t *dict_node = ast_init(parser->alloc_list, AST_DICT_LITERAL, parser->lexer->line_num);
        dict_node->value.dict_literal.keys = keys;
        dict_node->value.dict_literal.values = values;
        dict_node->value.dict_literal.pair_count = pair_count;
        return dict_node;
    }
    case TOKEN_LBRACKET:
        /* List literal: [expr, expr, ...] */
        return parser_parse_list_literal(parser);
    case TOKEN_BYTES:
    {
        /* The lexer guarantees an even number of valid hex digits */
        const char *hex = parser->current_token->value; // "1A024A..."
        int length = (int)(strlen(hex) / 2);
        if (length > TI_MAX_BYTES_LEN) {
          ti_log("[Parser Error] Bytes literal exceeds %d bytes at " TI_BUILD_AT_FMT "\n", TI_MAX_BYTES_LEN, TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
          ti_log_line(parser->lexer->line);
          lexer_abort(parser->lexer);
        }

        ast_t *bytes_node = ast_init(parser->alloc_list, AST_BYTES_LITERAL, parser->lexer->line_num);
        bytes_node->value.bytes_literal.length = length;
        bytes_node->value.bytes_literal.data = NULL;

        /* Decode 2 digits per bytes: high nibble first */
        if (length > 0)
        {
            /* Allocate length bytes of data */
            uint8_t *data = tracked_calloc(parser->alloc_list, length, sizeof(uint8_t));
            for (int i = 0; i < length; i++)
            {
                /* Combine high nibble and low nibble into a single byte */
                data[i] = (uint8_t)((parser_hex_digit(hex[2 * i]) << 4) | parser_hex_digit(hex[2 * i + 1]));
            }
            bytes_node->value.bytes_literal.data = data;
        }
        parser_eat(parser,TOKEN_BYTES); // Eat the literal (frees the token's hex string)
        return bytes_node;
    }
    case TOKEN_LPAREN: {
        /* Parenthesized grouped subexpression (expr) */
        parser_eat(parser, TOKEN_LPAREN);
        ast_t *expr = parser_parse_expr(parser);
        parser_eat(parser, TOKEN_RPAREN);
        return expr;
    }
    default:
        ti_log("[Parser Error] Unexpected token %s ('%s') in expression at " TI_BUILD_AT_FMT "\n",
               token_to_str(parser->current_token->type),
               parser->current_token->value ? parser->current_token->value : "",
               TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        ti_log_line(parser->lexer->line);
        lexer_abort(parser->lexer);
        return NULL;
    }
}

/**
 * @brief Parse the element type keyword that follows 'list' in a type specifier.
 * @param parser Pointer to parser.
 * @return Element value type (VAL_INT, VAL_FLOAT, VAL_STRING or VAL_BOOL).
 */
/* list <elem_type> */
static val_type_t parser_parse_list_element_type(parser_t *parser)
{
    val_type_t element_type = VAL_NULL;
    switch (parser->current_token->type) {
    case TOKEN_KW_INT:    element_type = VAL_INT;    break;
    case TOKEN_KW_FLOAT:  element_type = VAL_FLOAT;  break;
    case TOKEN_KW_STRING: element_type = VAL_STRING; break;
    case TOKEN_KW_BOOL:   element_type = VAL_BOOL;   break;
    case TOKEN_KW_LIST:   element_type = VAL_LIST;   break;
    case TOKEN_KW_DICT:   element_type = VAL_DICT;   break;
    default:
        /* Containers are rejected as elements: refcounting cannot reclaim reference cycles */
        ti_log("[Parser Error] Expect list element type , but got %s at " TI_BUILD_AT_FMT "\n",
               token_to_str(parser->current_token->type), TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        ti_log_line(parser->lexer->line);
        lexer_abort(parser->lexer);
        return VAL_NULL;
    }
    parser_eat(parser, parser->current_token->type); // Eat <elem_type>
    return element_type;
}

/**
 * @brief Parse a list literal: [expr, expr, ...] (empty list and trailing comma allowed).
 * @param parser Pointer to parser.
 * @return AST list literal node.
 */
/* [<expr>, <expr>, ...] */
static ast_t *parser_parse_list_literal(parser_t *parser)
{
    /* Record the opening line so runtime errors point at the start of the literal */
    int line = parser->lexer->line_num;
    parser_eat(parser, TOKEN_LBRACKET); // Eat '['

    ast_t **elements = NULL;
    int element_count = 0;

    /* Parse comma-separated element expressions until the closing bracket */
    while (parser->current_token->type != TOKEN_RBRACKET) {
        /* Nested list literals are allowed: elements must be scalar or string */

        /* Reject literals that could never fit in a list at runtime */
        if (element_count >= TI_MAX_LIST_ITEMS) {
            ti_log("[Parser Error] List literal exceeds %d elements at " TI_BUILD_AT_FMT "\n", TI_MAX_LIST_ITEMS, TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
            ti_log_line(parser->lexer->line);
            lexer_abort(parser->lexer);
        }

        /* Elements are arbitrary expressions, evaluated and type-checked at runtime */
        ast_t *element_node = parser_parse_expr(parser);
        elements = tracked_realloc(parser->alloc_list, elements, (element_count + 1) * sizeof(ast_t *));
        elements[element_count] = element_node;
        element_count++;

        /* Handle comma separator (optional before the closing bracket) */
        if (parser->current_token->type == TOKEN_COMMA) {
            parser_eat(parser, TOKEN_COMMA);
        } else if (parser->current_token->type != TOKEN_RBRACKET) {
            ti_log("[Parser Error] Expected ',' or ']' in list literal at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
            ti_log_line(parser->lexer->line);
            lexer_abort(parser->lexer);
        }
    }
    parser_eat(parser, TOKEN_RBRACKET); // Eat ']'

    /* Construct AST list literal node */
    ast_t *list_node = ast_init(parser->alloc_list, AST_LIST_LITERAL, line);
    list_node->value.list_literal.elements = elements;
    list_node->value.list_literal.element_count = element_count;
    return list_node;
}

/**
 * @brief Parse the rest of a variable declaration after '<type> <name>': '[size]', '= expr' or nothing, no ';'.
 * Without an initializer the node's value is NULL and the runtime creates the type's default value.
 * @param parser Pointer to parser (current token is '[', '=' or ';').
 * @param type Declared type (with element type for lists).
 * @param name Variable name (ownership passes to the AST node).
 * @return AST variable definition node (value is NULL for a plain or sized declaration).
 */
/* [ '[' <expr> ']' | = <expr> ] */
static ast_t *parser_parse_variable_declaration(parser_t *parser, type_spec_t type, char *name)
{
    ast_t *value = NULL;
    ast_t *size = NULL;

    if (parser->current_token->type == TOKEN_LBRACKET) {
        /* Sized declaration: only a list has an element count */
        if (type.type != VAL_LIST) {
            ti_log("[Parser Error] Only a list can be declared with a size ('%s') at " TI_BUILD_AT_FMT "\n",
                   name, TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
            ti_log_line(parser->lexer->line);
            lexer_abort(parser->lexer);
        }

        /* Element count expression, checked by the runtime; ';' is left for the caller, so '= ...' after it is an error */
        parser_eat(parser, TOKEN_LBRACKET); // Eat '['
        size = parser_parse_expr(parser);
        parser_eat(parser, TOKEN_RBRACKET); // Eat ']'
    } else if (parser->current_token->type != TOKEN_SEMI) {
        /* Definition: parse assignment operator and initialization expression */
        parser_eat(parser, TOKEN_EQUALS); // Eat '='
        value = parser_parse_expr(parser);

        /* A list literal takes its element type from the declaration (needed for empty lists) */
        if (type.type == VAL_LIST && value->type == AST_LIST_LITERAL) {
            value->value.list_literal.element_type = type.element_type;
        }
    }

    /* Construct AST variable definition node */
    ast_t *var_def_node = ast_init(parser->alloc_list, AST_VARIABLE_DEFINITION, parser->lexer->line_num);
    var_def_node->value.variable_definition.variable_type = type.type;
    var_def_node->value.variable_definition.element_type = type.element_type;
    var_def_node->value.variable_definition.variable_name = name;
    var_def_node->value.variable_definition.value = value;
    var_def_node->value.variable_definition.size = size;
    return var_def_node;
}

/**
 * @brief Parse while loop statement: while (condition) { body }.
 * @param parser Pointer to parser.
 * @return AST while node.
 */
/* while (<condition>) { <compound> } */
static ast_t *parser_parse_while_statement(parser_t *parser)
{
    /* Consume 'while' keyword and condition enclosed in parentheses */
    parser_eat(parser, TOKEN_KW_WHILE); // Eat 'while'
    parser_eat(parser, TOKEN_LPAREN);   // Eat '('
    ast_t *condition = parser_parse_expr(parser);
    parser_eat(parser, TOKEN_RPAREN);   // Eat ')'

    /* Parse loop body statements */
    ast_t *body = parser_parse_statements(parser);
    ast_t *while_node = ast_init(parser->alloc_list, AST_WHILE_STATEMENT, parser->lexer->line_num);
    while_node->value.while_statement.condition = condition;
    while_node->value.while_statement.body = body;
    return while_node;
}

/**
 * @brief Parse if/else statement: if (condition) body [else body].
 * @param parser Pointer to parser.
 * @return AST if node.
 */
/* if (<condition>) <compound> [else <compound>] */
static ast_t *parser_parse_if_statement(parser_t *parser)
{
    /* Consume 'if' keyword and condition expression enclosed in parentheses */
    parser_eat(parser, TOKEN_KW_IF);   // Eat 'if'
    parser_eat(parser, TOKEN_LPAREN);  // Eat '('
    ast_t *condition = parser_parse_expr(parser);
    parser_eat(parser, TOKEN_RPAREN);  // Eat ')'

    /* Parse true branch body (either compound block or single statement) */
    ast_t *body = NULL;
    if (parser->current_token->type == TOKEN_LBRACE) {
        body = parser_parse_statements(parser);
    } else {
        body = parser_parse_statement(parser);
    }

    ast_t *if_node = ast_init(parser->alloc_list, AST_IF_STATEMENT, parser->lexer->line_num);
    if_node->value.if_statement.condition = condition;
    if_node->value.if_statement.body = body;
    if_node->value.if_statement.else_body = NULL;

    /* Parse optional 'else' branch if present */
    if (parser->current_token->type == TOKEN_KW_ELSE) {
        parser_eat(parser, TOKEN_KW_ELSE); // Eat 'else'
        if (parser->current_token->type == TOKEN_LBRACE) {
            if_node->value.if_statement.else_body = parser_parse_statements(parser);
        } else {
            if_node->value.if_statement.else_body = parser_parse_statement(parser);
        }
    }
    return if_node;
}

/**
 * @brief Abort the build when a parser allocation failed.
 * Everything allocated so far is on the alloc list, so ti_compile frees it after the abort.
 * @param parser Pointer to parser.
 * @param ptr Result of the allocation to check.
 * @return ptr itself (never NULL: on NULL the build is aborted and this does not return).
 */
static void *parser_check_alloc(parser_t *parser, void *ptr)
{
    if (ptr == NULL) {
        ti_log("[Parser Error] Out of memory at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        lexer_abort(parser->lexer); // Does not return
    }
    return ptr;
}

/**
 * @brief Parse a parenthesized argument list: (arg1, arg2, ...), shared by function and method calls.
 * @param parser Pointer to parser.
 * @param args Output: array of argument expression nodes (NULL when there are none).
 * @param arg_count Output: number of arguments parsed.
 */
/* (<arg1>, <arg2>, ...) */
static void parser_parse_args(parser_t *parser, ast_t ***args, int *arg_count)
{
    parser_eat(parser, TOKEN_LPAREN); // Eat '('
    *args = NULL;
    *arg_count = 0;

    /* Parse comma-separated argument expression list */
    if (parser->current_token->type != TOKEN_RPAREN) {
        *args = parser_check_alloc(parser, tracked_calloc(parser->alloc_list, 1, sizeof(struct AST_STRUCT *)));
        ast_t *arg_node = parser_parse_expr(parser);
        (*args)[*arg_count] = arg_node;
        (*arg_count)++;
    }
    while (parser->current_token->type == TOKEN_COMMA) {
        parser_eat(parser, TOKEN_COMMA); // Eat ','
        /* On failure the old array stays on the alloc list, so the abort still frees it */
        *args = parser_check_alloc(parser, tracked_realloc(parser->alloc_list, *args, (*arg_count + 1) * sizeof(struct AST_STRUCT *)));
        ast_t *arg_node = parser_parse_expr(parser);
        (*args)[*arg_count] = arg_node;
        (*arg_count)++;
    }
    parser_eat(parser, TOKEN_RPAREN); // Eat ')'
}

/**
 * @brief Parse function call expression: func(arg1, arg2, ...).
 * @param parser Pointer to parser.
 * @param func_name Name of function being called.
 * @return AST function call node.
 */
/* <func_name>(<arg1>, <arg2>, ...) */
static ast_t *parser_parse_function_call(parser_t *parser, char *func_name)
{
    ast_t **args = NULL;
    int arg_count = 0;
    parser_parse_args(parser, &args, &arg_count);

    /* Construct AST function call node */
    ast_t *func_call_node = ast_init(parser->alloc_list, AST_FUNCTION_CALL, parser->lexer->line_num);
    func_call_node->value.function_call.func_name = func_name;
    func_call_node->value.function_call.args = args;
    func_call_node->value.function_call.arg_count = arg_count;
    return func_call_node;
}

/**
 * @brief Parse the method calls and attribute accesses that follow an expression: node.m(...).attr...
 * Each member wraps the expression before it, so a.b().c becomes (a.b()).c.
 * @param parser Pointer to parser.
 * @param node Receiver expression already parsed (identifier, function call or array access).
 * @return node itself when no '.' follows, otherwise the outermost method call or attribute node.
 */
/* <node> { . <name>(<arg1>, <arg2>, ...) | . <name> } */
static ast_t *parser_parse_member_access(parser_t *parser, ast_t *node)
{
    while (parser->current_token->type == TOKEN_DOT) {
        parser_eat(parser, TOKEN_DOT); // Eat '.'

        /* The member name must follow the dot (rejects dev. and dev.5) */
        if (parser->current_token->type != TOKEN_ID) {
            ti_log("[Parser Error] Expected member name after '.' at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
            ti_log_line(parser->lexer->line);
            lexer_abort(parser->lexer);
        }
        char *name = parser->current_token->value;
        parser->current_token->value = NULL; // Change the owner to ast instead of token
        parser_eat(parser, TOKEN_ID);

        /* No '(' after the name: attribute access, read or (as an assignment target) written */
        if (parser->current_token->type != TOKEN_LPAREN) {
            ast_t *attr_node = parser_check_alloc(parser, ast_init(parser->alloc_list, AST_ATTRIBUTE, parser->lexer->line_num));
            attr_node->value.attribute.object = node;
            attr_node->value.attribute.name = name;
            node = attr_node;
            continue;
        }

        /* Method call: parse the written arguments (self is added at run time) */
        ast_t **args = NULL;
        int arg_count = 0;
        parser_parse_args(parser, &args, &arg_count); // Eat left parenthesis iniside funciton (

        /* Wrap the current expression as the receiver of this call */
        ast_t *call_node = parser_check_alloc(parser, ast_init(parser->alloc_list, AST_METHOD_CALL, parser->lexer->line_num));
        call_node->value.method_call.object = node;
        call_node->value.method_call.method = name;
        call_node->value.method_call.args = args;
        call_node->value.method_call.arg_count = arg_count;
        node = call_node;
    }
    return node;
}

/**
 * @brief Parse an assignment-like statement without the terminating semicolon.
 * 'target = e' is a plain assignment. 'target += e' (and -=, *=, /=) and 'target++' (and --) are
 * rewritten to 'target = target <op> e' (e is the literal 1 for ++ and --), so the evaluators
 * only ever see AST_ASSIGNMENT. The target is cloned because it is both the destination and the
 * left operand and each node must have exactly one owner.
 * @param parser Pointer to parser.
 * @param target Target AST node already parsed (identifier or array access).
 * @return AST assignment node.
 */
/* <target> (= | += | -= | *= | /= | %=) <expr>   |   <target> (++ | --) */
static ast_t *parser_parse_assignment_expr(parser_t *parser, ast_t *target)
{
    int token_type = parser->current_token->type;
    int line = parser->lexer->line_num;
    ast_t *value = NULL;

    if (token_type == TOKEN_EQUALS) {
        /* Plain assignment: the right-hand side is used as is */
        parser_eat(parser, TOKEN_EQUALS); // Eat '='
        value = parser_parse_expr(parser);
    } else {
        /* Map the operator token to the binary operator it stands for */
        int op = OP_ADD;
        switch (token_type) {
        case TOKEN_PLUS_EQUALS:
        case TOKEN_PLUS_PLUS:
            op = OP_ADD;
            break;
        case TOKEN_MINUS_EQUALS:
        case TOKEN_MINUS_MINUS:
            op = OP_SUB;
            break;
        case TOKEN_STAR_EQUALS:
            op = OP_MUL;
            break;
        case TOKEN_SLASH_EQUALS:
            op = OP_DIV;
            break;
        case TOKEN_PERCENT_EQUALS:
            op = OP_MOD;
            break;
        default:
            ti_log("[Parser Error] Unexpected token %s in assignment at " TI_BUILD_AT_FMT "\n",
                   token_to_str(token_type), TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
            ti_log_line(parser->lexer->line);
            lexer_abort(parser->lexer);
            return NULL;
        }
        parser_eat(parser, token_type); // Eat the operator token

        /* Right operand: the literal 1 for ++/--, otherwise the parsed expression */
        ast_t *right = NULL;
        if (token_type == TOKEN_PLUS_PLUS || token_type == TOKEN_MINUS_MINUS) {
            right = ast_init(parser->alloc_list, AST_INT_LITERAL, line);
            right->value.int_value = 1;
        } else {
            right = parser_parse_expr(parser);
        }

        /* The target is reused as the left operand, so it needs its own copy */
        ast_t *left = ast_clone(parser->alloc_list, target);
        if (left == NULL) {
            ti_log("[Parser Error] Unsupported target for compound assignment at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, line));
            ti_log_line(parser->lexer->line);
            lexer_abort(parser->lexer);
            return NULL;
        }

        value = ast_init(parser->alloc_list, AST_BINARY_EXPR, line);
        value->value.binary_expr.op = op;
        value->value.binary_expr.left = left;
        value->value.binary_expr.right = right;
    }

    /* Construct AST assignment node (the caller consumes the terminator) */
    ast_t *assignment_node = ast_init(parser->alloc_list, AST_ASSIGNMENT, parser->lexer->line_num);
    assignment_node->value.assignment.target = target;
    assignment_node->value.assignment.value = value;
    return assignment_node;
}

/**
 * @brief Parse return statement: return [expr];.
 * @param parser Pointer to parser.
 * @return AST return statement node.
 */
/* return [<expr>]; */
static ast_t *parser_parse_return_statement(parser_t *parser)
{
    /* Consume 'return' keyword */
    parser_eat(parser, TOKEN_KW_RETURN); // Eat 'return'

    ast_t *return_node = ast_init(parser->alloc_list, AST_RETURN_STATEMENT, parser->lexer->line_num);
    return_node->value.return_statement.value = NULL;

    /* Parse optional return expression if semicolon does not follow immediately */
    if (parser->current_token->type != TOKEN_SEMI) {
        return_node->value.return_statement.value = parser_parse_expr(parser);
    }

    parser_eat(parser, TOKEN_SEMI); // Eat ';'
    return return_node;
}

/**
 * @brief Parse break statement: break;.
 * @param parser Pointer to parser.
 * @return AST break statement node.
 */
/* break; */
static ast_t *parser_parse_break_statement(parser_t *parser)
{
    parser_eat(parser, TOKEN_KW_BREAK); // Eat 'break'
    parser_eat(parser, TOKEN_SEMI);     // Eat ';'

    return ast_init(parser->alloc_list, AST_BREAK_STATEMENT, parser->lexer->line_num);
}

/**
 * @brief Parse continue statement: continue;.
 * @param parser Pointer to parser.
 * @return AST continue statement node.
 */
/* continue; */
static ast_t *parser_parse_continue_statement(parser_t *parser)
{
    parser_eat(parser, TOKEN_KW_CONTINUE); // Eat 'continue'
    parser_eat(parser, TOKEN_SEMI);         // Eat ';'

    return ast_init(parser->alloc_list, AST_CONTINUE_STATEMENT, parser->lexer->line_num);
}

/**
 * @brief Parse import statement: import [./ | ../ ...]<name>[/<name>...] [as <alias>];.
 * Without 'as' the variable is named after the last part ('import ../lib/count;' binds 'count').
 * 'as' is not a keyword: it is recognized only here, so scripts may still use it as a name.
 * @param parser Pointer to parser.
 * @return AST import statement node (alias is always set: the 'as' name or the last part).
 */
/* import ('./' | '../')* <id> ('/' <id>)* [as <alias>]; */
static ast_t *parser_parse_import_statement(parser_t *parser)
{
    int line = parser->lexer->line_num;
    parser_eat(parser, TOKEN_KW_IMPORT); // Eat 'import'

    /* The module name is a path written without quotes: "lib", "lib/count", "./count", "../../lib/count".
     * The library gives it no meaning (the host's loader resolves it); any other token is a syntax error
     * raised by parser_eat. Everything is on the alloc list, so an abort frees it with the program */
    char *module_name = parser_check_alloc(parser, tracked_strdup(parser->alloc_list, ""));

    /* Step 1a: leading "./" and "../" parts ('.' or '..', always followed by '/') */
    while (parser->current_token->type == TOKEN_DOT) {
        const char *prefix = "./";
        parser_eat(parser, TOKEN_DOT); // Eat '.'
        if (parser->current_token->type == TOKEN_DOT) {
            prefix = "../";
            parser_eat(parser, TOKEN_DOT); // Eat the second '.'
        }
        parser_eat(parser, TOKEN_SLASH); // Not a '/': syntax error, does not return

        size_t used = strlen(module_name);
        module_name = parser_check_alloc(parser, tracked_realloc(parser->alloc_list, module_name,
                                                                 used + strlen(prefix) + 1));
        strcpy(module_name + used, prefix);
    }

    /* Step 1b: names separated by '/'; the last one is kept as the default variable name */
    char *last_part = NULL;
    for (;;) {
        /* Take the identifier before eating it (parser_eat frees the token's value) */
        char *part = (parser->current_token->type == TOKEN_ID) ? parser->current_token->value : NULL;
        if (part != NULL) {
            parser->current_token->value = NULL; // Change the owner to the parser instead of the token
        }
        parser_eat(parser, TOKEN_ID); // Not a name: syntax error, does not return

        /* Append the part, after a '/' unless it is the first one */
        bool first = (last_part == NULL);
        size_t used = strlen(module_name);
        module_name = parser_check_alloc(parser, tracked_realloc(parser->alloc_list, module_name,
                                                                 used + (first ? 0 : 1) + strlen(part) + 1));
        if (!first) {
            module_name[used++] = '/';
        }
        strcpy(module_name + used, part);

        /* Only the last part is kept */
        tracked_free(parser->alloc_list, last_part);
        last_part = part;

        /* A '/' means another name follows */
        if (parser->current_token->type != TOKEN_SLASH) {
            break;
        }
        parser_eat(parser, TOKEN_SLASH); // Eat '/'
    }

    /* Step 2: optional alias: 'as' arrives as an identifier token, followed by the variable name */
    char *alias = NULL;
    if (parser->current_token->type == TOKEN_ID && strcmp(parser->current_token->value, "as") == 0) {
        parser_eat(parser, TOKEN_ID); // Eat 'as'
        alias = (parser->current_token->type == TOKEN_ID) ? parser->current_token->value : NULL;
        if (alias != NULL) {
            parser->current_token->value = NULL; // Change the owner to ast instead of token
        }
        parser_eat(parser, TOKEN_ID); // Not a name: syntax error, does not return
    }

    /* Step 3: without 'as', the variable is named after the last part ("../lib/count" -> count) */
    if (alias == NULL) {
        alias = last_part;
    } else {
        tracked_free(parser->alloc_list, last_part);
    }
    parser_eat(parser, TOKEN_SEMI); // Eat ';'

    ast_t *import_node = parser_check_alloc(parser, ast_init(parser->alloc_list, AST_IMPORT_STATEMENT, line));
    import_node->value.import_statement.module_name = module_name;
    import_node->value.import_statement.alias = alias;
    return import_node;
}

/**
 * @brief Parse the rest of a variable definition after '<type> <name>': ['[' expr ']' | = expr];.
 * @param parser Pointer to parser (current token is '[', '=' or ';').
 * @param type Declared type.
 * @param name Variable name (ownership passes to the AST node).
 * @return AST variable definition node.
 */
static ast_t *parser_parse_variable_definition(parser_t *parser, type_spec_t type, char *name)
{
    ast_t *var_def_node = parser_parse_variable_declaration(parser, type, name);
    parser_eat(parser, TOKEN_SEMI); // Eat ';'
    return var_def_node;
}

/**
 * @brief Check whether a token starts the right part of an assignment-like statement.
 * @param token_type Token type enum value.
 * @return true for '=', '+=', '-=', '*=', '/=', '++' and '--'.
 */
static bool parser_is_update_token(int token_type)
{
    return token_type == TOKEN_EQUALS || token_type == TOKEN_PLUS_EQUALS ||
           token_type == TOKEN_MINUS_EQUALS || token_type == TOKEN_STAR_EQUALS ||
           token_type == TOKEN_SLASH_EQUALS || token_type == TOKEN_PERCENT_EQUALS || token_type == TOKEN_PLUS_PLUS ||
           token_type == TOKEN_MINUS_MINUS;
}

/**
 * @brief Parse variable assignment statement (target = expr;).
 * @param parser Pointer to parser.
 * @param target Target AST node for assignment.
 * @return AST assignment node.
 */
static ast_t *parser_parse_assignment(parser_t *parser, ast_t *target)
{
    ast_t *assignment_node = parser_parse_assignment_expr(parser, target);
    parser_eat(parser, TOKEN_SEMI);   // Eat ';'
    return assignment_node;
}

/**
 * @brief Parse for loop statement: for (init; condition; step) { body }.
 * Each header part may be omitted. init is a variable definition or an assignment, condition is
 * an expression, step is an assignment (assignment is a statement, so there is no i++).
 * @param parser Pointer to parser.
 * @return AST for node.
 */
/* for ([<definition> | <assignment>]; [<expr>]; [<assignment>]) { <compound> } */
static ast_t *parser_parse_for_statement(parser_t *parser)
{
    int line = parser->lexer->line_num;
    ast_t *init = NULL;
    ast_t *condition = NULL;
    ast_t *step = NULL;

    parser_eat(parser, TOKEN_KW_FOR); // Eat 'for'
    parser_eat(parser, TOKEN_LPAREN); // Eat '('

    /* Init part: a declaration or an assignment, followed by the first separator */
    switch (parser->current_token->type) {
    case TOKEN_SEMI:
        break; /* omitted */
    case TOKEN_KW_INT:
    case TOKEN_KW_LONG:
    case TOKEN_KW_FLOAT:
    case TOKEN_KW_STRING:
    case TOKEN_KW_BOOL:
    case TOKEN_KW_DICT:
    case TOKEN_KW_LIST:
    case TOKEN_KW_FUNC:
    case TOKEN_KW_BYTES:
    case TOKEN_KW_HANDLE: {
        type_spec_t init_type = parser_parse_type(parser);
        char *init_name = parser_take_identifier(parser);
        init = parser_parse_variable_declaration(parser, init_type, init_name);
        break;
    }
    case TOKEN_ID: {
        ast_t *target = parser_parse_expr(parser);
        if (!parser_is_update_token(parser->current_token->type)) {
            ti_log("[Parser Error] for-loop init must be a definition or an assignment at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
            ti_log_line(parser->lexer->line);
            lexer_abort(parser->lexer);
        }
        init = parser_parse_assignment_expr(parser, target);
        break;
    }
    default:
        ti_log("[Parser Error] Unexpected token %s in for-loop init at " TI_BUILD_AT_FMT "\n",
               token_to_str(parser->current_token->type), TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
        ti_log_line(parser->lexer->line);
        lexer_abort(parser->lexer);
    }
    parser_eat(parser, TOKEN_SEMI); // Eat first ';'

    /* Condition part: an expression (omitted means always true) */
    if (parser->current_token->type != TOKEN_SEMI) {
        condition = parser_parse_expr(parser);
    }
    parser_eat(parser, TOKEN_SEMI); // Eat second ';'

    /* Step part: an assignment (omitted is allowed) */
    if (parser->current_token->type != TOKEN_RPAREN) {
        if (parser->current_token->type != TOKEN_ID) {
            ti_log("[Parser Error] for-loop step must be an assignment at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
            ti_log_line(parser->lexer->line);
            lexer_abort(parser->lexer);
        }
        /* Current token is TOKEN_ID, so the AST returned from parser_expr should be identifier or array access*/
        ast_t *target = parser_parse_expr(parser);
        if (!parser_is_update_token(parser->current_token->type)) {
            ti_log("[Parser Error] for-loop step must be an assignment at " TI_BUILD_AT_FMT "\n", TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
            ti_log_line(parser->lexer->line);
            lexer_abort(parser->lexer);
        }
        step = parser_parse_assignment_expr(parser, target);
    }
    parser_eat(parser, TOKEN_RPAREN); // Eat ')'

    /* Loop body is always a compound block */
    ast_t *body = parser_parse_statements(parser);

    ast_t *for_node = ast_init(parser->alloc_list, AST_FOR_STATEMENT, line);
    for_node->value.for_statement.init = init;
    for_node->value.for_statement.condition = condition;
    for_node->value.for_statement.step = step;
    for_node->value.for_statement.body = body;
    return for_node;
}

/**
 * @brief Parse try statement: try { body } catch (error as name) { catch_body }.
 * Both blocks must be compounds; the catch variable is always an error handle.
 * @param parser Pointer to parser.
 * @return AST try node.
 */
/* try <compound> catch (error as <ID>) <compound> */
static ast_t *parser_parse_try_statement(parser_t *parser)
{
    /* Report the statement at the line of 'try', not at the end of the catch block */
    int line = parser->lexer->line_num;

    /* Try block */
    parser_eat(parser, TOKEN_KW_TRY);   // Eat 'try'
    ast_t *body = parser_parse_statements(parser);

    /* Catch header: 'error' and 'as' are plain identifiers, not keywords, so scripts may still use them as names */
    parser_eat(parser, TOKEN_KW_CATCH); // Eat 'catch'
    parser_eat(parser, TOKEN_LPAREN);   // Eat '('
    parser_eat_word(parser, "error");   // Eat 'error'
    parser_eat_word(parser, "as");      // Eat 'as'
    char *error_name = parser_take_identifier(parser);
    parser_eat(parser, TOKEN_RPAREN);   // Eat ')'

    /* Catch block */
    ast_t *catch_body = parser_parse_statements(parser);

    ast_t *try_node = ast_init(parser->alloc_list, AST_TRY_STATEMENT, line);
    try_node->value.try_statement.body = body;
    try_node->value.try_statement.error_name = error_name;
    try_node->value.try_statement.catch_body = catch_body;
    return try_node;
}

/* -------------------- Public Functions -------------------- */

/* Initialize a new parser using the given lexer */
parser_t *parser_init(alloc_hdr_t **list, lexer_t *lexer)
{
    parser_t *parser = tracked_calloc(list, 1, sizeof(struct PARSER_STRUCT));
    if (!parser) {
        return NULL;
    }
    parser->alloc_list = list;
    parser->lexer = lexer;
    parser->current_token = lexer_get_next_token(parser->lexer);
    return parser;
}

/* Parse the entire source code into a program AST */
ast_t *parser_parse(parser_t *parser)
{
    return parser_parse_main_program(parser);
}
