#include "nectar.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static char *read_whole_file(const char *path, size_t *out_len, LangError *err) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        lang_error_set(err, 0, "'%s' पढ़ा नहीं जा सका: %s", path,
                       strerror(errno));
        return NULL;
    }
    StrBuf data;
    sb_init(&data);
    char buf[4096];
    for (;;) {
        size_t n = fread(buf, 1, sizeof buf, f);
        if (n)
            sb_addn(&data, buf, n);
        if (n < sizeof buf) {
            if (ferror(f)) {
                lang_error_set(err, 0, "'%s' पढ़ा नहीं जा सका: %s", path,
                               strerror(errno));
                fclose(f);
                sb_free(&data);
                return NULL;
            }
            break;
        }
    }
    fclose(f);
    *out_len = data.len;
    return sb_take(&data);
}

static void print_usage(FILE *out) {
    fprintf(out,
            "Nectar %s — C में लिखी सामान्य-प्रयोजन भाषा (.nct)\n"
            "\n"
            "उपयोग:\n"
            "  nectar                  इंटरैक्टिव टर्मिनल कार्यक्षेत्र खोलें\n"
            "  nectar ui [options]     टर्मिनल कार्यक्षेत्र (नीचे विकल्प देखें)\n"
            "  nectar run FILE.nct     प्रोग्राम फ़ाइल चलाएँ\n"
            "  nectar eval SOURCE      इनलाइन स्रोत चलाएँ\n"
            "  nectar check FILE.nct   केवल व्याकरण जाँचें\n"
            "  nectar serve [PORT]     HTTP API (डिफ़ॉल्ट 127.0.0.1:8115)\n"
            "  nectar selftest         अंतर्निहित परीक्षण चलाएँ\n"
            "  nectar --version        संस्करण दिखाएँ\n"
            "  nectar --help           यह सहायता दिखाएँ\n"
            "\n"
            "ui विकल्प:\n"
            "  --dump                  एक फ़्रेम सादा पाठ में (बिना ANSI)\n"
            "  --width N --height N    फ़्रेम का आकार\n"
            "  --view NAME             कार्यक्षेत्र|अजेंडा|विवरण|मार्गदर्शन\n"
            "  --url URL               nectar://नियम?दृश्य=… पता खोलें\n"
            "\n"
            "उदाहरण: 示例/*.nct\n"
            "भाषा मार्गदर्शन: 文档/语法规则.md और 文档/入门教程.md\n",
            NECTAR_VERSION);
}

static int print_report(const Report *r, int error_status) {
    if (!r->ok) {
        char *text = lang_error_text(&(LangError){r->error_line, r->error_msg});
        fprintf(stderr, "%s\n", text);
        free(text);
        return error_status;
    }
    fputs(r->output ? r->output : "", stdout);
    fflush(stdout);
    return 0;
}

static int run_text(const char *source, size_t len) {
    Report report;
    execute_source(source, len, &report);
    int code = print_report(&report, 1);
    report_free(&report);
    return code;
}

static int parse_port(const char *text, int *port) {
    if (!text || !*text)
        return 0;
    char *end = NULL;
    errno = 0;
    long n = strtol(text, &end, 10);
    if (errno || !end || *end || n < 0 || n > 65535)
        return 0;
    *port = (int)n;
    return 1;
}

int main(int argc, char **argv) {
    if (argc < 2)
        return tui_main(0, NULL);
    const char *cmd = argv[1];
    if (strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0 ||
        strcmp(cmd, "help") == 0) {
        print_usage(stdout);
        return 0;
    }
    if (strcmp(cmd, "--version") == 0 || strcmp(cmd, "-V") == 0) {
        printf("Nectar %s (C11)\n", NECTAR_VERSION);
        return 0;
    }
    if (strcmp(cmd, "ui") == 0)
        return tui_main(argc - 2, argv + 2);
    if (strcmp(cmd, "run") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Nectar error [line 0]: 'run' को फ़ाइल पथ चाहिए\n");
            return 1;
        }
        LangError err;
        memset(&err, 0, sizeof err);
        size_t len = 0;
        char *source = read_whole_file(argv[2], &len, &err);
        if (!source) {
            char *text = lang_error_text(&err);
            fprintf(stderr, "%s\n", text);
            free(text);
            lang_error_clear(&err);
            return 1;
        }
        int code = run_text(source, len);
        free(source);
        return code;
    }
    if (strcmp(cmd, "eval") == 0) {
        if (argc < 3) {
            fprintf(stderr,
                    "Nectar error [line 0]: 'eval' को स्रोत स्ट्रिंग चाहिए\n");
            return 1;
        }
        return run_text(argv[2], strlen(argv[2]));
    }
    if (strcmp(cmd, "serve") == 0) {
        int port = 8115;
        const char *arg = argc >= 3 ? argv[2] : getenv("NECTAR_PORT");
        if (getenv("NECTAR_PORT") && argc < 3)
            arg = getenv("NECTAR_PORT");
        if (arg && !parse_port(arg, &port)) {
            fprintf(stderr, "Nectar error [line 0]: अमान्य पोर्ट '%s'\n", arg);
            return 1;
        }
        int rc = http_serve(port);
        return rc == 0 ? 0 : 1;
    }
    if (strcmp(cmd, "selftest") == 0) {
        bool verbose = argc >= 3 && strcmp(argv[2], "--verbose") == 0;
        return run_selftests(verbose);
    }
    if (strcmp(cmd, "check") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Nectar error [line 0]: 'check' को फ़ाइल पथ चाहिए\n");
            return 1;
        }
        LangError err;
        memset(&err, 0, sizeof err);
        size_t len = 0;
        char *source = read_whole_file(argv[2], &len, &err);
        if (!source) {
            char *text = lang_error_text(&err);
            fprintf(stderr, "%s\n", text);
            free(text);
            lang_error_clear(&err);
            return 1;
        }
        Program p;
        if (!parse_source(source, len, &p, &err)) {
            char *text = lang_error_text(&err);
            fprintf(stderr, "%s\n", text);
            free(text);
            lang_error_clear(&err);
            free(source);
            return 1;
        }
        program_free(&p);
        free(source);
        printf("ok\n");
        return 0;
    }
    fprintf(stderr, "Nectar error [line 0]: अज्ञात आदेश '%s'\n", cmd);
    print_usage(stderr);
    return 1;
}
