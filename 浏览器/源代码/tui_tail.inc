/* Included at the end of tui.c: panels that build on the grid renderer. */

static void code_segment(Grid *g, int *cx, int y, int limit, const char *line,
                         size_t start, size_t end, unsigned char style) {
    if (end <= start)
        return;
    char *part = xstrndup(line + start, end - start);
    *cx = grid_put(g, *cx, y, limit, part, style);
    free(part);
}

/* A lexical highlighter: comments, string literals, and everything else. */
static void draw_code_line(Grid *g, int x, int y, int limit, const char *line) {
    int cx = x;
    size_t n = strlen(line), i = 0, seg = 0;
    unsigned char style = ST_PANEL_CODE;
    bool in_string = false;
    while (i < n) {
        unsigned char c = (unsigned char)line[i];
        if (!in_string && c == '#') {
            code_segment(g, &cx, y, limit, line, seg, i, style);
            grid_put(g, cx, y, limit, line + i, ST_PANEL_COMMENT);
            return;
        }
        if (!in_string && c == '"') {
            code_segment(g, &cx, y, limit, line, seg, i, style);
            seg = i;
            style = ST_PANEL_ACCENT;
            in_string = true;
            i++;
            continue;
        }
        if (in_string) {
            if (c == '\\' && i + 1 < n) {
                i += 2;
                continue;
            }
            if (c == '"') {
                i++;
                code_segment(g, &cx, y, limit, line, seg, i, style);
                seg = i;
                style = ST_PANEL_CODE;
                in_string = false;
                continue;
            }
        }
        i++;
    }
    code_segment(g, &cx, y, limit, line, seg, n, style);
}

static void draw_editor(Grid *g, int x, int y, int w, int h,
                        const TuiApp *app) {
    draw_panel(g, x, y, w, h, "संपादक · नियम.nct", ST_PANEL,
               ST_PANEL_TITLE, ST_PANEL_ACCENT);
    if (w < 8 || h < 3)
        return;
    const char *src = app->source ? app->source : "";
    size_t len = app->source_len;
    int total = source_line_count(src, len);
    int max_lines = h - 2;
    if (total == 0) {
        grid_put(g, x + 2, y + 1, x + w - 1,
                 "स्रोत खाली — संपादन आदेश से लिखें।", ST_PANEL_MUTED);
        return;
    }
    int shown = total > max_lines ? max_lines - 1 : total;
    if (shown < 0)
        shown = 0;
    size_t pos = 0;
    for (int i = 0; i < shown; i++) {
        size_t start = pos;
        while (pos < len && src[pos] != '\n')
            pos++;
        size_t seg_len = pos - start;
        if (pos < len && src[pos] == '\n')
            pos++;
        char *line = xstrndup(src + start, seg_len);
        char number[16];
        if (w >= 20)
            snprintf(number, sizeof number, "%4d ", i + 1);
        else
            number[0] = '\0';
        grid_put(g, x + 2, y + 1 + i, x + w - 1, number, ST_PANEL_MUTED);
        draw_code_line(g, x + 2 + text_width(number), y + 1 + i, x + w - 1,
                       line);
        free(line);
    }
    if (total > max_lines)
        grid_putf(g, x + 2, y + h - 2, x + w - 1, ST_PANEL_MUTED,
                  "… %d पंक्तियाँ और", total - shown);
}

static const char GUIDE_TEXT[] =
    "नेक्टर दर्शक — मार्गदर्शन\n"
    "\n"
    "आदेश\n"
    "  चलाओ / run · संपादन / edit · साफ़ / clear\n"
    "  उदाहरण N · दृश्य 1–4 · मदद / help · बाहर / quit\n"
    "  जाओ URL (nectar://नियम?दृश्य=अजेंडा) · पीछे · आगे\n"
    "\n"
    "भाषा\n"
    "  चर x = 1.   बदलो x = x + 1.   छापो x.\n"
    "  अगर x > 0 ... वरना ... अंत    जबतक x < 5 ... अंत\n"
    "  फलन नाम(क, ख) ... वापस मान. अंत\n"
    "  तथ्य p(a, 1).   नियम r जब p(?x, ?n) तब जोड़ो q(?x). अंत\n"
    "  चलाओ.   पूछो q(?x).\n"
    "\n"
    "अधिक: 文档/语法规则.md (व्याकरण) · 文档/入门教程.md (सीखें)\n"
    "संकेत: `ui --dump --view विवरण` एक फ़्रेम सादा पाठ में देता है।";

static void draw_guide(Grid *g, int x, int y, int w, int h) {
    draw_panel(g, x, y, w, h, "मार्गदर्शन", ST_PANEL, ST_PANEL_TITLE,
               ST_PANEL_ACCENT);
    if (w < 8 || h < 3)
        return;
    grid_draw_wrapped(g, x + 3, y + 1, w - 6, h - 2, GUIDE_TEXT, ST_PANEL,
                      false);
}

static void draw_details(Grid *g, int x, int y, int w, int h,
                         const TuiApp *app, int cols, int rows) {
    draw_panel(g, x, y, w, h, "UI सारांश", ST_PANEL, ST_PANEL_TITLE,
               ST_PANEL_ACCENT);
    if (w < 8 || h < 3)
        return;
    StrBuf sb;
    sb_init(&sb);
    sb_add(&sb, "UI सारांश\n");
    sb_addf(&sb, "पत्रक नेक्टर %d %d\n", cols, rows);
    sb_add(&sb, "इंजन: अग्र-शृंखला · ANSI कैनवास · C11\n");
    sb_add(&sb, "इंटरफ़ेस: C में सीधे खींचा गया\n\n");
    if (app->has_report) {
        const Report *r = &app->report;
        sb_addf(&sb, "स्थिति: %s\n", r->ok ? "सफल" : "त्रुटि");
        sb_addf(&sb, "तथ्य: %zu   नियम: %zu   सक्रियण: %zu\n", r->fact_len,
                r->rule_len, r->firing_len);
        sb_addf(&sb, "चक्र: %zu   समय: %ld ms\n", r->rounds, r->elapsed_ms);
        if (!r->ok)
            sb_addf(&sb, "त्रुटि पंक्ति %d: %s\n", r->error_line,
                    r->error_msg ? r->error_msg : "");
        sb_add(&sb, "\nनियम\n");
        for (size_t i = 0; i < r->rule_len; i++) {
            const RuleInfo *rule = &r->rules[i];
            sb_addf(&sb, "  ▸ %s   (%d बार)\n", rule->name,
                    fired_count(r, rule->name));
            sb_addf(&sb, "    जब %s\n", rule->when);
            for (size_t j = 0; j < rule->then_len; j++)
                sb_addf(&sb, "    %s\n", rule->then[j]);
        }
        if (r->firing_len == 0)
            sb_add(&sb, "  (अभी कोई नियम सक्रिय नहीं हुआ)\n");
    } else {
        sb_add(&sb, "स्थिति: अभी कोई दौड़ नहीं\n");
    }
    grid_draw_wrapped(g, x + 3, y + 1, w - 6, h - 2, sb.data, ST_PANEL,
                      false);
    sb_free(&sb);
}

static void draw_left_rail(Grid *g, int x, int y, int w, int h,
                           const TuiApp *app) {
    if (h >= 8) {
        int facts_h = h * 45 / 100;
        if (facts_h < 4)
            facts_h = 4;
        if (facts_h > h - 3)
            facts_h = h - 3;
        draw_facts_panel(g, x, y, w, facts_h, app);
        draw_rules_panel(g, x, y + facts_h, w, h - facts_h, app);
    } else {
        draw_facts_panel(g, x, y, w, h, app);
    }
}

static void draw_workspace(Grid *g, int x, int y, int w, int h,
                           const TuiApp *app) {
    int left = 0, right = 0;
    if (w >= 92) {
        left = w * 24 / 100;
        if (left < 22)
            left = 22;
        right = left;
    } else if (w >= 66) {
        left = w * 28 / 100;
        if (left < 22)
            left = 22;
    }
    int mid = w - left - right;
    if (left > 0)
        draw_left_rail(g, x, y, left, h, app);
    draw_editor(g, x + left, y, mid, h, app);
    if (right > 0) {
        int rx = x + left + mid;
        int agenda_h = h;
        int stats_h = 0;
        if (h >= 11) {
            stats_h = 5;
            agenda_h = h - stats_h;
        }
        draw_panel(g, rx, y, right, agenda_h, "अजेंडा", ST_PANEL,
                   ST_PANEL_TITLE, ST_PANEL_ACCENT);
        draw_agenda_body(g, rx + 2, y + 1, right - 4, agenda_h - 2, app,
                         true);
        if (stats_h > 0)
            draw_stats_panel(g, rx, y + agenda_h, right, stats_h, app);
    }
}

static void draw_agenda_view(Grid *g, int x, int y, int w, int h,
                             const TuiApp *app) {
    int left = 0;
    if (w >= 66) {
        left = w * 26 / 100;
        if (left < 22)
            left = 22;
    }
    if (left > 0)
        draw_left_rail(g, x, y, left, h, app);
    int mx = x + left, mw = w - left;
    draw_panel(g, mx, y, mw, h, "अजेंडा / व्युत्पत्तियाँ", ST_PANEL,
               ST_PANEL_TITLE, ST_PANEL_ACCENT);
    draw_agenda_body(g, mx + 2, y + 1, mw - 4, h - 2, app, false);
}

static void draw_details_view(Grid *g, int x, int y, int w, int h,
                              const TuiApp *app, int cols, int rows) {
    int left = 0;
    if (w >= 72) {
        left = w * 26 / 100;
        if (left < 22)
            left = 22;
    }
    if (left > 0)
        draw_left_rail(g, x, y, left, h, app);
    draw_details(g, x + left, y, w - left, h, app, cols, rows);
}

static void draw_view(Grid *g, const TuiApp *app, int body_y, int body_h,
                      int w, int full_h) {
    switch (app->view) {
    case VIEW_WORKSPACE:
        draw_workspace(g, 0, body_y, w, body_h, app);
        break;
    case VIEW_AGENDA:
        draw_agenda_view(g, 0, body_y, w, body_h, app);
        break;
    case VIEW_DETAILS:
        draw_details_view(g, 0, body_y, w, body_h, app, w, full_h);
        break;
    case VIEW_GUIDE:
    default:
        draw_guide(g, 0, body_y, w, body_h);
        break;
    }
}

static void draw_header(Grid *g, const TuiApp *app) {
    int w = g->w;
    grid_fill(g, 0, 0, w, 1, ST_HEADER);
    const char *state = app->has_report
                            ? (app->report.ok ? "स्थिर" : "त्रुटि")
                            : "तैयार";
    int sw = text_width(state);
    bool show_state = w >= 64;
    int title_limit = show_state ? w - sw - 3 : w;
    int cx = grid_put(g, 1, 0, title_limit, "◆ नेक्टर नियम प्रयोगशाला",
                      ST_HEADER_ACCENT);
    const char *engine = "· C11 · अग्र-शृंखला";
    if (cx + 4 + text_width(engine) < title_limit)
        grid_put(g, cx + 3, 0, title_limit, engine, ST_HEADER_MUTED);
    if (show_state)
        grid_put(g, w - sw - 2, 0, w - 1, state,
                 app->has_report && !app->report.ok ? ST_HEADER_ACCENT
                                                    : ST_HEADER_MUTED);

    grid_fill(g, 0, 1, w, 1, ST_TABS);
    int tx = 1;
    for (int i = 0; i < VIEW_COUNT && tx < w; i++) {
        char label[96];
        snprintf(label, sizeof label, " %d %s ", i + 1, VIEW_NAMES[i]);
        tx = grid_put(g, tx, 1, w, label,
                      i == app->view ? ST_TAB_ACTIVE : ST_TABS);
    }

    grid_fill(g, 0, 2, w, 1, ST_ADDRESS);
    StrBuf addr;
    sb_init(&addr);
    sb_addf(&addr, " nectar://नियम?दृश्य=%s&इंजन=अग्र-शृंखला&पोर्ट=8115",
            VIEW_NAMES[app->view]);
    grid_put(g, 0, 2, w, addr.data, ST_ADDRESS);
    sb_free(&addr);

    grid_fill(g, 0, 3, w, 1, ST_BASE);
    for (int i = 0; i < w; i++)
        grid_put(g, i, 3, i + 1, "─", ST_HEADER_LINE);
}

static void draw_status_bar(Grid *g, const TuiApp *app) {
    int w = g->w, y = g->h - 1;
    grid_fill(g, 0, y, w, 1, ST_STATUS);
    int limit = w - 1;
    const char *hint = "आदेश: चलाओ · मदद";
    int hint_w = text_width(hint);
    int status_limit = limit;
    if (w >= 72) {
        grid_put(g, w - hint_w - 2, y, limit, hint, ST_STATUS_ACCENT);
        status_limit = w - hint_w - 4;
    }
    grid_put(g, 1, y, status_limit, app->status ? app->status : "",
             ST_STATUS);
}

static void render_app(Grid *g, const TuiApp *app) {
    draw_header(g, app);
    int h = g->h;
    int status_y = h - 1;
    int oh = h / 4;
    if (oh < 4)
        oh = 4;
    if (oh > 9)
        oh = 9;
    int body_h = status_y - oh - 4;
    if (body_h < 3) {
        oh = status_y - 4 - 3;
        if (oh < 2)
            oh = 2;
        body_h = status_y - oh - 4;
    }
    if (body_h < 0)
        body_h = 0;
    int output_y = 4 + body_h;
    draw_view(g, app, 4, body_h, g->w, h);
    draw_output(g, 0, output_y, g->w, oh, app);
    draw_status_bar(g, app);
}

/* --------------------------------------------------------------------- */
/* Grid output                                                           */
/* --------------------------------------------------------------------- */

static void ansi_style_to_buf(StrBuf *sb, unsigned char style) {
    const StyleDef *st = &STYLES[style];
    sb_addf(sb, "\x1b[0;38;2;%u;%u;%u;48;2;%u;%u;%u%s", st->fg[0], st->fg[1],
            st->fg[2], st->bg[0], st->bg[1], st->bg[2],
            st->bold ? ";1m" : "m");
}

static char *grid_render(Grid *g, bool ansi) {
    StrBuf out;
    sb_init(&out);
    if (ansi) {
        int current = -1;
        for (int y = 0; y < g->h; y++) {
            for (int x = 0; x < g->w; x++) {
                Cell *c = grid_at(g, x, y);
                if (c->width == 0)
                    continue;
                if ((int)c->style != current) {
                    ansi_style_to_buf(&out, c->style);
                    current = c->style;
                }
                sb_addn(&out, c->text, c->len);
            }
            sb_add(&out, "\x1b[0m\n");
            current = -1;
        }
    } else {
        for (int y = 0; y < g->h; y++) {
            size_t line_start = out.len;
            for (int x = 0; x < g->w; x++) {
                Cell *c = grid_at(g, x, y);
                if (c->width == 0)
                    continue;
                sb_addn(&out, c->text, c->len);
            }
            while (out.len > line_start &&
                   (out.data[out.len - 1] == ' ' || out.data[out.len - 1] == '\t'))
                out.data[--out.len] = '\0';
            sb_addc(&out, '\n');
        }
    }
    return sb_take(&out);
}

/* --------------------------------------------------------------------- */
/* Terminal sizing and UI entry point                                    */
/* --------------------------------------------------------------------- */

static bool parse_positive_int(const char *text, int min, int max, int *out) {
    if (!text || !*text)
        return false;
    char *end = NULL;
    errno = 0;
    long n = strtol(text, &end, 10);
    if (errno || !end || *end || n < min || n > max)
        return false;
    *out = (int)n;
    return true;
}

static void terminal_size(int *cols, int *rows) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 &&
        ws.ws_row > 0) {
        *cols = ws.ws_col;
        *rows = ws.ws_row;
        return;
    }
    const char *c = getenv("COLUMNS");
    const char *r = getenv("LINES");
    int env_cols = 100, env_rows = 30;
    if (c)
        parse_positive_int(c, 40, 500, &env_cols);
    if (r)
        parse_positive_int(r, 12, 200, &env_rows);
    *cols = env_cols;
    *rows = env_rows;
}

static int dump_frame(const TuiApp *app, int width, int height) {
    Grid g;
    grid_init(&g, width, height);
    render_app(&g, app);
    char *frame = grid_render(&g, false);
    fputs(frame, stdout);
    fflush(stdout);
    free(frame);
    grid_free(&g);
    return 0;
}

static int run_interactive(TuiApp *app, bool have_width, int width,
                           bool have_height, int height) {
    bool ansi = isatty(STDOUT_FILENO) != 0 ||
                getenv("NECTAR_FORCE_ANSI") != NULL;
    for (;;) {
        int cols = 100, rows = 30;
        terminal_size(&cols, &rows);
        int w = have_width ? width : (cols > 1 ? cols - 1 : 100);
        if (!have_width && w < 40)
            w = 40;
        if (have_width && cols > 1 && w > cols - 1 && cols >= 40)
            w = cols - 1;
        int fh = have_height ? height : (rows > 1 ? rows - 1 : 29);
        if (fh < 10)
            fh = 10;
        if (w < 20)
            w = 20;

        Grid g;
        grid_init(&g, w, fh);
        render_app(&g, app);
        char *frame = grid_render(&g, ansi);
        if (ansi)
            fputs("\x1b[2J\x1b[H", stdout);
        fputs(frame, stdout);
        free(frame);
        grid_free(&g);
        fputs("आदेश › ", stdout);
        fflush(stdout);

        char *line = NULL;
        size_t cap = 0;
        ssize_t n = getline(&line, &cap, stdin);
        if (n < 0) {
            free(line);
            break;
        }
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        bool keep_going = handle_command(app, line);
        free(line);
        if (!keep_going)
            break;
    }
    if (ansi)
        fputs("\x1b[0m\x1b[2J\x1b[H", stdout);
    fputs("नेक्टर: बाहर।\n", stdout);
    fflush(stdout);
    return 0;
}

int tui_main(int argc, char **argv) {
    bool dump = false;
    bool have_width = false, have_height = false;
    int width = 100, height = 30;
    int initial_view = VIEW_WORKSPACE;
    bool have_view = false, have_url = false;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--dump") == 0) {
            dump = true;
        } else if (strcmp(argv[i], "--width") == 0) {
            if (i + 1 >= argc ||
                !parse_positive_int(argv[i + 1], 40, 500, &width)) {
                fprintf(stderr, "Nectar error [line 0]: --width 40–500 चाहिए\n");
                return 2;
            }
            have_width = true;
            i++;
        } else if (strcmp(argv[i], "--height") == 0) {
            if (i + 1 >= argc ||
                !parse_positive_int(argv[i + 1], 12, 200, &height)) {
                fprintf(stderr, "Nectar error [line 0]: --height 12–200 चाहिए\n");
                return 2;
            }
            have_height = true;
            i++;
        } else if (strcmp(argv[i], "--view") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Nectar error [line 0]: --view को नाम चाहिए\n");
                return 2;
            }
            int v = view_from_text(argv[i + 1]);
            if (v < 0) {
                fprintf(stderr, "Nectar error [line 0]: अज्ञात दृश्य '%s'\n",
                        argv[i + 1]);
                return 2;
            }
            initial_view = v;
            have_view = true;
            i++;
        } else if (strcmp(argv[i], "--url") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Nectar error [line 0]: --url को पता चाहिए\n");
                return 2;
            }
            int v = url_to_view(argv[i + 1]);
            if (v < 0) {
                fprintf(stderr, "Nectar error [line 0]: अज्ञात पता '%s'\n",
                        argv[i + 1]);
                return 2;
            }
            initial_view = v;
            have_url = true;
            i++;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            fputs("उपयोग: nectar ui [--dump] [--width N] [--height N]\n"
                  "       [--view कार्यक्षेत्र|अजेंडा|विवरण|मार्गदर्शन]\n"
                  "       [--url nectar://नियम?दृश्य=…]\n",
                  stdout);
            return 0;
        } else {
            fprintf(stderr, "Nectar error [line 0]: अज्ञात ui विकल्प '%s'\n",
                    argv[i]);
            return 2;
        }
    }
    if (have_view && have_url) {
        fprintf(stderr,
                "Nectar error [line 0]: --view और --url साथ नहीं दिए जा सकते\n");
        return 2;
    }
    TuiApp app;
    app_init(&app, initial_view);
    int rc = 0;
    if (dump) {
        if (!have_width)
            width = 100;
        if (!have_height)
            height = 30;
        rc = dump_frame(&app, width, height);
    } else {
        rc = run_interactive(&app, have_width, width, have_height, height);
    }
    app_free(&app);
    return rc;
}
