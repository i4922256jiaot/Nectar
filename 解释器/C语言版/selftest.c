#include "nectar.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static int passed;
static int failed;
static bool verbose;

static void note(const char *format, ...) {
    if (!verbose)
        return;
    va_list ap;
    va_start(ap, format);
    vprintf(format, ap);
    va_end(ap);
}

static void print_failure(const char *name, const char *detail) {
    failed++;
    printf("FAIL  %s\n", name);
    if (detail)
        printf("      %s\n", detail);
}

/* n1..n3 are searchable fragments that must be present; forbid, when not
 * NULL, must be absent. */
static void expect_ok(const char *name, const char *src, const char *n1,
                      const char *n2, const char *n3, const char *forbid) {
    Report r;
    execute_source(src, strlen(src), &r);
    if (!r.ok) {
        LangError e = {r.error_line, r.error_msg};
        char *txt = lang_error_text(&e);
        StrBuf d;
        sb_init(&d);
        sb_addf(&d, "unexpected error: %s", txt);
        print_failure(name, d.data);
        sb_free(&d);
        free(txt);
        report_free(&r);
        return;
    }
    const char *out = r.output ? r.output : "";
    const char *needles[3] = {n1, n2, n3};
    for (int i = 0; i < 3; i++) {
        if (needles[i] && !strstr(out, needles[i])) {
            StrBuf d;
            sb_init(&d);
            sb_addf(&d, "missing output: %s", needles[i]);
            print_failure(name, d.data);
            sb_free(&d);
            report_free(&r);
            return;
        }
    }
    if (forbid && strstr(out, forbid)) {
        StrBuf d;
        sb_init(&d);
        sb_addf(&d, "forbidden output was present: %s", forbid);
        print_failure(name, d.data);
        sb_free(&d);
        report_free(&r);
        return;
    }
    report_free(&r);
    passed++;
    note("ok    %s\n", name);
}

static void expect_fail(const char *name, const char *src, int line,
                        const char *needle) {
    Report r;
    execute_source(src, strlen(src), &r);
    if (r.ok) {
        print_failure(name, "expected an error, but the program succeeded");
        report_free(&r);
        return;
    }
    if ((line >= 0 && r.error_line != line) ||
        (needle && (!r.error_msg || !strstr(r.error_msg, needle)))) {
        StrBuf d;
        sb_init(&d);
        sb_addf(&d, "got line %d: %s", r.error_line,
                r.error_msg ? r.error_msg : "(null)");
        print_failure(name, d.data);
        sb_free(&d);
        report_free(&r);
        return;
    }
    report_free(&r);
    passed++;
    note("ok    %s\n", name);
}

static void expect_exact(const char *name, const char *src,
                         const char *expected) {
    Report r;
    execute_source(src, strlen(src), &r);
    if (!r.ok || strcmp(r.output ? r.output : "", expected) != 0) {
        StrBuf d;
        sb_init(&d);
        sb_addf(&d, "expected [%s], got [%s]", expected,
                r.ok ? (r.output ? r.output : "") : "(error)");
        print_failure(name, d.data);
        sb_free(&d);
        report_free(&r);
        return;
    }
    report_free(&r);
    passed++;
    note("ok    %s\n", name);
}

int run_selftests(bool want_verbose) {
    verbose = want_verbose;
    passed = failed = 0;

    expect_ok("forward chain",
              "तथ्य किनारा(a, b).\n"
              "तथ्य किनारा(b, c).\n"
              "नियम पहुँच जब किनारा(?x, ?y) तब जोड़ो पथ(?x, ?y). अंत\n"
              "नियम बढ़ाओ जब पथ(?x, ?y), किनारा(?y, ?z) तब जोड़ो पथ(?x, ?z). अंत\n"
              "चलाओ.\n"
              "पूछो पथ(?x, ?y).\n",
              "पथ(a, c)", NULL, NULL, NULL);
    expect_ok("join, comparison guard",
              "तथ्य व्यक्ति(अदा, 34).\n"
              "तथ्य व्यक्ति(बो, 17).\n"
              "नियम वयस्क जब व्यक्ति(?व्यक्ति, ?आयु), ?आयु >= 18 तब\n"
              "  छापो पाठ(?व्यक्ति) + \" वयस्क है\".\n"
              "अंत\n"
              "चलाओ.\n",
              "अदा वयस्क है", NULL, NULL, "बो वयस्क है");
    expect_ok("structured term and length",
              "तथ्य डिब्बा(pair(1, \"two\"), [a, b, 3]).\n"
              "नियम दिखाओ जब डिब्बा(?पद, ?सूची) तब\n"
              "  छापो \"term=\" + पाठ(?पद) + \" len=\" + पाठ(लंबाई(?सूची)).\n"
              "अंत\n"
              "चलाओ.\n",
              "term=pair(1, two) len=3", NULL, NULL, NULL);
    expect_ok("retract counter",
              "तथ्य गिनती(0).\n"
              "नियम बढ़ाओ जब गिनती(?n), ?n < 2 तब\n"
              "  हटाओ गिनती(?n).\n"
              "  जोड़ो गिनती(?n + 1).\n"
              "अंत\n"
              "चलाओ.\n"
              "पूछो गिनती(?n).\n",
              "गिनती(2)", NULL, NULL, "गिनती(0)");
    expect_ok("zero-arity predicates",
              "तथ्य तैयार.\n"
              "नियम जाओ जब तैयार तब जोड़ो सशस्त्र. अंत\n"
              "चलाओ.\n"
              "पूछो सशस्त्र.\n",
              "सशस्त्र", NULL, NULL, NULL);
    expect_exact("truth constants are retained atoms",
                 "तथ्य स्थिति(सत्य).\n"
                 "तथ्य स्थिति(असत्य).\n"
                 "तथ्य रिक्त(शून्य).\n"
                 "पूछो स्थिति(?मान).\n",
                 "स्थिति(सत्य)\nस्थिति(असत्य)\n");
    expect_exact("mutable variables and while",
                 "चर योग = 0.\n"
                 "चर i = 1.\n"
                 "जबतक i <= 5\n"
                 "  बदलो योग = योग + i.\n"
                 "  बदलो i = i + 1.\n"
                 "अंत\n"
                 "छापो \"योग=\" + पाठ(योग).\n",
                 "योग=15\n");
    expect_ok("if / else",
              "चर n = 7.\n"
              "अगर n > 3\n  छापो \"बड़ा\".\nवरना\n  छापो \"छोटा\".\nअंत\n",
              "बड़ा", NULL, NULL, "छोटा");
    expect_ok("recursive function",
              "फलन फैक्ट(न)\n"
              "  अगर न <= 1\n    वापस 1.\n  अंत\n"
              "  वापस न * फैक्ट(न - 1).\n"
              "अंत\n"
              "छापो \"5!=\" + पाठ(फैक्ट(5)).\n",
              "5!=120", NULL, NULL, NULL);
    expect_fail("functions do not see globals", "चर x = 9.\n"
                "फलन f()\n  वापस ?x.\nअंत\n"
                "छापो f().\n",
                3, "अबद्ध चर 'x'");
    expect_ok("top-level if leaks no separate block scope",
              "अगर सत्य\n  चर x = 4.\nअंत\nछापो x.\n", "4", NULL, NULL, NULL);
    expect_ok("truthiness",
              "अगर 0\n  छापो \"bad\".\nवरना\n  छापो \"zero-false\".\nअंत\n"
              "अगर \"\"\n  छापो \"bad\".\nवरना\n  छापो \"empty-false\".\nअंत\n"
              "अगर \"0\"\n  छापो \"str-true\".\nअंत\n",
              "zero-false", "empty-false", "str-true", NULL);

    expect_ok("arithmetic precedence and integer division",
              "छापो 2 + 3 * 4.\nछापो -7 / 2.\n", "14", "-3", NULL, NULL);
    expect_ok("string concatenation",
              "छापो \"a\" + 1 + \"b\" + [x, 2].\n",
              "a1b[x, 2]", NULL, NULL, NULL);
    expect_ok("builtins: split, lines, index",
              "छापो पाठ(विभाजन(\"a,b,\", \",\")).\n"
              "छापो पाठ(पंक्तियाँ(\"a\\r\\nb\\n\")).\n"
              "छापो तत्व(\"कखग\", 1).\n"
              "छापो विभाजन(\"कख\", \"\").\n"
              "छापो बड़ा(\"abc-क\").\n"
              "छापो संख्या(\" -42 \").\n",
              "[a, b, ]", "[a, b]", "ख", NULL);
    expect_ok("empty separator splits scalars",
              "छापो पाठ(विभाजन(\"कख\", \"\")).\n", "[क, ख]", NULL, NULL,
              NULL);
    expect_ok("user function in a rule action",
              "फलन वर्ग(न)\n  वापस न * न.\nअंत\n"
              "तथ्य स(3).\n"
              "नियम r जब स(?x) तब छापो \"वर्ग=\" + पाठ(वर्ग(?x)). अंत\n"
              "चलाओ.\n",
              "वर्ग=9", NULL, NULL, NULL);
    expect_ok("condition two uses equality constraints",
              "तथ्य p(1, 1).\nतथ्य p(1, 2).\n"
              "नियम r जब p(?x, ?y), ?x = ?y तब छापो \"eq\". अंत\n"
              "चलाओ.\n",
              "eq", NULL, NULL, NULL);
    expect_exact("a fired binding does not fire again",
                 "तथ्य p(1).\n"
                 "नियम r जब p(?x) तब छापो \"hit\". अंत\n"
                 "चलाओ.\nचलाओ.\n",
                 "hit\n");
    expect_exact("query output order and quoting",
                 "तथ्य रंग(a, \"x\").\nतथ्य रंग(b, \"y\").\n"
                 "पूछो रंग(?न, ?व).\n",
                 "रंग(a, \"x\")\nरंग(b, \"y\")\n");
    expect_exact("assert deduplicates",
                 "तथ्य p(1).\n"
                 "नियम r जब p(?x) तब जोड़ो p(?x). अंत\n"
                 "चलाओ.\nपूछो p(?x).\n",
                 "p(1)\n");
    expect_ok("number reading accepts a sign and copies an integer",
              "छापो संख्या(\"-9223372036854775808\").\n", "-9223372036854775808",
              NULL, NULL, NULL);

    expect_fail("variables are not ground facts",
                "तथ्य पसंद(?P, चाय).\n", 1, "ठोस मान होने चाहिए");
    expect_fail("float literal is rejected",
                "छापो 1.5.\n", 1, "दशमलव");
    expect_fail("integer literal overflow",
                "छापो 9223372036854775808.\n", 1, "बहुत बड़ा");
    expect_fail("duplicate rule",
                "नियम r जब a तब छापो 1. अंत\nनियम r जब a तब छापो 2. अंत\n",
                2, "पुनरावृत्त नियम");
    expect_fail("undefined predicate in rule",
                "नियम r जब ghost(?x) तब छापो ?x. अंत\n", 1,
                "अपरिभाषित विधेय 'ghost'");
    expect_fail("undefined predicate in query",
                "तथ्य a(1).\nपूछो nope(?x).\n", 2,
                "अपरिभाषित विधेय 'nope'");
    expect_fail("assigning an undeclared variable",
                "बदलो x = 1.\n", 1, "अपरिभाषित चर 'x'");
    expect_fail("wrong function arity",
                "फलन जोड़(क, ख)\n  वापस क + ख.\nअंत\nछापो जोड़(1).\n",
                4, "को 2 तर्क चाहिए, मिले 1");
    expect_fail("return outside a function",
                "वापस 1.\n", 1, "केवल फलन के भीतर");
    expect_fail("function without a return",
                "फलन f(क)\n  चर x = क.\nअंत\nछापो f(1).\n", 1,
                "'वापस' के बिना समाप्त");
    expect_fail("loop bound",
                "जबतक सत्य\n  चर x = 1.\nअंत\n", 1,
                "100000 पुनरावृत्तियों से आगे");
    expect_fail("recursion bound",
                "फलन अंतहीन(न)\n  वापस अंतहीन(न + 1).\nअंत\n"
                "छापो अंतहीन(0).\n",
                2, "आह्वान 512 स्तरों");
    expect_fail("missing end",
                "नियम r जब f(?x) तब छापो ?x.\n", 1, "अधूरा नियम");
    expect_fail("unknown action",
                "नियम r जब a तब emit 1. अंत\n", 1, "अज्ञात क्रिया 'emit'");
    expect_fail("builtin name is reserved",
                "फलन पाठ(x)\n  वापस x.\nअंत\n", 1,
                "आरक्षित अंतर्निहित नाम");
    expect_fail("comparison cannot be printed as a value",
                "छापो 1 < 2.\n", 1,
                "तुलना को मान के रूप में उपयोग नहीं किया जा सकता");
    expect_fail("division by zero",
                "तथ्य a(0).\nनियम r जब a(?x) तब छापो 1 / ?x. अंत\nचलाओ.\n",
                2, "शून्य से भाग");
    expect_fail("unbound variable in a rule condition order",
                "तथ्य p(1).\n"
                "नियम r जब ?x > 0, p(?x) तब छापो ?x. अंत\n"
                "चलाओ.\n",
                2, "अबद्ध चर 'x'");
    expect_fail("ordering only supports ints and strings",
                "अगर a < b\n  छापो \"x\".\nअंत\n", 1,
                "तुलना नहीं हो सकती");
    expect_fail("unreadable file",
                "छापो फ़ाइल_पढ़ो(\"/nope/nectar-missing.txt\").\n", 1,
                "पढ़ी नहीं जा सकी");
    expect_fail("unknown escape",
                "छापो \"\\q\".\n", 1, "अज्ञात एस्केप");
    expect_fail("missing function end",
                "फलन f(x) वापस x.\n", 1, "अधूरा 'फलन'");
    expect_fail("unterminated string",
                "छापो \"abc.\n", 1, "अधूरा स्ट्रिंग");

    /* Exercise the embedded examples through the same path the TUI uses. */
    size_t nexamples = 0;
    const Example *examples = embedded_examples(&nexamples);
    if (nexamples < 1) {
        print_failure("embedded examples", "none embedded");
    } else {
        static const char *const needles[] = {
            "अदा को कॉफ़ी पसंद है",
            "पूर्वज(अदा, एली)",
            "पितामह(जॉन, अन्ना)",
            "तैनाती 4 प्रयासों में पूर्ण",
            "नियम इंजन: सक्रिय"
        };
        for (size_t i = 0; i < nexamples && i < 5; i++) {
            Report r;
            execute_source(examples[i].source, examples[i].source_len, &r);
            if (!r.ok || !r.output || !strstr(r.output, needles[i])) {
                StrBuf d;
                sb_init(&d);
                sb_addf(&d, "example %s failed: %s", examples[i].name,
                        r.ok ? "missing expected output" : r.error_msg);
                print_failure("embedded example", d.data);
                sb_free(&d);
            } else {
                passed++;
                note("ok    embedded example %s\n", examples[i].name);
            }
            report_free(&r);
        }
    }

    printf("Nectar selftest: %d passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}
