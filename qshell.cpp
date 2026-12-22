/**
 * @ Author: luoqi
 * @ Create Time: 2025-04-03 16:01
 * @ Modified by: luoqi
 * @ Modified time: 2025-04-29 17:10
 * @ Description:
 */

#ifdef _WIN32
#include <Windows.h>
#include <conio.h>
#else
#include <termios.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <poll.h>
#endif
#include <cstdarg>
#include <chrono>
#include <new>
#include <algorithm>
#include "qshell.h"

#ifndef _WIN32
static struct termios g_org_termios;
static bool g_termios_saved = false;
#endif

void set_echo(bool enable)
{
#ifdef _WIN32
    HANDLE hStdin = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    if(hStdin == INVALID_HANDLE_VALUE || !GetConsoleMode(hStdin, &mode)) {
        return;
    }
    if(enable) {
        mode |= ENABLE_ECHO_INPUT;
    } else {
        mode &= ~ENABLE_ECHO_INPUT;
    }
    SetConsoleMode(hStdin, mode);
#else
    /* Not a tty (pipe/file): keep the original termios settings untouched. */
    if(!isatty(STDIN_FILENO)) {
        return;
    }
    if(enable) {
        if(g_termios_saved) {
            tcsetattr(STDIN_FILENO, TCSANOW, &g_org_termios);
            g_termios_saved = false;
        }
    } else {
        if(!g_termios_saved) {
            if(tcgetattr(STDIN_FILENO, &g_org_termios) != 0) {
                return;
            }
            g_termios_saved = true;
        }
        struct termios raw = g_org_termios;
        /* cfmakeraw() replicates "stty raw": it disables canonical mode,
         * echo, signals, and CR->NL input translation (ICRNL). Without it
         * the Enter key would arrive as LF ('\n'), which qcli treats as a
         * no-op on an empty line. */
        cfmakeraw(&raw);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    }
#endif
}

int keyboard_getch()
{
#ifdef _WIN32
    static int pending_scan = -1;
    if(pending_scan >= 0) {
        int scan = pending_scan;
        pending_scan = -1;
        return scan;
    }

    HANDLE hStdin = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;

    if(hStdin == INVALID_HANDLE_VALUE || !GetConsoleMode(hStdin, &mode)) {
        return EOF;
    }

    SetConsoleMode(hStdin, mode & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT));

    int c = 0;
    DWORD result = WaitForSingleObject(hStdin, 20);
    if(result == WAIT_OBJECT_0 && _kbhit()) {
        c = _getch();
        if(c == 0 || c == 0xe0) {
            pending_scan = _getch();
            c = 0xe0;
        }
    }

    SetConsoleMode(hStdin, mode);
    return c;
#else
    struct pollfd pfd;
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    pfd.revents = 0;

    /* Poll with a short timeout so exit() can stop the input thread even
     * when no byte arrives. */
    int r = poll(&pfd, 1, 50);
    if(r <= 0) {
        return 0;
    }
    if(pfd.revents & POLLIN) {
        unsigned char ch = 0;
        ssize_t n = read(STDIN_FILENO, &ch, 1);
        if(n == 1) {
            return ch;
        }
        if(n == 0) {
            return EOF;
        }
        return 0;
    }
    if(pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) {
        return EOF;
    }
    return 0;
#endif
}

static int shell_vprint_(QcliCore *cli, bool newline, const char *fmt, va_list ap)
{
    if(!cli || !cli->print || !fmt) {
        return -1;
    }

    char stack_buf[128];
    va_list ap_copy;
    va_copy(ap_copy, ap);

    int len = vsnprintf(stack_buf, sizeof(stack_buf), fmt, ap);
    if(len < 0) {
        va_end(ap_copy);
        return -1;
    }

    if((size_t)len < sizeof(stack_buf)) {
        va_end(ap_copy);
        int r = newline ? cli->print("%s\r\n", stack_buf) : cli->print("%s", stack_buf);
        fflush(stdout);
        return (r < 0) ? -1 : 0;
    }

    std::vector<char> buf((size_t)len + 1);
    int sz = vsnprintf(buf.data(), buf.size(), fmt, ap_copy);
    va_end(ap_copy);
    if(sz < 0 || sz != len) {
        return -1;
    }

    int r = newline ? cli->print("%s\r\n", buf.data()) : cli->print("%s", buf.data());
    fflush(stdout);
    return (r < 0) ? -1 : 0;
}

QShell::QShell(QcliPrint print, GetChFunc getch)
{
    this->getch = getch;
    if(qcli_init(&cli, print) == QCLI_ERR_NONE) {
        inited = true;
    }
}

QShell::~QShell()
{
    /* Stop the input thread before freeing commands it may be dispatching. */
    exit();
    for(auto *cmd : cmds_addr) {
        delete cmd;
    }
    cmds_addr.clear();
}

void QShell::init(QcliPrint print, GetChFunc getch)
{
    if(inited) {
        return;
    }
    this->getch = getch;
    if(qcli_init(&cli, print) == QCLI_ERR_NONE) {
        inited = true;
    }
}

int QShell::start()
{
    if(!inited) {
        return -1;
    }
    if(thr.joinable()) {
        if(!is_exit) {
            return -1;
        }
        thr.join();
    }
    is_exit = false;
    thr = std::jthread(&QShell::exec, this);

    return 0;
}

int QShell::exit()
{
    is_exit = true;
    if(thr.joinable() && thr.get_id() != std::this_thread::get_id()) {
        thr.join();
    }
    return 0;
}

int QShell::println(const char *fmt, ...)
{
    if(!inited || fmt == nullptr) {
        return -1;
    }

    va_list args;
    va_start(args, fmt);
    int ret = shell_vprint_(&cli, true, fmt, args);
    va_end(args);
    return ret;
}

int QShell::print(const char *fmt, ...)
{
    if(!inited || fmt == nullptr) {
        return -1;
    }

    va_list args;
    va_start(args, fmt);
    int ret = shell_vprint_(&cli, false, fmt, args);
    va_end(args);
    return ret;
}

int QShell::cmd_add(const char *name, QShellCmdHandler handler, const char *desc)
{
    if(!inited || name == nullptr || handler == nullptr || desc == nullptr) {
        return -1;
    }
    QcliCmd *cmd = new (std::nothrow) QcliCmd;
    if(cmd == nullptr) {
        return -1;
    }
    int ret = qcli_add(&cli, cmd, name, handler, desc);
    if(ret != 0) {
        delete cmd;
        return ret;
    }
    cmds_addr.push_back(cmd);
    return ret;
}

int QShell::cmd_del(const char *name)
{
    if(!inited || name == nullptr) {
        return -1;
    }

    QcliCmd *cmd = qcli_find(&cli, name);
    int ret = qcli_del(&cli, name);
    if(ret == 0) {
        bool owned = false;
        for(auto it = cmds_addr.begin(); it != cmds_addr.end(); ++it) {
            if(*it == cmd) {
                cmds_addr.erase(it);
                owned = true;
                break;
            }
        }
        /* Built-in commands live inside QcliCore and must not be deleted. */
        if(owned) {
            delete cmd;
        }
        sub_cmds.erase(name);
    }

    return ret;
}

int QShell::cmd_sub_add(const char *parent_name, const char *subcmd_name, QShellCmdHandler handler, const char *desc)
{
    if(parent_name == nullptr || subcmd_name == nullptr || handler == nullptr || desc == nullptr) {
        return -1;
    }

    // The new qcli core does not maintain a per-command subcommand list;
    // subcommands are dispatched through qcli_args_trick() with a QcliTable.
    // Store the registration here so args_exec/args_help can build the table
    // on demand, merging it with any static table supplied by the caller.
    auto &subs = sub_cmds[parent_name];
    for(const auto &sc : subs) {
        if(sc.name == subcmd_name) {
            return QCLI_ERR_EXIST;
        }
    }
    subs.push_back({ subcmd_name, handler, desc });
    return 0;
}

int QShell::xstr(const std::string &str)
{
    if(!inited || str.empty()) {
        return -1;
    }
    if(str.size() > QCLI_LINE_MAX) {
        return QCLI_ERR_BUF;
    }
    char buf[QCLI_LINE_MAX + 1];
    memcpy(buf, str.data(), str.size());
    buf[str.size()] = '\0';
    return qcli_xstr(&cli, buf);
}

void QShell::exec()
{
    if(!inited) {
        return;
    }

    set_echo(false);

    unsigned idle_ms = 1;
    while(!is_exit) {
        int c = 0;
        if(getch != nullptr) {
            c = getch();
        } else {
            c = keyboard_getch();
        }
        if(c == EOF) {
            // stdin closed: exit the shell cleanly instead of busy-looping
            break;
        }
        if(c <= 0) {
            /* Back off when getch() is non-blocking so an idle background
             * shell cannot spin at 100% CPU; negative values are not bytes. */
            std::this_thread::sleep_for(std::chrono::milliseconds(idle_ms));
            idle_ms = std::min(idle_ms * 2, 20u);
            continue;
        }
        idle_ms = 1;
        if(c == 3) { // ctrl+c
            cli.print("\33[2K");
            cli.print("\033[H\033[J");
            cli.print("\r\n -QSH EXIT-\r\n");
            break;
        }

        // qcli_exec's internal state machine handles escape sequences
        // (ESC / 0xe0) byte-by-byte, so no manual pre-parsing is needed.
        qcli_exec(&cli, c);
        /* qcli prints prompts and per-character echoes without a newline;
         * flush so an interactive terminal sees them immediately. */
        fflush(stdout);
    }
    set_echo(true);

    if(on_exit) {
        on_exit();
    }
    fflush(stdout);
    is_exit = true;
}

int QShell::execc(char c)
{
    if(!inited) {
        return -1;
    }
    int ret = qcli_exec(&cli, c);
    fflush(stdout);
    return ret;
}

int QShell::args_help(const char *parent, ArgsTable *table, size_t sz)
{
    if(!inited || table == nullptr) {
        return -1;
    }

    size_t static_n = sz / sizeof(ArgsTable);
    size_t l = 0;
    for(size_t i = 0; i < static_n; i++) {
        if(table[i].name) {
            l = std::max(l, strlen(table[i].name));
        }
    }
    auto it = sub_cmds.find(parent ? parent : "");
    if(it != sub_cmds.end()) {
        for(const auto &sc : it->second) {
            l = std::max(l, sc.name.size());
        }
    }

    for(size_t i = 0; i < static_n; i++) {
        const char *name = table[i].name ? table[i].name : "";
        const char *desc = table[i].desc ? table[i].desc : "";
        cli.print(" %-*s  %s\r\n", (int)l, name, desc);
    }
    if(it != sub_cmds.end()) {
        for(const auto &sc : it->second) {
            cli.print(" %-*s  %s\r\n", (int)l, sc.name.c_str(), sc.desc.c_str());
        }
    }
    return 0;
}

int QShell::args_exec(int argc, char **argv, const ArgsTable *table, size_t table_size)
{
    if(!inited) {
        return -1;
    }
    if(argc < 2 || argv == nullptr || argv[1] == nullptr) {
        return QCLI_ERR_PARAM;
    }

    const std::vector<SubCmd> *subs = nullptr;
    if(argv[0] != nullptr) {
        auto it = sub_cmds.find(argv[0]);
        if(it != sub_cmds.end() && !it->second.empty()) {
            subs = &it->second;
        }
    }
    if(subs == nullptr) {
        return qcli_args_trick(argc, argv, table, table_size);
    }

    // Merge the static table with subcommands registered via cmd_sub_add()
    // for the parent command (argv[0]).
    std::vector<QcliTable> merged;
    size_t static_n = (table != nullptr) ? table_size / sizeof(ArgsTable) : 0;
    merged.reserve(static_n + subs->size());
    for(size_t i = 0; i < static_n; i++) {
        merged.push_back(table[i]);
    }
    for(const auto &sc : *subs) {
        merged.push_back({ sc.name.c_str(), sc.cb, sc.desc.c_str() });
    }

    return qcli_args_trick(argc, argv, merged.data(), merged.size() * sizeof(QcliTable));
}

void QShell::title(void)
{
    if(!inited) {
        return;
    }
    qcli_title(&cli);
    fflush(stdout);
}

void QShell::exit_hook_set(Hook hook)
{
    on_exit = hook;
}
