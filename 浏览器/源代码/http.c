#include "nectar.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static const char ROOT_TEXT[] =
    "Nectar 2.0.0-c — स्थानीय HTTP इंटरफ़ेस\n"
    "======================================\n"
    "\n"
    "Nectar का इंटरप्रेटर और टर्मिनल रेंडरर एक ही C बाइनरी में हैं।\n"
    "\n"
    "चलाने के लिए:\n"
    "  nectar\n"
    "  nectar ui --dump\n"
    "\n"
    "HTTP API (text/JSON):\n"
    "  GET  /api/health\n"
    "  GET  /api/ui\n"
    "  GET  /api/examples\n"
    "  POST /api/run\n"
    "  POST /api/analyze\n";

static const char UI_SUMMARY[] =
    "UI सारांश — Nectar C11\n"
    "पत्रक नेक्टर 100 30\n"
    "इंजन: अग्र-शृंखला · ANSI कैनवास · C11\n"
    "दृश्य: 4 (कार्यक्षेत्र, अजेंडा, विवरण, मार्गदर्शन)\n"
    "रंग 25 · पैनल और नोड C कोड से सीधे खींचे जाते हैं\n"
    "संपादक · नियम.nct\n"
    "तथ्य आधार · नियम पुस्तिका · अजेंडा · निर्गम\n"
    "सीधे C11 और libc/POSIX द्वारा चित्रित.\n";

static const char *reason_phrase(int status) {
    switch (status) {
    case 200:
        return "OK";
    case 400:
        return "Bad Request";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 413:
        return "Payload Too Large";
    case 431:
        return "Request Header Fields Too Large";
    case 500:
        return "Internal Server Error";
    default:
        return "OK";
    }
}

static void send_all(int fd, const char *data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR)
                continue;
            break;
        }
        sent += (size_t)n;
    }
}

static void respond(int fd, int status, const char *type, const char *body,
                    size_t body_len, const char *extra_name,
                    const char *extra_value) {
    StrBuf head;
    sb_init(&head);
    sb_addf(&head,
            "HTTP/1.1 %d %s\r\n"
            "Content-Type: %s\r\n"
            "Content-Length: %zu\r\n"
            "Connection: close\r\n"
            "Cache-Control: no-store\r\n",
            status, reason_phrase(status), type, body_len);
    if (extra_name && extra_value)
        sb_addf(&head, "%s: %s\r\n", extra_name, extra_value);
    sb_add(&head, "\r\n");
    send_all(fd, head.data, head.len);
    if (body && body_len)
        send_all(fd, body, body_len);
    sb_free(&head);
}

static ssize_t find_sub(const char *haystack, size_t hay_len,
                        const char *needle, size_t needle_len) {
    if (needle_len == 0 || hay_len < needle_len)
        return -1;
    for (size_t i = 0; i + needle_len <= hay_len; i++) {
        if (memcmp(haystack + i, needle, needle_len) == 0)
            return (ssize_t)i;
    }
    return -1;
}

static char *examples_json(void) {
    size_t n = 0;
    const Example *examples = embedded_examples(&n);
    StrBuf sb;
    sb_init(&sb);
    sb_addc(&sb, '[');
    for (size_t i = 0; i < n; i++) {
        if (i)
            sb_addc(&sb, ',');
        sb_add(&sb, "{\"name\":\"");
        sb_json_escape(&sb, examples[i].name);
        sb_add(&sb, "\",\"source\":\"");
        sb_json_escape(&sb, examples[i].source);
        sb_add(&sb, "\"}");
    }
    sb_addc(&sb, ']');
    return sb_take(&sb);
}

static int parse_content_length(const char *headers, size_t header_len,
                                size_t *out) {
    *out = 0;
    size_t i = 0;
    while (i < header_len) {
        size_t end = i;
        /* `headers` stops before the blank line, so the final header may
         * end at header_len with no trailing CRLF.  Do not shorten it. */
        while (end < header_len &&
               !(end + 1 < header_len && headers[end] == '\r' &&
                 headers[end + 1] == '\n'))
            end++;
        size_t line_len = end - i;
        const char *colon = memchr(headers + i, ':', line_len);
        if (colon) {
            size_t name_len = (size_t)(colon - (headers + i));
            if (name_len == 14 &&
                strncasecmp(headers + i, "Content-Length", 14) == 0) {
                const char *p = colon + 1;
                const char *limit = headers + i + line_len;
                while (p < limit && (*p == ' ' || *p == '\t'))
                    p++;
                unsigned long value = 0;
                bool any = false;
                while (p < limit && *p >= '0' && *p <= '9') {
                    any = true;
                    unsigned d = (unsigned)(*p - '0');
                    if (value > (100UL * 1024 * 1024 - d) / 10) {
                        *out = (size_t)-1;
                        return 1;
                    }
                    value = value * 10 + d;
                    p++;
                }
                if (any)
                    *out = (size_t)value;
            }
        }
        if (end + 1 >= header_len)
            break;
        i = end + 2;
    }
    return 1;
}

static int route_request(int fd, const char *method, const char *target,
                         const char *body, size_t body_len) {
    char *route = xstrdup(target);
    char *q = strchr(route, '?');
    if (q)
        *q = '\0';

    bool is_get = strcmp(method, "GET") == 0;
    bool is_post = strcmp(method, "POST") == 0;

    if (strcmp(route, "/") == 0) {
        if (!is_get) {
            respond(fd, 405, "text/plain; charset=utf-8",
                    "method not allowed\n", 19, NULL, NULL);
        } else {
            respond(fd, 200, "text/plain; charset=utf-8", ROOT_TEXT,
                    strlen(ROOT_TEXT), NULL, NULL);
        }
    } else if (strcmp(route, "/api/health") == 0) {
        if (!is_get) {
            respond(fd, 405, "text/plain; charset=utf-8",
                    "method not allowed\n", 19, NULL, NULL);
        } else {
            respond(fd, 200, "text/plain; charset=utf-8", "ok", 2, NULL, NULL);
        }
    } else if (strcmp(route, "/api/ui") == 0) {
        if (!is_get) {
            respond(fd, 405, "text/plain; charset=utf-8",
                    "method not allowed\n", 19, NULL, NULL);
        } else {
            respond(fd, 200, "text/plain; charset=utf-8", UI_SUMMARY,
                    strlen(UI_SUMMARY), NULL, NULL);
        }
    } else if (strcmp(route, "/api/examples") == 0) {
        if (!is_get) {
            respond(fd, 405, "text/plain; charset=utf-8",
                    "method not allowed\n", 19, NULL, NULL);
        } else {
            char *json = examples_json();
            respond(fd, 200, "application/json; charset=utf-8", json,
                    strlen(json), NULL, NULL);
            free(json);
        }
    } else if (strcmp(route, "/api/run") == 0) {
        if (!is_post) {
            respond(fd, 405, "text/plain; charset=utf-8",
                    "method not allowed\n", 19, NULL, NULL);
        } else if (!utf8_valid(body, body_len)) {
            const char *msg = "invalid UTF-8 request body\n";
            respond(fd, 400, "text/plain; charset=utf-8", msg, strlen(msg),
                    NULL, NULL);
        } else {
            Report r;
            execute_source(body, body_len, &r);
            if (r.ok) {
                respond(fd, 200, "text/plain; charset=utf-8",
                        r.output ? r.output : "", r.output ? strlen(r.output) : 0,
                        "X-Lang-Status", "ok");
            } else {
                LangError e = {r.error_line, r.error_msg};
                char *text = lang_error_text(&e);
                StrBuf msg;
                sb_init(&msg);
                sb_add(&msg, text);
                sb_addc(&msg, '\n');
                respond(fd, 200, "text/plain; charset=utf-8", msg.data,
                        msg.len, "X-Lang-Status", "error");
                sb_free(&msg);
                free(text);
            }
            report_free(&r);
        }
    } else if (strcmp(route, "/api/analyze") == 0) {
        if (!is_post) {
            respond(fd, 405, "text/plain; charset=utf-8",
                    "method not allowed\n", 19, NULL, NULL);
        } else if (!utf8_valid(body, body_len)) {
            const char *msg = "invalid UTF-8 request body\n";
            respond(fd, 400, "text/plain; charset=utf-8", msg, strlen(msg),
                    NULL, NULL);
        } else {
            Report r;
            execute_source(body, body_len, &r);
            char *json = report_to_json(&r);
            respond(fd, 200, "application/json; charset=utf-8", json,
                    strlen(json), NULL, NULL);
            free(json);
            report_free(&r);
        }
    } else {
        respond(fd, 404, "text/plain; charset=utf-8", "not found\n", 10, NULL,
                NULL);
    }
    free(route);
    return 0;
}

static void handle_connection(int fd) {
    struct timeval tv;
    tv.tv_sec = 10;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    StrBuf buf;
    sb_init(&buf);
    char chunk[4096];
    ssize_t header_end = -1;
    while (header_end < 0) {
        ssize_t n = recv(fd, chunk, sizeof chunk, 0);
        if (n == 0) {
            if (buf.len > 0)
                respond(fd, 400, "text/plain; charset=utf-8",
                        "malformed request\n", 18, NULL, NULL);
            sb_free(&buf);
            return;
        }
        if (n < 0) {
            if (errno == EINTR)
                continue;
            sb_free(&buf);
            return;
        }
        sb_addn(&buf, chunk, (size_t)n);
        header_end = find_sub(buf.data, buf.len, "\r\n\r\n", 4);
        if (header_end > 64 * 1024 ||
            (header_end < 0 && buf.len > 64 * 1024)) {
            respond(fd, 431, "text/plain; charset=utf-8",
                    "request header too large\n", 25, NULL, NULL);
            sb_free(&buf);
            return;
        }
    }
    size_t head_len = (size_t)header_end;
    char *head = xstrndup(buf.data, head_len);
    char line[2048];
    char method[24], target[1024], version[32];
    const char *eol = strstr(head, "\r\n");
    size_t line_len = eol ? (size_t)(eol - head) : head_len;
    if (line_len >= sizeof line)
        line_len = sizeof line - 1;
    memcpy(line, head, line_len);
    line[line_len] = '\0';
    int parts = sscanf(line, "%23s %1023s %31s", method, target, version);
    if (parts != 3 || strncmp(version, "HTTP/", 5) != 0) {
        respond(fd, 400, "text/plain; charset=utf-8",
                "malformed request line\n", 23, NULL, NULL);
        free(head);
        sb_free(&buf);
        return;
    }

    size_t content_length = 0;
    parse_content_length(head, head_len, &content_length);
    if (content_length > 4 * 1024 * 1024) {
        respond(fd, 413, "text/plain; charset=utf-8",
                "request body too large\n", 23, NULL, NULL);
        free(head);
        sb_free(&buf);
        return;
    }
    size_t body_start = head_len + 4;
    while (buf.len < body_start + content_length) {
        ssize_t n = recv(fd, chunk, sizeof chunk, 0);
        if (n <= 0)
            break;
        sb_addn(&buf, chunk, (size_t)n);
    }
    size_t got = buf.len > body_start ? buf.len - body_start : 0;
    if (got > content_length)
        got = content_length;
    char *body = xmalloc(got + 1);
    if (got)
        memcpy(body, buf.data + body_start, got);
    body[got] = '\0';

    route_request(fd, method, target, body, got);
    free(body);
    free(head);
    sb_free(&buf);
}

int http_serve(int port) {
    signal(SIGPIPE, SIG_IGN);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        fprintf(stderr, "Nectar error [line 0]: socket: %s\n", strerror(errno));
        return 1;
    }
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(0x7f000001u);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        fprintf(stderr, "Nectar error [line 0]: cannot bind 127.0.0.1:%d: %s\n",
                port, strerror(errno));
        close(fd);
        return 1;
    }
    if (listen(fd, 16) != 0) {
        fprintf(stderr, "Nectar error [line 0]: listen: %s\n", strerror(errno));
        close(fd);
        return 1;
    }
    socklen_t alen = sizeof addr;
    if (getsockname(fd, (struct sockaddr *)&addr, &alen) == 0) {
        printf("Nectar HTTP API (C11) सुन रहा है: http://127.0.0.1:%d\n",
               ntohs(addr.sin_port));
        fflush(stdout);
    }
    puts("इंटरैक्टिव टर्मिनल के लिए: nectar");
    puts("रोकने के लिए Ctrl+C दबाएँ।");
    fflush(stdout);
    for (;;) {
        int client = accept(fd, NULL, NULL);
        if (client < 0) {
            if (errno == EINTR)
                continue;
            continue;
        }
        handle_connection(client);
        close(client);
    }
    close(fd);
    return 0;
}
