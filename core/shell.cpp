// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Stands in for the GP2X's /bin/sh and the small commands that go with it, for the scripts that
// start programs and for programs that run commands themselves. A shell is a task like any
// other, but with a script in place of a program: it takes its turns in runShell().
#include "cramfs.h"
#include "gp2x.h"
#include <algorithm>
#include <cctype>
#include <cstring>

namespace gpem {

using Words = std::vector<std::string>;
static constexpr u64 US = 1000000; // picoseconds
static constexpr u32 SIG_KILL = 9;

// ---------------------------------------------------------------- reading a script

static bool any(const std::string& s, std::initializer_list<const char*> of) { return std::any_of(of.begin(), of.end(), [&](const char* x) { return s == x; }); }
static bool nameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Where something that opened at `i` ends, just past its close: '...', "...", `...`, $(...), ${...}
static size_t past(const std::string& s, size_t i) {
    const char c = s[i];
    if (c == '$') {
        if (i + 1 >= s.size() || (s[i + 1] != '(' && s[i + 1] != '{')) return i + 1;
        const char open = s[i + 1], close = open == '(' ? ')' : '}';
        int depth = 1;
        for (i += 2; i < s.size() && depth; i++) depth += s[i] == open ? 1 : s[i] == close ? -1 : 0;
        return i;
    }
    for (i++; i < s.size() && s[i] != c; i++) if (s[i] == '\\' && c != '\'') i++;
        else if (c == '"' && s[i] == '$') i = past(s, i) - 1;
    return std::min(i + 1, s.size());
}

// Words keep their quotes until they're used.
void Linux::Shell::read() {
    tokens.clear();
    size_t kept = 0; // it may have been written on Windows
    for (size_t i = 0; i < text.size(); i++) if (text[i] != '\r' || i + 1 >= text.size() || text[i + 1] != '\n') text[kept++] = text[i];
    text.resize(kept);
    bool command = true; // a keyword only counts where a command could start
    const std::string& s = text;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '\\' && i + 1 < s.size() && (s[i + 1] == '\n' || s[i + 1] == '\r')) { i += s[i + 1] == '\r' && i + 2 < s.size() && s[i + 2] == '\n' ? 3 : 2; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
        if (c == '#') { i = std::min(s.find('\n', i), s.size()); continue; }
        size_t digits = i;
        while (digits < s.size() && s[digits] >= '0' && s[digits] <= '9') digits++;
        const bool redirect = digits < s.size() && (s[digits] == '<' || s[digits] == '>') && digits - i < 2;
        if (redirect || (c == '&' && i + 1 < s.size() && s[i + 1] == '>')) {
            const int fd = c == '&' ? 1 : digits > i ? c - '0' : s[digits] == '<' ? 0 : 1;
            i = c == '&' ? i + 1 : digits;
            const char way = s[i++];
            std::string op(1, way);
            if (i < s.size() && (s[i] == way || s[i] == '&')) op += s[i++];
            if (c == '&') op = ">&";
            tokens.push_back({Token::REDIRECT, fd, op});
            continue;
        }
        if (std::strchr("\n;&|()", c)) {
            std::string op(1, c);
            if (i + 1 < s.size() && s[i + 1] == c && std::strchr(";&|", c)) op += c;
            i += op.size();
            tokens.push_back({Token::OPERATOR, 0, op});
            command = true;
            continue;
        }
        const size_t from = i;
        while (i < s.size() && !std::strchr(" \t\r\n;&|()<>", s[i])) {
            if (s[i] == '\\') i = std::min(i + 2, s.size());
            else if (std::strchr("'\"`$", s[i])) i = past(s, i);
            else i++;
        }
        const std::string w = s.substr(from, i - from);
        const bool key = command && any(w, {"if", "then", "elif", "else", "fi", "while", "until", "for", "do", "done", "case", "esac", "!", "{", "}"});
        tokens.push_back({key ? Token::KEY : Token::WORD, 0, w});
        command = key && w != "for" && w != "case" && w != "fi" && w != "done" && w != "esac" && w != "}";
    }
    tokens.push_back({Token::OPERATOR, 0, "\n"});
}

// Moves to one of `ends` that belongs with where it is now, passing over whole ones inside.
void Linux::Shell::skipTo(std::initializer_list<const char*> ends) {
    const std::string last = *(ends.end() - 1); // "fi", "done" or "esac"
    int depth = 0;
    for (; at < tokens.size(); at++) {
        if (tokens[at].kind != Token::KEY) continue;
        const std::string& w = tokens[at].text;
        if (!depth && any(w, ends)) return;
        if (last == "fi" ? w == "if" : last == "esac" ? w == "case" : any(w, {"for", "while", "until"})) depth++;
        else if (w == last) depth--;
    }
}

// After "a &&" or "a ||" that has settled things: to the end of the list, or to the other kind.
void Linux::Shell::skipCommand(const char* other) {
    int depth = 0;
    for (; at < tokens.size(); at++) {
        const Token& t = tokens[at];
        if (!depth && t.kind == Token::OPERATOR && (t.text == other || any(t.text, {"\n", ";", "&", ")"}))) return;
        if (t.kind == Token::KEY) {
            if (any(t.text, {"if", "for", "while", "until", "case", "{"})) depth++;
            else if (any(t.text, {"fi", "done", "esac", "}"})) { if (!depth--) return; }
        } else if (t.kind == Token::OPERATOR) depth += t.text == "(" ? 1 : t.text == ")" ? -1 : 0;
    }
}

static std::string variable(const Words& env, const std::string& name) {
    for (const std::string& v : env) if (v.size() > name.size() && v[name.size()] == '=' && v.compare(0, name.size(), name) == 0) return v.substr(name.size() + 1);
    return "";
}
static void setVariable(Words& env, const std::string& assignment) {
    const size_t eq = assignment.find('=');
    std::erase_if(env, [&](const std::string& e) { return e.compare(0, eq + 1, assignment, 0, eq + 1) == 0; });
    env.push_back(assignment);
}
static bool isAssignment(const std::string& w) {
    const size_t eq = w.find('=');
    return eq != std::string::npos && eq > 0 && !std::isdigit(static_cast<unsigned char>(w[0])) && std::all_of(w.begin(), w.begin() + static_cast<std::ptrdiff_t>(eq), nameChar);
}

static bool matches(const char* p, const char* s, int depth = 0) { // * and ?
    for (; *p; p++, s++) {
        if (*p == '*') {
            while (*p == '*') p++;
            if (!*p) return true;
            for (; *s; s++) if (depth < 8 && matches(p, s, depth + 1)) return true;
            return false;
        }
        if (!*s || (*p != '?' && *p != *s)) return false;
    }
    return !*s;
}

// What a word stands for: usually one word, but it can be none or several.
Words Linux::expand(Task& t, const std::string& w, bool split) {
    const Shell& sh = *t.shell;
    Words out;
    std::string cur;
    bool in = false, wild = false;
    const auto finish = [&] {
        if (in && wild && split) {
            const size_t cut = cur.rfind('/');
            const std::string dir = cut == std::string::npos ? "" : cur.substr(0, cut + 1), pattern = cur.substr(dir.size());
            const NodePtr n = lookup(*t.cwd, dir.empty() ? "." : dir);
            bool found = false;
            if (n) for (const auto& [name, c] : n->children) if ((name[0] != '.' || pattern[0] == '.') && matches(pattern.c_str(), name.c_str())) { out.push_back(dir + name); found = true; }
            if (!found) out.push_back(cur);
        } else if (in) out.push_back(cur);
        cur.clear();
        in = wild = false;
    };
    bool quoted = false;
    for (size_t i = 0; i < w.size() && cur.size() < 65536 && out.size() < 4096;) {
        const char c = w[i];
        if (c == '\'' && !quoted) { const size_t e = past(w, i); cur += w.substr(i + 1, e > i + 1 ? e - i - 2 : 0); in = true; i = e; continue; }
        if (c == '"') { quoted = !quoted; in = true; i++; continue; }
        if (c == '\\' && i + 1 < w.size()) {
            if (quoted && !std::strchr("$`\"\\\n", w[i + 1])) cur += c;
            cur += w[i + 1];
            in = true;
            i += 2;
            continue;
        }
        if (c != '$' && c != '`') { wild = wild || (!quoted && (c == '*' || c == '?')); cur += c; in = true; i++; continue; }
        // Something that's replaced
        std::string v;
        size_t e = past(w, i);
        if (c == '`' || (i + 1 < w.size() && w[i + 1] == '(')) {
            const size_t head = c == '`' ? 1 : 2;
            v = e > i + head ? output(t, w.substr(i + head, e - i - head - 1)) : "";
            while (!v.empty() && v.back() == '\n') v.pop_back();
        } else {
            std::string name;
            if (e > i + 1) name = w.substr(i + 2, e - i - 3); // ${name}
            else {
                if (e < w.size() && !nameChar(w[e])) { if (std::strchr("@*#?$!", w[e])) name = w[e++]; }
                else if (e < w.size() && std::isdigit(static_cast<unsigned char>(w[e]))) name = w[e++];
                else while (e < w.size() && nameChar(w[e])) name += w[e++];
                if (name.empty()) { cur += '$'; in = true; i = e; continue; }
            }
            if ((name == "@" || name == "*") && split) {
                for (size_t k = 1; k < sh.args.size(); k++) { if (k > 1) finish(); cur += sh.args[k]; in = true; }
                if (quoted && sh.args.size() < 2) quoted = in = false; // "$@" with nothing in it is nothing
                if (!quoted && e < w.size() && w[e] == '"') e++;
                i = e;
                continue;
            }
            std::string otherwise;
            if (const size_t d = name.find(":-"); d != std::string::npos) { otherwise = name.substr(d + 2); name.resize(d); }
            if (name == "#") v = std::to_string(sh.args.empty() ? 0 : sh.args.size() - 1);
            else if (name == "?") v = std::to_string(sh.status);
            else if (name == "$") v = std::to_string(t.pid);
            else if (name == "PWD") v = *t.cwd;
            else if (!name.empty() && name.size() < 4 && std::all_of(name.begin(), name.end(), [](char x) { return x >= '0' && x <= '9'; })) { const size_t k = std::stoul(name); if (k < sh.args.size()) v = sh.args[k]; }
            else v = variable(sh.env, name);
            if (v.empty()) v = otherwise;
        }
        i = e;
        if (quoted || !split) { cur += v; in = in || quoted || !v.empty(); continue; }
        for (const char x : v) { if (x == ' ' || x == '\t' || x == '\n') finish(); else { cur += x; in = true; wild = wild || x == '*' || x == '?'; } }
    }
    finish();
    if (!split && out.empty()) out.push_back("");
    return out;
}

static void emit(Gp2x& m, std::vector<u8>* to, const std::string& s) {
    if (to) { if (to->size() < 64u << 20) to->insert(to->end(), s.begin(), s.end()); return; }
    if (m.trace.size() < 1 << 20) m.trace += s;
    m.printed(s.data(), s.size());
}

// $(command), for the commands that are built in.
std::string Linux::output(Task& t, const std::string& command) {
    if (++depth_ > 6) { depth_--; return ""; }
    Shell inner;
    inner.text = command;
    inner.read();
    Words w;
    for (const auto& k : inner.tokens) { if (k.kind != Token::WORD) break; for (std::string& x : expand(t, k.text)) w.push_back(std::move(x)); }
    std::string out, wrong;
    int status = 0;
    Open *const from = from_, *const onto = onto_;
    from_ = onto_ = nullptr;
    if (!w.empty()) builtin(t, w, out, wrong, status);
    from_ = from;
    onto_ = onto;
    emit(m_, nullptr, wrong);
    depth_--;
    return out;
}

// ---------------------------------------------------------------- the commands that go with it

bool Linux::mount(Task& t, const std::string& image, const std::string& on) {
    const NodePtr f = lookup(*t.cwd, image), dir = lookup(*t.cwd, on);
    if (!f || f->kind != Node::FILE || !dir || dir->kind != Node::DIR || dir == root_) return false;
    std::map<std::string, NodePtr> folders = {{"", dir}};
    return readCramfs(f->bytes(), [&](const CramFile& c) {
        const size_t cut = c.path.rfind('/');
        const auto in = folders.find(cut == std::string::npos ? "" : c.path.substr(0, cut));
        if (in == folders.end()) return;
        const u32 type = c.mode & 0170000;
        const NodePtr n = newNode(type == 0040000 ? Node::DIR : type == 0120000 ? Node::LINK : Node::FILE, c.path.substr(cut + 1));
        if (n->kind == Node::DIR) folders[c.path] = n;
        else if (n->kind == Node::LINK) { const std::vector<u8> d = cramData(f->bytes(), c); n->target.assign(d.begin(), d.end()); }
        else { n->size = c.size; n->load = [f, c] { return cramData(f->bytes(), c); }; }
        n->mounted = true;
        in->second->children[n->name] = n;
    });
}

static int test(Words w, const std::function<NodePtr(const std::string&)>& find) { // 0 is true
    if (w.empty()) return 1;
    for (const char* join : {"-o", "-a"}) if (const auto it = std::find(w.begin() + 1, w.end(), join); it != w.end() && w.end() - it > 1) {
        const int a = test(Words(w.begin(), it), find), b = test(Words(it + 1, w.end()), find);
        return join[1] == 'o' ? a && b : a || b;
    }
    if (w[0] == "!" && w.size() > 1) return !test(Words(w.begin() + 1, w.end()), find);
    if (w.size() == 1) return w[0].empty();
    if (w.size() == 2) {
        if (w[0] == "-z") return !w[1].empty();
        if (w[0] == "-n") return w[1].empty();
        const NodePtr n = find(w[1]);
        if (!n) return 1;
        return w[0] == "-f" ? n->kind != Node::FILE : w[0] == "-d" ? n->kind != Node::DIR : w[0] == "-s" ? !n->length() : w[0] == "-c" || w[0] == "-b" ? n->kind <= Node::LINK : 0;
    }
    if (w.size() != 3) return 2;
    if (w[1] == "=" || w[1] == "==") return w[0] != w[2];
    if (w[1] == "!=") return w[0] == w[2];
    const long a = std::strtol(w[0].c_str(), nullptr, 10), b = std::strtol(w[2].c_str(), nullptr, 10);
    return !(w[1] == "-eq" ? a == b : w[1] == "-ne" ? a != b : w[1] == "-lt" ? a < b : w[1] == "-le" ? a <= b : w[1] == "-gt" ? a > b : w[1] == "-ge" ? a >= b : false);
}

static std::string bare(std::string name) {
    for (const char* dir : {"/bin/", "/sbin/", "/usr/bin/", "/usr/sbin/"}) if (name.rfind(dir, 0) == 0) return name.substr(std::strlen(dir));
    return name;
}
bool Linux::isShell(const std::string& path) { return any(bare(path), {"sh", "bash", "ash"}); }
// The commands a program may run directly, by their full names
bool Linux::isCommand(const std::string& path) {
    const std::string n = bare(path);
    return n != path && any(n, {"true", "false", "sync", "chmod", "chown", "modprobe", "insmod", "rmmod", "mount", "umount", "mkdir", "rmdir", "rm", "cp", "mv", "touch", "cat", "echo", "ls", "sleep", "usleep",
        "killall", "mkswap", "swapon", "swapoff", "uname", "date", "test", "pwd", "ln", "dd", "mknod", "losetup", "hdparm", "stty", "clear"});
}

// Runs a command that needs no program. False if it's not one of these.
bool Linux::builtin(Task& t, const Words& w, std::string& out, std::string& wrong, int& status) {
    const std::string name = bare(w[0]);
    status = 0;
    Words files; // the arguments that aren't options
    bool deep = false;
    for (size_t i = 1; i < w.size(); i++) if (w[i].size() > 1 && w[i][0] == '-') deep = deep || w[i].find_first_of("rRap") != std::string::npos; else files.push_back(w[i]);
    const auto find = [&](const std::string& p) { return lookup(*t.cwd, p); };
    const auto say = [&](const std::string& s) { wrong += name + ": " + s + "\n"; status = 1; };
    const auto now = [&] { return static_cast<u32>(epoch_ + static_cast<s64>(m_.now() / Gp2x::SECOND)); };

    if (any(name, {":", "true", "sync", "chmod", "chown", "modprobe", "insmod", "rmmod", "lsmod", "ulimit", "umask", "trap", "set", "mkswap", "swapon", "swapoff", "stty", "hdparm", "renice",
            "killall", "fg", "bg", "jobs", "ifconfig", "route", "dd", "mknod", "losetup", "read", "ln", "alias", "local"})) return true;
    if (name == "false") { status = 1; return true; }
    if (name == "cd") {
        const std::string to = files.empty() ? variable(t.shell->env, "HOME") : files[0];
        if (!enter(t, to)) say("can't cd to " + to);
        return true;
    }
    if (name == "pwd") { out += *t.cwd + "\n"; return true; }
    if (name == "echo") {
        const bool line = w.size() < 2 || w[1] != "-n";
        for (size_t i = line ? 1 : 2; i < w.size(); i++) { if (i > (line ? 1u : 2u)) out += ' '; out += w[i]; }
        if (line) out += '\n';
        return true;
    }
    if (name == "export") { for (const std::string& f : files) if (isAssignment(f)) setVariable(t.shell->env, f); return true; }
    if (name == "unset") { for (const std::string& f : files) std::erase_if(t.shell->env, [&](const std::string& e) { return e.compare(0, f.size() + 1, f + "=") == 0; }); return true; }
    if (name == "shift") { if (t.shell->args.size() > 1) t.shell->args.erase(t.shell->args.begin() + 1); else status = 1; return true; }
    if (name == "test" || name == "[") {
        Words e(w.begin() + 1, w.end());
        if (name == "[" && !e.empty() && e.back() == "]") e.pop_back();
        status = test(e, find);
        return true;
    }
    if (name == "basename" || name == "dirname") {
        std::string p = files.empty() ? "" : files[0];
        while (p.size() > 1 && p.back() == '/') p.pop_back();
        const size_t cut = p.rfind('/');
        if (name == "dirname") p = cut == std::string::npos ? "." : cut ? p.substr(0, cut) : "/";
        else {
            if (cut != std::string::npos && p.size() > 1) p.erase(0, cut + 1);
            if (files.size() > 1 && p.size() > files[1].size() && p.ends_with(files[1])) p.resize(p.size() - files[1].size());
        }
        out += p + "\n";
        return true;
    }
    if (name == "uname") { out += files.size() == w.size() - 1 ? "Linux\n" : "Linux gp2x 2.4.25 armv4tl\n"; return true; }
    if (name == "whoami") { out += "root\n"; return true; }
    if (name == "mount") {
        Words what;
        for (size_t i = 1; i < w.size(); i++) if (w[i] == "-t" || w[i] == "-o") i++; else if (w[i][0] != '-') what.push_back(w[i]);
        if (what.size() == 2) if (const NodePtr n = find(what[0]); n && n->kind == Node::FILE && !mount(t, what[0], what[1])) say("mounting " + what[0] + " on " + what[1] + " failed");
        return true;
    }
    if (name == "umount") {
        for (const std::string& f : files) if (const NodePtr n = find(f)) std::erase_if(n->children, [](const auto& c) { return c.second->mounted; });
        return true;
    }
    if (name == "mkdir" || name == "touch" || name == "rm" || name == "rmdir") {
        for (const std::string& f : files) {
            NodePtr dir, n;
            std::string last;
            if (name == "mkdir" && deep) for (size_t i = f.find('/', 1); i != std::string::npos; i = f.find('/', i + 1)) {
                const std::string part = f.substr(0, i);
                if (!lookup(*t.cwd, part, true, &dir, &last) && dir && dir->kind == Node::DIR && !last.empty()) dir->children[last] = newNode(Node::DIR, last);
            }
            dir = nullptr;
            last.clear();
            n = lookup(*t.cwd, f, name[0] != 'r', &dir, &last);
            if (name[0] == 'r') {
                if (!n || !dir || last.empty()) { if (w.size() < 2 || w[1].find('f') == std::string::npos) say(f + ": No such file or directory"); continue; }
                if (n->kind == Node::DIR && (name == "rm" ? !deep : !n->children.empty())) { say(f + ": Is a directory"); continue; }
                std::erase_if(dir->children, [&](const auto& c) { return c.second == n; });
            } else if (n) { if (name == "mkdir" && !deep) say(f + ": File exists"); else n->time = now(); }
            else if (!dir || dir->kind != Node::DIR || last.empty()) say(f + ": No such file or directory");
            else { n = newNode(name == "mkdir" ? Node::DIR : Node::FILE, last); n->changed = n->kind == Node::FILE; dir->children[last] = n; }
        }
        return true;
    }
    if (name == "cp" || name == "mv") {
        if (files.size() < 2) { say("missing file"); return true; }
        const std::string to = files.back();
        files.pop_back();
        for (const std::string& f : files) {
            NodePtr from, dir;
            std::string was, last;
            const NodePtr n = lookup(*t.cwd, f, true, &from, &was);
            NodePtr into = lookup(*t.cwd, to, true, &dir, &last);
            if (into && into->kind == Node::DIR) { dir = into; last = was; }
            if (!n || (name == "cp" && n->kind != Node::FILE)) { say(f + (n ? ": not a file" : ": No such file or directory")); continue; }
            if (!dir || dir->kind != Node::DIR || last.empty()) { say("can't create " + to); continue; }
            if (const auto it = dir->children.find(last); it != dir->children.end() && it->second == n) continue;
            if (name == "cp") { const NodePtr c = newNode(Node::FILE, last); c->toWrite() = n->bytes(); dir->children[last] = c; continue; }
            if (n->kind == Node::DIR) { // not into itself
                bool inside = false;
                const std::function<void(const Node&)> look = [&](const Node& x) { if (&x == dir.get()) inside = true; for (const auto& [k, c] : x.children) look(*c); };
                look(*n);
                if (inside) { say(f + ": can't move it into itself"); continue; }
            }
            std::erase_if(from->children, [&](const auto& c) { return c.second == n; });
            n->name = last;
            if (n->kind == Node::FILE) n->toWrite();
            dir->children[last] = n;
        }
        return true;
    }
    return textCommand(t, w, out, wrong, status);
}

// Changes a task's folder.
bool Linux::enter(Task& t, const std::string& path) {
    const NodePtr d = lookup(*t.cwd, path);
    if (!d || d->kind != Node::DIR) return false;
    const std::string full = path[0] == '/' ? path : *t.cwd + "/" + path;
    std::string out;
    for (size_t i = 0; i < full.size();) {
        const size_t e = std::min(full.find('/', i), full.size());
        const std::string x = full.substr(i, e - i);
        if (x == "..") out.erase(std::min(out.rfind('/'), out.size())); else if (!x.empty() && x != ".") out += "/" + x;
        i = e + 1;
    }
    *t.cwd = out.empty() ? "/" : out;
    return true;
}

// ---------------------------------------------------------------- running it

// Makes a task a shell. The arguments are as a program's: the first is its own name.
bool Linux::becomeShell(Task& t, const std::string& text, const Words& args, const Words& env) {
    if (text.size() > 1u << 20) return false;
    auto s = std::make_shared<Shell>();
    s->text = text;
    s->args = args;
    s->env = env;
    s->read();
    releaseMemory(t.mem);
    if (on_ == &t) mapped_ = nullptr;
    t.shell = s;
    t.name = args.empty() ? "sh" : args[0];
    t.pending = 0;
    t.blocked = true; // starting one takes a moment, so scripts that start each other can't take for ever
    t.wake = m_.now() + 1000 * US;
    t.deadline = 0;
    t.done = 0;
    t.actions = std::make_shared<Actions>();
    return true;
}

// Starts one command, whose words begin at `at`. False if what it needs now is to wait.
bool Linux::command(Task& t) {
    const std::shared_ptr<Shell> sh = t.shell;
    Shell& s = *sh;
    std::shared_ptr<Pipe> from;
    for (;;) {
        Words w, env = s.env;
        Files files = *t.files;
        if (from) { auto o = std::make_shared<Open>(); o->pipe = from; from->readers++; files[0] = o; }
        bool bad = false, assigned = false;
        const auto complain = [&](const std::string& what) { const auto it = files.find(2); if (it != files.end() && it->second->tty) { it->second->tty->print(what); wakeAll(); } else emit(m_, nullptr, what); };
        for (; s.at < s.tokens.size() && s.tokens[s.at].kind != Token::OPERATOR; s.at++) {
            const Token& k = s.tokens[s.at];
            if (k.kind != Token::REDIRECT) {
                if (w.empty() && isAssignment(k.text)) {
                    const size_t eq = k.text.find('=') + 1;
                    setVariable(env, k.text.substr(0, eq) + expand(t, k.text.substr(eq), false)[0]);
                    assigned = true;
                } else for (std::string& x : expand(t, k.text)) w.push_back(std::move(x));
                continue;
            }
            if (s.at + 1 >= s.tokens.size() || s.tokens[s.at + 1].kind != Token::WORD) { bad = true; continue; }
            const std::string file = expand(t, s.tokens[++s.at].text, false)[0];
            if (k.text.size() > 1 && k.text[1] == '&' && file.size() == 1 && std::isdigit(static_cast<unsigned char>(file[0]))) {
                const auto o = files.find(file[0] - '0');
                if (o != files.end()) files[k.fd] = o->second;
                continue;
            }
            if (k.text == "<<") continue; // there's no text to give it
            const s32 fd = openFile(file, k.text[0] == '<' ? 0u : k.text == ">>" ? 0x441u : 0x241u); // in this shell's own list for a moment
            if (fd < 0) { bad = true; complain("sh: can't open " + file + "\n"); continue; }
            files[k.fd] = (*t.files)[fd];
            if (k.text == ">&") files[2] = files[1];
            t.files->erase(fd);
        }
        const std::string after = s.at < s.tokens.size() ? s.tokens[s.at].text : "\n";
        const bool piped = after == "|", behind = after == "&";
        std::shared_ptr<Pipe> next;
        if (piped) { next = std::make_shared<Pipe>(); auto o = std::make_shared<Open>(); o->pipe = next; o->writeEnd = true; next->writers++; files[1] = o; }

        const auto print = [&](int fd, const std::string& what) {
            const auto it = files.find(fd);
            if (what.empty() || it == files.end()) return;
            Open& o = *it->second;
            if (o.pipe) emit(m_, &o.pipe->data, what);
            else if (o.tty) { o.tty->print(what); wakeAll(); }
            else if (o.node->kind == Node::FILE) { emit(m_, &o.node->toWrite(), what); o.at = o.node->length(); }
            else if (o.node->kind == Node::TTY) emit(m_, nullptr, what);
        };
        bool replace = false;
        while (!w.empty() && any(w[0], {"exec", "nice", "nohup", "command", "time", "builtin"})) {
            replace = replace || w[0] == "exec";
            w.erase(w.begin());
            while (!w.empty() && w[0].size() > 1 && w[0][0] == '-') w.erase(w.begin());
        }
        s.status = bad ? 1 : 0;
        if (w.empty()) { if (assigned) s.env = env; if (replace) *t.files = files; }
        else if (!bad) {
            if (w[0].find("gp2xmenu") != std::string::npos) { backToMenu(); return false; }
            if (w[0] == "exit" || w[0] == "return") { exit(t, (w.size() > 1 ? std::atoi(w[1].c_str()) & 255 : s.status) << 8); return false; }
            if (w[0] == "break" || w[0] == "continue") {
                if (!s.loops.empty()) { s.skipTo({"done"}); if (w[0] == "break") { s.loops.pop_back(); s.at++; } return true; }
            } else if (w[0] == "wait") {
                // nothing that was left running matters to what follows
            } else if (any(bare(w[0]), {"sleep", "usleep"})) {
                const double n = w.size() > 1 ? std::clamp(std::atof(w[1].c_str()), 0.0, 1e9) : 0;
                if (!behind) { t.deadline = m_.now() + static_cast<Time>(n * (bare(w[0])[0] == 'u' ? static_cast<double>(US) : static_cast<double>(Gp2x::SECOND))); if (!piped) return false; }
            } else {
                // A path is looked for as it is. A bare name is one of these commands, then anything in the program's own folder.
                std::string program = w[0], out, wrong;
                NodePtr n = program.find('/') != std::string::npos ? lookup(*t.cwd, program) : nullptr;
                const bool shell = isShell(program);
                if (n && (n->kind != Node::FILE || !n->length())) n = nullptr;
                int status = 0;
                const auto end = [&](int fd) { const auto it = files.find(fd); return it == files.end() ? nullptr : it->second.get(); };
                from_ = end(0);
                onto_ = end(1);
                const bool done = !n && !shell && builtin(t, w, out, wrong, status);
                from_ = onto_ = nullptr;
                if (done) {
                    s.status = status;
                    print(1, out);
                    print(2, wrong);
                } else {
                    if (!n && !shell && program.find('/') == std::string::npos) { program = "./" + program; n = lookup(*t.cwd, program); if (n && n->kind != Node::FILE) n = nullptr; }
                    if (!n && !shell) { s.status = 127; print(2, "sh: " + w[0] + ": not found\n"); }
                    else if (replace) {
                        *t.files = files;
                        if (exec(t, program, w, env)) return false;
                        m_.failed("Can't run " + program);
                        exit(t, 126 << 8);
                        return false;
                    } else if (tasks_.size() > 200) s.status = 126;
                    else {
                        auto c = std::make_unique<Task>();
                        c->pid = nextPid_++;
                        c->parent = piped || behind ? 1 : t.pid;
                        c->group = t.group;
                        c->files = std::make_shared<Files>(files);
                        c->cwd = std::make_shared<std::string>(*t.cwd);
                        c->tty = t.tty;
                        c->actions = std::make_shared<Actions>();
                        if (!exec(*c, program, w, env)) { s.status = 126; if (m_.problem().empty()) m_.failed("Can't run " + program); }
                        else { if (!piped && !behind) s.child = c->pid; tasks_.push_back(std::move(c)); }
                    }
                }
            }
        }
        if (!piped) return !s.child;
        from = next;
        s.at++;
    }
}

// Takes a shell as far as it can go for now. The time it takes is nothing.
void Linux::runShell(Task& t) {
    const std::shared_ptr<Shell> hold = t.shell;
    Shell& s = *hold;
    on_ = &t;
    const auto rest = [&](Time until) { if (on_ == &t) { block(until); on_ = nullptr; } };
    if (s.interactive) {
        if (t.pending >> 1 & 1) { t.deadline = 0; s.at = s.tokens.size(); s.loops.clear(); } // ^C stops what it's doing
        t.pending &= ~(u64(1) << 1 | u64(1) << 14 | u64(1) << 2);
    }
    if (t.pending & (u64(1) << (SIG_KILL - 1) | u64(1) << 14 | u64(1) << 1 | u64(1))) { exit(t, static_cast<int>(SIG_KILL)); return; }
    t.pending = 0;
    if (s.child) {
        Task* c = task(s.child);
        if (c && !c->zombie) { rest(~Time(0)); return; }
        s.status = !c ? 0 : c->status & 127 ? 128 + (c->status & 127) : c->status >> 8 & 255;
        if (c) c->parent = 1; // it'll be cleared away
        s.child = 0;
    }
    for (int steps = 0;; steps++) {
        if (t.deadline) { if (m_.now() < t.deadline) { rest(t.deadline); return; } t.deadline = 0; }
        if (steps > 5000) { rest(m_.now() + 10000 * US); return; } // going round and round
        if (s.at >= s.tokens.size()) {
            const Asked a = s.interactive ? ask(t) : Asked::OVER;
            if (a == Asked::READY) continue;
            if (a == Asked::WAIT) rest(~Time(0)); else exit(t, s.status << 8);
            return;
        }
        const Token& k = s.tokens[s.at];
        if (k.kind == Token::OPERATOR) {
            if (s.negate) { s.status = !s.status; s.negate = false; }
            s.at++;
            if (k.text == "&&" && s.status) s.skipCommand("||");
            else if (k.text == "||" && !s.status) s.skipCommand("&&");
            continue;
        }
        if (k.kind == Token::KEY) {
            const std::string w = k.text;
            s.at++;
            if (w == "!") s.negate = !s.negate;
            else if (w == "then") { if (s.status) { s.skipTo({"elif", "else", "fi"}); if (s.at < s.tokens.size() && s.tokens[s.at].text == "fi") s.status = 0; s.at++; } }
            else if (w == "elif" || w == "else") { s.skipTo({"fi"}); s.at++; }
            else if (w == "case") { s.skipTo({"esac"}); s.at++; }
            else if (w == "while" || w == "until") { if (s.loops.size() < 64) s.loops.push_back({static_cast<u32>(s.at), 0, w == "until", "", {}}); }
            else if (w == "for") {
                Shell::Loop l{0, 0, false, s.at < s.tokens.size() ? s.tokens[s.at].text : "", {}};
                s.at++;
                if (s.at < s.tokens.size() && s.tokens[s.at].kind == Token::WORD && s.tokens[s.at].text == "in")
                    for (s.at++; s.at < s.tokens.size() && s.tokens[s.at].kind == Token::WORD; s.at++) for (std::string& x : expand(t, s.tokens[s.at].text)) l.words.push_back(std::move(x));
                else if (!s.args.empty()) l.words.assign(s.args.begin() + 1, s.args.end());
                l.at = static_cast<u32>(s.at);
                if (s.loops.size() < 64) s.loops.push_back(l);
            } else if (w == "do" && !s.loops.empty()) {
                Shell::Loop& l = s.loops.back();
                const bool go = l.name.empty() ? (s.status != 0) == l.until : l.next < l.words.size();
                if (go && !l.name.empty()) setVariable(s.env, l.name + "=" + l.words[l.next++]);
                if (!go) { s.skipTo({"done"}); s.at++; s.loops.pop_back(); }
                s.status = 0;
            } else if (w == "done" && !s.loops.empty()) s.at = s.loops.back().at;
            continue;
        }
        const size_t was = s.at;
        if (!command(t)) {
            if (on_ != &t || t.shell != hold) { on_ = nullptr; return; } // it's over, or is a program now
            if (s.child) { rest(~Time(0)); return; }
            continue; // asleep
        }
        if (s.at == was) s.at++;
    }
}

} // namespace gpem
