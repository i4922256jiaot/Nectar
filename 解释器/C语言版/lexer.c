#include "nectar.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static bool ascii_alpha(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool ascii_digit(unsigned char c) {
    return c >= '0' && c <= '9';
}

/* Nectar's lexical core is ASCII plus the Devanagari block.  The danda
 * (U+0964) and double danda (U+0965) are punctuation, not letters.  All
 * other scalars in the block may occur inside an identifier, which is what
 * makes vowel signs, nukta and virama part of names such as जोड़ो. */
static bool devanagari_word(uint32_t cp) {
    return cp >= 0x0900u && cp <= 0x097Fu && cp != 0x0964u && cp != 0x0965u;
}

static bool ident_start(uint32_t cp) {
    if (cp < 0x80)
        return ascii_alpha((unsigned char)cp) || cp == '_';
    return devanagari_word(cp) && !(cp >= 0x0966u && cp <= 0x096Fu);
}

static bool ident_part(uint32_t cp) {
    if (cp < 0x80)
        return ascii_alpha((unsigned char)cp) || ascii_digit((unsigned char)cp) ||
               cp == '_';
    return devanagari_word(cp);
}

static bool unicode_space(uint32_t cp) {
    if (cp < 0x80)
        return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' ||
               cp == '\f' || cp == '\v';
    return cp == 0x00A0u || (cp >= 0x2000u && cp <= 0x200Au) ||
           cp == 0x202Fu || cp == 0x205Fu || cp == 0x3000u;
}

static void tokens_push(TokenList *list, Token tok) {
    if (list->len == list->cap) {
        list->cap = list->cap ? list->cap * 2 : 64;
        list->items = xrealloc(list->items, list->cap * sizeof(Token));
    }
    list->items[list->len++] = tok;
}

void token_list_free(TokenList *list) {
    if (!list)
        return;
    for (size_t i = 0; i < list->len; i++)
        free(list->items[i].text);
    free(list->items);
    list->items = NULL;
    list->len = 0;
    list->cap = 0;
}

bool lex_source(const char *src, size_t len, TokenList *out, LangError *err) {
    memset(out, 0, sizeof(*out));
    /* Validate the complete source once.  In particular, bytes inside a
     * string literal are copied verbatim below, so they need this check
     * before they reach any value. */
    {
        size_t at = 0;
        int vline = 1;
        while (at < len) {
            uint32_t cp = 0;
            size_t n = utf8_decode(src + at, len - at, &cp);
            if (n == 0) {
                lang_error_set(err, vline, "अवैध UTF-8 बाइट क्रम");
                return false;
            }
            if (cp == '\n')
                vline++;
            at += n;
        }
    }
    size_t i = 0;
    int line = 1;

    while (i < len) {
        uint32_t cp = 0;
        size_t step = utf8_decode(src + i, len - i, &cp);
        if (step == 0) {
            lang_error_set(err, line, "अवैध UTF-8 बाइट क्रम");
            return false;
        }
        if (cp == '\n') {
            line++;
            i += step;
            continue;
        }
        if (unicode_space(cp)) {
            i += step;
            continue;
        }
        if (cp == '#') {
            while (i < len && src[i] != '\n')
                i++;
            continue;
        }

        if (cp >= '0' && cp <= '9') {
            int start_line = line;
            size_t start = i;
            uint64_t value = 0;
            while (i < len && src[i] >= '0' && src[i] <= '9') {
                unsigned digit = (unsigned)(src[i] - '0');
                if (value > ((uint64_t)INT64_MAX - digit) / 10u) {
                    lang_error_set(err, start_line,
                                   "पूर्णांक शाब्दिक बहुत बड़ा है");
                    return false;
                }
                value = value * 10u + digit;
                i++;
            }
            if (i + 1 < len && src[i] == '.' && src[i + 1] >= '0' &&
                src[i + 1] <= '9') {
                lang_error_set(err, start_line,
                               "दशमलव (फ़्लोट) शाब्दिक समर्थित नहीं हैं; Nectar पूर्णांकों का उपयोग करता है");
                return false;
            }
            Token tok;
            memset(&tok, 0, sizeof tok);
            tok.kind = TK_INT;
            tok.text = xstrndup(src + start, i - start);
            tok.len = i - start;
            tok.integer = (int64_t)value;
            tok.line = start_line;
            tokens_push(out, tok);
            continue;
        }

        if (cp == '?') {
            int start_line = line;
            i++;
            if (i >= len) {
                lang_error_set(err, start_line,
                               "'?' के बाद चर का नाम अपेक्षित है");
                return false;
            }
            size_t next_step = utf8_decode(src + i, len - i, &cp);
            if (next_step == 0 || !ident_start(cp)) {
                lang_error_set(err, start_line,
                               "'?' के बाद चर का नाम अपेक्षित है");
                return false;
            }
            size_t start = i;
            while (i < len) {
                uint32_t c = 0;
                size_t s = utf8_decode(src + i, len - i, &c);
                if (s == 0 || !ident_part(c))
                    break;
                i += s;
            }
            Token tok;
            memset(&tok, 0, sizeof tok);
            tok.kind = TK_VAR;
            tok.text = xstrndup(src + start, i - start);
            tok.len = i - start;
            tok.line = start_line;
            tokens_push(out, tok);
            continue;
        }

        if (ident_start(cp)) {
            int start_line = line;
            size_t start = i;
            while (i < len) {
                uint32_t c = 0;
                size_t s = utf8_decode(src + i, len - i, &c);
                if (s == 0 || !ident_part(c))
                    break;
                i += s;
            }
            Token tok;
            memset(&tok, 0, sizeof tok);
            tok.kind = (src[start] >= 'A' && src[start] <= 'Z') ? TK_VAR
                                                                 : TK_IDENT;
            tok.text = xstrndup(src + start, i - start);
            tok.len = i - start;
            tok.line = start_line;
            tokens_push(out, tok);
            continue;
        }

        if (cp == '"') {
            int start_line = line;
            i++;
            StrBuf value;
            sb_init(&value);
            bool closed = false;
            while (i < len) {
                if (src[i] == '"') {
                    closed = true;
                    i++;
                    break;
                }
                if (src[i] == '\\') {
                    i++;
                    if (i >= len)
                        break;
                    switch (src[i]) {
                    case 'n':
                        sb_addc(&value, '\n');
                        break;
                    case 't':
                        sb_addc(&value, '\t');
                        break;
                    case 'r':
                        sb_addc(&value, '\r');
                        break;
                    case '"':
                        sb_addc(&value, '"');
                        break;
                    case '\\':
                        sb_addc(&value, '\\');
                        break;
                    default: {
                        uint32_t esc = 0;
                        size_t n = utf8_decode(src + i, len - i, &esc);
                        char shown[5] = {0};
                        if (n == 0)
                            n = 1;
                        memcpy(shown, src + i, n);
                        lang_error_set(err, line, "अज्ञात एस्केप अनुक्रम '\\%s'",
                                       shown);
                        sb_free(&value);
                        return false;
                    }
                    }
                    i++;
                    continue;
                }
                if (src[i] == '\n')
                    line++;
                if (src[i] == '\0') {
                    lang_error_set(err, start_line,
                                   "स्ट्रिंग में NUL बाइट समर्थित नहीं है");
                    sb_free(&value);
                    return false;
                }
                sb_addc(&value, src[i]);
                i++;
            }
            if (!closed) {
                lang_error_set(err, start_line, "अधूरा स्ट्रिंग शाब्दिक");
                sb_free(&value);
                return false;
            }
            Token tok;
            memset(&tok, 0, sizeof tok);
            tok.kind = TK_STR;
            char *text = sb_take(&value);
            tok.text = text;
            tok.len = strlen(text);
            tok.line = start_line;
            tokens_push(out, tok);
            continue;
        }

        /* Two-character comparison symbols. */
        if (i + 1 < len &&
            ((src[i] == '!' && src[i + 1] == '=') ||
             (src[i] == '<' && src[i + 1] == '=') ||
             (src[i] == '>' && src[i + 1] == '='))) {
            Token tok;
            memset(&tok, 0, sizeof tok);
            tok.kind = TK_SYM;
            tok.text = xstrndup(src + i, 2);
            tok.len = 2;
            tok.line = line;
            tokens_push(out, tok);
            i += 2;
            continue;
        }

        if (cp < 0x80 && strchr("()[],.+-*/=<>", (int)cp) != NULL) {
            Token tok;
            memset(&tok, 0, sizeof tok);
            tok.kind = TK_SYM;
            tok.text = xstrndup(src + i, 1);
            tok.len = 1;
            tok.line = line;
            tokens_push(out, tok);
            i++;
            continue;
        }

        char shown[5] = {0};
        memcpy(shown, src + i, step);
        lang_error_set(err, line, "अप्रत्याशित वर्ण '%s'", shown);
        return false;
    }

    Token eof;
    memset(&eof, 0, sizeof eof);
    eof.kind = TK_EOF;
    eof.text = xstrdup("");
    eof.line = line;
    tokens_push(out, eof);
    return true;
}
