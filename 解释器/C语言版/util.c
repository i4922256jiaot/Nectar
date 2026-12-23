#include "nectar.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fputs("Nectar: out of memory\n", stderr);
        exit(2);
    }
    return p;
}

void *xcalloc(size_t n, size_t size) {
    void *p = calloc(n ? n : 1, size ? size : 1);
    if (!p) {
        fputs("Nectar: out of memory\n", stderr);
        exit(2);
    }
    return p;
}

void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) {
        fputs("Nectar: out of memory\n", stderr);
        exit(2);
    }
    return q;
}

char *xstrdup(const char *s) {
    size_t n = strlen(s);
    char *out = xmalloc(n + 1);
    memcpy(out, s, n + 1);
    return out;
}

char *xstrndup(const char *s, size_t n) {
    char *out = xmalloc(n + 1);
    memcpy(out, s, n);
    out[n] = '\0';
    return out;
}

void sb_init(StrBuf *sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void sb_clear(StrBuf *sb) {
    sb->len = 0;
    if (sb->data)
        sb->data[0] = '\0';
}

bool sb_reserve(StrBuf *sb, size_t extra) {
    if (extra > (size_t)-1 - sb->len - 1)
        return false;
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap)
        return true;
    size_t cap = sb->cap ? sb->cap : 64;
    while (cap < need) {
        if (cap > ((size_t)-1) / 2) {
            cap = need;
            break;
        }
        cap *= 2;
    }
    sb->data = xrealloc(sb->data, cap);
    sb->cap = cap;
    if (sb->len == 0)
        sb->data[0] = '\0';
    return true;
}

void sb_addn(StrBuf *sb, const char *s, size_t n) {
    if (n == 0)
        return;
    if (!sb_reserve(sb, n)) {
        fputs("Nectar: out of memory\n", stderr);
        exit(2);
    }
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

void sb_add(StrBuf *sb, const char *s) {
    sb_addn(sb, s, strlen(s));
}

void sb_addc(StrBuf *sb, char c) {
    sb_addn(sb, &c, 1);
}

void sb_add_i64(StrBuf *sb, int64_t n) {
    char buf[32];
    snprintf(buf, sizeof buf, "%lld", (long long)n);
    sb_add(sb, buf);
}

void sb_addf(StrBuf *sb, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (n > 0) {
        if (!sb_reserve(sb, (size_t)n)) {
            fputs("Nectar: out of memory\n", stderr);
            exit(2);
        }
        vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap);
        sb->len += (size_t)n;
    }
    va_end(ap);
}

char *sb_take(StrBuf *sb) {
    if (!sb->data) {
        char *empty = xstrdup("");
        return empty;
    }
    char *out = sb->data;
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
    return out;
}

void lang_error_clear(LangError *err) {
    if (!err)
        return;
    free(err->msg);
    err->msg = NULL;
    err->line = 0;
}

void lang_error_set(LangError *err, int line, const char *fmt, ...) {
    if (!err)
        return;
    va_list ap;
    va_start(ap, fmt);
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    char *msg = xmalloc((size_t)(n > 0 ? n : 0) + 1);
    if (n > 0)
        vsnprintf(msg, (size_t)n + 1, fmt, ap);
    else
        msg[0] = '\0';
    va_end(ap);
    free(err->msg);
    err->msg = msg;
    err->line = line;
}

char *lang_error_text(const LangError *err) {
    StrBuf out;
    sb_init(&out);
    if (err && err->msg)
        sb_addf(&out, "Nectar error [line %d]: %s", err->line, err->msg);
    else
        sb_add(&out, "Nectar error [line 0]: unknown error");
    return sb_take(&out);
}

/* Decode one UTF-8 scalar value. Returns the number of bytes, or 0 when
 * the sequence is malformed. Decoding is deliberately strict: overlong
 * forms, surrogates and values above U+10FFFF are rejected. */
size_t utf8_decode(const char *s, size_t len, uint32_t *cp) {
    const unsigned char *p = (const unsigned char *)s;
    if (len == 0)
        return 0;
    unsigned char c = p[0];
    if (c < 0x80) {
        if (cp)
            *cp = c;
        return 1;
    }
    size_t need;
    uint32_t value;
    if ((c & 0xE0) == 0xC0) {
        need = 2;
        value = c & 0x1Fu;
        if (value < 2)
            return 0;
    } else if ((c & 0xF0) == 0xE0) {
        need = 3;
        value = c & 0x0Fu;
    } else if ((c & 0xF8) == 0xF0) {
        need = 4;
        value = c & 0x07u;
        if (value > 4)
            return 0;
    } else {
        return 0;
    }
    if (len < need)
        return 0;
    for (size_t i = 1; i < need; i++) {
        if ((p[i] & 0xC0u) != 0x80u)
            return 0;
        value = (value << 6) | (p[i] & 0x3Fu);
    }
    if ((need == 3 && value < 0x800u) || (need == 4 && value < 0x10000u))
        return 0;
    if (value >= 0xD800u && value <= 0xDFFFu)
        return 0;
    if (value > 0x10FFFFu)
        return 0;
    if (cp)
        *cp = value;
    return need;
}

size_t utf8_encode(uint32_t cp, char out[4]) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    out[0] = (char)(0xF0u | (cp >> 18));
    out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    out[3] = (char)(0x80u | (cp & 0x3Fu));
    return 4;
}

bool utf8_valid(const char *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        size_t n = utf8_decode(s + i, len - i, NULL);
        if (n == 0)
            return false;
        i += n;
    }
    return true;
}

size_t utf8_count(const char *s, size_t len) {
    size_t i = 0, count = 0;
    while (i < len) {
        size_t n = utf8_decode(s + i, len - i, NULL);
        if (n == 0) {
            i++;
        } else {
            i += n;
        }
        count++;
    }
    return count;
}

/* Byte offset of the index-th codepoint; len if index is out of range. */
size_t utf8_nth_byte(const char *s, size_t len, size_t index) {
    size_t i = 0, at = 0;
    while (i < len) {
        if (at == index)
            return i;
        size_t n = utf8_decode(s + i, len - i, NULL);
        if (n == 0)
            n = 1;
        i += n;
        at++;
    }
    return len;
}
