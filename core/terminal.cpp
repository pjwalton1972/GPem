// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Pseudo-terminals, for programs like Termula2x that are a terminal; and GPem's shell as it is
// when someone's typing at it.
#include "linux.h"
#include "gp2x.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace gpem {

using Words = std::vector<std::string>;
static constexpr u64 US = 1000000; // picoseconds
enum : s32 { E_IO = -5, E_AGAIN = -11, E_FAULT = -14, E_INVAL = -22, E_NOTTY = -25 };
enum : u32 { ICRNL = 0x100, IGNCR = 0x80, INLCR = 0x40, OPOST = 1, ONLCR = 4, ISIG = 1, ICANON = 2, ECHO = 8, ECHOCTL = 0x200 };

// ---------------------------------------------------------------- the terminals

void Linux::Terminal::print(const std::string& s) {
    if (out.size() > 1u << 20) return; // nobody's reading it
    for (const char c : s) {
        if (c == '\n' && (oflag & OPOST) && (oflag & ONLCR)) out.push_back('\r');
        out.push_back(static_cast<u8>(c));
    }
}

// Makes a new one, or another end of one that there is.
void Linux::openTerminal(Open& f, u32 flags) {
    if (f.node->kind == Node::PTMX) {
        auto y = std::make_shared<Terminal>();
        while (std::any_of(terminals_.begin(), terminals_.end(), [&](const auto& t) { return t->number == y->number; })) y->number++;
        if (y->number >= 64) return;
        terminals_.push_back(y);
        const NodePtr dir = makeDir("/dev/pts");
        const std::string name = std::to_string(y->number);
        dir->children[name] = newNode(Node::PTS, name);
        f.tty = y;
        f.writeEnd = true;
        y->masters++;
        return;
    }
    std::shared_ptr<Terminal> y = f.node->kind == Node::TTY ? on_->tty : nullptr;
    for (const auto& t : terminals_) if (f.node->kind == Node::PTS && std::to_string(t->number) == f.node->name) y = t;
    if (!y || !y->masters) return;
    f.tty = y;
    y->slaves++;
    y->used = true;
    if (!on_->tty && !(flags & 0x100)) on_->tty = y;
}

// Those that are finished with, and programs whose terminal has gone away.
void Linux::clearTerminals() {
    for (auto it = terminals_.begin(); it != terminals_.end();) {
        const auto y = *it;
        if (y->masters) { ++it; continue; }
        for (auto& t : tasks_) if (t->tty == y) { t->tty = nullptr; if (!t->zombie) kill(*t, 1); }
        if (y->slaves) { ++it; continue; }
        if (const NodePtr dir = find("/dev/pts")) dir->children.erase(std::to_string(y->number));
        it = terminals_.erase(it);
    }
}

void Linux::typed(Terminal& y, const std::vector<u8>& keys) {
    const auto echo = [&](u8 c) {
        if (!(y.lflag & ECHO)) return;
        if (c < 32 && c != '\n' && c != '\t' && (y.lflag & ECHOCTL)) y.print({'^', static_cast<char>(c + 64)}); else y.print(std::string(1, static_cast<char>(c)));
    };
    for (u8 c : keys) {
        if (y.in.size() + y.line.size() > 65536) break;
        if (y.asking) { y.in.push_back(c); continue; }
        if (c == '\r') { if (y.iflag & IGNCR) continue; if (y.iflag & ICRNL) c = '\n'; } else if (c == '\n' && (y.iflag & INLCR)) c = '\r';
        if ((y.lflag & ISIG) && c && (c == y.cc[0] || c == y.cc[1])) {
            echo(c);
            y.line.clear();
            y.in.clear();
            for (size_t i = 0; i < tasks_.size(); i++) if (Task& t = *tasks_[i]; t.tty.get() == &y && !t.zombie) kill(t, c == y.cc[0] ? 2 : 3);
            continue;
        }
        if (!(y.lflag & ICANON)) { y.in.push_back(c); echo(c); continue; }
        if (c == y.cc[2] || c == 8) { if (!y.line.empty()) { y.line.pop_back(); if (y.lflag & ECHO) y.print("\b \b"); } continue; }
        if (c == y.cc[3]) { if (y.lflag & ECHO) for (size_t i = 0; i < y.line.size(); i++) y.print("\b \b"); y.line.clear(); continue; }
        if (c == y.cc[4]) { if (y.line.empty()) y.ended = true; y.in.insert(y.in.end(), y.line.begin(), y.line.end()); y.line.clear(); continue; }
        y.line += static_cast<char>(c);
        echo(c);
        if (c == '\n') { y.in.insert(y.in.end(), y.line.begin(), y.line.end()); y.line.clear(); }
    }
}

s32 Linux::readTerminal(Open& f, u32 va, u32 n) {
    Terminal& y = *f.tty;
    if (!n) return 0;
    std::vector<u8>& from = f.writeEnd ? y.out : y.in;
    if (from.empty()) {
        if (f.writeEnd ? y.used && !y.slaves : !y.masters) return f.writeEnd ? E_IO : 0;
        if (!f.writeEnd && y.ended) { y.ended = false; return 0; }
        if (f.flags & 0x800) return E_AGAIN;
        if (!f.writeEnd && !(y.lflag & ICANON) && !y.cc[6]) { // wait no longer than it says
            if (!on_->deadline) on_->deadline = m_.now() + y.cc[5] * (Gp2x::SECOND / 10);
            return m_.now() >= on_->deadline ? 0 : block(on_->deadline);
        }
        return block();
    }
    size_t k = std::min<size_t>(n, from.size());
    if (!f.writeEnd && (y.lflag & ICANON)) k = std::min<size_t>(k, static_cast<size_t>(std::find(from.begin(), from.end(), '\n') - from.begin()) + 1); // a line at a time
    if (!put(va, from.data(), k)) return E_FAULT;
    from.erase(from.begin(), from.begin() + static_cast<std::ptrdiff_t>(k));
    wakeAll();
    return static_cast<s32>(k);
}

s32 Linux::writeTerminal(Open& f, u32 va, u32 n) {
    Terminal& y = *f.tty;
    if (!f.writeEnd) {
        if (!y.masters) return E_IO;
        if (y.out.size() > 65536) return f.flags & 0x800 ? E_AGAIN : block();
    }
    std::vector<u8> b(std::min(n, 65536u));
    if (!get(va, b.data(), b.size())) return E_FAULT;
    if (f.writeEnd) typed(y, b); else y.print(std::string(b.begin(), b.end()));
    wakeAll();
    return static_cast<s32>(b.size());
}

s32 Linux::controlTerminal(Open& f, u32 cmd, u32 arg) {
    Terminal& y = *f.tty;
    u8 b[36] = {};
    const auto word = [&](size_t at) { return b[at] | static_cast<u32>(b[at + 1]) << 8 | static_cast<u32>(b[at + 2]) << 16 | static_cast<u32>(b[at + 3]) << 24; };
    switch (cmd) {
        case 0x5401:
            for (u32 i = 0; i < 4; i++) { const u32 v = i == 0 ? y.iflag : i == 1 ? y.oflag : i == 2 ? y.cflag : y.lflag; for (u32 k = 0; k < 4; k++) b[i * 4 + k] = static_cast<u8>(v >> k * 8); }
            std::memcpy(b + 17, y.cc, 19);
            return put(arg, b, sizeof b) ? 0 : E_FAULT;
        case 0x5402: case 0x5403: case 0x5404:
            if (!get(arg, b, sizeof b)) return E_FAULT;
            y.iflag = word(0); y.oflag = word(4); y.cflag = word(8); y.lflag = word(12);
            std::memcpy(y.cc, b + 17, 19);
            if (cmd == 0x5404) y.in.clear();
            if (!(y.lflag & ICANON)) { y.in.insert(y.in.end(), y.line.begin(), y.line.end()); y.line.clear(); }
            return 0;
        case 0x5413: return put(arg, y.size, 8) ? 0 : E_FAULT;
        case 0x5414: {
            u16 v[4];
            if (!get(arg, v, 8)) return E_FAULT;
            if (std::memcmp(v, y.size, 8)) { std::memcpy(y.size, v, 8); for (auto& t : tasks_) if (t->tty == f.tty && !t->shell) kill(*t, 28); }
            return 0;
        }
        case 0x540E: on_->tty = f.tty; return 0;       // it's this program's own
        case 0x5422: on_->tty = nullptr; return 0;     // or not
        case 0x540F: case 0x5429: return put32(arg, 100) ? 0 : E_FAULT; // whose turn it is: all are in one group
        case 0x541B: return put32(arg, static_cast<u32>((f.writeEnd ? y.out : y.in).size())) ? 0 : E_FAULT;
        case 0x5421: f.flags = (f.flags & ~0x800u) | (get32(arg) ? 0x800 : 0); return 0;
        case 0x80045430: return f.writeEnd ? (put32(arg, static_cast<u32>(y.number)) ? 0 : E_FAULT) : E_NOTTY;
        case 0x40045431: case 0x5410: case 0x5409: case 0x5425: case 0x540A: return 0;
        case 0x540B: if (arg != 1) (f.writeEnd ? y.out : y.in).clear(); return 0;
        default: return E_INVAL;
    }
}

// ---------------------------------------------------------------- typing at the shell

static constexpr const char* COMMANDS[] = {"basename", "cat", "cd", "chmod", "clear", "cp", "date", "df", "dirname", "du", "echo", "env", "exit", "export", "free", "grep", "head", "help", "history", "id", "kill", "killall",
    "less", "ls", "mkdir", "more", "mount", "mv", "ps", "pwd", "rm", "rmdir", "sleep", "tail", "test", "touch", "umount", "uname", "unset", "wc", "which"};

std::string Linux::columns(const Words& names, u32 width) {
    size_t widest = 0;
    for (const std::string& n : names) widest = std::max(widest, n.size() + 2);
    const size_t across = std::max<size_t>(1, width / std::max<size_t>(widest, 1)), down = (names.size() + across - 1) / across;
    std::string s;
    for (size_t y = 0; y < down; y++) {
        for (size_t i = y; i < names.size(); i += down) { s += names[i]; if (i + down < names.size()) s.append(widest - names[i].size(), ' '); }
        s += '\n';
    }
    return s;
}

// Finishes the name that's being typed, as far as there's only one way to; or else says what there is.
void Linux::complete(Task& t, Terminal& y, const std::string& prompt) {
    Shell& s = *t.shell;
    size_t from = s.cursor;
    while (from && !(std::strchr(" ;|&<>", s.line[from - 1]) && (from < 2 || s.line[from - 2] != '\\'))) from--;
    std::string word;
    for (size_t i = from; i < s.cursor; i++) if (s.line[i] != '\\' || i + 1 == s.cursor) word += s.line[i];
    const size_t cut = word.rfind('/') == std::string::npos ? 0 : word.rfind('/') + 1;
    const std::string start = word.substr(cut);
    std::map<std::string, bool> found; // and whether it's a folder
    if (!cut && s.line.find_first_not_of(' ') >= from) for (const char* c : COMMANDS) if (std::string(c).rfind(start, 0) == 0) found[c] = false;
    if (const NodePtr d = lookup(*t.cwd, cut ? word.substr(0, cut) : "."); d && d->kind == Node::DIR)
        for (const auto& [name, n] : d->children) if (name.rfind(start, 0) == 0 && (name[0] != '.' || !start.empty())) found[name] = n->kind == Node::DIR;
    if (found.empty()) return;
    std::string same = found.begin()->first;
    for (const auto& [name, folder] : found) while (name.rfind(same, 0) != 0) same.pop_back();
    if (found.size() > 1 && same.size() == start.size()) {
        Words names;
        for (const auto& [name, folder] : found) names.push_back(folder ? name + "/" : name);
        y.print("\n" + columns(names, y.size[1]) + prompt + s.line);
        if (s.cursor < s.line.size()) y.print("\033[" + std::to_string(s.line.size() - s.cursor) + "D");
        return;
    }
    std::string rest;
    for (const char c : same.substr(start.size())) { if (std::strchr(" '\"\\$&;()|<>*?`", c)) rest += '\\'; rest += c; }
    if (found.size() == 1) rest += found.begin()->second ? '/' : ' ';
    s.line.insert(s.cursor, rest);
    s.cursor += rest.size();
    y.print("\r\033[K" + prompt + s.line);
    if (s.cursor < s.line.size()) y.print("\033[" + std::to_string(s.line.size() - s.cursor) + "D");
}

Linux::Asked Linux::ask(Task& t) {
    Shell& s = *t.shell;
    const auto it = t.files->find(0);
    const std::shared_ptr<Terminal> tty = it == t.files->end() ? nullptr : it->second->tty;
    if (!tty || !tty->masters) return Asked::OVER;
    Terminal& y = *tty;
    const std::string prompt = *t.cwd + " # ";
    const auto over = [&] { y.asking = s.asking = false; };
    if (!s.asking) {
        if (s.history.empty() && s.recalled == 0 && s.line.empty()) y.print("GPem's shell. Type help for what it can do.\n");
        y.asking = s.asking = true;
        s.line.clear();
        s.cursor = 0;
        s.recalled = s.history.size() + 1; // none of them
        if (s.more.empty()) y.print(prompt);
        wakeAll();
    }
    const auto page = [&](size_t lines) {
        size_t at = 0;
        for (; lines && at < s.more.size(); at++) lines -= s.more[at] == '\n';
        y.print("\r\033[K" + s.more.substr(0, at));
        s.more.erase(0, at);
        y.print(s.more.empty() ? prompt : "--More--");
    };
    const auto redraw = [&] { y.print("\r\033[K" + prompt + s.line); if (s.cursor < s.line.size()) y.print("\033[" + std::to_string(s.line.size() - s.cursor) + "D"); };
    const auto recall = [&](size_t i) { s.recalled = i; s.line = i < s.history.size() ? s.history[i] : ""; s.cursor = s.line.size(); redraw(); };
    bool any = false;
    while (!y.in.empty()) {
        any = true;
        const char c = static_cast<char>(y.in.front());
        y.in.erase(y.in.begin());
        if (!s.more.empty()) {
            if (c == 'q' || c == 3) { s.more.clear(); y.print("\r\033[K" + prompt); }
            else page(c == '\r' || c == '\n' ? 1 : y.size[0] > 1 ? y.size[0] - 1u : 1);
            continue;
        }
        if (!s.key.empty()) {
            s.key += c;
            if ((s.key.size() == 2 && (c == '[' || c == 'O')) || (s.key.size() > 2 && s.key.size() < 8 && (std::isdigit(static_cast<unsigned char>(c)) || c == ';'))) continue;
            const std::string k = s.key.size() > 2 ? s.key.substr(2) : "";
            s.key.clear();
            const size_t end = s.history.size(), now = std::min(s.recalled, end);
            if (k == "A") { if (now) recall(now - 1); }
            else if (k == "B") { if (now < end) recall(now + 1); }
            else if (k == "C") { if (s.cursor < s.line.size()) { s.cursor++; y.print("\033[C"); } }
            else if (k == "D") { if (s.cursor) { s.cursor--; y.print("\b"); } }
            else if (k == "H" || k == "1~") { s.cursor = 0; redraw(); }
            else if (k == "F" || k == "4~") { s.cursor = s.line.size(); redraw(); }
            else if (k == "3~" && s.cursor < s.line.size()) { s.line.erase(s.cursor, 1); redraw(); }
            continue;
        }
        switch (c) {
            case '\r': case '\n':
                y.print("\n");
                over();
                s.at = 0;
                s.text = s.line;
                s.tokens.clear();
                s.loops.clear();
                s.negate = false;
                s.read();
                if (s.line.find_first_not_of(' ') != std::string::npos && (s.history.empty() || s.history.back() != s.line)) s.history.push_back(s.line);
                if (s.history.size() > 100) s.history.erase(s.history.begin());
                s.line.clear();
                s.cursor = 0;
                wakeAll();
                return Asked::READY;
            case 27: s.key = c; break;
            case 8: case 127: if (s.cursor) { s.line.erase(--s.cursor, 1); if (s.cursor == s.line.size()) y.print("\b \b"); else redraw(); } break;
            case 3: y.print("^C\n" + prompt); s.line.clear(); s.cursor = 0; break;
            case 4: if (s.line.empty()) { y.print("exit\n"); over(); wakeAll(); return Asked::OVER; } break;
            case 1: s.cursor = 0; redraw(); break;
            case 5: s.cursor = s.line.size(); redraw(); break;
            case 21: s.line.erase(0, s.cursor); s.cursor = 0; redraw(); break;
            case 11: s.line.resize(s.cursor); redraw(); break;
            case 12: y.print("\033[H\033[J"); redraw(); break;
            case '\t': complete(t, y, prompt); break;
            default:
                if (static_cast<u8>(c) < 32 || s.line.size() > 1000) break;
                s.line.insert(s.cursor++, 1, c);
                if (s.cursor == s.line.size()) y.print(std::string(1, c)); else redraw();
        }
    }
    if (any) wakeAll();
    return Asked::WAIT;
}

// ---------------------------------------------------------------- commands that are mostly for people

bool Linux::textCommand(Task& t, const Words& w, std::string& out, std::string& wrong, int& status) {
    const std::string name = w[0].substr(w[0].rfind('/') == std::string::npos ? 0 : w[0].rfind('/') + 1);
    std::string options;
    Words files;
    long lines = 10;
    for (size_t i = 1; i < w.size(); i++) {
        if (w[i].size() < 2 || w[i][0] != '-') { files.push_back(w[i]); continue; }
        if ((name == "head" || name == "tail") && w[i] == "-n" && i + 1 < w.size()) lines = std::strtol(w[++i].c_str(), nullptr, 10);
        else if ((name == "head" || name == "tail") && std::isdigit(static_cast<unsigned char>(w[i][1]))) lines = std::strtol(w[i].c_str() + 1, nullptr, 10);
        else options += w[i].substr(1);
    }
    const auto has = [&](char c) { return options.find(c) != std::string::npos; };
    const auto say = [&](const std::string& s) { wrong += name + ": " + s + "\n"; status = 1; };
    const Terminal* y = onto_ ? onto_->tty.get() : nullptr;
    const u32 now = static_cast<u32>(epoch_ + static_cast<s64>(m_.now() / Gp2x::SECOND));
    const auto when = [](u32 time, bool brief) { // UTC
        static const char* const days[] = {"Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed"}, *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        const u32 d = time / 86400, z = d + 719468, era = z / 146097, doe = z % 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
        const u32 day = doy - (153 * mp + 2) / 5 + 1, month = mp < 10 ? mp + 2 : mp - 10, year = yoe + era * 400 + (month < 2);
        char b[64];
        if (brief) std::snprintf(b, sizeof b, "%s %2u %02u:%02u", months[month], day, time / 3600 % 24, time / 60 % 60);
        else std::snprintf(b, sizeof b, "%s %s %2u %02u:%02u:%02u UTC %u", days[d % 7], months[month], day, time / 3600 % 24, time / 60 % 60, time % 60, year);
        return std::string(b);
    };
    // What the command reads: the files it's given, or what's sent to it.
    const auto each = [&](const Words& from, const std::function<void(const std::string&, const std::string&)>& use) {
        if (from.empty() && from_) {
            if (from_->pipe) { use("", std::string(from_->pipe->data.begin(), from_->pipe->data.end())); from_->pipe->data.clear(); wakeAll(); }
            else if (from_->node->kind == Node::FILE) { const std::vector<u8>& d = from_->node->bytes(); use("", std::string(d.begin(), d.end())); }
            return;
        }
        for (const std::string& f : from) {
            const NodePtr n = lookup(*t.cwd, f);
            if (!n || n->kind == Node::DIR) { say(f + (n ? ": Is a directory" : ": No such file or directory")); continue; }
            if (n->kind != Node::FILE) { say(f + ": not a file"); continue; }
            const std::vector<u8>& d = n->bytes();
            use(f, std::string(d.begin(), d.end()));
        }
    };

    if (name == "ls") {
        if (files.empty()) files.push_back(".");
        const auto one = [&](const std::string& shown, const Node& n) {
            char b[96];
            const char* const type = n.kind == Node::DIR ? "d" : n.kind == Node::LINK ? "l" : n.kind == Node::FILE ? "-" : "c";
            std::snprintf(b, sizeof b, "%srwxr-xr-x 1 root root %9zu %s ", type, n.kind == Node::FILE ? n.length() : 0, when(n.time, true).c_str());
            return b + shown + (n.kind == Node::LINK ? " -> " + n.target : "") + "\n";
        };
        Words loose;
        for (const std::string& f : files) {
            const NodePtr n = lookup(*t.cwd, f);
            if (!n) { say(f + ": No such file or directory"); continue; }
            if (n->kind != Node::DIR || has('d')) { if (has('l')) out += one(f, *n); else loose.push_back(f); continue; }
            if (files.size() > 1) out += (out.empty() ? "" : "\n") + f + ":\n";
            Words names;
            for (const auto& [x, c] : n->children) {
                if (x[0] == '.' && !has('a') && y) continue;
                if (has('l')) out += one(x, *c); else names.push_back(y && c->kind == Node::DIR ? x + "/" : x);
            }
            if (y && !has('1')) out += columns(names, y->size[1]); else for (const std::string& x : names) out += x + "\n";
        }
        if (!loose.empty()) { std::string s; if (y && !has('1')) s = columns(loose, y->size[1]); else for (const std::string& x : loose) s += x + "\n"; out = s + out; }
        return true;
    }
    if (name == "cat" || name == "more" || name == "less") {
        each(files, [&](const std::string&, const std::string& s) { out += s; });
        if (name != "cat" && y && t.shell->interactive && std::count(out.begin(), out.end(), '\n') >= y->size[0]) { // the rest when a key's pressed
            size_t at = 0;
            for (u32 n = y->size[0] - 1u; n && at < out.size(); at++) n -= out[at] == '\n';
            t.shell->more = out.substr(at);
            out.resize(at);
            out += "--More--";
        }
        return true;
    }
    if (name == "date") {
        out += !files.empty() && files[0] == "+%s" ? std::to_string(now) + "\n" : when(now, false) + "\n";
        return true;
    }
    if (name == "grep") {
        if (files.empty()) { say("what for?"); return true; }
        const auto fold = [&](std::string s) { if (has('i')) for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; };
        std::string want = fold(files[0]);
        files.erase(files.begin());
        const bool start = want.size() > 1 && want[0] == '^', end = want.size() > 1 && want.back() == '$';
        if (start) want.erase(0, 1);
        if (end) want.pop_back();
        status = 1;
        const bool several = files.size() > 1;
        each(files, [&](const std::string& f, const std::string& s) {
            size_t number = 1, count = 0;
            for (size_t i = 0; i < s.size(); number++) {
                const size_t e = std::min(s.find('\n', i), s.size());
                const std::string line = s.substr(i, e - i), l = fold(line);
                const bool hit = start ? l.rfind(want, 0) == 0 && (!end || l == want) : end ? l.ends_with(want) : l.find(want) != std::string::npos;
                if (hit != has('v')) {
                    status = 0;
                    count++;
                    if (!has('q') && !has('c') && !has('l')) out += (several ? f + ":" : "") + (has('n') ? std::to_string(number) + ":" : "") + line + "\n";
                }
                i = e + 1;
            }
            if (has('c')) out += (several ? f + ":" : "") + std::to_string(count) + "\n";
            if (has('l') && count) out += f + "\n";
        });
        return true;
    }
    if (name == "head" || name == "tail") {
        each(files, [&](const std::string&, const std::string& s) {
            const size_t want = static_cast<size_t>(std::max(lines, 0l));
            size_t at = 0;
            if (name == "head") { for (size_t n = want; n && at < s.size(); at++) n -= s[at] == '\n'; out += s.substr(0, at); return; }
            at = s.size();
            for (size_t n = 0; at && (s[at - 1] != '\n' || at == s.size() || ++n < want); at--) {}
            if (want) out += s.substr(at);
        });
        return true;
    }
    if (name == "wc") {
        each(files, [&](const std::string& f, const std::string& s) {
            size_t words = 0;
            for (size_t i = 0; i < s.size(); i++) words += !std::isspace(static_cast<unsigned char>(s[i])) && (!i || std::isspace(static_cast<unsigned char>(s[i - 1])));
            const size_t l = static_cast<size_t>(std::count(s.begin(), s.end(), '\n'));
            out += (has('l') ? std::to_string(l) : has('w') ? std::to_string(words) : has('c') ? std::to_string(s.size()) : std::to_string(l) + " " + std::to_string(words) + " " + std::to_string(s.size())) + (f.empty() ? "" : " " + f) + "\n";
        });
        return true;
    }
    if (name == "ps") {
        out += "  PID COMMAND\n";
        for (const auto& p : tasks_) if (!p->zombie) { char b[16]; std::snprintf(b, sizeof b, "%5d ", p->pid); out += b + p->name + "\n"; }
        return true;
    }
    if (name == "kill") {
        const int signal = options.empty() || !std::isdigit(static_cast<unsigned char>(options[0])) ? 15 : std::atoi(options.c_str());
        for (const std::string& f : files) if (std::atoi(f.c_str()) <= 0 || kill(std::atoi(f.c_str()), signal) < 0) say(f + ": No such process");
        return true;
    }
    if (name == "free") {
        const size_t spare = frames_.size() * PAGE / 1024, all = 30504;
        out += "        total   used   free (KB)\nMem:    " + std::to_string(all) + "  " + std::to_string(all - std::min(all, spare)) + "  " + std::to_string(std::min(all, spare)) + "\n";
        return true;
    }
    if (name == "df") { out += "Filesystem  Size  Used  Available  Use%  Mounted on\n/dev/mmcsd   2.0G  1.0G       1.0G   50%  /mnt/sd\n"; return true; }
    if (name == "du") {
        const std::function<size_t(const Node&)> size = [&](const Node& n) { size_t k = n.kind == Node::FILE ? (n.length() + 1023) / 1024 : 0; for (const auto& [x, c] : n.children) k += size(*c); return k; };
        if (files.empty()) files.push_back(".");
        for (const std::string& f : files) {
            const NodePtr n = lookup(*t.cwd, f);
            if (!n) { say(f + ": No such file or directory"); continue; }
            if (!has('s')) for (const auto& [x, c] : n->children) if (c->kind == Node::DIR) out += std::to_string(size(*c)) + "\t" + f + "/" + x + "\n";
            out += std::to_string(size(*n)) + "\t" + f + "\n";
        }
        return true;
    }
    if (name == "env") { for (const std::string& e : t.shell->env) out += e + "\n"; return true; }
    if (name == "id") { out += "uid=0(root) gid=0(root)\n"; return true; }
    if (name == "history") { for (size_t i = 0; i < t.shell->history.size(); i++) out += std::to_string(i + 1) + "  " + t.shell->history[i] + "\n"; return true; }
    if (name == "clear" || name == "reset") { if (y) out += "\033[H\033[J"; return true; }
    if (name == "which") {
        for (const std::string& f : files) if (std::any_of(std::begin(COMMANDS), std::end(COMMANDS), [&](const char* c) { return f == c; })) out += f + ": part of the shell\n"; else status = 1;
        return true;
    }
    if (name == "help") {
        out += "These are part of the shell:\n" + columns(Words(std::begin(COMMANDS), std::end(COMMANDS)), y ? y->size[1] : 80) +
            "Tab finishes names, and up and down go through what you've typed before.\nPrograms run too, such as ./duke3d.gpe: you're back here when they end.\n";
        return true;
    }
    return false;
}

} // namespace gpem
