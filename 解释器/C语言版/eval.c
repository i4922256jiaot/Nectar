#include "nectar.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------------- */
/* Values                                                               */
/* --------------------------------------------------------------------- */

static Value value_empty(ValueKind kind) {
    Value v;
    memset(&v, 0, sizeof v);
    v.kind = kind;
    return v;
}

Value value_atom(const char *text) {
    Value v = value_empty(VAL_ATOM);
    v.u.str = xstrdup(text);
    return v;
}

Value value_str(const char *text) {
    Value v = value_empty(VAL_STR);
    v.u.str = xstrdup(text);
    return v;
}

Value value_int(int64_t n) {
    Value v = value_empty(VAL_INT);
    v.u.integer = n;
    return v;
}

Value value_list(size_t len, const Value *items) {
    Value v = value_empty(VAL_LIST);
    v.u.list.len = len;
    v.u.list.items = xcalloc(len ? len : 1, sizeof(Value));
    for (size_t i = 0; i < len; i++)
        v.u.list.items[i] = value_clone(&items[i]);
    return v;
}

Value value_term(const char *name, size_t len, const Value *args) {
    Value v = value_empty(VAL_TERM);
    v.u.term.name = xstrdup(name);
    v.u.term.len = len;
    v.u.term.args = xcalloc(len ? len : 1, sizeof(Value));
    for (size_t i = 0; i < len; i++)
        v.u.term.args[i] = value_clone(&args[i]);
    return v;
}

Value value_clone(const Value *v) {
    if (!v)
        return value_empty(VAL_INT);
    switch (v->kind) {
    case VAL_ATOM:
        return value_atom(v->u.str);
    case VAL_STR:
        return value_str(v->u.str);
    case VAL_INT:
        return value_int(v->u.integer);
    case VAL_LIST:
        return value_list(v->u.list.len, v->u.list.items);
    case VAL_TERM:
        return value_term(v->u.term.name, v->u.term.len, v->u.term.args);
    }
    return value_empty(VAL_INT);
}

void value_free(Value *v) {
    if (!v)
        return;
    switch (v->kind) {
    case VAL_ATOM:
    case VAL_STR:
        free(v->u.str);
        break;
    case VAL_LIST:
        for (size_t i = 0; i < v->u.list.len; i++)
            value_free(&v->u.list.items[i]);
        free(v->u.list.items);
        break;
    case VAL_TERM:
        free(v->u.term.name);
        for (size_t i = 0; i < v->u.term.len; i++)
            value_free(&v->u.term.args[i]);
        free(v->u.term.args);
        break;
    case VAL_INT:
        break;
    }
    memset(v, 0, sizeof(*v));
}

bool value_equal(const Value *a, const Value *b) {
    if (a->kind != b->kind)
        return false;
    switch (a->kind) {
    case VAL_ATOM:
    case VAL_STR:
        return strcmp(a->u.str, b->u.str) == 0;
    case VAL_INT:
        return a->u.integer == b->u.integer;
    case VAL_LIST:
        if (a->u.list.len != b->u.list.len)
            return false;
        for (size_t i = 0; i < a->u.list.len; i++)
            if (!value_equal(&a->u.list.items[i], &b->u.list.items[i]))
                return false;
        return true;
    case VAL_TERM:
        if (strcmp(a->u.term.name, b->u.term.name) != 0 ||
            a->u.term.len != b->u.term.len)
            return false;
        for (size_t i = 0; i < a->u.term.len; i++)
            if (!value_equal(&a->u.term.args[i], &b->u.term.args[i]))
                return false;
        return true;
    }
    return false;
}

static void sb_add_quoted(StrBuf *out, const char *s) {
    sb_addc(out, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"':
            sb_add(out, "\\\"");
            break;
        case '\\':
            sb_add(out, "\\\\");
            break;
        case '\n':
            sb_add(out, "\\n");
            break;
        case '\t':
            sb_add(out, "\\t");
            break;
        case '\r':
            sb_add(out, "\\r");
            break;
        default:
            sb_addc(out, (char)*p);
            break;
        }
    }
    sb_addc(out, '"');
}

void value_render_into(const Value *v, bool quoted, StrBuf *out) {
    switch (v->kind) {
    case VAL_ATOM:
        sb_add(out, v->u.str);
        break;
    case VAL_STR:
        if (quoted)
            sb_add_quoted(out, v->u.str);
        else
            sb_add(out, v->u.str);
        break;
    case VAL_INT:
        sb_add_i64(out, v->u.integer);
        break;
    case VAL_LIST:
        sb_addc(out, '[');
        for (size_t i = 0; i < v->u.list.len; i++) {
            if (i)
                sb_add(out, ", ");
            value_render_into(&v->u.list.items[i], quoted, out);
        }
        sb_addc(out, ']');
        break;
    case VAL_TERM:
        sb_add(out, v->u.term.name);
        if (v->u.term.len > 0) {
            sb_addc(out, '(');
            for (size_t i = 0; i < v->u.term.len; i++) {
                if (i)
                    sb_add(out, ", ");
                value_render_into(&v->u.term.args[i], quoted, out);
            }
            sb_addc(out, ')');
        }
        break;
    }
}

char *value_render(const Value *v, bool quoted) {
    StrBuf out;
    sb_init(&out);
    value_render_into(v, quoted, &out);
    return sb_take(&out);
}

/* --------------------------------------------------------------------- */
/* Environments                                                         */
/* --------------------------------------------------------------------- */

void env_init(Env *env) {
    env->top = xcalloc(1, sizeof(Scope));
}

void env_push_scope(Env *env) {
    Scope *s = xcalloc(1, sizeof(*s));
    s->parent = env->top;
    env->top = s;
}

void env_pop_scope(Env *env) {
    if (!env->top)
        return;
    Scope *s = env->top;
    env->top = s->parent;
    EnvBinding *b = s->bindings;
    while (b) {
        EnvBinding *next = b->next;
        free(b->name);
        value_free(&b->value);
        free(b);
        b = next;
    }
    free(s);
}

void env_free(Env *env) {
    while (env->top)
        env_pop_scope(env);
}

static EnvBinding *env_find_scope(Scope *scope, const char *name) {
    for (EnvBinding *b = scope->bindings; b; b = b->next)
        if (strcmp(b->name, name) == 0)
            return b;
    return NULL;
}

void env_declare(Env *env, const char *name, const Value *value) {
    EnvBinding *b = env_find_scope(env->top, name);
    if (b) {
        value_free(&b->value);
        b->value = value_clone(value);
        return;
    }
    b = xcalloc(1, sizeof(*b));
    b->name = xstrdup(name);
    b->value = value_clone(value);
    b->next = env->top->bindings;
    env->top->bindings = b;
}

bool env_assign(Env *env, const char *name, const Value *value) {
    for (Scope *s = env->top; s; s = s->parent) {
        EnvBinding *b = env_find_scope(s, name);
        if (b) {
            value_free(&b->value);
            b->value = value_clone(value);
            return true;
        }
    }
    return false;
}

bool env_get(const Env *env, const char *name, Value *out) {
    for (Scope *s = env->top; s; s = s->parent) {
        EnvBinding *b = env_find_scope(s, name);
        if (b) {
            *out = value_clone(&b->value);
            return true;
        }
    }
    return false;
}

/* --------------------------------------------------------------------- */
/* Rule bindings                                                         */
/* --------------------------------------------------------------------- */

void bindings_init(Bindings *b) {
    memset(b, 0, sizeof(*b));
}

void bindings_free(Bindings *b) {
    for (size_t i = 0; i < b->len; i++) {
        free(b->items[i].name);
        value_free(&b->items[i].value);
    }
    free(b->items);
    memset(b, 0, sizeof(*b));
}

Bindings *bindings_clone(const Bindings *b) {
    Bindings *out = xcalloc(1, sizeof(*out));
    if (b->len) {
        out->items = xcalloc(b->len, sizeof(BindPair));
        out->len = out->cap = b->len;
        for (size_t i = 0; i < b->len; i++) {
            out->items[i].name = xstrdup(b->items[i].name);
            out->items[i].value = value_clone(&b->items[i].value);
        }
    }
    return out;
}

const Value *bindings_get(const Bindings *b, const char *name) {
    for (size_t i = 0; i < b->len; i++)
        if (strcmp(b->items[i].name, name) == 0)
            return &b->items[i].value;
    return NULL;
}

void bindings_set(Bindings *b, const char *name, const Value *value) {
    size_t i = 0;
    while (i < b->len && strcmp(b->items[i].name, name) < 0)
        i++;
    if (i < b->len && strcmp(b->items[i].name, name) == 0) {
        value_free(&b->items[i].value);
        b->items[i].value = value_clone(value);
        return;
    }
    if (b->len == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 4;
        b->items = xrealloc(b->items, b->cap * sizeof(BindPair));
    }
    if (i < b->len)
        memmove(&b->items[i + 1], &b->items[i],
                (b->len - i) * sizeof(BindPair));
    b->items[i].name = xstrdup(name);
    b->items[i].value = value_clone(value);
    b->len++;
}

/* --------------------------------------------------------------------- */
/* Evaluator                                                            */
/* --------------------------------------------------------------------- */

bool is_builtin_name(const char *name) {
    static const char *const names[] = {
        "पाठ", "बड़ा", "छोटा", "लंबाई", "संख्या", "तत्व",
        "फ़ाइल_पढ़ो", "पंक्तियाँ", "विभाजन"
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (strcmp(name, names[i]) == 0)
            return true;
    return false;
}

FuncDecl *find_function(Program *prog, const char *name) {
    for (size_t i = 0; i < prog->len; i++)
        if (prog->items[i].kind == IT_FUNC &&
            strcmp(prog->items[i].u.func.name, name) == 0)
            return &prog->items[i].u.func;
    return NULL;
}

static bool truthy(const Value *v) {
    switch (v->kind) {
    case VAL_ATOM:
        return strcmp(v->u.str, "असत्य") != 0;
    case VAL_STR:
        return v->u.str[0] != '\0';
    case VAL_INT:
        return v->u.integer != 0;
    case VAL_LIST:
        return v->u.list.len != 0;
    case VAL_TERM:
        return true;
    }
    return false;
}

static bool compare_values(CmpOp op, const Value *l, const Value *r, int line,
                           LangError *err, bool *result) {
    if (op == CMP_EQ || op == CMP_NE) {
        bool eq = value_equal(l, r);
        *result = (op == CMP_EQ) ? eq : !eq;
        return true;
    }
    int ord;
    if (l->kind == VAL_INT && r->kind == VAL_INT) {
        ord = (l->u.integer > r->u.integer) - (l->u.integer < r->u.integer);
    } else if (l->kind == VAL_STR && r->kind == VAL_STR) {
        int c = strcmp(l->u.str, r->u.str);
        ord = (c > 0) - (c < 0);
    } else {
        char *a = value_render(l, false);
        char *b = value_render(r, false);
        lang_error_set(err, line,
                       "%s और %s की तुलना नहीं हो सकती (पूर्णांक या स्ट्रिंग उपयोग करें)",
                       a, b);
        free(a);
        free(b);
        return false;
    }
    switch (op) {
    case CMP_LT:
        *result = ord < 0;
        break;
    case CMP_LE:
        *result = ord <= 0;
        break;
    case CMP_GT:
        *result = ord > 0;
        break;
    case CMP_GE:
        *result = ord >= 0;
        break;
    default:
        *result = false;
        break;
    }
    return true;
}

static bool apply_builtin(const char *name, Value *args, size_t nargs, int line,
                          LangError *err, Value *result) {
    if (strcmp(name, "पाठ") == 0 || strcmp(name, "बड़ा") == 0 ||
        strcmp(name, "छोटा") == 0 || strcmp(name, "लंबाई") == 0 ||
        strcmp(name, "संख्या") == 0 || strcmp(name, "फ़ाइल_पढ़ो") == 0 ||
        strcmp(name, "पंक्तियाँ") == 0) {
        if (nargs != 1) {
            lang_error_set(err, line,
                           "%s() ठीक 1 तर्क चाहता है, मिले %zu", name, nargs);
            return false;
        }
    }
    if (strcmp(name, "पाठ") == 0) {
        StrBuf sb;
        sb_init(&sb);
        value_render_into(&args[0], false, &sb);
        *result = value_str(sb.data ? sb.data : "");
        sb_free(&sb);
        return true;
    }
    if (strcmp(name, "बड़ा") == 0 || strcmp(name, "छोटा") == 0) {
        bool upper = strcmp(name, "बड़ा") == 0;
        char *text = value_render(&args[0], false);
        for (char *p = text; *p; p++) {
            unsigned char c = (unsigned char)*p;
            if (c >= 'a' && c <= 'z' && upper)
                *p = (char)(c - 'a' + 'A');
            else if (c >= 'A' && c <= 'Z' && !upper)
                *p = (char)(c - 'A' + 'a');
        }
        *result = value_str(text);
        free(text);
        return true;
    }
    if (strcmp(name, "लंबाई") == 0) {
        int64_t n;
        switch (args[0].kind) {
        case VAL_STR:
        case VAL_ATOM:
            n = (int64_t)utf8_count(args[0].u.str, strlen(args[0].u.str));
            break;
        case VAL_LIST:
            n = (int64_t)args[0].u.list.len;
            break;
        case VAL_TERM:
            n = (int64_t)args[0].u.term.len;
            break;
        default:
            lang_error_set(err, line, "लंबाई() पाठ, सूची या पद चाहता है");
            return false;
        }
        *result = value_int(n);
        return true;
    }
    if (strcmp(name, "संख्या") == 0) {
        const Value *v = &args[0];
        if (v->kind == VAL_INT) {
            *result = value_int(v->u.integer);
            return true;
        }
        if (v->kind != VAL_STR && v->kind != VAL_ATOM) {
            lang_error_set(err, line,
                           "संख्या() पूर्णांक, स्ट्रिंग या परमाणु चाहता है");
            return false;
        }
        const char *s = v->u.str;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' ||
               *s == '\f' || *s == '\v')
            s++;
        bool neg = false;
        if (*s == '+' || *s == '-') {
            neg = *s == '-';
            s++;
        }
        uint64_t limit = neg ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
        uint64_t value = 0;
        const char *digits = s;
        while (*s >= '0' && *s <= '9') {
            unsigned d = (unsigned)(*s - '0');
            if (value > (limit - d) / 10u) {
                lang_error_set(err, line,
                               "'%s' को पूर्णांक के रूप में पढ़ा नहीं जा सका",
                               v->u.str);
                return false;
            }
            value = value * 10u + d;
            s++;
        }
        const char *tail = s;
        while (*tail == ' ' || *tail == '\t' || *tail == '\n' || *tail == '\r' ||
               *tail == '\f' || *tail == '\v')
            tail++;
        if (s == digits || *tail != '\0') {
            lang_error_set(err, line,
                           "'%s' को पूर्णांक के रूप में पढ़ा नहीं जा सका",
                           v->u.str);
            return false;
        }
        int64_t out;
        if (neg)
            out = value == (uint64_t)INT64_MAX + 1u
                      ? INT64_MIN
                      : -(int64_t)value;
        else
            out = (int64_t)value;
        *result = value_int(out);
        return true;
    }
    if (strcmp(name, "फ़ाइल_पढ़ो") == 0) {
        char *path = value_render(&args[0], false);
        FILE *f = fopen(path, "rb");
        if (!f) {
            lang_error_set(err, line, "फ़ाइल '%s' पढ़ी नहीं जा सकी: %s", path,
                           strerror(errno));
            free(path);
            return false;
        }
        StrBuf data;
        sb_init(&data);
        char buf[4096];
        bool read_ok = true;
        for (;;) {
            size_t n = fread(buf, 1, sizeof buf, f);
            if (n)
                sb_addn(&data, buf, n);
            if (n < sizeof buf) {
                if (ferror(f)) {
                    read_ok = false;
                    break;
                }
                if (feof(f))
                    break;
            }
        }
        fclose(f);
        if (!read_ok) {
            lang_error_set(err, line, "फ़ाइल '%s' पढ़ी नहीं जा सकी: %s", path,
                           strerror(errno));
            free(path);
            sb_free(&data);
            return false;
        }
        if (!utf8_valid(data.data ? data.data : "", data.len)) {
            lang_error_set(err, line,
                           "फ़ाइल '%s' में अवैध UTF-8 है", path);
            free(path);
            sb_free(&data);
            return false;
        }
        if (memchr(data.data ? data.data : "", '\0', data.len) != NULL) {
            lang_error_set(err, line,
                           "फ़ाइल '%s' में NUL बाइट समर्थित नहीं है", path);
            free(path);
            sb_free(&data);
            return false;
        }
        *result = value_str(data.data ? data.data : "");
        free(path);
        sb_free(&data);
        return true;
    }
    if (strcmp(name, "पंक्तियाँ") == 0) {
        char *text = value_render(&args[0], false);
        size_t n = strlen(text);
        size_t cap = 0, count = 0;
        Value *items = NULL;
        if (n > 0) {
            size_t pos = 0;
            while (pos < n) {
                size_t start = pos;
                while (pos < n && text[pos] != '\n')
                    pos++;
                size_t end = pos;
                if (pos < n && text[pos] == '\n')
                    pos++;
                while (end > start && text[end - 1] == '\r')
                    end--;
                if (count == cap) {
                    cap = cap ? cap * 2 : 4;
                    items = xrealloc(items, cap * sizeof(Value));
                }
                char *line = xstrndup(text + start, end - start);
                items[count++] = value_str(line);
                free(line);
            }
        }
        free(text);
        if (count == 0) {
            free(items);
            *result = value_list(0, NULL);
        } else {
            Value v = value_empty(VAL_LIST);
            v.u.list.items = items;
            v.u.list.len = count;
            *result = v;
        }
        return true;
    }
    if (strcmp(name, "तत्व") == 0) {
        if (nargs != 2) {
            lang_error_set(err, line,
                           "तत्व() ठीक 2 तर्क चाहता है, मिले %zu", nargs);
            return false;
        }
        if (args[1].kind != VAL_INT) {
            char *shown = value_render(&args[1], false);
            lang_error_set(err, line,
                           "तत्व() का सूचकांक पूर्णांक होना चाहिए, मिला %s",
                           shown);
            free(shown);
            return false;
        }
        int64_t index = args[1].u.integer;
        if (index < 0) {
            lang_error_set(err, line,
                           "तत्व() का सूचकांक ऋणात्मक नहीं हो सकता");
            return false;
        }
        bool found = false;
        Value picked = value_empty(VAL_INT);
        size_t idx = (size_t)index;
        switch (args[0].kind) {
        case VAL_LIST:
            if (idx < args[0].u.list.len) {
                picked = value_clone(&args[0].u.list.items[idx]);
                found = true;
            }
            break;
        case VAL_TERM:
            if (idx < args[0].u.term.len) {
                picked = value_clone(&args[0].u.term.args[idx]);
                found = true;
            }
            break;
        case VAL_STR:
        case VAL_ATOM: {
            size_t len = strlen(args[0].u.str);
            size_t at = utf8_nth_byte(args[0].u.str, len, idx);
            if (at < len) {
                size_t clen = utf8_decode(args[0].u.str + at, len - at, NULL);
                if (clen == 0)
                    clen = 1;
                char one[5] = {0};
                memcpy(one, args[0].u.str + at, clen);
                picked = value_str(one);
                found = true;
            }
            break;
        }
        case VAL_INT:
            break;
        }
        if (!found) {
            lang_error_set(err, line,
                           "तत्व() का सूचकांक %lld सीमा से बाहर है",
                           (long long)index);
            return false;
        }
        *result = picked;
        return true;
    }
    if (strcmp(name, "विभाजन") == 0) {
        if (nargs != 2) {
            lang_error_set(err, line,
                           "विभाजन() ठीक 2 तर्क चाहता है, मिले %zu", nargs);
            return false;
        }
        char *text = value_render(&args[0], false);
        char *sep = value_render(&args[1], false);
        Value *items = NULL;
        size_t count = 0, cap = 0;
        if (sep[0] == '\0') {
            size_t n = strlen(text), i = 0;
            while (i < n) {
                size_t clen = utf8_decode(text + i, n - i, NULL);
                if (clen == 0)
                    clen = 1;
                if (count == cap) {
                    cap = cap ? cap * 2 : 4;
                    items = xrealloc(items, cap * sizeof(Value));
                }
                char *one = xstrndup(text + i, clen);
                items[count++] = value_str(one);
                free(one);
                i += clen;
            }
        } else {
            size_t sep_len = strlen(sep);
            const char *p = text;
            for (;;) {
                char *hit = strstr(p, sep);
                size_t n = hit ? (size_t)(hit - p) : strlen(p);
                if (count == cap) {
                    cap = cap ? cap * 2 : 4;
                    items = xrealloc(items, cap * sizeof(Value));
                }
                char *piece = xstrndup(p, n);
                items[count++] = value_str(piece);
                free(piece);
                if (!hit)
                    break;
                p = hit + sep_len;
            }
        }
        free(text);
        free(sep);
        if (count == 0) {
            free(items);
            *result = value_list(0, NULL);
        } else {
            Value v = value_empty(VAL_LIST);
            v.u.list.items = items;
            v.u.list.len = count;
            *result = v;
        }
        return true;
    }
    lang_error_set(err, line, "अज्ञात अंतर्निहित फलन '%s'", name);
    return false;
}

static bool arith(ArithOp op, Value *a, Value *b, int line, LangError *err,
                  Value *result) {
    if (op == AR_ADD) {
        if (a->kind == VAL_INT && b->kind == VAL_INT) {
            int64_t r;
            if (__builtin_add_overflow(a->u.integer, b->u.integer, &r)) {
                lang_error_set(err, line, "'+' में पूर्णांक अतिप्रवाह");
                return false;
            }
            *result = value_int(r);
            return true;
        }
        StrBuf sb;
        sb_init(&sb);
        value_render_into(a, false, &sb);
        value_render_into(b, false, &sb);
        *result = value_str(sb.data ? sb.data : "");
        sb_free(&sb);
        return true;
    }
    if (a->kind != VAL_INT || b->kind != VAL_INT) {
        char *x = value_render(a, false);
        char *y = value_render(b, false);
        lang_error_set(err, line,
                       "अंकगणित पूर्णांक चाहता है, मिले %s और %s", x, y);
        free(x);
        free(y);
        return false;
    }
    int64_t x = a->u.integer, y = b->u.integer, r;
    switch (op) {
    case AR_SUB:
        if (__builtin_sub_overflow(x, y, &r)) {
            lang_error_set(err, line, "'-' में पूर्णांक अतिप्रवाह");
            return false;
        }
        *result = value_int(r);
        return true;
    case AR_MUL:
        if (__builtin_mul_overflow(x, y, &r)) {
            lang_error_set(err, line, "'*' में पूर्णांक अतिप्रवाह");
            return false;
        }
        *result = value_int(r);
        return true;
    case AR_DIV:
        if (y == 0) {
            lang_error_set(err, line, "शून्य से भाग");
            return false;
        }
        if (x == INT64_MIN && y == -1) {
            lang_error_set(err, line, "'/' में पूर्णांक अतिप्रवाह");
            return false;
        }
        *result = value_int(x / y);
        return true;
    case AR_ADD:
        break;
    }
    return false;
}

bool eval_condition(const Expr *e, Env *env, Program *prog, int line, int depth,
                    StrBuf *out, LangError *err, bool *result) {
    if (e->kind == EX_CMP) {
        Value l, r;
        if (!eval_expr(e->u.cmp.left, env, prog, line, depth, out, err, &l))
            return false;
        if (!eval_expr(e->u.cmp.right, env, prog, line, depth, out, err, &r)) {
            value_free(&l);
            return false;
        }
        bool ok = compare_values(e->u.cmp.op, &l, &r, line, err, result);
        value_free(&l);
        value_free(&r);
        return ok;
    }
    Value v;
    if (!eval_expr(e, env, prog, line, depth, out, err, &v))
        return false;
    *result = truthy(&v);
    value_free(&v);
    return true;
}

static bool call_function(FuncDecl *func, Value *args, size_t nargs,
                          Program *prog, int line, int depth, StrBuf *out,
                          LangError *err, Value *result) {
    if (nargs != func->param_len) {
        lang_error_set(err, line, "फलन '%s' को %zu तर्क चाहिए, मिले %zu",
                       func->name, func->param_len, nargs);
        return false;
    }
    if (depth >= (int)NECTAR_MAX_CALL_DEPTH) {
        lang_error_set(err, line,
                       "फलन आह्वान %u स्तरों से आगे बढ़ गया (अनंत पुनरावृत्ति?)",
                       NECTAR_MAX_CALL_DEPTH);
        return false;
    }
    Env env;
    env_init(&env);
    for (size_t i = 0; i < nargs; i++)
        env_declare(&env, func->params[i], &args[i]);
    bool returned = false;
    Value retval = value_empty(VAL_INT);
    bool ok = exec_statements(func->body, func->body_len, &env, prog, out,
                              depth + 1, err, &retval, &returned);
    env_free(&env);
    if (!ok) {
        value_free(&retval);
        return false;
    }
    if (!returned) {
        value_free(&retval);
        lang_error_set(err, func->line,
                       "फलन '%s' ने 'वापस' के बिना समाप्त हो गया",
                       func->name);
        return false;
    }
    *result = retval;
    return true;
}

bool eval_expr(const Expr *e, Env *env, Program *prog, int line, int depth,
               StrBuf *out, LangError *err, Value *result) {
    switch (e->kind) {
    case EX_ATOM: {
        Value found;
        if (env_get(env, e->u.atom, &found)) {
            *result = found;
        } else {
            *result = value_atom(e->u.atom);
        }
        return true;
    }
    case EX_INT:
        *result = value_int(e->u.integer);
        return true;
    case EX_STR:
        *result = value_str(e->u.str);
        return true;
    case EX_VAR: {
        if (env_get(env, e->u.var, result))
            return true;
        lang_error_set(err, line, "अबद्ध चर '%s'", e->u.var);
        return false;
    }
    case EX_LIST: {
        Value v = value_empty(VAL_LIST);
        size_t n = e->u.list.len;
        v.u.list.items = xcalloc(n ? n : 1, sizeof(Value));
        v.u.list.len = n;
        for (size_t i = 0; i < n; i++) {
            if (!eval_expr(e->u.list.items[i], env, prog, line, depth, out,
                           err, &v.u.list.items[i])) {
                for (size_t j = 0; j < i; j++)
                    value_free(&v.u.list.items[j]);
                free(v.u.list.items);
                return false;
            }
        }
        *result = v;
        return true;
    }
    case EX_CALL: {
        size_t n = e->u.call.len;
        Value *args = xcalloc(n ? n : 1, sizeof(Value));
        for (size_t i = 0; i < n; i++) {
            if (!eval_expr(e->u.call.args[i], env, prog, line, depth, out, err,
                           &args[i])) {
                for (size_t j = 0; j < i; j++)
                    value_free(&args[j]);
                free(args);
                return false;
            }
        }
        bool ok;
        FuncDecl *fn = find_function(prog, e->u.call.name);
        if (fn)
            ok = call_function(fn, args, n, prog, line, depth, out, err,
                               result);
        else if (is_builtin_name(e->u.call.name))
            ok = apply_builtin(e->u.call.name, args, n, line, err, result);
        else {
            *result = value_term(e->u.call.name, n, args);
            ok = true;
        }
        for (size_t i = 0; i < n; i++)
            value_free(&args[i]);
        free(args);
        return ok;
    }
    case EX_NEG: {
        Value v;
        if (!eval_expr(e->u.neg, env, prog, line, depth, out, err, &v))
            return false;
        if (v.kind != VAL_INT) {
            char *shown = value_render(&v, false);
            lang_error_set(err, line,
                           "एकघात '-' पूर्णांक चाहता है, मिला %s", shown);
            free(shown);
            value_free(&v);
            return false;
        }
        if (v.u.integer == INT64_MIN) {
            lang_error_set(err, line, "'-' में पूर्णांक अतिप्रवाह");
            value_free(&v);
            return false;
        }
        *result = value_int(-v.u.integer);
        value_free(&v);
        return true;
    }
    case EX_ARITH: {
        Value a, b;
        if (!eval_expr(e->u.arith.left, env, prog, line, depth, out, err, &a))
            return false;
        if (!eval_expr(e->u.arith.right, env, prog, line, depth, out, err,
                       &b)) {
            value_free(&a);
            return false;
        }
        bool ok = arith(e->u.arith.op, &a, &b, line, err, result);
        value_free(&a);
        value_free(&b);
        return ok;
    }
    case EX_CMP:
        lang_error_set(err, line,
                       "तुलना को मान के रूप में उपयोग नहीं किया जा सकता");
        return false;
    }
    lang_error_set(err, line, "अमान्य व्यंजक");
    return false;
}

bool exec_statements(Stmt **stmts, size_t len, Env *env, Program *prog,
                     StrBuf *out, int depth, LangError *err, Value *retval,
                     bool *returned) {
    for (size_t i = 0; i < len; i++) {
        Stmt *s = stmts[i];
        switch (s->kind) {
        case ST_LET: {
            Value v;
            if (!eval_expr(s->u.let.value, env, prog, s->line, depth, out, err,
                           &v))
                return false;
            env_declare(env, s->u.let.name, &v);
            value_free(&v);
            break;
        }
        case ST_ASSIGN: {
            Value v;
            if (!eval_expr(s->u.assign.value, env, prog, s->line, depth, out,
                           err, &v))
                return false;
            bool ok = env_assign(env, s->u.assign.name, &v);
            value_free(&v);
            if (!ok) {
                lang_error_set(err, s->line,
                               "अपरिभाषित चर '%s'; पहले 'चर' से घोषित करें",
                               s->u.assign.name);
                return false;
            }
            break;
        }
        case ST_PRINT: {
            Value v;
            if (!eval_expr(s->u.print, env, prog, s->line, depth, out, err,
                           &v))
                return false;
            value_render_into(&v, false, out);
            sb_addc(out, '\n');
            value_free(&v);
            break;
        }
        case ST_RETURN: {
            Value v;
            if (!eval_expr(s->u.return_value, env, prog, s->line, depth, out,
                           err, &v))
                return false;
            *retval = v;
            *returned = true;
            return true;
        }
        case ST_IF: {
            bool cond;
            if (!eval_condition(s->u.ifs.cond, env, prog, s->line, depth, out,
                                err, &cond))
                return false;
            Stmt **body = cond ? s->u.ifs.then_body : s->u.ifs.else_body;
            size_t n = cond ? s->u.ifs.then_len : s->u.ifs.else_len;
            if (!exec_statements(body, n, env, prog, out, depth, err, retval,
                                 returned))
                return false;
            if (*returned)
                return true;
            break;
        }
        case ST_WHILE: {
            unsigned iterations = 0;
            for (;;) {
                bool cond;
                if (!eval_condition(s->u.while_stmt.cond, env, prog, s->line,
                                    depth, out, err, &cond))
                    return false;
                if (!cond)
                    break;
                iterations++;
                if (iterations > NECTAR_MAX_LOOP_ITERS) {
                    lang_error_set(
                        err, s->line,
                        "'जबतक' लूप %u पुनरावृत्तियों से आगे बढ़ गया",
                        NECTAR_MAX_LOOP_ITERS);
                    return false;
                }
                if (!exec_statements(s->u.while_stmt.body,
                                     s->u.while_stmt.body_len, env, prog, out,
                                     depth, err, retval, returned))
                    return false;
                if (*returned)
                    return true;
            }
            break;
        }
        }
    }
    return true;
}
