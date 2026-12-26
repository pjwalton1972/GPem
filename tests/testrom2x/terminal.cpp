// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Types at the shell through a pseudo-terminal, as a terminal program does, and checks what comes
// back. Built by gp2x/build/test.sh
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pty.h>
#include <pwd.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static int bad, shell;
static void check(const char* what, bool ok) { if (!ok) { std::printf("WRONG: %s\n", what); bad++; } }
static std::string type(const char* keys) { // and what's said within a tenth of a second
    if (*keys) write(shell, keys, std::strlen(keys));
    std::string s;
    for (;;) {
        fd_set f;
        FD_ZERO(&f);
        FD_SET(shell, &f);
        timeval t = {0, 100000};
        if (select(shell + 1, &f, 0, 0, &t) <= 0) return s;
        char b[512];
        const int n = read(shell, b, sizeof b);
        if (n <= 0) return s + "<over>";
        s.append(b, n);
    }
}
static bool has(const std::string& s, const char* x) { return s.find(x) != std::string::npos; }

int main() {
    // The terminal itself: a line at a time, with corrections, and then key by key
    int a, b;
    char name[64], c[64];
    winsize w = {24, 60, 0, 0}, v = {};
    check("openpty", openpty(&a, &b, name, 0, &w) == 0 && std::strncmp(name, "/dev/pts/", 9) == 0 && isatty(b) && ttyname(b) && !std::strcmp(ttyname(b), name));
    check("size", ioctl(b, TIOCGWINSZ, &v) == 0 && v.ws_col == 60);
    write(a, "cax\177t\r", 6);
    int n = read(b, c, sizeof c);
    check("a line", n == 4 && !std::memcmp(c, "cat\n", 4));
    n = read(a, c, sizeof c);
    check("its echo", n == 9 && !std::memcmp(c, "cax\b \bt\r\n", 9));
    termios t;
    tcgetattr(b, &t);
    cfmakeraw(&t);
    tcsetattr(b, TCSANOW, &t);
    write(a, "x\r", 2);
    check("raw", read(b, c, sizeof c) == 2 && c[1] == '\r');
    write(b, "\n", 1);
    check("raw out", read(a, c, sizeof c) == 1);
    close(b);
    check("hung up", read(a, c, sizeof c) == -1);
    close(a);
    check("accounts", getpwuid(getuid()) && !std::strcmp(getpwuid(getuid())->pw_dir, "/root"));

    const int pid = forkpty(&shell, 0, 0, &w);
    if (!pid) { execl("/bin/sh", "sh", (char*)0); _exit(127); }
    check("prompt", has(type(""), " # "));
    type("mkdir -p /tmp/t/games\rcd /tmp/t\recho one > first.txt; echo two >> first.txt; echo three > 'a file'\r");
    check("ls", has(type("ls\r"), "a file     first.txt  games/\r\n"));
    check("cat", has(type("cat fi\t\r"), "\r\none\r\ntwo\r\n"));
    check("a space", has(type("cat a\t\r"), "\r\nthree\r\n"));
    check("grep", has(type("cat first.txt | grep -n tw\r"), "\r\n2:two\r\n"));
    check("editing", has(type("ecko\177\177ho helo\033[Dl\r"), "\r\nhello\r\n"));
    check("history", has(type("\033[A\r"), "\r\nhello\r\n"));
    check("wrong name", has(type("nothing\r"), "sh: nothing: not found\r\n"));
    const std::string s = type("sleep 60; echo late\r");
    check("^C", !has(s, " # ") && has(type("\003"), " # ") && !has(type(""), "late"));
    std::string out = type("cd /mnt/sd; ./shell.gpe\r"); // which then waits
    for (int i = 0; i < 9; i++) out += type("");
    check("a program", has(out, "all checks passed") && !has(out, "shell.gpe\r\n/") && has(type("\003"), "/mnt/sd # "));
    check("exit", has(type("exit\r"), "<over>"));
    int status = -1;
    check("status", waitpid(pid, &status, 0) == pid && WIFEXITED(status));
    std::printf(bad ? "%d checks failed\n" : "all checks passed\n", bad);
    std::fflush(stdout);
    for (;;) sleep(1);
}
