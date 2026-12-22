#include "qcli.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if(!(cond)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                                 \
        }                                                                 \
    } while(0)

static char g_out[8192];
static size_t g_out_len = 0;

static void out_reset(void)
{
    g_out_len = 0;
    g_out[0] = '\0';
}

static int cap_print(const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);

    if(n > 0) {
        size_t len = (size_t)n;
        if(len >= sizeof(tmp)) {
            len = sizeof(tmp) - 1;
        }
        if(g_out_len + len >= sizeof(g_out)) {
            len = sizeof(g_out) - 1 - g_out_len;
        }
        memcpy(g_out + g_out_len, tmp, len);
        g_out_len += len;
        g_out[g_out_len] = '\0';
    }
    return n;
}

typedef struct {
    int calls;
    int argc;
    int sentinel_ok;
    char argv[QCLI_ARGC_MAX][32];
} Record;

static Record g_rec;

static void rec_reset(void)
{
    memset(&g_rec, 0, sizeof(g_rec));
}

static int record_cb(int argc, char **argv)
{
    g_rec.calls++;
    g_rec.argc = argc;
    g_rec.sentinel_ok = (argc <= QCLI_ARGC_MAX && argv[argc] == NULL);
    for(int i = 0; i < argc && i < QCLI_ARGC_MAX; i++) {
        snprintf(g_rec.argv[i], sizeof(g_rec.argv[i]), "%s", argv[i]);
    }
    return QCLI_ERR_NONE;
}

static int err_cb(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return QCLI_ERR_UNK;
}

static void feed(QcliCore *cli, const char *s)
{
    while(*s) {
        qcli_exec(cli, *s++);
    }
}

static void test_init_and_registry(void)
{
    QcliCore cli;
    QcliCmd cmd1;
    QcliCmd cmd2;

    CHECK(qcli_init(NULL, cap_print) == QCLI_ERR_NULL);
    CHECK(qcli_init(&cli, NULL) == QCLI_ERR_NULL);
    CHECK(qcli_init(&cli, cap_print) == QCLI_ERR_NONE);

    CHECK(qcli_find(&cli, "?") != NULL);
    CHECK(qcli_find(&cli, "echo") != NULL);
    CHECK(qcli_find(&cli, "history") != NULL);
    CHECK(qcli_find(&cli, "clear") != NULL);
    CHECK(qcli_find(&cli, "missing") == NULL);

    CHECK(qcli_add(&cli, &cmd1, "test", record_cb, "desc") == QCLI_ERR_NONE);
    CHECK(qcli_find(&cli, "test") == &cmd1);
    CHECK(qcli_add(&cli, &cmd2, "test", record_cb, "desc") == QCLI_ERR_EXIST);
    CHECK(qcli_del(&cli, "test") == QCLI_ERR_NONE);
    CHECK(qcli_find(&cli, "test") == NULL);
    CHECK(qcli_del(&cli, "test") == QCLI_ERR_NOTFOUND);
}

static void test_parser_and_xstr(void)
{
    QcliCore cli;
    QcliCmd cmd;
    CHECK(qcli_init(&cli, cap_print) == QCLI_ERR_NONE);
    CHECK(qcli_add(&cli, &cmd, "t", record_cb, "test") == QCLI_ERR_NONE);

    rec_reset();
    CHECK(qcli_xstr(&cli, "t a b") == QCLI_ERR_NONE);
    CHECK(g_rec.calls == 1);
    CHECK(g_rec.argc == 3);
    CHECK(g_rec.sentinel_ok);
    CHECK(strcmp(g_rec.argv[0], "t") == 0);
    CHECK(strcmp(g_rec.argv[1], "a") == 0);
    CHECK(strcmp(g_rec.argv[2], "b") == 0);

    rec_reset();
    CHECK(qcli_xstr(&cli, "   t   a   b   ") == QCLI_ERR_NONE);
    CHECK(g_rec.calls == 1 && g_rec.argc == 3 && g_rec.sentinel_ok);
    CHECK(strcmp(g_rec.argv[1], "a") == 0 && strcmp(g_rec.argv[2], "b") == 0);

    /* Maximum total argv count is QCLI_ARGC_MAX (including command). */
    char line[512];
    strcpy(line, "t");
    for(int i = 1; i < QCLI_ARGC_MAX; i++) {
        char part[8];
        snprintf(part, sizeof(part), " %d", i);
        strcat(line, part);
    }
    rec_reset();
    CHECK(qcli_xstr(&cli, line) == QCLI_ERR_NONE);
    CHECK(g_rec.calls == 1 && g_rec.argc == QCLI_ARGC_MAX && g_rec.sentinel_ok);

    strcat(line, " overflow");
    rec_reset();
    CHECK(qcli_xstr(&cli, line) == QCLI_ERR_MORE);
    CHECK(g_rec.calls == 0);

    rec_reset();
    CHECK(qcli_xstr(&cli, "   ") == QCLI_ERR_PARAM);
    CHECK(qcli_xstr(&cli, "unknown_cmd") == QCLI_ERR_NOTFOUND);
    CHECK(qcli_xstr(NULL, "t") == QCLI_ERR_NULL);
    CHECK(qcli_xstr(&cli, NULL) == QCLI_ERR_NULL);

    /* Oversized strings must not be truncated by a uint16_t cast. */
    size_t big = 70000;
    char *s = (char *)malloc(big + 1);
    CHECK(s != NULL);
    if(s) {
        memset(s, 'a', big);
        s[big] = '\0';
        rec_reset();
        CHECK(qcli_xstr(&cli, s) == QCLI_ERR_BUF);
        CHECK(g_rec.calls == 0);
        free(s);
    }

    QcliCmd errcmd;
    CHECK(qcli_add(&cli, &errcmd, "err", err_cb, "err") == QCLI_ERR_NONE);
    CHECK(qcli_xstr(&cli, "err") == QCLI_ERR_UNK);
}

static void test_line_editing_and_escape(void)
{
    QcliCore cli;
    QcliCmd cmd;
    QcliCmd democmd;
    CHECK(qcli_init(&cli, cap_print) == QCLI_ERR_NONE);
    CHECK(qcli_add(&cli, &cmd, "t", record_cb, "test") == QCLI_ERR_NONE);
    CHECK(qcli_add(&cli, &democmd, "democmd", record_cb, "demo") == QCLI_ERR_NONE);

    /* ESC [ 3 ~ (Delete) must be swallowed, not inserted as '~'. */
    rec_reset();
    feed(&cli, "t a\033[3~b\r");
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[1], "ab") == 0);

    /* CRLF executes exactly once. */
    rec_reset();
    feed(&cli, "t x\r\n");
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[1], "x") == 0);

    /* Backspace. */
    rec_reset();
    feed(&cli, "t ab\x7f\r");
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[1], "a") == 0);

    /* Left arrow + mid-line insert. */
    rec_reset();
    feed(&cli, "t ab\033[D\033[Dx\r");
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[1], "xab") == 0);

    /* Tab completion of a unique command prefix. */
    rec_reset();
    feed(&cli, "democ\t\r");
    CHECK(g_rec.calls == 1 && g_rec.argc == 1);
    CHECK(strcmp(g_rec.argv[0], "democmd") == 0);

    /* Tab after a space is ignored. */
    rec_reset();
    feed(&cli, "democmd a\t\r");
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[1], "a") == 0);

    /* History navigation. Use isolated instances so recorded commands from
     * earlier tests do not affect the expected order. */
    QcliCore hcli;
    QcliCmd hcmd;
    CHECK(qcli_init(&hcli, cap_print) == QCLI_ERR_NONE);
    CHECK(qcli_add(&hcli, &hcmd, "t", record_cb, "test") == QCLI_ERR_NONE);
    feed(&hcli, "t one\r");
    feed(&hcli, "t two\r");

    rec_reset();
    feed(&hcli, "\033[A\r");
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[1], "two") == 0);

    rec_reset();
    feed(&hcli, "\033[A\033[A\r");
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[1], "one") == 0);

    QcliCore hcli2;
    QcliCmd hcmd2;
    CHECK(qcli_init(&hcli2, cap_print) == QCLI_ERR_NONE);
    CHECK(qcli_add(&hcli2, &hcmd2, "t", record_cb, "test") == QCLI_ERR_NONE);
    feed(&hcli2, "t one\r");
    feed(&hcli2, "t two\r");
    rec_reset();
    feed(&hcli2, "\033[A\033[A\033[B\r");
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[1], "two") == 0);
}

static int g_hook_calls = 0;
static char g_hook_arg[16];

static void echo_hook_cb(int argc, const char **argv)
{
    g_hook_calls++;
    if(argc > 1 && argv[1]) {
        snprintf(g_hook_arg, sizeof(g_hook_arg), "%s", argv[1]);
    }
}

static void test_echo_and_builtins(void)
{
    QcliCore cli;
    QcliCmd cmd;
    CHECK(qcli_init(&cli, cap_print) == QCLI_ERR_NONE);
    CHECK(qcli_add(&cli, &cmd, "t", record_cb, "test") == QCLI_ERR_NONE);
    CHECK(qcli_echo_hook_set(&cli, echo_hook_cb) == QCLI_ERR_NONE);

    g_hook_calls = 0;
    feed(&cli, "echo off\r");
    CHECK(g_hook_calls == 1 && strcmp(g_hook_arg, "off") == 0);
    CHECK(cli.is_disp == false);

    rec_reset();
    out_reset();
    feed(&cli, "t hidden\r");
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(g_out_len == 0);

    feed(&cli, "echo on\r");
    CHECK(g_hook_calls == 2 && strcmp(g_hook_arg, "on") == 0);
    CHECK(cli.is_disp == true);

    /* History built-in lists recorded commands. */
    out_reset();
    CHECK(qcli_xstr(&cli, "history") == QCLI_ERR_NONE);
    CHECK(strstr(g_out, "t hidden") != NULL);
}

static int sub_cb(int argc, char **argv)
{
    return record_cb(argc, argv);
}

static void test_args_trick(void)
{
    QcliTable table[] = {
        { NULL, NULL, NULL },
        { "sub", sub_cb, "sub command" },
    };
    char *argv[] = { "parent", "sub", "arg", NULL };

    rec_reset();
    CHECK(qcli_args_trick(3, argv, table, sizeof(table)) == QCLI_ERR_NONE);
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[0], "sub") == 0 && strcmp(g_rec.argv[1], "arg") == 0);

    CHECK(qcli_args_trick(3, argv, NULL, sizeof(table)) == QCLI_ERR_PARAM);
    CHECK(qcli_args_trick(2, NULL, table, sizeof(table)) == QCLI_ERR_PARAM);
    CHECK(qcli_args_trick(1, argv, table, sizeof(table)) == QCLI_ERR_PARAM);
    CHECK(qcli_args_trick(3, argv, table, 0) == QCLI_ERR_UNK);

    char *unknown[] = { "parent", "nope", NULL };
    CHECK(qcli_args_trick(2, unknown, table, sizeof(table)) == QCLI_ERR_UNK);

    QcliTable badcb[] = { { "bad", NULL, "bad" } };
    char *badargv[] = { "parent", "bad", NULL };
    CHECK(qcli_args_trick(2, badargv, badcb, sizeof(badcb)) == QCLI_ERR_PARAM);
}

int main(void)
{
    test_init_and_registry();
    test_parser_and_xstr();
    test_line_editing_and_escape();
    test_echo_and_builtins();
    test_args_trick();

    if(g_failures) {
        fprintf(stderr, "test_qcli_core: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("test_qcli_core: OK\n");
    return 0;
}
