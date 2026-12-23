#include "nectar.h"

#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------------- */
/* AST helpers and destruction                                          */
/* --------------------------------------------------------------------- */

Expr *expr_new(ExprKind kind, int line) {
    Expr *e = xcalloc(1, sizeof(*e));
    e->kind = kind;
    e->line = line;
    return e;
}

void expr_free(Expr *e) {
    if (!e)
        return;
    switch (e->kind) {
    case EX_ATOM:
        free(e->u.atom);
        break;
    case EX_VAR:
        free(e->u.var);
        break;
    case EX_STR:
        free(e->u.str);
        break;
    case EX_LIST:
        for (size_t i = 0; i < e->u.list.len; i++)
            expr_free(e->u.list.items[i]);
        free(e->u.list.items);
        break;
    case EX_CALL:
        free(e->u.call.name);
        for (size_t i = 0; i < e->u.call.len; i++)
            expr_free(e->u.call.args[i]);
        free(e->u.call.args);
        break;
    case EX_NEG:
        expr_free(e->u.neg);
        break;
    case EX_ARITH:
        expr_free(e->u.arith.left);
        expr_free(e->u.arith.right);
        break;
    case EX_CMP:
        expr_free(e->u.cmp.left);
        expr_free(e->u.cmp.right);
        break;
    case EX_INT:
        break;
    }
    free(e);
}

static void action_free(Action *a) {
    expr_free(a->expr);
}

static void stmt_free(Stmt *s);

static void stmt_vec_free(Stmt **items, size_t len) {
    for (size_t i = 0; i < len; i++)
        stmt_free(items[i]);
    free(items);
}

static void stmt_free(Stmt *s) {
    if (!s)
        return;
    switch (s->kind) {
    case ST_LET:
        free(s->u.let.name);
        expr_free(s->u.let.value);
        break;
    case ST_ASSIGN:
        free(s->u.assign.name);
        expr_free(s->u.assign.value);
        break;
    case ST_PRINT:
        expr_free(s->u.print);
        break;
    case ST_IF:
        expr_free(s->u.ifs.cond);
        stmt_vec_free(s->u.ifs.then_body, s->u.ifs.then_len);
        stmt_vec_free(s->u.ifs.else_body, s->u.ifs.else_len);
        break;
    case ST_WHILE:
        expr_free(s->u.while_stmt.cond);
        stmt_vec_free(s->u.while_stmt.body, s->u.while_stmt.body_len);
        break;
    case ST_RETURN:
        expr_free(s->u.return_value);
        break;
    }
    free(s);
}

void program_free(Program *program) {
    if (!program)
        return;
    for (size_t i = 0; i < program->len; i++) {
        Item *it = &program->items[i];
        switch (it->kind) {
        case IT_FACT:
            free(it->u.fact.pred);
            for (size_t j = 0; j < it->u.fact.len; j++)
                expr_free(it->u.fact.args[j]);
            free(it->u.fact.args);
            break;
        case IT_RULE:
            free(it->u.rule.name);
            for (size_t j = 0; j < it->u.rule.cond_len; j++)
                expr_free(it->u.rule.conds[j]);
            free(it->u.rule.conds);
            for (size_t j = 0; j < it->u.rule.action_len; j++)
                action_free(&it->u.rule.actions[j]);
            free(it->u.rule.actions);
            break;
        case IT_STMT:
            stmt_free(it->u.stmt);
            break;
        case IT_FUNC:
            free(it->u.func.name);
            for (size_t j = 0; j < it->u.func.param_len; j++)
                free(it->u.func.params[j]);
            free(it->u.func.params);
            stmt_vec_free(it->u.func.body, it->u.func.body_len);
            break;
        case IT_QUERY:
            expr_free(it->u.query.pattern);
            break;
        case IT_RUN:
            break;
        }
    }
    free(program->items);
    program->items = NULL;
    program->len = 0;
    program->cap = 0;
}

/* --------------------------------------------------------------------- */
/* Small growable arrays used only while parsing                        */
/* --------------------------------------------------------------------- */

typedef struct ExprVec {
    Expr **items;
    size_t len;
    size_t cap;
} ExprVec;

typedef struct StmtVec {
    Stmt **items;
    size_t len;
    size_t cap;
} StmtVec;

typedef struct ActionVec {
    Action *items;
    size_t len;
    size_t cap;
} ActionVec;

static void exprvec_push(ExprVec *v, Expr *e) {
    if (v->len == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 4;
        v->items = xrealloc(v->items, v->cap * sizeof(*v->items));
    }
    v->items[v->len++] = e;
}

static void stmtvec_push(StmtVec *v, Stmt *s) {
    if (v->len == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 4;
        v->items = xrealloc(v->items, v->cap * sizeof(*v->items));
    }
    v->items[v->len++] = s;
}

static void actionvec_push(ActionVec *v, Action a) {
    if (v->len == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 4;
        v->items = xrealloc(v->items, v->cap * sizeof(*v->items));
    }
    v->items[v->len++] = a;
}

static void exprvec_free(ExprVec *v) {
    for (size_t i = 0; i < v->len; i++)
        expr_free(v->items[i]);
    free(v->items);
    v->items = NULL;
    v->len = v->cap = 0;
}

static void stmtvec_destroy(StmtVec *v) {
    for (size_t i = 0; i < v->len; i++)
        stmt_free(v->items[i]);
    free(v->items);
    v->items = NULL;
    v->len = v->cap = 0;
}

static void actionvec_free(ActionVec *v) {
    for (size_t i = 0; i < v->len; i++)
        action_free(&v->items[i]);
    free(v->items);
    v->items = NULL;
    v->len = v->cap = 0;
}

static void program_push(Program *p, Item item) {
    if (p->len == p->cap) {
        p->cap = p->cap ? p->cap * 2 : 8;
        p->items = xrealloc(p->items, p->cap * sizeof(*p->items));
    }
    p->items[p->len++] = item;
}

/* --------------------------------------------------------------------- */
/* Parser                                                               */
/* --------------------------------------------------------------------- */

typedef struct Parser {
    TokenList *toks;
    size_t pos;
} Parser;

static const Token *peek(const Parser *p) {
    return &p->toks->items[p->pos];
}

static int parser_line(const Parser *p) {
    return peek(p)->line;
}

static const Token *bump(Parser *p) {
    const Token *t = peek(p);
    if (p->pos + 1 < p->toks->len)
        p->pos++;
    return t;
}

static bool is_sym(const Parser *p, const char *sym) {
    const Token *t = peek(p);
    return t->kind == TK_SYM && strcmp(t->text, sym) == 0;
}

static bool is_kw(const Parser *p, const char *word) {
    const Token *t = peek(p);
    return t->kind == TK_IDENT && strcmp(t->text, word) == 0;
}

static bool eat_sym(Parser *p, const char *sym) {
    if (is_sym(p, sym)) {
        bump(p);
        return true;
    }
    return false;
}

static bool expect_sym(Parser *p, const char *sym, LangError *err) {
    if (eat_sym(p, sym))
        return true;
    lang_error_set(err, parser_line(p), "अपेक्षित '%s'", sym);
    return false;
}

static char *parser_ident(Parser *p, LangError *err) {
    const Token *t = peek(p);
    if (t->kind == TK_IDENT) {
        char *s = xstrdup(t->text);
        bump(p);
        return s;
    }
    if (t->kind == TK_VAR) {
        lang_error_set(err, t->line, "अपेक्षित: पहचानकर्ता, मिला चर '%s'",
                       t->text);
    } else {
        lang_error_set(err, t->line, "अपेक्षित: पहचानकर्ता");
    }
    return NULL;
}

static void validate_pattern(const Expr *e, int line, LangError *err, bool *ok);
static void validate_value(const Expr *e, int line, LangError *err, bool *ok);

static void validate_pattern(const Expr *e, int line, LangError *err, bool *ok) {
    switch (e->kind) {
    case EX_ATOM:
    case EX_VAR:
    case EX_INT:
    case EX_STR:
        *ok = true;
        return;
    case EX_LIST:
        for (size_t i = 0; i < e->u.list.len; i++) {
            validate_pattern(e->u.list.items[i], line, err, ok);
            if (!*ok)
                return;
        }
        *ok = true;
        return;
    case EX_CALL:
        for (size_t i = 0; i < e->u.call.len; i++) {
            validate_pattern(e->u.call.args[i], line, err, ok);
            if (!*ok)
                return;
        }
        *ok = true;
        return;
    case EX_CMP:
        lang_error_set(err, line,
                       "तुलना को प्रतिरूप के रूप में उपयोग नहीं किया जा सकता");
        *ok = false;
        return;
    default:
        lang_error_set(err, line,
                       "अमान्य प्रतिरूप: परमाणु, पद, शाब्दिक या चर अपेक्षित है");
        *ok = false;
        return;
    }
}

static void validate_ground(const Expr *e, int line, LangError *err, bool *ok) {
    switch (e->kind) {
    case EX_VAR:
        lang_error_set(err, line,
                       "तथ्य के तर्क ठोस मान होने चाहिए; '%s' एक चर है",
                       e->u.var);
        *ok = false;
        return;
    case EX_ATOM:
    case EX_INT:
    case EX_STR:
        *ok = true;
        return;
    case EX_LIST:
        for (size_t i = 0; i < e->u.list.len; i++) {
            validate_ground(e->u.list.items[i], line, err, ok);
            if (!*ok)
                return;
        }
        *ok = true;
        return;
    case EX_CALL:
        for (size_t i = 0; i < e->u.call.len; i++) {
            validate_ground(e->u.call.args[i], line, err, ok);
            if (!*ok)
                return;
        }
        *ok = true;
        return;
    default:
        lang_error_set(err, line, "तथ्य के तर्क शाब्दिक, पद या सूची होने चाहिए");
        *ok = false;
        return;
    }
}

static void validate_value(const Expr *e, int line, LangError *err, bool *ok) {
    switch (e->kind) {
    case EX_CMP:
        lang_error_set(err, line,
                       "तुलना को मान के रूप में उपयोग नहीं किया जा सकता");
        *ok = false;
        return;
    case EX_LIST:
        for (size_t i = 0; i < e->u.list.len; i++) {
            validate_value(e->u.list.items[i], line, err, ok);
            if (!*ok)
                return;
        }
        *ok = true;
        return;
    case EX_CALL:
        for (size_t i = 0; i < e->u.call.len; i++) {
            validate_value(e->u.call.args[i], line, err, ok);
            if (!*ok)
                return;
        }
        *ok = true;
        return;
    case EX_NEG:
        validate_value(e->u.neg, line, err, ok);
        return;
    case EX_ARITH:
        validate_value(e->u.arith.left, line, err, ok);
        if (*ok)
            validate_value(e->u.arith.right, line, err, ok);
        return;
    default:
        *ok = true;
        return;
    }
}

static void validate_term(const Expr *e, int line, LangError *err, bool *ok) {
    if (e->kind == EX_ATOM) {
        *ok = true;
        return;
    }
    if (e->kind == EX_CALL) {
        for (size_t i = 0; i < e->u.call.len; i++) {
            validate_value(e->u.call.args[i], line, err, ok);
            if (!*ok)
                return;
        }
        *ok = true;
        return;
    }
    lang_error_set(err, line,
                   "विधेय पद अपेक्षित है, जैसे कॉफ़ी_पीनेवाला(?व्यक्ति)");
    *ok = false;
}

static Expr *parse_expr(Parser *p, LangError *err);
static Stmt *parse_stmt(Parser *p, LangError *err);

static Expr *parse_primary(Parser *p, LangError *err) {
    const Token *t = peek(p);
    if (t->kind == TK_INT) {
        Expr *e = expr_new(EX_INT, t->line);
        e->u.integer = t->integer;
        bump(p);
        return e;
    }
    if (t->kind == TK_STR) {
        Expr *e = expr_new(EX_STR, t->line);
        e->u.str = xstrdup(t->text);
        bump(p);
        return e;
    }
    if (t->kind == TK_VAR) {
        Expr *e = expr_new(EX_VAR, t->line);
        e->u.var = xstrdup(t->text);
        bump(p);
        return e;
    }
    if (t->kind == TK_IDENT) {
        char *id = xstrdup(t->text);
        int line = t->line;
        bump(p);
        if (strcmp(id, "सत्य") == 0 || strcmp(id, "असत्य") == 0 ||
            strcmp(id, "शून्य") == 0) {
            Expr *e = expr_new(EX_ATOM, line);
            e->u.atom = id;
            return e;
        }
        if (eat_sym(p, "(")) {
            ExprVec args = {0};
            if (!is_sym(p, ")")) {
                for (;;) {
                    Expr *arg = parse_expr(p, err);
                    if (!arg) {
                        exprvec_free(&args);
                        free(id);
                        return NULL;
                    }
                    exprvec_push(&args, arg);
                    if (eat_sym(p, ","))
                        continue;
                    break;
                }
            }
            if (!expect_sym(p, ")", err)) {
                exprvec_free(&args);
                free(id);
                return NULL;
            }
            Expr *e = expr_new(EX_CALL, line);
            e->u.call.name = id;
            e->u.call.args = args.items;
            e->u.call.len = args.len;
            return e;
        }
        Expr *e = expr_new(EX_ATOM, line);
        e->u.atom = id;
        return e;
    }
    if (is_sym(p, "(")) {
        bump(p);
        Expr *e = parse_expr(p, err);
        if (!e)
            return NULL;
        if (!expect_sym(p, ")", err)) {
            expr_free(e);
            return NULL;
        }
        return e;
    }
    if (is_sym(p, "[")) {
        int line = parser_line(p);
        bump(p);
        ExprVec items = {0};
        if (!is_sym(p, "]")) {
            for (;;) {
                Expr *item = parse_expr(p, err);
                if (!item) {
                    exprvec_free(&items);
                    return NULL;
                }
                exprvec_push(&items, item);
                if (eat_sym(p, ","))
                    continue;
                break;
            }
        }
        if (!expect_sym(p, "]", err)) {
            exprvec_free(&items);
            return NULL;
        }
        Expr *e = expr_new(EX_LIST, line);
        e->u.list.items = items.items;
        e->u.list.len = items.len;
        return e;
    }
    lang_error_set(err, parser_line(p), "अपेक्षित: व्यंजक");
    return NULL;
}

static Expr *parse_unary(Parser *p, LangError *err) {
    if (is_sym(p, "-")) {
        int line = parser_line(p);
        bump(p);
        Expr *inner = parse_unary(p, err);
        if (!inner)
            return NULL;
        Expr *e = expr_new(EX_NEG, line);
        e->u.neg = inner;
        return e;
    }
    return parse_primary(p, err);
}

static Expr *parse_mul(Parser *p, LangError *err) {
    Expr *lhs = parse_unary(p, err);
    if (!lhs)
        return NULL;
    for (;;) {
        ArithOp op;
        if (is_sym(p, "*"))
            op = AR_MUL;
        else if (is_sym(p, "/"))
            op = AR_DIV;
        else
            break;
        int line = parser_line(p);
        bump(p);
        Expr *rhs = parse_unary(p, err);
        if (!rhs) {
            expr_free(lhs);
            return NULL;
        }
        Expr *e = expr_new(EX_ARITH, line);
        e->u.arith.op = op;
        e->u.arith.left = lhs;
        e->u.arith.right = rhs;
        lhs = e;
    }
    return lhs;
}

static Expr *parse_add(Parser *p, LangError *err) {
    Expr *lhs = parse_mul(p, err);
    if (!lhs)
        return NULL;
    for (;;) {
        ArithOp op;
        if (is_sym(p, "+"))
            op = AR_ADD;
        else if (is_sym(p, "-"))
            op = AR_SUB;
        else
            break;
        int line = parser_line(p);
        bump(p);
        Expr *rhs = parse_mul(p, err);
        if (!rhs) {
            expr_free(lhs);
            return NULL;
        }
        Expr *e = expr_new(EX_ARITH, line);
        e->u.arith.op = op;
        e->u.arith.left = lhs;
        e->u.arith.right = rhs;
        lhs = e;
    }
    return lhs;
}

static Expr *parse_expr(Parser *p, LangError *err) {
    Expr *lhs = parse_add(p, err);
    if (!lhs)
        return NULL;
    CmpOp op;
    bool has_op = true;
    if (is_sym(p, "="))
        op = CMP_EQ;
    else if (is_sym(p, "!="))
        op = CMP_NE;
    else if (is_sym(p, "<"))
        op = CMP_LT;
    else if (is_sym(p, "<="))
        op = CMP_LE;
    else if (is_sym(p, ">"))
        op = CMP_GT;
    else if (is_sym(p, ">="))
        op = CMP_GE;
    else
        has_op = false;
    if (!has_op)
        return lhs;
    int line = parser_line(p);
    bump(p);
    Expr *rhs = parse_add(p, err);
    if (!rhs) {
        expr_free(lhs);
        return NULL;
    }
    Expr *e = expr_new(EX_CMP, line);
    e->u.cmp.op = op;
    e->u.cmp.left = lhs;
    e->u.cmp.right = rhs;
    return e;
}

static bool terminator_here(const Parser *p, const char *const *terms,
                            size_t nterms) {
    const Token *t = peek(p);
    if (t->kind != TK_IDENT)
        return false;
    for (size_t i = 0; i < nterms; i++) {
        if (strcmp(t->text, terms[i]) == 0)
            return true;
    }
    return false;
}

static bool parse_block(Parser *p, StmtVec *out, const char *const *terms,
                        size_t nterms, int open_line, const char *what,
                        LangError *err) {
    for (;;) {
        if (peek(p)->kind == TK_EOF) {
            lang_error_set(err, open_line,
                           "अधूरा '%s': 'अंत' अनुपस्थित है", what);
            return false;
        }
        if (terminator_here(p, terms, nterms))
            return true;
        Stmt *s = parse_stmt(p, err);
        if (!s)
            return false;
        stmtvec_push(out, s);
    }
}

static Stmt *parse_stmt(Parser *p, LangError *err) {
    int line = parser_line(p);
    char *kw = parser_ident(p, err);
    if (!kw)
        return NULL;
    if (strcmp(kw, "चर") == 0 || strcmp(kw, "बदलो") == 0) {
        bool is_let = strcmp(kw, "चर") == 0;
        free(kw);
        char *name = parser_ident(p, err);
        if (!name)
            return NULL;
        if (!expect_sym(p, "=", err)) {
            free(name);
            return NULL;
        }
        Expr *value = parse_expr(p, err);
        if (!value) {
            free(name);
            return NULL;
        }
        if (!expect_sym(p, ".", err)) {
            free(name);
            expr_free(value);
            return NULL;
        }
        Stmt *s = xcalloc(1, sizeof(*s));
        s->line = line;
        if (is_let) {
            s->kind = ST_LET;
            s->u.let.name = name;
            s->u.let.value = value;
        } else {
            s->kind = ST_ASSIGN;
            s->u.assign.name = name;
            s->u.assign.value = value;
        }
        return s;
    }
    if (strcmp(kw, "छापो") == 0) {
        free(kw);
        Expr *value = parse_expr(p, err);
        if (!value)
            return NULL;
        if (!expect_sym(p, ".", err)) {
            expr_free(value);
            return NULL;
        }
        Stmt *s = xcalloc(1, sizeof(*s));
        s->kind = ST_PRINT;
        s->line = line;
        s->u.print = value;
        return s;
    }
    if (strcmp(kw, "वापस") == 0) {
        free(kw);
        Expr *value = parse_expr(p, err);
        if (!value)
            return NULL;
        if (!expect_sym(p, ".", err)) {
            expr_free(value);
            return NULL;
        }
        Stmt *s = xcalloc(1, sizeof(*s));
        s->kind = ST_RETURN;
        s->line = line;
        s->u.return_value = value;
        return s;
    }
    if (strcmp(kw, "अगर") == 0) {
        free(kw);
        Expr *cond = parse_expr(p, err);
        if (!cond)
            return NULL;
        StmtVec then_body = {0};
        const char *const then_terms[] = {"वरना", "अंत"};
        if (!parse_block(p, &then_body, then_terms, 2, line, "अगर", err)) {
            expr_free(cond);
            stmtvec_destroy(&then_body);
            return NULL;
        }
        StmtVec else_body = {0};
        if (is_kw(p, "वरना")) {
            bump(p);
            const char *const else_terms[] = {"अंत"};
            if (!parse_block(p, &else_body, else_terms, 1, line, "वरना",
                             err)) {
                expr_free(cond);
                stmtvec_destroy(&then_body);
                stmtvec_destroy(&else_body);
                return NULL;
            }
        }
        if (!is_kw(p, "अंत")) {
            lang_error_set(err, line, "अधूरा 'अगर': 'अंत' अनुपस्थित है");
            expr_free(cond);
            stmtvec_destroy(&then_body);
            stmtvec_destroy(&else_body);
            return NULL;
        }
        bump(p);
        eat_sym(p, ".");
        Stmt *s = xcalloc(1, sizeof(*s));
        s->kind = ST_IF;
        s->line = line;
        s->u.ifs.cond = cond;
        s->u.ifs.then_body = then_body.items;
        s->u.ifs.then_len = then_body.len;
        s->u.ifs.else_body = else_body.items;
        s->u.ifs.else_len = else_body.len;
        return s;
    }
    if (strcmp(kw, "जबतक") == 0) {
        free(kw);
        Expr *cond = parse_expr(p, err);
        if (!cond)
            return NULL;
        StmtVec body = {0};
        const char *const terms[] = {"अंत"};
        if (!parse_block(p, &body, terms, 1, line, "जबतक", err)) {
            expr_free(cond);
            stmtvec_destroy(&body);
            return NULL;
        }
        bump(p);
        eat_sym(p, ".");
        Stmt *s = xcalloc(1, sizeof(*s));
        s->kind = ST_WHILE;
        s->line = line;
        s->u.while_stmt.cond = cond;
        s->u.while_stmt.body = body.items;
        s->u.while_stmt.body_len = body.len;
        return s;
    }
    lang_error_set(err, line,
                   "अज्ञात कथन '%s' (अपेक्षित: चर, बदलो, छापो, वापस, अगर या जबतक)",
                   kw);
    free(kw);
    return NULL;
}

static bool parse_func_decl(Parser *p, int line, FuncDecl *out,
                            LangError *err) {
    memset(out, 0, sizeof(*out));
    out->line = line;
    out->name = parser_ident(p, err);
    if (!out->name)
        return false;
    if (!expect_sym(p, "(", err))
        goto fail;
    char **params = NULL;
    size_t nparams = 0, cap = 0;
    if (!is_sym(p, ")")) {
        for (;;) {
            char *param = parser_ident(p, err);
            if (!param)
                goto fail_params;
            for (size_t i = 0; i < nparams; i++) {
                if (strcmp(params[i], param) == 0) {
                    lang_error_set(err, line,
                                   "फलन '%s' में पुनरावृत्त पैरामीटर '%s'",
                                   out->name, param);
                    free(param);
                    goto fail_params;
                }
            }
            if (nparams == cap) {
                cap = cap ? cap * 2 : 4;
                params = xrealloc(params, cap * sizeof(*params));
            }
            params[nparams++] = param;
            if (eat_sym(p, ","))
                continue;
            break;
        }
    }
    if (!expect_sym(p, ")", err))
        goto fail_params;
    StmtVec body = {0};
    const char *const terms[] = {"अंत"};
    if (!parse_block(p, &body, terms, 1, line, "फलन", err)) {
        stmtvec_destroy(&body);
        goto fail_params;
    }
    bump(p);
    eat_sym(p, ".");
    out->params = params;
    out->param_len = nparams;
    out->body = body.items;
    out->body_len = body.len;
    return true;

fail_params:
    for (size_t i = 0; i < nparams; i++)
        free(params[i]);
    free(params);
fail:
    free(out->name);
    out->name = NULL;
    return false;
}

static bool parse_fact_item(Parser *p, int line, FactDecl *out,
                            LangError *err) {
    memset(out, 0, sizeof(*out));
    out->line = line;
    out->pred = parser_ident(p, err);
    if (!out->pred)
        return false;
    ExprVec args = {0};
    if (eat_sym(p, "(")) {
        if (!is_sym(p, ")")) {
            for (;;) {
                Expr *arg = parse_expr(p, err);
                if (!arg)
                    goto fail;
                exprvec_push(&args, arg);
                if (eat_sym(p, ","))
                    continue;
                break;
            }
        }
        if (!expect_sym(p, ")", err))
            goto fail;
    }
    for (size_t i = 0; i < args.len; i++) {
        bool ok = false;
        validate_ground(args.items[i], line, err, &ok);
        if (!ok)
            goto fail;
    }
    if (!expect_sym(p, ".", err))
        goto fail;
    out->args = args.items;
    out->len = args.len;
    return true;

fail:
    free(out->pred);
    out->pred = NULL;
    exprvec_free(&args);
    return false;
}

static bool parse_rule_item(Parser *p, int line, RuleDecl *out,
                            LangError *err) {
    memset(out, 0, sizeof(*out));
    out->line = line;
    out->name = parser_ident(p, err);
    if (!out->name)
        return false;
    if (!is_kw(p, "जब")) {
        lang_error_set(err, parser_line(p),
                       "नियम के नाम के बाद 'जब' अपेक्षित है");
        goto fail_name;
    }
    bump(p);
    ExprVec conds = {0};
    for (;;) {
        if (is_kw(p, "तब"))
            break;
        int cline = parser_line(p);
        Expr *e = parse_expr(p, err);
        if (!e)
            goto fail_conds;
        if (e->kind == EX_CMP) {
            /* accepted as a guard */
        } else if (e->kind == EX_ATOM || e->kind == EX_CALL) {
            bool ok = false;
            validate_pattern(e, cline, err, &ok);
            if (!ok) {
                expr_free(e);
                goto fail_conds;
            }
        } else {
            lang_error_set(err, cline,
                           "शर्त एक विधेय प्रतिरूप जैसे पसंद(?व्यक्ति, कॉफ़ी) या तुलना होनी चाहिए");
            expr_free(e);
            goto fail_conds;
        }
        exprvec_push(&conds, e);
        if (eat_sym(p, ","))
            continue;
        break;
    }
    if (conds.len == 0) {
        lang_error_set(err, line,
                       "नियम में कम से कम एक 'जब' शर्त आवश्यक है");
        goto fail_conds;
    }
    if (!is_kw(p, "तब")) {
        lang_error_set(err, parser_line(p),
                       "शर्तों के बाद 'तब' अपेक्षित है");
        goto fail_conds;
    }
    bump(p);
    ActionVec actions = {0};
    while (!is_kw(p, "अंत")) {
        if (peek(p)->kind == TK_EOF) {
            lang_error_set(err, line, "अधूरा नियम: 'अंत' अनुपस्थित है");
            goto fail_actions;
        }
        int aline = parser_line(p);
        char *kw = parser_ident(p, err);
        if (!kw)
            goto fail_actions;
        Action action;
        memset(&action, 0, sizeof action);
        action.line = aline;
        if (strcmp(kw, "जोड़ो") == 0) {
            action.kind = ACT_ASSERT;
        } else if (strcmp(kw, "हटाओ") == 0) {
            action.kind = ACT_RETRACT;
        } else if (strcmp(kw, "छापो") == 0) {
            action.kind = ACT_PRINT;
        } else {
            lang_error_set(err, aline,
                           "अज्ञात क्रिया '%s' (अपेक्षित: जोड़ो, हटाओ या छापो)",
                           kw);
            free(kw);
            goto fail_actions;
        }
        free(kw);
        action.expr = parse_expr(p, err);
        if (!action.expr)
            goto fail_actions;
        bool ok = false;
        if (action.kind == ACT_PRINT)
            validate_value(action.expr, aline, err, &ok);
        else
            validate_term(action.expr, aline, err, &ok);
        if (!ok) {
            expr_free(action.expr);
            goto fail_actions;
        }
        if (!expect_sym(p, ".", err)) {
            expr_free(action.expr);
            goto fail_actions;
        }
        actionvec_push(&actions, action);
    }
    bump(p);
    eat_sym(p, ".");
    if (actions.len == 0) {
        lang_error_set(err, line,
                       "नियम में 'अंत' से पहले कम से कम एक क्रिया आवश्यक है");
        goto fail_actions;
    }
    out->conds = conds.items;
    out->cond_len = conds.len;
    out->actions = actions.items;
    out->action_len = actions.len;
    return true;

fail_actions:
    actionvec_free(&actions);
fail_conds:
    exprvec_free(&conds);
fail_name:
    free(out->name);
    out->name = NULL;
    return false;
}

bool parse_source(const char *src, size_t len, Program *out, LangError *err) {
    memset(out, 0, sizeof(*out));
    TokenList tokens;
    if (!lex_source(src, len, &tokens, err))
        return false;
    Parser p = {&tokens, 0};
    while (peek(&p)->kind != TK_EOF) {
        int line = parser_line(&p);
        const Token *t = peek(&p);
        if (t->kind != TK_IDENT) {
            lang_error_set(err, line,
                           "अपेक्षित शीर्ष-स्तरीय रूप: तथ्य, नियम, चलाओ या पूछो");
            goto fail;
        }
        char *kw = xstrdup(t->text);
        bump(&p);
        if (strcmp(kw, "तथ्य") == 0) {
            FactDecl fact;
            if (!parse_fact_item(&p, line, &fact, err)) {
                free(kw);
                goto fail;
            }
            Item item;
            memset(&item, 0, sizeof item);
            item.kind = IT_FACT;
            item.u.fact = fact;
            program_push(out, item);
        } else if (strcmp(kw, "नियम") == 0) {
            RuleDecl rule;
            if (!parse_rule_item(&p, line, &rule, err)) {
                free(kw);
                goto fail;
            }
            Item item;
            memset(&item, 0, sizeof item);
            item.kind = IT_RULE;
            item.u.rule = rule;
            program_push(out, item);
        } else if (strcmp(kw, "चलाओ") == 0) {
            free(kw);
            if (!expect_sym(&p, ".", err))
                goto fail;
            Item item;
            memset(&item, 0, sizeof item);
            item.kind = IT_RUN;
            item.u.run_line = line;
            program_push(out, item);
        } else if (strcmp(kw, "पूछो") == 0) {
            free(kw);
            Expr *pattern = parse_expr(&p, err);
            if (!pattern)
                goto fail;
            bool ok = false;
            validate_pattern(pattern, line, err, &ok);
            if (!ok) {
                expr_free(pattern);
                goto fail;
            }
            if (!expect_sym(&p, ".", err)) {
                expr_free(pattern);
                goto fail;
            }
            Item item;
            memset(&item, 0, sizeof item);
            item.kind = IT_QUERY;
            item.u.query.pattern = pattern;
            item.u.query.line = line;
            program_push(out, item);
        } else if (strcmp(kw, "फलन") == 0) {
            free(kw);
            FuncDecl fn;
            if (!parse_func_decl(&p, line, &fn, err))
                goto fail;
            Item item;
            memset(&item, 0, sizeof item);
            item.kind = IT_FUNC;
            item.u.func = fn;
            program_push(out, item);
        } else if (strcmp(kw, "चर") == 0 || strcmp(kw, "बदलो") == 0 ||
                   strcmp(kw, "छापो") == 0 || strcmp(kw, "अगर") == 0 ||
                   strcmp(kw, "जबतक") == 0) {
            /* parse_stmt expects to consume the keyword itself */
            p.pos--;
            Stmt *stmt = parse_stmt(&p, err);
            free(kw);
            if (!stmt)
                goto fail;
            Item item;
            memset(&item, 0, sizeof item);
            item.kind = IT_STMT;
            item.u.stmt = stmt;
            program_push(out, item);
        } else if (strcmp(kw, "वापस") == 0) {
            lang_error_set(err, line,
                           "'वापस' केवल फलन के भीतर उपयोग किया जा सकता है");
            free(kw);
            goto fail;
        } else {
            lang_error_set(err, line, "अज्ञात शीर्ष-स्तरीय रूप '%s'", kw);
            free(kw);
            goto fail;
        }
    }
    token_list_free(&tokens);
    return true;

fail:
    token_list_free(&tokens);
    program_free(out);
    return false;
}
