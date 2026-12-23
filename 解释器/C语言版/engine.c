#include "nectar.h"

#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

/* --------------------------------------------------------------------- */
/* String-keyed open-addressing index                                    */
/* --------------------------------------------------------------------- */

typedef struct StrIndex {
    char **keys;
    size_t *vals;
    unsigned char *state; /* 0 empty, 1 used, 2 tombstone */
    size_t cap;
    size_t size;
    size_t filled;
} StrIndex;

static uint64_t hash_text(const char *s) {
    uint64_t h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= *p;
        h *= 1099511628211ULL;
    }
    return h;
}

static void si_rehash(StrIndex *t, size_t cap) {
    char **old_keys = t->keys;
    size_t *old_vals = t->vals;
    unsigned char *old_state = t->state;
    size_t old_cap = t->cap;

    t->keys = xcalloc(cap, sizeof(char *));
    t->vals = xcalloc(cap, sizeof(size_t));
    t->state = xcalloc(cap, sizeof(unsigned char));
    t->cap = cap;
    t->size = 0;
    t->filled = 0;
    for (size_t i = 0; i < old_cap; i++) {
        if (old_state[i] != 1)
            continue;
        size_t at = (size_t)(hash_text(old_keys[i]) & (uint64_t)(cap - 1));
        while (t->state[at] == 1)
            at = (at + 1) & (cap - 1);
        t->state[at] = 1;
        t->keys[at] = old_keys[i];
        t->vals[at] = old_vals[i];
        t->size++;
    }
    t->filled = t->size;
    free(old_keys);
    free(old_vals);
    free(old_state);
}

static void si_init(StrIndex *t) {
    memset(t, 0, sizeof(*t));
}

static void si_free(StrIndex *t) {
    for (size_t i = 0; i < t->cap; i++)
        if (t->state[i] == 1)
            free(t->keys[i]);
    free(t->keys);
    free(t->vals);
    free(t->state);
    memset(t, 0, sizeof(*t));
}

static size_t si_find(const StrIndex *t, const char *key, bool *found) {
    if (t->cap == 0) {
        *found = false;
        return 0;
    }
    size_t at = (size_t)(hash_text(key) & (uint64_t)(t->cap - 1));
    for (;;) {
        if (t->state[at] == 0) {
            *found = false;
            return at;
        }
        if (t->state[at] == 1 && strcmp(t->keys[at], key) == 0) {
            *found = true;
            return at;
        }
        at = (at + 1) & (t->cap - 1);
    }
}

static bool si_get(const StrIndex *t, const char *key, size_t *value) {
    bool found = false;
    size_t at = si_find(t, key, &found);
    if (found && value)
        *value = t->vals[at];
    return found;
}

/* Returns true if the key was newly inserted; false if it already existed
 * (in which case its value is updated). */
static bool si_put(StrIndex *t, const char *key, size_t value) {
    if (t->cap == 0)
        si_rehash(t, 64);
    else if ((t->filled + 1) * 10 >= t->cap * 7)
        si_rehash(t, t->cap * 2);

    size_t at = (size_t)(hash_text(key) & (uint64_t)(t->cap - 1));
    size_t first_tomb = SIZE_MAX;
    for (;;) {
        if (t->state[at] == 0) {
            size_t use = first_tomb != SIZE_MAX ? first_tomb : at;
            if (first_tomb == SIZE_MAX)
                t->filled++;
            t->state[use] = 1;
            t->keys[use] = xstrdup(key);
            t->vals[use] = value;
            t->size++;
            return true;
        }
        if (t->state[at] == 2) {
            if (first_tomb == SIZE_MAX)
                first_tomb = at;
        } else if (strcmp(t->keys[at], key) == 0) {
            t->vals[at] = value;
            return false;
        }
        at = (at + 1) & (t->cap - 1);
    }
}

static bool si_remove(StrIndex *t, const char *key, size_t *value) {
    bool found = false;
    size_t at = si_find(t, key, &found);
    if (!found)
        return false;
    if (value)
        *value = t->vals[at];
    free(t->keys[at]);
    t->keys[at] = NULL;
    t->state[at] = 2;
    t->size--;
    return true;
}

/* --------------------------------------------------------------------- */
/* Engine data                                                           */
/* --------------------------------------------------------------------- */

typedef struct FactSlot {
    Value term;
    bool derived;
    bool alive;
} FactSlot;

typedef struct Engine {
    Program *prog;
    StrIndex declared;
    StrIndex fired;
    RuleDecl **rules;
    size_t rule_len, rule_cap;
    FactSlot *slots;
    size_t slot_len, slot_cap;
    StrIndex live; /* repr -> slot index */
    StrBuf output;
    FiringInfo *firings;
    size_t firing_len, firing_cap;
    size_t rounds;
    LangError err;
    bool failed;
} Engine;

static long now_ms(void);

static void rules_push(Engine *e, RuleDecl *rule) {
    if (e->rule_len == e->rule_cap) {
        e->rule_cap = e->rule_cap ? e->rule_cap * 2 : 8;
        e->rules = xrealloc(e->rules, e->rule_cap * sizeof(*e->rules));
    }
    e->rules[e->rule_len++] = rule;
}

static const char *head_name_expr(const Expr *e) {
    if (e->kind == EX_ATOM)
        return e->u.atom;
    if (e->kind == EX_CALL)
        return e->u.call.name;
    return NULL;
}

/* Build a ground value from a fully validated fact argument. */
static bool ground_expr(const Expr *ex, int line, LangError *err, Value *out) {
    switch (ex->kind) {
    case EX_ATOM:
        *out = value_atom(ex->u.atom);
        return true;
    case EX_INT:
        *out = value_int(ex->u.integer);
        return true;
    case EX_STR:
        *out = value_str(ex->u.str);
        return true;
    case EX_LIST: {
        size_t n = ex->u.list.len;
        Value *items = xcalloc(n ? n : 1, sizeof(Value));
        for (size_t i = 0; i < n; i++) {
            if (!ground_expr(ex->u.list.items[i], line, err, &items[i])) {
                for (size_t j = 0; j < i; j++)
                    value_free(&items[j]);
                free(items);
                return false;
            }
        }
        Value v;
        memset(&v, 0, sizeof v);
        v.kind = VAL_LIST;
        v.u.list.items = items;
        v.u.list.len = n;
        *out = v;
        return true;
    }
    case EX_CALL: {
        size_t n = ex->u.call.len;
        Value *items = xcalloc(n ? n : 1, sizeof(Value));
        for (size_t i = 0; i < n; i++) {
            if (!ground_expr(ex->u.call.args[i], line, err, &items[i])) {
                for (size_t j = 0; j < i; j++)
                    value_free(&items[j]);
                free(items);
                return false;
            }
        }
        Value v;
        memset(&v, 0, sizeof v);
        v.kind = VAL_TERM;
        v.u.term.name = xstrdup(ex->u.call.name);
        v.u.term.args = items;
        v.u.term.len = n;
        *out = v;
        return true;
    }
    default:
        lang_error_set(err, line, "तथ्य के तर्क ठोस मान होने चाहिए");
        return false;
    }
}

static int insert_fact(Engine *e, Value term, bool derived, int line,
                       bool *fresh) {
    char *key = value_render(&term, true);
    if (si_get(&e->live, key, NULL)) {
        free(key);
        value_free(&term);
        *fresh = false;
        return 1;
    }
    if (e->live.size >= NECTAR_MAX_FACTS) {
        lang_error_set(
            &e->err, line,
            "तथ्य सीमा %u पार हो गई (अनियंत्रित व्युत्पत्ति?)",
            NECTAR_MAX_FACTS);
        e->failed = true;
        free(key);
        value_free(&term);
        return 0;
    }
    if (e->slot_len == e->slot_cap) {
        e->slot_cap = e->slot_cap ? e->slot_cap * 2 : 64;
        e->slots = xrealloc(e->slots, e->slot_cap * sizeof(*e->slots));
    }
    size_t idx = e->slot_len++;
    e->slots[idx].term = term;
    e->slots[idx].derived = derived;
    e->slots[idx].alive = true;
    si_put(&e->live, key, idx);
    free(key);
    *fresh = true;
    return 1;
}

static bool retract_fact(Engine *e, const char *key) {
    size_t idx = 0;
    if (!si_get(&e->live, key, &idx))
        return false;
    si_remove(&e->live, key, NULL);
    if (idx < e->slot_len) {
        e->slots[idx].alive = false;
        value_free(&e->slots[idx].term);
    }
    return true;
}

static bool load_engine(Engine *e) {
    Program *prog = e->prog;
    for (size_t ii = 0; ii < prog->len; ii++) {
        Item *it = &prog->items[ii];
        if (it->kind == IT_FACT) {
            FactDecl *f = &it->u.fact;
            size_t n = f->len;
            Value *args = xcalloc(n ? n : 1, sizeof(Value));
            for (size_t i = 0; i < n; i++) {
                if (!ground_expr(f->args[i], f->line, &e->err, &args[i])) {
                    for (size_t j = 0; j < i; j++)
                        value_free(&args[j]);
                    free(args);
                    e->failed = true;
                    return false;
                }
            }
            Value term = value_term(f->pred, n, args);
            for (size_t i = 0; i < n; i++)
                value_free(&args[i]);
            free(args);
            si_put(&e->declared, f->pred, 0);
            bool fresh = false;
            if (!insert_fact(e, term, false, f->line, &fresh))
                return false;
        } else if (it->kind == IT_RULE) {
            RuleDecl *r = &it->u.rule;
            for (size_t i = 0; i < e->rule_len; i++) {
                if (strcmp(e->rules[i]->name, r->name) == 0) {
                    lang_error_set(&e->err, r->line, "पुनरावृत्त नियम '%s'",
                                   r->name);
                    e->failed = true;
                    return false;
                }
            }
            for (size_t j = 0; j < r->action_len; j++) {
                Action *a = &r->actions[j];
                if (a->kind == ACT_ASSERT || a->kind == ACT_RETRACT) {
                    const char *head = head_name_expr(a->expr);
                    if (!head) {
                        lang_error_set(&e->err, a->line,
                                       "जोड़ो/हटाओ को विधेय पद चाहिए");
                        e->failed = true;
                        return false;
                    }
                    si_put(&e->declared, head, 0);
                }
            }
            rules_push(e, r);
        } else if (it->kind == IT_FUNC) {
            FuncDecl *fn = &it->u.func;
            if (is_builtin_name(fn->name)) {
                lang_error_set(&e->err, fn->line,
                               "'%s' एक आरक्षित अंतर्निहित नाम है", fn->name);
                e->failed = true;
                return false;
            }
            for (size_t j = 0; j < ii; j++) {
                if (prog->items[j].kind == IT_FUNC &&
                    strcmp(prog->items[j].u.func.name, fn->name) == 0) {
                    lang_error_set(&e->err, fn->line,
                                   "पुनरावृत्त फलन '%s'", fn->name);
                    e->failed = true;
                    return false;
                }
            }
        }
    }
    for (size_t ri = 0; ri < e->rule_len; ri++) {
        RuleDecl *r = e->rules[ri];
        for (size_t ci = 0; ci < r->cond_len; ci++) {
            Expr *cond = r->conds[ci];
            if (cond->kind == EX_CMP)
                continue;
            const char *head = head_name_expr(cond);
            if (head && !si_get(&e->declared, head, NULL)) {
                lang_error_set(&e->err, r->line,
                               "नियम '%s' में अपरिभाषित विधेय '%s'", r->name,
                               head);
                e->failed = true;
                return false;
            }
        }
    }
    return true;
}

/* --------------------------------------------------------------------- */
/* Matching                                                              */
/* --------------------------------------------------------------------- */

static bool unify_in_place(const Expr *pat, const Value *val, Bindings *b) {
    switch (pat->kind) {
    case EX_VAR: {
        const Value *bound = bindings_get(b, pat->u.var);
        if (bound)
            return value_equal(bound, val);
        bindings_set(b, pat->u.var, val);
        return true;
    }
    case EX_ATOM:
        return val->kind == VAL_ATOM && strcmp(val->u.str, pat->u.atom) == 0;
    case EX_INT:
        return val->kind == VAL_INT && val->u.integer == pat->u.integer;
    case EX_STR:
        return val->kind == VAL_STR && strcmp(val->u.str, pat->u.str) == 0;
    case EX_LIST:
        if (val->kind != VAL_LIST || val->u.list.len != pat->u.list.len)
            return false;
        for (size_t i = 0; i < pat->u.list.len; i++)
            if (!unify_in_place(pat->u.list.items[i], &val->u.list.items[i], b))
                return false;
        return true;
    case EX_CALL:
        if (val->kind != VAL_TERM ||
            strcmp(val->u.term.name, pat->u.call.name) != 0 ||
            val->u.term.len != pat->u.call.len)
            return false;
        for (size_t i = 0; i < pat->u.call.len; i++)
            if (!unify_in_place(pat->u.call.args[i], &val->u.term.args[i], b))
                return false;
        return true;
    default:
        return false;
    }
}

/* A bare atom in top-level pattern position denotes a zero-arity predicate. */
static bool match_pattern(const Expr *pat, const Value *val, Bindings *b) {
    if (pat->kind == EX_ATOM)
        return val->kind == VAL_TERM && val->u.term.len == 0 &&
               strcmp(val->u.term.name, pat->u.atom) == 0;
    return unify_in_place(pat, val, b);
}

static void env_from_bindings(Env *env, const Bindings *b) {
    env_init(env);
    for (size_t i = 0; i < b->len; i++)
        env_declare(env, b->items[i].name, &b->items[i].value);
}

typedef struct BindList {
    Bindings **items;
    size_t len, cap;
} BindList;

static void bindlist_push(BindList *v, Bindings *b) {
    if (v->len == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 8;
        v->items = xrealloc(v->items, v->cap * sizeof(*v->items));
    }
    v->items[v->len++] = b;
}

static void bindlist_free(BindList *v) {
    for (size_t i = 0; i < v->len; i++)
        bindings_free(v->items[i]);
    free(v->items);
    memset(v, 0, sizeof(*v));
}

static bool walk_rule(Engine *e, RuleDecl *rule, const size_t *snapshot,
                      size_t nsnap, size_t ci, Bindings *cur, BindList *out) {
    if (ci == rule->cond_len) {
        bindlist_push(out, bindings_clone(cur));
        return true;
    }
    Expr *cond = rule->conds[ci];
    if (cond->kind == EX_CMP) {
        Env env;
        env_from_bindings(&env, cur);
        bool result = false;
        bool ok = eval_condition(cond, &env, e->prog, rule->line, 0,
                                 &e->output, &e->err, &result);
        env_free(&env);
        if (!ok) {
            e->failed = true;
            return false;
        }
        if (result)
            return walk_rule(e, rule, snapshot, nsnap, ci + 1, cur, out);
        return true;
    }
    for (size_t i = 0; i < nsnap; i++) {
        size_t fi = snapshot[i];
        if (!e->slots[fi].alive)
            continue;
        Bindings *next = bindings_clone(cur);
        if (match_pattern(cond, &e->slots[fi].term, next)) {
            bool ok = walk_rule(e, rule, snapshot, nsnap, ci + 1, next, out);
            if (!ok) {
                bindings_free(next);
                return false;
            }
        }
        bindings_free(next);
    }
    return true;
}

static bool collect_rule(Engine *e, RuleDecl *rule, const size_t *snapshot,
                         size_t nsnap, BindList *out) {
    Bindings empty;
    bindings_init(&empty);
    bool ok = walk_rule(e, rule, snapshot, nsnap, 0, &empty, out);
    bindings_free(&empty);
    return ok;
}

static char *activation_key(const RuleDecl *rule, const Bindings *b) {
    StrBuf sb;
    sb_init(&sb);
    sb_add(&sb, rule->name);
    sb_addc(&sb, '|');
    for (size_t i = 0; i < b->len; i++) {
        sb_add(&sb, b->items[i].name);
        sb_addc(&sb, '=');
        value_render_into(&b->items[i].value, true, &sb);
        sb_addc(&sb, ';');
    }
    return sb_take(&sb);
}

static void snapshot_alive(const Engine *e, size_t **out, size_t *out_len) {
    size_t n = 0;
    for (size_t i = 0; i < e->slot_len; i++)
        if (e->slots[i].alive)
            n++;
    size_t *snap = xcalloc(n ? n : 1, sizeof(size_t));
    size_t k = 0;
    for (size_t i = 0; i < e->slot_len; i++)
        if (e->slots[i].alive)
            snap[k++] = i;
    *out = snap;
    *out_len = n;
}

/* --------------------------------------------------------------------- */
/* Firing and chaining                                                   */
/* --------------------------------------------------------------------- */

static void effects_push(char ***items, size_t *len, size_t *cap, char *s) {
    if (*len == *cap) {
        *cap = *cap ? *cap * 2 : 4;
        *items = xrealloc(*items, *cap * sizeof(**items));
    }
    (*items)[(*len)++] = s;
}

static bool eval_action_term(Engine *e, const Expr *ex, const Bindings *b,
                             int line, Value *out) {
    if (ex->kind == EX_ATOM) {
        *out = value_term(ex->u.atom, 0, NULL);
        return true;
    }
    if (ex->kind != EX_CALL) {
        lang_error_set(&e->err, line, "जोड़ो/हटाओ को विधेय पद चाहिए");
        e->failed = true;
        return false;
    }
    Env env;
    env_from_bindings(&env, b);
    size_t n = ex->u.call.len;
    Value *args = xcalloc(n ? n : 1, sizeof(Value));
    bool ok = true;
    for (size_t i = 0; i < n; i++) {
        if (!eval_expr(ex->u.call.args[i], &env, e->prog, line, 0, &e->output,
                       &e->err, &args[i])) {
            for (size_t j = 0; j < i; j++)
                value_free(&args[j]);
            ok = false;
            e->failed = true;
            break;
        }
    }
    env_free(&env);
    if (!ok) {
        free(args);
        return false;
    }
    *out = value_term(ex->u.call.name, n, args);
    for (size_t i = 0; i < n; i++)
        value_free(&args[i]);
    free(args);
    return true;
}

static void firing_push(Engine *e, FiringInfo f) {
    if (e->firing_len == e->firing_cap) {
        e->firing_cap = e->firing_cap ? e->firing_cap * 2 : 16;
        e->firings = xrealloc(e->firings,
                              e->firing_cap * sizeof(*e->firings));
    }
    e->firings[e->firing_len++] = f;
}

static bool fire_rule(Engine *e, RuleDecl *rule, const Bindings *b,
                      size_t round) {
    FiringInfo f;
    memset(&f, 0, sizeof f);
    f.round = round;
    f.rule = xstrdup(rule->name);
    f.binding_len = b->len;
    f.bindings = xcalloc(b->len ? b->len : 1, sizeof(FiringBinding));
    for (size_t i = 0; i < b->len; i++) {
        f.bindings[i].name = xstrdup(b->items[i].name);
        f.bindings[i].value = value_render(&b->items[i].value, true);
    }
    char **effects = NULL;
    size_t effect_len = 0, effect_cap = 0;
    for (size_t ai = 0; ai < rule->action_len; ai++) {
        Action *a = &rule->actions[ai];
        char *effect = NULL;
        if (a->kind == ACT_ASSERT) {
            Value term;
            if (!eval_action_term(e, a->expr, b, a->line, &term))
                goto record;
            char *text = value_render(&term, true);
            bool fresh = false;
            if (!insert_fact(e, term, true, a->line, &fresh)) {
                free(text);
                goto record;
            }
            if (fresh) {
                StrBuf sb;
                sb_init(&sb);
                sb_addf(&sb, "+ %s", text);
                effect = sb_take(&sb);
            } else {
                StrBuf sb;
                sb_init(&sb);
                sb_addf(&sb, "= %s (पहले से ज्ञात)", text);
                effect = sb_take(&sb);
            }
            free(text);
        } else if (a->kind == ACT_RETRACT) {
            Value term;
            if (!eval_action_term(e, a->expr, b, a->line, &term))
                goto record;
            char *key = value_render(&term, true);
            bool removed = retract_fact(e, key);
            StrBuf sb;
            sb_init(&sb);
            if (removed)
                sb_addf(&sb, "- %s", key);
            else
                sb_addf(&sb, "x %s (अनुपस्थित)", key);
            effect = sb_take(&sb);
            free(key);
            value_free(&term);
        } else { /* ACT_PRINT */
            Env env;
            env_from_bindings(&env, b);
            Value v;
            bool ok = eval_expr(a->expr, &env, e->prog, a->line, 0, &e->output,
                                &e->err, &v);
            env_free(&env);
            if (!ok) {
                e->failed = true;
                goto record;
            }
            value_render_into(&v, false, &e->output);
            sb_addc(&e->output, '\n');
            char *text = value_render(&v, false);
            StrBuf sb;
            sb_init(&sb);
            sb_addf(&sb, "» %s", text);
            effect = sb_take(&sb);
            free(text);
            value_free(&v);
        }
        effects_push(&effects, &effect_len, &effect_cap, effect);
    }

record:
    f.effects = effects;
    f.effect_len = effect_len;
    firing_push(e, f);
    if (e->failed)
        return false;
    return true;
}

static bool chaining_pass(Engine *e, const size_t *snapshot, size_t nsnap,
                          size_t round, bool *fired_any) {
    *fired_any = false;
    for (size_t ri = 0; ri < e->rule_len; ri++) {
        RuleDecl *rule = e->rules[ri];
        BindList activations;
        memset(&activations, 0, sizeof activations);
        if (!collect_rule(e, rule, snapshot, nsnap, &activations)) {
            bindlist_free(&activations);
            return false;
        }
        for (size_t ai = 0; ai < activations.len; ai++) {
            Bindings *b = activations.items[ai];
            char *key = activation_key(rule, b);
            if (!si_put(&e->fired, key, 0)) {
                free(key);
                continue;
            }
            free(key);
            *fired_any = true;
            if (!fire_rule(e, rule, b, round)) {
                bindlist_free(&activations);
                return false;
            }
            if (e->firing_len >= NECTAR_MAX_FIRINGS) {
                lang_error_set(
                    &e->err, rule->line,
                    "%u सक्रियण सीमा पार हो गई (अनियंत्रित नियम?)",
                    NECTAR_MAX_FIRINGS);
                e->failed = true;
                bindlist_free(&activations);
                return false;
            }
        }
        bindlist_free(&activations);
    }
    return true;
}

static bool chain_engine(Engine *e, int run_line) {
    size_t local_rounds = 0;
    for (;;) {
        local_rounds++;
        if (local_rounds > NECTAR_MAX_ROUNDS) {
            local_rounds--;
            lang_error_set(
                &e->err, run_line,
                "अग्र-शृंखला %u चक्रों से आगे बढ़ गई (अनियंत्रित नियम?)",
                NECTAR_MAX_ROUNDS);
            e->failed = true;
            break;
        }
        size_t *snapshot = NULL;
        size_t nsnap = 0;
        snapshot_alive(e, &snapshot, &nsnap);
        bool fired_any = false;
        bool ok = chaining_pass(e, snapshot, nsnap, local_rounds, &fired_any);
        free(snapshot);
        if (!ok)
            break;
        if (!fired_any) {
            local_rounds--;
            break;
        }
    }
    e->rounds += local_rounds;
    return !e->failed;
}

static bool query_engine(Engine *e, Expr *pattern, int line) {
    const char *head = head_name_expr(pattern);
    if (!head) {
        lang_error_set(&e->err, line, "पूछो को विधेय प्रतिरूप चाहिए");
        e->failed = true;
        return false;
    }
    if (!si_get(&e->declared, head, NULL)) {
        lang_error_set(&e->err, line, "अपरिभाषित विधेय '%s'", head);
        e->failed = true;
        return false;
    }
    size_t *snapshot = NULL;
    size_t nsnap = 0;
    snapshot_alive(e, &snapshot, &nsnap);
    bool ok = true;
    for (size_t i = 0; i < nsnap; i++) {
        size_t fi = snapshot[i];
        if (!e->slots[fi].alive)
            continue;
        Bindings b;
        bindings_init(&b);
        bool matched = match_pattern(pattern, &e->slots[fi].term, &b);
        if (matched) {
            Env env;
            env_from_bindings(&env, &b);
            Value value;
            bool eval_ok = eval_expr(pattern, &env, e->prog, line, 0,
                                     &e->output, &e->err, &value);
            env_free(&env);
            if (!eval_ok) {
                ok = false;
                e->failed = true;
                bindings_free(&b);
                break;
            }
            value_render_into(&value, true, &e->output);
            sb_addc(&e->output, '\n');
            value_free(&value);
        }
        bindings_free(&b);
    }
    free(snapshot);
    return ok;
}

static bool run_items(Engine *e) {
    Env globals;
    env_init(&globals);
    bool ok = true;
    for (size_t i = 0; i < e->prog->len; i++) {
        Item *it = &e->prog->items[i];
        if (it->kind == IT_STMT) {
            bool returned = false;
            Value retval;
            memset(&retval, 0, sizeof retval);
            if (!exec_statements(&it->u.stmt, 1, &globals, e->prog,
                                 &e->output, 0, &e->err, &retval, &returned)) {
                e->failed = true;
                ok = false;
                break;
            }
            value_free(&retval);
            if (returned) {
                lang_error_set(&e->err, 0,
                               "'वापस' केवल फलन के भीतर उपयोग किया जा सकता है");
                e->failed = true;
                ok = false;
                break;
            }
        } else if (it->kind == IT_RUN) {
            if (!chain_engine(e, it->u.run_line)) {
                ok = false;
                break;
            }
        } else if (it->kind == IT_QUERY) {
            if (!query_engine(e, it->u.query.pattern, it->u.query.line)) {
                ok = false;
                break;
            }
        }
    }
    env_free(&globals);
    return ok;
}

static void engine_init(Engine *e, Program *prog) {
    memset(e, 0, sizeof(*e));
    e->prog = prog;
    si_init(&e->declared);
    si_init(&e->live);
    si_init(&e->fired);
    sb_init(&e->output);
}

static void engine_free(Engine *e) {
    si_free(&e->declared);
    si_free(&e->live);
    si_free(&e->fired);
    for (size_t i = 0; i < e->slot_len; i++)
        value_free(&e->slots[i].term);
    free(e->slots);
    free(e->rules);
    for (size_t i = 0; i < e->firing_len; i++) {
        FiringInfo *f = &e->firings[i];
        free(f->rule);
        for (size_t j = 0; j < f->binding_len; j++) {
            free(f->bindings[j].name);
            free(f->bindings[j].value);
        }
        free(f->bindings);
        for (size_t j = 0; j < f->effect_len; j++)
            free(f->effects[j]);
        free(f->effects);
    }
    free(e->firings);
    sb_free(&e->output);
    lang_error_clear(&e->err);
}

/* --------------------------------------------------------------------- */
/* Pretty-printing AST fragments for report metadata                     */
/* --------------------------------------------------------------------- */

static void sb_add_escaped_quoted(StrBuf *sb, const char *s) {
    sb_addc(sb, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"':
            sb_add(sb, "\\\"");
            break;
        case '\\':
            sb_add(sb, "\\\\");
            break;
        case '\n':
            sb_add(sb, "\\n");
            break;
        case '\t':
            sb_add(sb, "\\t");
            break;
        case '\r':
            sb_add(sb, "\\r");
            break;
        default:
            sb_addc(sb, (char)*p);
            break;
        }
    }
    sb_addc(sb, '"');
}

static void fmt_expr_into(const Expr *e, StrBuf *sb) {
    switch (e->kind) {
    case EX_ATOM:
        sb_add(sb, e->u.atom);
        break;
    case EX_VAR:
        sb_add(sb, e->u.var);
        break;
    case EX_INT:
        sb_add_i64(sb, e->u.integer);
        break;
    case EX_STR:
        sb_add_escaped_quoted(sb, e->u.str);
        break;
    case EX_LIST:
        sb_addc(sb, '[');
        for (size_t i = 0; i < e->u.list.len; i++) {
            if (i)
                sb_add(sb, ", ");
            fmt_expr_into(e->u.list.items[i], sb);
        }
        sb_addc(sb, ']');
        break;
    case EX_CALL:
        sb_add(sb, e->u.call.name);
        if (e->u.call.len > 0) {
            sb_addc(sb, '(');
            for (size_t i = 0; i < e->u.call.len; i++) {
                if (i)
                    sb_add(sb, ", ");
                fmt_expr_into(e->u.call.args[i], sb);
            }
            sb_addc(sb, ')');
        }
        break;
    case EX_NEG:
        sb_addc(sb, '-');
        fmt_expr_into(e->u.neg, sb);
        break;
    case EX_ARITH: {
        static const char *const names[] = {"+", "-", "*", "/"};
        fmt_expr_into(e->u.arith.left, sb);
        sb_addf(sb, " %s ", names[e->u.arith.op]);
        fmt_expr_into(e->u.arith.right, sb);
        break;
    }
    case EX_CMP: {
        static const char *const names[] = {"=", "!=", "<", "<=", ">", ">="};
        fmt_expr_into(e->u.cmp.left, sb);
        sb_addf(sb, " %s ", names[e->u.cmp.op]);
        fmt_expr_into(e->u.cmp.right, sb);
        break;
    }
    }
}

static char *fmt_action(const Action *a) {
    const char *prefix = a->kind == ACT_ASSERT  ? "जोड़ो "
                         : a->kind == ACT_RETRACT ? "हटाओ "
                                                  : "छापो ";
    StrBuf sb;
    sb_init(&sb);
    sb_add(&sb, prefix);
    fmt_expr_into(a->expr, &sb);
    return sb_take(&sb);
}

static void engine_finish(Engine *e, Report *r, long start_ms) {
    memset(r, 0, sizeof(*r));
    r->ok = !e->failed;
    r->rounds = e->rounds;
    r->output = sb_take(&e->output);
    if (!r->output)
        r->output = xstrdup("");
    r->elapsed_ms = now_ms() - start_ms;
    if (e->failed) {
        r->error_line = e->err.line;
        r->error_msg = e->err.msg ? xstrdup(e->err.msg) : NULL;
    }
    size_t nfacts = 0;
    for (size_t i = 0; i < e->slot_len; i++)
        if (e->slots[i].alive)
            nfacts++;
    r->facts = xcalloc(nfacts ? nfacts : 1, sizeof(FactInfo));
    r->fact_len = nfacts;
    size_t k = 0;
    for (size_t i = 0; i < e->slot_len; i++) {
        if (!e->slots[i].alive)
            continue;
        r->facts[k].text = value_render(&e->slots[i].term, true);
        r->facts[k].derived = e->slots[i].derived;
        k++;
    }
    r->rules = xcalloc(e->rule_len ? e->rule_len : 1, sizeof(RuleInfo));
    r->rule_len = e->rule_len;
    for (size_t i = 0; i < e->rule_len; i++) {
        RuleDecl *rule = e->rules[i];
        r->rules[i].name = xstrdup(rule->name);
        StrBuf when;
        sb_init(&when);
        for (size_t j = 0; j < rule->cond_len; j++) {
            if (j)
                sb_add(&when, ", ");
            fmt_expr_into(rule->conds[j], &when);
        }
        r->rules[i].when = sb_take(&when);
        r->rules[i].then_len = rule->action_len;
        r->rules[i].then =
            xcalloc(rule->action_len ? rule->action_len : 1, sizeof(char *));
        for (size_t j = 0; j < rule->action_len; j++)
            r->rules[i].then[j] = fmt_action(&rule->actions[j]);
    }
    r->firings = xcalloc(e->firing_len ? e->firing_len : 1,
                         sizeof(FiringInfo));
    r->firing_len = e->firing_len;
    for (size_t i = 0; i < e->firing_len; i++) {
        FiringInfo *src = &e->firings[i];
        FiringInfo *dst = &r->firings[i];
        dst->round = src->round;
        dst->rule = xstrdup(src->rule);
        dst->binding_len = src->binding_len;
        dst->bindings =
            xcalloc(src->binding_len ? src->binding_len : 1,
                    sizeof(FiringBinding));
        for (size_t j = 0; j < src->binding_len; j++) {
            dst->bindings[j].name = xstrdup(src->bindings[j].name);
            dst->bindings[j].value = xstrdup(src->bindings[j].value);
        }
        dst->effect_len = src->effect_len;
        dst->effects =
            xcalloc(src->effect_len ? src->effect_len : 1, sizeof(char *));
        for (size_t j = 0; j < src->effect_len; j++)
            dst->effects[j] = xstrdup(src->effects[j]);
    }
}

static long now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long)(tv.tv_sec * 1000LL + tv.tv_usec / 1000);
}

bool execute_source(const char *src, size_t len, Report *out) {
    long start = now_ms();
    memset(out, 0, sizeof(*out));
    Program program;
    LangError parse_err;
    memset(&parse_err, 0, sizeof parse_err);
    if (!parse_source(src, len, &program, &parse_err)) {
        out->ok = false;
        out->error_line = parse_err.line;
        out->error_msg = xstrdup(parse_err.msg ? parse_err.msg : "parse error");
        out->output = xstrdup("");
        out->elapsed_ms = now_ms() - start;
        lang_error_clear(&parse_err);
        return false;
    }
    Engine engine;
    engine_init(&engine, &program);
    if (load_engine(&engine)) {
        bool ok = run_items(&engine);
        (void)ok;
    }
    engine_finish(&engine, out, start);
    engine_free(&engine);
    program_free(&program);
    return out->ok;
}

void report_free(Report *r) {
    if (!r)
        return;
    free(r->error_msg);
    free(r->output);
    for (size_t i = 0; i < r->fact_len; i++)
        free(r->facts[i].text);
    free(r->facts);
    for (size_t i = 0; i < r->rule_len; i++) {
        free(r->rules[i].name);
        free(r->rules[i].when);
        for (size_t j = 0; j < r->rules[i].then_len; j++)
            free(r->rules[i].then[j]);
        free(r->rules[i].then);
    }
    free(r->rules);
    for (size_t i = 0; i < r->firing_len; i++) {
        free(r->firings[i].rule);
        for (size_t j = 0; j < r->firings[i].binding_len; j++) {
            free(r->firings[i].bindings[j].name);
            free(r->firings[i].bindings[j].value);
        }
        free(r->firings[i].bindings);
        for (size_t j = 0; j < r->firings[i].effect_len; j++)
            free(r->firings[i].effects[j]);
        free(r->firings[i].effects);
    }
    free(r->firings);
    memset(r, 0, sizeof(*r));
}

/* --------------------------------------------------------------------- */
/* JSON export                                                           */
/* --------------------------------------------------------------------- */

void sb_json_escape(StrBuf *sb, const char *text) {
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        switch (*p) {
        case '"':
            sb_add(sb, "\\\"");
            break;
        case '\\':
            sb_add(sb, "\\\\");
            break;
        case '\n':
            sb_add(sb, "\\n");
            break;
        case '\r':
            sb_add(sb, "\\r");
            break;
        case '\t':
            sb_add(sb, "\\t");
            break;
        case '\b':
            sb_add(sb, "\\b");
            break;
        case '\f':
            sb_add(sb, "\\f");
            break;
        default:
            if (*p < 0x20)
                sb_addf(sb, "\\u%04x", *p);
            else
                sb_addc(sb, (char)*p);
            break;
        }
    }
}

static void json_string(StrBuf *sb, const char *text) {
    sb_addc(sb, '"');
    sb_json_escape(sb, text);
    sb_addc(sb, '"');
}

char *report_to_json(const Report *report) {
    StrBuf sb;
    sb_init(&sb);
    sb_addf(&sb, "{\"status\":\"%s\",\"error\":", report->ok ? "ok" : "error");
    if (report->ok) {
        sb_add(&sb, "null");
    } else {
        sb_addf(&sb, "{\"line\":%d,\"message\":", report->error_line);
        json_string(&sb, report->error_msg ? report->error_msg : "");
        sb_addc(&sb, '}');
    }
    sb_add(&sb, ",\"output\":");
    json_string(&sb, report->output);
    sb_addf(&sb, ",\"rounds\":%zu,\"elapsed_ms\":%ld", report->rounds,
            report->elapsed_ms);
    sb_add(&sb, ",\"facts\":[");
    for (size_t i = 0; i < report->fact_len; i++) {
        if (i)
            sb_addc(&sb, ',');
        sb_add(&sb, "{\"text\":");
        json_string(&sb, report->facts[i].text);
        sb_addf(&sb, ",\"derived\":%s}",
                report->facts[i].derived ? "true" : "false");
    }
    sb_add(&sb, "],\"rules\":[");
    for (size_t i = 0; i < report->rule_len; i++) {
        if (i)
            sb_addc(&sb, ',');
        size_t fired = 0;
        for (size_t k = 0; k < report->firing_len; k++)
            if (strcmp(report->firings[k].rule, report->rules[i].name) == 0)
                fired++;
        sb_add(&sb, "{\"name\":");
        json_string(&sb, report->rules[i].name);
        sb_add(&sb, ",\"when\":");
        json_string(&sb, report->rules[i].when);
        sb_add(&sb, ",\"then\":[");
        for (size_t j = 0; j < report->rules[i].then_len; j++) {
            if (j)
                sb_addc(&sb, ',');
            json_string(&sb, report->rules[i].then[j]);
        }
        sb_addf(&sb, "],\"fired\":%zu}", fired);
    }
    sb_add(&sb, "],\"firings\":[");
    for (size_t i = 0; i < report->firing_len; i++) {
        if (i)
            sb_addc(&sb, ',');
        FiringInfo *f = &report->firings[i];
        sb_addf(&sb, "{\"round\":%zu,\"rule\":", f->round);
        json_string(&sb, f->rule);
        sb_add(&sb, ",\"bindings\":[");
        for (size_t j = 0; j < f->binding_len; j++) {
            if (j)
                sb_addc(&sb, ',');
            sb_add(&sb, "{\"name\":");
            json_string(&sb, f->bindings[j].name);
            sb_add(&sb, ",\"value\":");
            json_string(&sb, f->bindings[j].value);
            sb_addc(&sb, '}');
        }
        sb_add(&sb, "],\"effects\":[");
        for (size_t j = 0; j < f->effect_len; j++) {
            if (j)
                sb_addc(&sb, ',');
            json_string(&sb, f->effects[j]);
        }
        sb_add(&sb, "]}");
    }
    sb_add(&sb, "]}");
    return sb_take(&sb);
}
