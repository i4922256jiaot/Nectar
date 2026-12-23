#ifndef NECTAR_H
#define NECTAR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define NECTAR_VERSION "2.0.0-c"

#define NECTAR_MAX_ROUNDS 200u
#define NECTAR_MAX_FACTS 2000u
#define NECTAR_MAX_FIRINGS 20000u
#define NECTAR_MAX_CALL_DEPTH 512u
#define NECTAR_MAX_LOOP_ITERS 100000u

/* --------------------------------------------------------------------- */
/* Allocation and text helpers                                           */
/* --------------------------------------------------------------------- */

void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t size);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);

typedef struct StrBuf {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

void sb_init(StrBuf *sb);
void sb_free(StrBuf *sb);
void sb_clear(StrBuf *sb);
bool sb_reserve(StrBuf *sb, size_t extra);
void sb_addn(StrBuf *sb, const char *s, size_t n);
void sb_add(StrBuf *sb, const char *s);
void sb_addc(StrBuf *sb, char c);
void sb_add_i64(StrBuf *sb, int64_t n);
void sb_addf(StrBuf *sb, const char *fmt, ...);
char *sb_take(StrBuf *sb);

/* Codepoint-aware helpers for UTF-8. */
size_t utf8_decode(const char *s, size_t len, uint32_t *cp);
size_t utf8_encode(uint32_t cp, char out[4]);
bool utf8_valid(const char *s, size_t len);
size_t utf8_count(const char *s, size_t len);
size_t utf8_nth_byte(const char *s, size_t len, size_t index);

/* --------------------------------------------------------------------- */
/* Errors                                                                */
/* --------------------------------------------------------------------- */

typedef struct LangError {
    int line;
    char *msg;
} LangError;

void lang_error_clear(LangError *err);
void lang_error_set(LangError *err, int line, const char *fmt, ...);
char *lang_error_text(const LangError *err);

/* --------------------------------------------------------------------- */
/* Lexer                                                                 */
/* --------------------------------------------------------------------- */

typedef enum TokKind {
    TK_EOF,
    TK_IDENT,
    TK_VAR,
    TK_INT,
    TK_STR,
    TK_SYM
} TokKind;

typedef struct Token {
    TokKind kind;
    char *text;
    size_t len;
    int64_t integer;
    int line;
} Token;

typedef struct TokenList {
    Token *items;
    size_t len;
    size_t cap;
} TokenList;

bool lex_source(const char *src, size_t len, TokenList *out, LangError *err);
void token_list_free(TokenList *list);

/* --------------------------------------------------------------------- */
/* AST                                                                   */
/* --------------------------------------------------------------------- */

typedef enum ArithOp {
    AR_ADD,
    AR_SUB,
    AR_MUL,
    AR_DIV
} ArithOp;

typedef enum CmpOp {
    CMP_EQ,
    CMP_NE,
    CMP_LT,
    CMP_LE,
    CMP_GT,
    CMP_GE
} CmpOp;

typedef enum ExprKind {
    EX_ATOM,
    EX_VAR,
    EX_INT,
    EX_STR,
    EX_LIST,
    EX_CALL,
    EX_NEG,
    EX_ARITH,
    EX_CMP
} ExprKind;

typedef struct Expr Expr;

struct Expr {
    ExprKind kind;
    int line;
    union {
        char *atom;
        char *var;
        int64_t integer;
        char *str;
        struct {
            Expr **items;
            size_t len;
        } list;
        struct {
            char *name;
            Expr **args;
            size_t len;
        } call;
        Expr *neg;
        struct {
            ArithOp op;
            Expr *left;
            Expr *right;
        } arith;
        struct {
            CmpOp op;
            Expr *left;
            Expr *right;
        } cmp;
    } u;
};

typedef enum ActionKind {
    ACT_ASSERT,
    ACT_RETRACT,
    ACT_PRINT
} ActionKind;

typedef struct Action {
    ActionKind kind;
    Expr *expr;
    int line;
} Action;

typedef enum StmtKind {
    ST_LET,
    ST_ASSIGN,
    ST_PRINT,
    ST_IF,
    ST_WHILE,
    ST_RETURN
} StmtKind;

typedef struct Stmt Stmt;

struct Stmt {
    StmtKind kind;
    int line;
    union {
        struct {
            char *name;
            Expr *value;
        } let;
        struct {
            char *name;
            Expr *value;
        } assign;
        Expr *print;
        struct {
            Expr *cond;
            Stmt **then_body;
            size_t then_len;
            Stmt **else_body;
            size_t else_len;
        } ifs;
        struct {
            Expr *cond;
            Stmt **body;
            size_t body_len;
        } while_stmt;
        Expr *return_value;
    } u;
};

typedef struct FactDecl {
    char *pred;
    Expr **args;
    size_t len;
    int line;
} FactDecl;

typedef struct RuleDecl {
    char *name;
    int line;
    Expr **conds;
    size_t cond_len;
    Action *actions;
    size_t action_len;
} RuleDecl;

typedef struct FuncDecl {
    char *name;
    char **params;
    size_t param_len;
    Stmt **body;
    size_t body_len;
    int line;
} FuncDecl;

typedef enum ItemKind {
    IT_FACT,
    IT_RULE,
    IT_STMT,
    IT_FUNC,
    IT_RUN,
    IT_QUERY
} ItemKind;

typedef struct Item {
    ItemKind kind;
    union {
        FactDecl fact;
        RuleDecl rule;
        Stmt *stmt;
        FuncDecl func;
        int run_line;
        struct {
            Expr *pattern;
            int line;
        } query;
    } u;
} Item;

typedef struct Program {
    Item *items;
    size_t len;
    size_t cap;
} Program;

bool parse_source(const char *src, size_t len, Program *out, LangError *err);
void program_free(Program *program);
Expr *expr_new(ExprKind kind, int line);
void expr_free(Expr *e);

/* --------------------------------------------------------------------- */
/* Values, environments and the procedural evaluator                     */
/* --------------------------------------------------------------------- */

typedef enum ValueKind {
    VAL_ATOM,
    VAL_STR,
    VAL_INT,
    VAL_LIST,
    VAL_TERM
} ValueKind;

typedef struct Value {
    ValueKind kind;
    union {
        char *str;
        int64_t integer;
        struct {
            struct Value *items;
            size_t len;
        } list;
        struct {
            char *name;
            struct Value *args;
            size_t len;
        } term;
    } u;
} Value;

Value value_atom(const char *text);
Value value_str(const char *text);
Value value_int(int64_t n);
Value value_list(size_t len, const Value *items);
Value value_term(const char *name, size_t len, const Value *args);
Value value_clone(const Value *v);
void value_free(Value *v);
bool value_equal(const Value *a, const Value *b);
void value_render_into(const Value *v, bool quoted, StrBuf *out);
char *value_render(const Value *v, bool quoted);

typedef struct EnvBinding {
    char *name;
    Value value;
    struct EnvBinding *next;
} EnvBinding;

typedef struct Scope {
    EnvBinding *bindings;
    struct Scope *parent;
} Scope;

typedef struct Env {
    Scope *top;
} Env;

void env_init(Env *env);
void env_free(Env *env);
void env_push_scope(Env *env);
void env_pop_scope(Env *env);
void env_declare(Env *env, const char *name, const Value *value);
bool env_assign(Env *env, const char *name, const Value *value);
bool env_get(const Env *env, const char *name, Value *out);

typedef struct BindPair {
    char *name;
    Value value;
} BindPair;

typedef struct Bindings {
    BindPair *items;
    size_t len;
    size_t cap;
} Bindings;

void bindings_init(Bindings *b);
void bindings_free(Bindings *b);
Bindings *bindings_clone(const Bindings *b);
const Value *bindings_get(const Bindings *b, const char *name);
void bindings_set(Bindings *b, const char *name, const Value *value);

bool eval_expr(const Expr *e, Env *env, Program *prog, int line, int depth,
               StrBuf *out, LangError *err, Value *result);
bool eval_condition(const Expr *e, Env *env, Program *prog, int line, int depth,
                    StrBuf *out, LangError *err, bool *result);
bool exec_statements(Stmt **stmts, size_t len, Env *env, Program *prog,
                     StrBuf *out, int depth, LangError *err, Value *retval,
                     bool *returned);
FuncDecl *find_function(Program *prog, const char *name);
bool is_builtin_name(const char *name);

/* --------------------------------------------------------------------- */
/* Engine and reports                                                    */
/* --------------------------------------------------------------------- */

typedef struct FactInfo {
    char *text;
    bool derived;
} FactInfo;

typedef struct RuleInfo {
    char *name;
    char *when;
    char **then;
    size_t then_len;
} RuleInfo;

typedef struct FiringBinding {
    char *name;
    char *value;
} FiringBinding;

typedef struct FiringInfo {
    size_t round;
    char *rule;
    FiringBinding *bindings;
    size_t binding_len;
    char **effects;
    size_t effect_len;
} FiringInfo;

typedef struct Report {
    bool ok;
    int error_line;
    char *error_msg;
    char *output;
    size_t rounds;
    long elapsed_ms;
    FactInfo *facts;
    size_t fact_len;
    RuleInfo *rules;
    size_t rule_len;
    FiringInfo *firings;
    size_t firing_len;
} Report;

bool execute_source(const char *src, size_t len, Report *out);
void report_free(Report *report);
char *report_to_json(const Report *report);
void sb_json_escape(StrBuf *sb, const char *text);

/* --------------------------------------------------------------------- */
/* CLI helpers implemented in main.c / tui.c / http.c                    */
/* --------------------------------------------------------------------- */

typedef struct Example {
    const char *name;
    const char *source;
    size_t source_len;
} Example;

const Example *embedded_examples(size_t *count);

int tui_main(int argc, char **argv);
int http_serve(int port);
int run_selftests(bool verbose);

#endif
