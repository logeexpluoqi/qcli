#include "qshell.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>

#ifndef _WIN32
#include <unistd.h>
#endif

static int g_failures = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if(!(cond)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                                 \
        }                                                                 \
    } while(0)

static std::string g_out;

static int cap_print(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if(n > 0) {
        g_out.append(buf, (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1);
    }
    return n;
}

static int g_silent_calls = 0;

static int silent_print(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    g_silent_calls++;
    return n;
}

typedef struct {
    int calls;
    int argc;
    char argv[QCLI_ARGC_MAX][32];
} Record;

static Record g_rec;

static void rec_reset()
{
    memset(&g_rec, 0, sizeof(g_rec));
}

static int record_cb(int argc, char **argv)
{
    g_rec.calls++;
    g_rec.argc = argc;
    for(int i = 0; i < argc && i < QCLI_ARGC_MAX; i++) {
        snprintf(g_rec.argv[i], sizeof(g_rec.argv[i]), "%s", argv[i]);
    }
    return 0;
}

static int idle_getch()
{
    return 0;
}

static long long cpu_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void test_guards(void)
{
    QShell sh;
    CHECK(sh.print("x") == -1);
    CHECK(sh.println("x") == -1);
    CHECK(sh.start() == -1);
    CHECK(sh.cmd_add("x", record_cb, "x") == -1);
    CHECK(sh.cmd_del("x") == -1);
    CHECK(sh.xstr("x") == -1);
    CHECK(sh.execc('x') == -1);
    sh.exec();
    sh.title();

    sh.init(cap_print, nullptr);
    CHECK(sh.cmd_add("rec", record_cb, "rec") == 0);
    rec_reset();
    CHECK(sh.xstr("rec a") == 0);
    CHECK(g_rec.calls == 1 && g_rec.argc == 2 && strcmp(g_rec.argv[1], "a") == 0);
}

static void test_command_lifecycle(void)
{
    QShell sh(cap_print, nullptr);
    CHECK(sh.cmd_add("rec", record_cb, "rec") == 0);
    CHECK(sh.cmd_add("rec", record_cb, "rec") == QCLI_ERR_EXIST);
    CHECK(sh.cmd_del("rec") == 0);
    CHECK(sh.cmd_del("rec") == QCLI_ERR_NOTFOUND);

    /* Built-ins are embedded in QcliCore and must be removable safely. */
    CHECK(sh.cmd_del("echo") == 0);
    CHECK(sh.cmd_del("history") == 0);
    CHECK(sh.cmd_del("clear") == 0);
    CHECK(sh.cmd_del("?") == 0);

    /* Subcommands. */
    CHECK(sh.cmd_sub_add("parent", "sub", record_cb, "sub desc") == 0);
    CHECK(sh.cmd_sub_add("parent", "sub", record_cb, "sub desc") == QCLI_ERR_EXIST);
}

static void test_args_dispatch_and_help(void)
{
    QShell sh(cap_print, nullptr);
    static QcliTable table[] = {
        { "dump", record_cb, "dump topic" },
    };

    char a0[] = "demo";
    char a1[] = "dump";
    char a2[] = "arg";
    char *argv[] = { a0, a1, a2, nullptr };
    rec_reset();
    CHECK(sh.args_exec(3, argv, table, sizeof(table)) == 0);
    CHECK(g_rec.calls == 1 && g_rec.argc == 2);
    CHECK(strcmp(g_rec.argv[0], "dump") == 0 && strcmp(g_rec.argv[1], "arg") == 0);

    char b0[] = "demo";
    char b1[] = "sub";
    char *subargv[] = { b0, b1, nullptr };
    CHECK(sh.cmd_sub_add("demo", "sub", record_cb, "sub desc") == 0);
    rec_reset();
    CHECK(sh.args_exec(2, subargv, table, sizeof(table)) == 0);
    CHECK(g_rec.calls == 1 && g_rec.argc == 1 && strcmp(g_rec.argv[0], "sub") == 0);

    char c0[] = "demo";
    char c1[] = "nope";
    char *unknown[] = { c0, c1, nullptr };
    CHECK(sh.args_exec(2, unknown, table, sizeof(table)) == QCLI_ERR_UNK);
    CHECK(sh.args_exec(1, unknown, table, sizeof(table)) == QCLI_ERR_PARAM);

    g_out.clear();
    CHECK(sh.args_help("demo", table, sizeof(table)) == 0);
    CHECK(g_out.find("dump") != std::string::npos);
    CHECK(g_out.find("sub") != std::string::npos);
}

static void test_xstr_execc_and_print(void)
{
    QShell sh(cap_print, nullptr);
    CHECK(sh.cmd_add("rec", record_cb, "rec") == 0);

    rec_reset();
    CHECK(sh.xstr("rec one") == 0);
    CHECK(g_rec.calls == 1 && strcmp(g_rec.argv[1], "one") == 0);

    rec_reset();
    CHECK(sh.xstr(std::string(QCLI_LINE_MAX + 1, 'a')) == QCLI_ERR_BUF);
    CHECK(sh.xstr("") == -1);

    rec_reset();
    const char *seq = "rec two\r";
    while(*seq) {
        sh.execc(*seq++);
    }
    CHECK(g_rec.calls == 1 && strcmp(g_rec.argv[1], "two") == 0);

    g_out.clear();
    CHECK(sh.print("a%d", 1) == 0);
    CHECK(g_out == "a1");
    g_out.clear();
    CHECK(sh.println("b%d", 2) == 0);
    CHECK(g_out == "b2\r\n");

    std::string longmsg(300, 'z');
    g_out.clear();
    CHECK(sh.print("%s", longmsg.c_str()) == 0);
    CHECK(g_out == longmsg);
}

static void test_background_idle(void)
{
    {
        g_silent_calls = 0;
        QShell sh(silent_print, idle_getch);
        long long c0 = cpu_ms();
        auto t0 = std::chrono::steady_clock::now();
        CHECK(sh.start() == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        sh.exit();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
        long long c1 = cpu_ms();
        CHECK(c1 - c0 < 50);
        CHECK(elapsed < 1000);
        CHECK(g_silent_calls == 0);

        /* The shell can be restarted after exit(). */
        CHECK(sh.start() == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        sh.exit();
        CHECK(g_silent_calls == 0);
    }

#ifndef _WIN32
    int fds[2];
    CHECK(pipe(fds) == 0);
    int saved = dup(STDIN_FILENO);
    CHECK(saved >= 0);
    CHECK(dup2(fds[0], STDIN_FILENO) == STDIN_FILENO);
    {
        g_silent_calls = 0;
        QShell sh(silent_print, nullptr);
        long long c0 = cpu_ms();
        auto t0 = std::chrono::steady_clock::now();
        CHECK(sh.start() == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        sh.exit();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
        long long c1 = cpu_ms();
        CHECK(c1 - c0 < 50);
        CHECK(elapsed < 1000);
        CHECK(g_silent_calls == 0);
    }
    dup2(saved, STDIN_FILENO);
    close(saved);
    close(fds[0]);
    close(fds[1]);
#endif
}

int main()
{
    test_guards();
    test_command_lifecycle();
    test_args_dispatch_and_help();
    test_xstr_execc_and_print();
    test_background_idle();

    if(g_failures) {
        fprintf(stderr, "test_qshell: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("test_qshell: OK\n");
    return 0;
}
