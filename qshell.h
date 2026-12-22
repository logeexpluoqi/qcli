/**
 * @ Author: luoqi
 * @ Create Time: 2025-04-03 16:01
 * @ Modified by: luoqi
 * @ Modified time: 2025-04-29 17:10
 * @ Description:
 */

#ifndef _QSHELL_H_
#define _QSHELL_H_

#pragma once

#include <thread>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <cstring>
#include <functional>
#include <unordered_map>

#include "qcli.h"

#define ISARG(str1, str2) ((str1) != nullptr && (str2) != nullptr && strcmp((str1), (str2)) == 0)

#define ISARGV(n, str) (argv[n] != nullptr && strcmp(argv[n], #str) == 0)

#define ISARGC(n) (argc == n)

class QShell {
public:
    // Constructor for QShell, initializes the shell with a print function and a get character function
    using ArgsTable = QcliTable;
    typedef int (*GetChFunc)(void);
    using Hook = std::function<void()>;
    QShell(QcliPrint print, GetChFunc getch);
    QShell() = default;
    QShell(const QShell &) = delete;
    QShell &operator=(const QShell &) = delete;
    QShell(QShell &&) = delete;
    QShell &operator=(QShell &&) = delete;
    // Destructor for QShell, cleans up resources
    ~QShell();

    void init(QcliPrint print, GetChFunc getch);

    void exit_hook_set(Hook hook);

    // Starts the shell thread
    int start();

    // Typedef for command handler function
    typedef int (*QShellCmdHandler)(int argc, char **argv);

    // Adds a command to the shell with its handler and desc description
    int cmd_add(const char *name, QShellCmdHandler handler, const char *desc);

    // Deletes a command from the shell by its name
    int cmd_del(const char *name);

    // Adds a subcommand to a parent command
    int cmd_sub_add(const char *parent_name, const char *subcmd_name, QShellCmdHandler handler, const char *desc);

    // Stops the shell thread
    int exit();

    // Function to display help for command arguments
    // parent: name of the parent command (argv[0]), used to look up dynamic subcommands
    int args_help(const char *parent, ArgsTable *table, size_t sz);

    // Function to handle command arguments
    // argc: Number of this second arguments, skip the first argument(command name)
    // argv: Array of argument strings, skip the first argument(command name)
    int args_exec(int argc, char **argv, const ArgsTable *table, size_t table_size);

    // Prints a string to the shell output
    int println(const char *fmt, ...);

    int print(const char *fmt, ...);

    int xstr(const std::string &str);

    void exec();

    int execc(char c);

    void title();

private:
    // Shell initialization flag
    bool inited = false;

    Hook on_exit;

    // Thread object for running the shell
    std::jthread thr;
    std::atomic<bool> is_exit{ false };

    // CLI object for handling command line interface operations
    QcliCore cli;

    std::vector<QcliCmd *> cmds_addr;

    // Dynamically registered subcommands, keyed by parent command name.
    struct SubCmd {
        std::string name;
        QShellCmdHandler cb;
        std::string desc;
    };
    std::unordered_map<std::string, std::vector<SubCmd>> sub_cmds;

    // Function pointer to the get character function
    GetChFunc getch = nullptr;
};

#endif
