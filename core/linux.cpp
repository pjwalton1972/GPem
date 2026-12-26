// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "linux.h"
#include "gp2x.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace gpem {

enum : s32 { E_NOENT = -2, E_SRCH = -3, E_INTR = -4, E_IO = -5, E_NOEXEC = -8, E_BADF = -9, E_CHILD = -10, E_AGAIN = -11, E_NOMEM = -12, E_FAULT = -14,
    E_EXIST = -17, E_NODEV = -19, E_NOTDIR = -20, E_ISDIR = -21, E_INVAL = -22, E_NOTTY = -25, E_SPIPE = -29, E_PIPE = -32, E_RANGE = -34, E_NOSYS = -38, E_NOTEMPTY = -39 };
static constexpr u64 US = 1000000; // picoseconds
static constexpr u32 POOL_START = 0x00100000, POOL_END = 0x02000000, TABLES = 0x00010000;
static constexpr u32 SIG_KILL = 9, SIG_SEGV = 11, SIG_PIPE = 13, SIG_CHLD = 17;

static std::string lower(std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }

// ---------------------------------------------------------------- start and stop

void Linux::reset() {
    on_ = nullptr;
    mapped_ = nullptr;
    tasks_.clear();
    main_ = 0;
    menuDue_ = inMenu_ = false;
    launched_ = 0;
    missing_.clear();
    nextPid_ = 100;
    frames_.clear();
    tableSlots_.clear();
    for (u32 a = POOL_END; a > POOL_START; a -= PAGE) frames_.push_back(a - PAGE);
    for (u32 a = POOL_START; a > TABLES; a -= 0x4000) tableSlots_.push_back(a - 0x4000);
    terminals_.clear();
    if (root_) { find("/dev/pts")->children.clear(); return; } // the card stays in
    root_ = newNode(Node::DIR, "/");
    for (const char* d : {"/dev/input", "/dev/misc", "/dev/fb", "/dev/pts", "/dev/sound", "/dev/shm", "/dev/touchscreen", "/dev/vc", "/mnt/tmp", "/mnt/sd", "/mnt/nand", "/mnt/ext", "/proc/self", "/tmp", "/var/tmp", "/usr/gp2x", "/usr/lib", "/etc", "/bin", "/sbin", "/usr/bin", "/root"}) makeDir(d);
    makeDir("/gpem/soft"); // libraries: see useLibraries()
    makeDir("/gpem/hard");
    const NodePtr lib = newNode(Node::LINK, "lib");
    lib->target = "/gpem/soft";
    root_->children["lib"] = lib;
    static const struct { const char* path; Node::Kind kind; } devices[] = {
        {"/dev/null", Node::NUL}, {"/dev/zero", Node::ZERO}, {"/dev/tty", Node::TTY}, {"/dev/console", Node::TTY}, {"/dev/tty0", Node::TTY}, {"/dev/vc/0", Node::TTY}, {"/dev/mem", Node::MEM},
        {"/dev/fb0", Node::FB}, {"/dev/fb1", Node::FB1}, {"/dev/fb/0", Node::FB}, {"/dev/fb/1", Node::FB1}, {"/dev/GPIO", Node::GPIO}, {"/dev/dsp", Node::DSP}, {"/dev/sound/dsp", Node::DSP}, {"/dev/mixer", Node::MIXER},
        {"/dev/sound/mixer", Node::MIXER}, {"/dev/random", Node::RANDOM}, {"/dev/urandom", Node::RANDOM}, {"/dev/batt", Node::OTHER}, {"/dev/mmuhack", Node::MMUHACK}, {"/dev/touchscreen/wm97xx", Node::TOUCH},
        {"/dev/dualcpu", Node::CODEC}, {"/dev/misc/dualcpu", Node::CODEC}, {"/dev/vpp", Node::SCALER}, {"/dev/misc/vpp", Node::SCALER}, {"/dev/ptmx", Node::PTMX}, {"/dev/rtc", Node::RTC}, {"/dev/misc/rtc", Node::RTC}};
    for (const auto& d : devices) addFile(d.path, std::vector<u8>{})->kind = d.kind;
    auto text = [&](const char* p, const char* s) { addFile(p, std::vector<u8>(s, s + std::strlen(s))); };
    text("/proc/cpuinfo", "Processor\t: ARM920Tid(wb) rev 0 (v4l)\nBogoMIPS\t: 99.73\nFeatures\t: swp half thumb \n\nHardware\t: MagicEye-MDK\n");
    text("/proc/meminfo", "        total:    used:    free:  shared: buffers:  cached:\nMem:  31236096 12582912 18653184 0 0 0\nSwap: 0 0 0\nMemTotal:        30504 kB\nMemFree:         18216 kB\n");
    text("/proc/version", "Linux version 2.4.25\n");
    text("/proc/sys/kernel/version", "#1\n");
    text("/bin/sh", ""); // the shell is GPem's own: see shell.cpp
    text("/usr/gp2x/version", "2.0.0\n");
    text("/etc/passwd", "root:x:0:0:root:/root:/bin/sh\n");
    text("/etc/group", "root:x:0:\ntty:x:5:\n");
    text("/etc/nsswitch.conf", "passwd: files\ngroup: files\nhosts: files\n");
    text("/etc/shells", "/bin/sh\n");
    text("/etc/pointercal", Gp2x::TOUCH_CALIBRATION);
    text("/etc/ts.conf", "module_raw ucb1x00\nmodule pthres pmin=1\nmodule variance delta=30\nmodule dejitter delta=100\nmodule linear\n");
}

void Linux::passTime() { epoch_ += static_cast<s64>(m_.now() / Gp2x::SECOND); }

bool Linux::start(const std::string& path) {
    const NodePtr n = find(path);
    if (!n || n->kind != Node::FILE) return false;
    // SDL for the GP2X never starts reading the touchscreen if the time, in microseconds, is
    // negative as an int, as it is for half of every 71 minutes. So the clock may start up to 20
    // minutes out. (Few GP2Xs knew the time.)
    constexpr s64 ROUND = 4295, GOOD = 2147 - 300; // seconds, leaving 5 minutes to get going
    const u32 us = static_cast<u32>((epoch_ + static_cast<s64>(m_.now() / Gp2x::SECOND)) * 1000000);
    if (const s64 at = us / 1000000; at >= GOOD) epoch_ += at - GOOD < ROUND - at ? GOOD - at : ROUND - at;
    const std::string dir = path.substr(0, path.rfind('/'));
    auto t = std::make_unique<Task>();
    t->pid = main_ = nextPid_++;
    t->parent = 1;
    t->files = std::make_shared<Files>();
    t->cwd = std::make_shared<std::string>(dir);
    t->actions = std::make_shared<Actions>();
    for (int fd = 0; fd < 3; fd++) {
        auto o = std::make_shared<Open>();
        o->node = find("/dev/tty");
        o->flags = 2;
        (*t->files)[fd] = o;
    }
    if (!exec(*t, path, {path}, {"HOME=" + dir, "PATH=/bin:/sbin:/usr/bin:/usr/gp2x", "LD_LIBRARY_PATH=/lib:/usr/lib:.", "TERM=vt100", "USER=root", "PWD=" + dir})) {
        if (m_.problem().empty()) m_.failed("Can't run " + path);
        return false;
    }
    tasks_.push_back(std::move(t));
    return true;
}

// ---------------------------------------------------------------- memory

u32 Linux::newFrame() {
    if (frames_.empty()) return 0;
    const u32 f = frames_.back();
    frames_.pop_back();
    std::memset(m_.ram() + f, 0, PAGE);
    m_.wrote(f, PAGE);
    return f;
}

// A program can reach its own page tables through /dev/mem, so don't trust what they say.
void Linux::freeFrame(u32 pa) { if (pa >= POOL_START && pa < POOL_END && frames_.size() < (POOL_END - POOL_START) / PAGE) frames_.push_back(pa & ~(PAGE - 1)); }

static u32 rd(const u8* p) { u32 v; std::memcpy(&v, p, 4); return v; }
static void wr(u8* p, u32 v) { std::memcpy(p, &v, 4); }

// Second-level tables are 1 KB each; four at a time share a page.
u32* Linux::entry(Memory& m, u32 va, bool make) {
    u8* l1 = m_.ram() + m.table + (va >> 20) * 4;
    if (!(rd(l1) & 3)) {
        if (!make) return nullptr;
        const u32 f = newFrame();
        if (!f) return nullptr;
        m.tables.push_back(f);
        u8* group = m_.ram() + m.table + (va >> 22) * 16;
        for (u32 i = 0; i < 4; i++) wr(group + i * 4, (f + i * 1024) | 0x11);
    }
    const u32 at = rd(l1) & ~0x3FFu;
    return at < POOL_END ? reinterpret_cast<u32*>(m_.ram() + at + (va >> 12 & 255) * 4) : nullptr;
}

void Linux::mapPage(Memory& m, u32 va, u32 pa, u32 prot, bool cached) {
    const u32 ap = prot & 2 ? 0xFF0 : 0xAA0; // user may write, or only read
    if (u32* e = entry(m, va, true)) *e = pa | ap | (cached ? 0xC : 0) | 2;
}

bool Linux::fault(Memory& m, u32 va, bool write) {
    auto it = m.areas.upper_bound(va);
    if (it != m.areas.begin() && va < std::prev(it)->second.end) --it;
    else { // the stack grows by itself
        if (it == m.areas.end() || it->second.end != STACK_TOP || va < STACK_TOP - MAX_STACK) return false;
        Area a = it->second;
        m.areas.erase(it);
        a.start = va & ~(PAGE - 1);
        it = m.areas.insert({a.start, a}).first;
    }
    const Area& a = it->second;
    if (!(a.prot & 7) || (write && !(a.prot & 2))) return false;
    const u32 page = va & ~(PAGE - 1);
    if (const u32* e = entry(m, page, false); e && (*e & 3)) {
        mapPage(m, page, *e & ~(PAGE - 1), a.prot, *e & 8);
        return true;
    }
    if (a.physical) { mapPage(m, page, a.base + (page - a.start), a.prot, false); return true; }
    const u32 f = newFrame();
    if (!f) { m_.failed("It ran out of memory"); return false; }
    if (a.file) {
        const std::vector<u8>& d = a.file->bytes();
        const size_t from = size_t(a.offset) + (page - a.start);
        if (from < d.size()) std::memcpy(m_.ram() + f, d.data() + from, std::min<size_t>(PAGE, d.size() - from));
    }
    mapPage(m, page, f, a.prot, true);
    return true;
}

bool Linux::pageFault(u32 va, bool write) {
    if (!on_) return false;
    if (fault(*on_->mem, va, write)) return true;
    char s[120];
    std::snprintf(s, sizeof s, "bad %s of %08x at %08x (lr %08x)", write ? "write" : "read", va, m_.cpu().current(), m_.cpu().reg(14));
    crash(s);
    return false;
}

void Linux::unmap(Memory& m, u32 start, u32 end) {
    for (auto it = m.areas.begin(); it != m.areas.end();) {
        Area a = it->second;
        if (a.end <= start || a.start >= end) { ++it; continue; }
        it = m.areas.erase(it);
        const u32 s = std::max(a.start, start), e = std::min(a.end, end);
        for (u32 p = s; p < e; p += PAGE) if (u32* x = entry(m, p, false); x && *x) {
            if (!a.physical) freeFrame(*x & ~(PAGE - 1));
            *x = 0;
        }
        if (a.start < s) { Area b = a; b.end = s; m.areas[b.start] = b; }
        if (a.end > e) { Area b = a; b.start = e; b.offset += e - a.start; b.base += e - a.start; m.areas[e] = b; }
    }
    if (mapped_ == &m) m_.cpu().flushTlb();
}

u32 Linux::freeSpace(Memory& m, u32 length) {
    u32 at = 0x40000000;
    for (const auto& [s, a] : m.areas) { if (a.end <= at) continue; if (s >= at && s - at >= length) break; at = a.end; }
    return at + u64(length) > STACK_TOP - MAX_STACK ? 0 : at;
}

u32 Linux::map(Memory& m, u32 hint, u32 length, u32 prot, u32 flags, NodePtr f, u32 offset) {
    length = (length + PAGE - 1) & ~(PAGE - 1);
    if (!length || length > 0xB0000000) return static_cast<u32>(E_INVAL);
    u32 at = hint & ~(PAGE - 1);
    if (flags & 0x10) { if (u64(at) + length > 0xC0000000u) return static_cast<u32>(E_INVAL); unmap(m, at, at + length); }
    else {
        bool clear = at != 0 && u64(at) + length < STACK_TOP - MAX_STACK;
        for (const auto& [s, a] : m.areas) clear = clear && (a.end <= at || s >= at + length);
        if (!clear) at = freeSpace(m, length);
        if (!at) return static_cast<u32>(E_NOMEM);
    }
    Area a{at, at + length, prot, nullptr, offset, false, 0};
    if (f && f->kind == Node::MEM) { a.physical = true; a.base = offset; }
    else if (f && f->kind == Node::FB) { a.physical = true; a.base = Gp2x::FRAMEBUFFER + offset; }
    else if (f && f->kind == Node::FB1) { a.physical = true; a.base = Gp2x::FRAMEBUFFER1 + offset; }
    else if (f && f->kind == Node::FILE) a.file = f;
    else if (f && f->kind != Node::ZERO) return static_cast<u32>(E_NODEV);
    m.areas[at] = a;
    return at;
}

std::shared_ptr<Linux::Memory> Linux::newMemory() {
    if (tableSlots_.empty()) return nullptr;
    auto m = std::make_shared<Memory>();
    m->table = tableSlots_.back();
    tableSlots_.pop_back();
    std::memset(m_.ram() + m->table, 0, 0x4000);
    m_.wrote(m->table, 0x4000);
    return m;
}

std::shared_ptr<Linux::Memory> Linux::copyMemory(Memory& from) {
    auto m = newMemory();
    if (!m) return nullptr;
    m->brkStart = from.brkStart;
    m->brk = from.brk;
    m->areas = from.areas;
    for (const auto& [s, a] : from.areas) if (!a.physical) for (u32 p = s; p < a.end; p += PAGE) {
        const u32* e = entry(from, p, false);
        if (!e || !*e) continue;
        if ((*e & ~(PAGE - 1)) >= Gp2x::RAM_SIZE) continue; // the program has been at its page tables
        const u32 f = newFrame();
        if (!f) { releaseMemory(m); return nullptr; }
        std::memcpy(m_.ram() + f, m_.ram() + (*e & ~(PAGE - 1)), PAGE);
        mapPage(*m, p, f, a.prot, true);
    }
    return m;
}

void Linux::releaseMemory(std::shared_ptr<Memory>& m) {
    if (m && m.use_count() == 1) {
        if (mapped_ == m.get()) mapped_ = nullptr;
        unmap(*m, 0, 0xFFFFF000u);
        for (u32 t : m->tables) freeFrame(t);
        tableSlots_.push_back(m->table);
    }
    m.reset();
}

u8* Linux::at(Memory& m, u32 va, bool write) {
    const u32* e = entry(m, va, false);
    if (!e || !(*e & 3) || (write && (*e >> 4 & 3) != 3)) { if (!fault(m, va, write)) return nullptr; e = entry(m, va, false); }
    if (!e) return nullptr;
    const u32 pa = (*e & ~(PAGE - 1)) | (va & (PAGE - 1));
    return pa < Gp2x::RAM_SIZE ? m_.ram() + pa : nullptr;
}

bool Linux::get(u32 va, void* out, size_t n) {
    for (u8* o = static_cast<u8*>(out); n;) {
        const size_t k = std::min<size_t>(n, PAGE - (va & (PAGE - 1)));
        const u8* p = at(*on_->mem, va, false);
        if (!p) return false;
        std::memcpy(o, p, k);
        o += k; va += static_cast<u32>(k); n -= k;
    }
    return true;
}
bool Linux::put(u32 va, const void* in, size_t n) {
    for (const u8* i = static_cast<const u8*>(in); n;) {
        const size_t k = std::min<size_t>(n, PAGE - (va & (PAGE - 1)));
        u8* p = at(*on_->mem, va, true);
        if (!p) return false;
        std::memcpy(p, i, k);
        m_.wrote(static_cast<size_t>(p - m_.ram()), k);
        i += k; va += static_cast<u32>(k); n -= k;
    }
    return true;
}
std::string Linux::string(u32 va) {
    std::string s;
    for (char c; s.size() < 4096 && get(va++, &c, 1) && c;) s += c;
    return s;
}

// ---------------------------------------------------------------- files

NodePtr Linux::newNode(Node::Kind k, const std::string& name) {
    auto n = std::make_shared<Node>();
    n->kind = k;
    n->name = name;
    n->inode = ++inodes_;
    n->time = static_cast<u32>(epoch_);
    return n;
}

NodePtr Linux::lookup(const std::string& cwd, const std::string& path, bool follow, NodePtr* parent, std::string* last, int depth) {
    if (path.empty() || depth > 8) return nullptr;
    std::vector<NodePtr> way = {root_};
    std::vector<std::string> parts;
    const std::string full = path[0] == '/' ? path : cwd + "/" + path;
    for (size_t i = 0; i < full.size();) {
        const size_t e = std::min(full.find('/', i), full.size());
        if (e > i) parts.push_back(full.substr(i, e - i));
        i = e + 1;
    }
    if (parent) *parent = root_;
    std::string where;
    for (size_t i = 0; i < parts.size(); i++) {
        const std::string& p = parts[i];
        if (way.back()->kind != Node::DIR) return nullptr;
        if (p == ".") continue;
        if (p == "..") { if (way.size() > 1) { way.pop_back(); where.erase(where.rfind('/')); } continue; }
        const bool end = i + 1 == parts.size();
        if (end && parent) { *parent = way.back(); if (last) *last = p; }
        const auto& c = way.back()->children;
        auto it = c.find(p);
        if (it == c.end()) { // the card's FAT ignores case
            const std::string l = lower(p);
            it = std::find_if(c.begin(), c.end(), [&](const auto& x) { return lower(x.first) == l; });
        }
        if (it == c.end()) { if (parent && !end) *parent = nullptr; return nullptr; }
        NodePtr n = it->second;
        if (n->kind == Node::LINK && (!end || follow)) {
            n = lookup(where.empty() ? "/" : where, n->target, true, nullptr, nullptr, depth + 1);
            if (!n) return nullptr;
        }
        way.push_back(n);
        where += "/" + p;
    }
    return way.back();
}

NodePtr Linux::makeDir(const std::string& path) {
    NodePtr n = root_;
    for (size_t i = 0; i < path.size();) {
        const size_t e = std::min(path.find('/', i), path.size());
        if (e > i) {
            const std::string p = path.substr(i, e - i);
            NodePtr& c = n->children[p];
            if (!c) c = newNode(Node::DIR, p);
            n = c;
        }
        i = e + 1;
    }
    return n;
}

void Linux::addLink(const std::string& path, const std::string& target) {
    if (find(path)) return;
    const size_t s = path.rfind('/');
    const NodePtr n = newNode(Node::LINK, path.substr(s + 1));
    n->target = target;
    makeDir(path.substr(0, s))->children[n->name] = n;
}

NodePtr Linux::addFile(const std::string& path, std::vector<u8> data) {
    const size_t s = path.rfind('/');
    NodePtr n = newNode(Node::FILE, path.substr(s + 1));
    n->data = std::move(data);
    makeDir(path.substr(0, s))->children[n->name] = n;
    return n;
}
NodePtr Linux::addFile(const std::string& path, size_t size, std::function<std::vector<u8>()> load, bool original, Node::Part part) {
    NodePtr n = addFile(path, std::vector<u8>{});
    n->size = size;
    if (original) { originals_[path] = {size, load, part}; n->origin = path; }
    n->load = std::move(load);
    n->part = std::move(part);
    return n;
}

void Linux::forEachFile(const std::string& dir, const std::function<void(const std::string&, Node&)>& f) {
    const NodePtr n = find(dir);
    if (!n) return;
    for (const auto& [name, c] : n->children) {
        if (c->kind == Node::DIR) forEachFile(dir + "/" + name, f);
        else if (c->kind == Node::FILE) f(dir + "/" + name, *c);
    }
}

std::shared_ptr<Linux::Open> Linux::file(int fd) {
    const auto it = on_->files->find(fd);
    return it == on_->files->end() ? nullptr : it->second;
}
int Linux::addFd(std::shared_ptr<Open> f, int from) {
    int fd = from;
    while (on_->files->count(fd)) fd++;
    (*on_->files)[fd] = std::move(f);
    return fd;
}

// What the well-known "mmuhack" kernel module does when it's opened: lets the memory above
// Linux's, which programs reach through /dev/mem, be cached.
void Linux::cacheUpperMemory() {
    Memory& m = *on_->mem;
    for (const auto& [s, a] : m.areas) if (a.physical) for (u32 p = s; p < a.end; p += PAGE) {
        const u32 pa = a.base + (p - s);
        if (pa < 0x02000000 || pa >= Gp2x::RAM_SIZE) continue;
        if (u32* e = entry(m, p, false); e && !*e) mapPage(m, p, pa, a.prot, true);
        else if (e) *e |= 0xC;
    }
    m_.cpu().flushTlb();
}

s32 Linux::openFile(const std::string& path, u32 flags) {
    NodePtr dir;
    std::string last;
    NodePtr n = lookup(*on_->cwd, path, true, &dir, &last);
    if (!n) {
        if (!(flags & 0x40) || !dir || dir->kind != Node::DIR || last.empty()) {
            if (const std::string full = path.empty() || path[0] == '/' ? path : *on_->cwd + "/" + path; !(flags & 3) && full.rfind("/mnt/sd/", 0) == 0 && full.find(".so") == std::string::npos) {
                std::erase(missing_, full);
                missing_.push_back(full);
                if (missing_.size() > 3) missing_.erase(missing_.begin());
            }
            return E_NOENT;
        }
        n = newNode(Node::FILE, last);
        n->changed = true;
        dir->children[last] = n;
    } else if ((flags & 0xC0) == 0xC0) return E_EXIST;
    if (n->kind == Node::DIR && (flags & 3)) return E_ISDIR;
    if (!missing_.empty()) std::erase_if(missing_, [&](const std::string& m) { const std::string a = m.substr(m.rfind('/') + 1), b = path.substr(path.rfind('/') + 1); return lower(b).rfind(lower(a), 0) == 0; }); // it was looking in several places
    if (n->kind == Node::MMUHACK) cacheUpperMemory();
    if (n->kind == Node::TOUCH) m_.touchWanted();
    if ((flags & 0x200) && n->kind == Node::FILE) { n->load = nullptr; n->toWrite().clear(); }
    auto f = std::make_shared<Open>();
    f->node = n;
    f->flags = flags;
    f->path = path;
    if (n->kind == Node::PTMX || n->kind == Node::PTS || (n->kind == Node::TTY && on_->tty)) { openTerminal(*f, flags); if (!f->tty) return E_IO; }
    return addFd(f);
}

s32 Linux::readFile(Open& f, u32 va, u32 n) {
    if (f.tty) return readTerminal(f, va, n);
    if (f.pipe) {
        if (f.pipe->data.empty()) return f.pipe->writers == 0 ? 0 : f.flags & 0x800 ? E_AGAIN : block();
        n = std::min<u32>(n, static_cast<u32>(f.pipe->data.size()));
        if (!put(va, f.pipe->data.data(), n)) return E_FAULT;
        f.pipe->data.erase(f.pipe->data.begin(), f.pipe->data.begin() + n);
        wakeAll();
        return static_cast<s32>(n);
    }
    switch (f.node->kind) {
        case Node::FILE: {
            if (f.node->load && f.node->part) {
                if (f.at >= f.node->size) return 0;
                std::vector<u8> b(static_cast<size_t>(std::min<u64>({n, f.node->size - f.at, 1u << 20})));
                b.resize(f.node->part(f.at, b.data(), b.size()));
                if (!put(va, b.data(), b.size())) return E_FAULT;
                f.at += b.size();
                m_.cpu().spend(b.size() / 8);
                return static_cast<s32>(b.size());
            }
            const std::vector<u8>& d = f.node->bytes();
            if (f.at >= d.size()) return 0;
            n = static_cast<u32>(std::min<u64>(n, d.size() - f.at));
            if (!put(va, d.data() + f.at, n)) return E_FAULT;
            f.at += n;
            m_.cpu().spend(n / 8);
            return static_cast<s32>(n);
        }
        case Node::DIR: return E_ISDIR;
        case Node::GPIO: { const u32 b = m_.buttonBits(); n = std::min(n, 4u); return put(va, &b, n) ? static_cast<s32>(n) : E_FAULT; }
        case Node::CODEC: {
            if (m_.now() < m_.video().replyAt()) return block(m_.video().replyAt());
            const std::vector<u8> r = m_.video().takeReply();
            return put(va, r.data(), std::min<size_t>(r.size(), n)) ? 1 : E_FAULT; // that's what the driver says
        }
        case Node::TOUCH: { const auto s = m_.touchSample(); return put(va, s.data(), 8) ? 8 : E_FAULT; } // one at a time, whatever's asked for
        case Node::MEM: case Node::FB: case Node::FB1: {
            const u64 pa = f.at + (f.node->kind == Node::FB ? Gp2x::FRAMEBUFFER : f.node->kind == Node::FB1 ? Gp2x::FRAMEBUFFER1 : 0);
            if (pa + n > Gp2x::RAM_SIZE) return E_FAULT;
            if (!put(va, m_.ram() + pa, n)) return E_FAULT;
            f.at += n;
            return static_cast<s32>(n);
        }
        case Node::ZERO: case Node::RANDOM:
            for (u32 i = 0; i < n; i++) { seed_ = seed_ * 1103515245 + 12345; const u8 b = f.node->kind == Node::ZERO ? 0 : static_cast<u8>(seed_ >> 16); if (!put(va + i, &b, 1)) return E_FAULT; }
            return static_cast<s32>(n);
        case Node::TTY: return f.flags & 0x800 ? E_AGAIN : block(); // nobody is typing
        default: return 0;
    }
}

s32 Linux::writeFile(Open& f, u32 va, u32 n) {
    if (n > 32u << 20) return E_INVAL;
    if (f.tty) return writeTerminal(f, va, n);
    if (f.pipe) {
        if (!f.pipe->readers) { kill(*on_, SIG_PIPE); return E_PIPE; }
        if (f.pipe->data.size() + n > 65536 && !f.pipe->data.empty()) return f.flags & 0x800 ? E_AGAIN : block();
        std::vector<u8> b(n);
        if (!get(va, b.data(), n)) return E_FAULT;
        f.pipe->data.insert(f.pipe->data.end(), b.begin(), b.end());
        wakeAll();
        return static_cast<s32>(n);
    }
    switch (f.node->kind) {
        case Node::FILE: {
            std::vector<u8>& d = f.node->toWrite();
            if (f.flags & 0x400) f.at = d.size();
            if (f.at + n > 256u << 20) return E_INVAL;
            if (f.at + n > d.size()) d.resize(f.at + n);
            if (!get(va, d.data() + f.at, n)) return E_FAULT;
            f.at += n;
            f.node->time = static_cast<u32>(epoch_ + static_cast<s64>(m_.now() / Gp2x::SECOND));
            return static_cast<s32>(n);
        }
        case Node::TTY: {
            std::vector<char> b(std::min(n, 4096u));
            if (!get(va, b.data(), b.size())) return E_FAULT;
            if (m_.trace.size() < 1 << 20) m_.trace.append(b.data(), b.size());
            m_.printed(b.data(), b.size());
            return static_cast<s32>(n);
        }
        case Node::MEM: case Node::FB: case Node::FB1: {
            const u64 pa = f.at + (f.node->kind == Node::FB ? Gp2x::FRAMEBUFFER : f.node->kind == Node::FB1 ? Gp2x::FRAMEBUFFER1 : 0);
            if (pa + n > Gp2x::RAM_SIZE) return E_FAULT;
            m_.wrote(pa, n);
            if (!get(va, m_.ram() + pa, n)) return E_FAULT;
            f.at += n;
            return static_cast<s32>(n);
        }
        case Node::DSP: {
            // The format's in the open file's position; the buffer holds what 8 fragments do.
            const u32 stereo = f.at & 1, wide = f.at >> 1 & 1, sign = f.at >> 2 & 1, frag = static_cast<u32>(f.at >> 8 & 0xFFFFFF);
            const u32 frame = (stereo + 1) * (wide + 1), room = std::max(frag / frame, 1u);
            m_.playUntilNow();
            while (on_->done < n) {
                const size_t used = m_.soundQueued();
                if (used >= room) {
                    if (f.flags & 0x800) return on_->done ? static_cast<s32>(on_->done) : E_AGAIN;
                    const size_t want = std::max<size_t>(room / 8, 1); // sleep until a fragment has played
                    return block(m_.now() + want * Gp2x::SECOND / std::max(m_.sound.rate, 1000u));
                }
                const u32 k = static_cast<u32>(std::min<size_t>((room - used) * frame, n - on_->done)) / frame * frame;
                if (!k) break;
                std::vector<u8> b(k);
                if (!get(va + on_->done, b.data(), k)) return E_FAULT;
                for (u32 i = 0; i < k; i += frame) for (u32 c = 0; c < 2; c++) {
                    const u32 o = i + (stereo ? c : 0) * (wide + 1);
                    m_.sound.queue.push_back(wide ? static_cast<int16_t>(b[o] | b[o + 1] << 8) : static_cast<int16_t>((sign ? b[o] : b[o] ^ 0x80) << 8));
                }
                on_->done += k;
            }
            return static_cast<s32>(n);
        }
        case Node::DIR: return E_ISDIR;
        default: return static_cast<s32>(n);
    }
}

s32 Linux::control(Open& f, u32 cmd, u32 arg) {
    if (f.pipe) return E_NOTTY;
    if (f.tty) return controlTerminal(f, cmd, arg);
    switch (f.node->kind) {
        case Node::DSP: {
            const u32 v = arg ? get32(arg) : 0;
            const u32 stereo = f.at & 1, wide = f.at >> 1 & 1, frame = (stereo + 1) * (wide + 1), size = std::max(static_cast<u32>(f.at >> 8 & 0xFFFFFF), 64u);
            switch (cmd & 0xFFFF) {
                case 0x5000: m_.playUntilNow(); m_.sound.queue.clear(); m_.sound.at = 0; return 0;         // reset
                case 0x5001: m_.playUntilNow(); return m_.soundQueued() ? block(m_.now() + 5000 * US) : 0; // sync
                case 0x5002: m_.playUntilNow(); m_.sound.rate = std::clamp(v, 4000u, 48000u); return put32(arg, m_.sound.rate) ? 0 : E_FAULT;
                case 0x5003: f.at = (f.at & ~u64(1)) | (v ? 1 : 0); return put32(arg, v ? 1 : 0) ? 0 : E_FAULT;
                case 0x5004: return put32(arg, size / 8) ? 0 : E_FAULT;                                     // fragment size
                case 0x5005: if (v == 0x10) f.at |= 2; else if (v == 0x40) f.at = (f.at & ~u64(2)) | 4; else if (v == 8) f.at &= ~u64(6);
                    return put32(arg, f.at & 2 ? 0x10 : f.at & 4 ? 0x40 : 8) ? 0 : E_FAULT;
                case 0x5006: f.at = (f.at & ~u64(1)) | (v > 1 ? 1 : 0); return put32(arg, v > 1 ? 2 : 1) ? 0 : E_FAULT;
                case 0x500A: { // fragments: how many, and the size of each as a power of two
                    const u32 bytes = 1u << std::clamp(v & 0xFFFF, 6u, 16u), count = std::clamp(v >> 16, 2u, 64u);
                    f.at = (f.at & 0xFF) | static_cast<u64>(std::min(bytes * count, 0x40000u)) << 8;
                    return 0;
                }
                case 0x500B: return put32(arg, 0x58) ? 0 : E_FAULT;                                          // formats
                case 0x500C: case 0x500D: {                                                                // space to write
                    m_.playUntilNow();
                    const u32 used = std::min(static_cast<u32>(m_.soundQueued()) * frame, size), info[4] = {(size - used) / (size / 8), 8, size / 8, size - used};
                    return put(arg, info, 16) ? 0 : E_FAULT;
                }
                case 0x5017: m_.playUntilNow(); return put32(arg, static_cast<u32>(m_.soundQueued()) * frame) ? 0 : E_FAULT; // delay
                case 0x500F: case 0x5010: case 0x500E: return cmd >> 30 & 2 ? (put32(arg, 1) ? 0 : E_FAULT) : 0;
                default: break;
            }
            break;
        }
        case Node::MIXER:
            if ((cmd >> 8 & 0xFF) == 'M') {
                if (cmd >> 30 & 1) { // set
                    const u32 v = get32(arg), channel = cmd & 0xFF;
                    if (channel == 0 || channel == 4) { mixer_ = v; m_.playUntilNow(); m_.sound.volume = std::min(100u, std::max(v & 0xFF, v >> 8 & 0xFF)); }
                    return 0;
                }
                return put32(arg, (cmd & 0xFF) >= 0xF0 ? 0x11 : mixer_) ? 0 : E_FAULT;
            }
            break;
        case Node::GPIO: {
            static const u32 clocks[] = {0x4904, 0x3B04, 0x2E04, 0x2004, 0x1804, 0x1204};
            if (arg >= 10 && arg <= 15) m_.setClock(clocks[arg - 10]);
            return 0;
        }
        case Node::FB: case Node::FB1:
            if (cmd == 0x4602) { // the fixed facts
                u8 b[68] = {};
                std::memcpy(b, "RGB0", 4);
                wr(b + 16, f.node->kind == Node::FB ? Gp2x::FRAMEBUFFER : Gp2x::FRAMEBUFFER1);
                wr(b + 20, 320 * 240 * 2);
                wr(b + 32, 2);
                wr(b + 44, 640);
                return put(arg, b, sizeof b) ? 0 : E_FAULT;
            }
            if (cmd == 0x4600) { // the mode
                u32 b[40] = {320, 240, 320, 240, 0, 0, 16, 0, 11, 5, 0, 5, 6, 0, 0, 5, 0, 0, 0, 0, 0, 0, ~0u, ~0u};
                return put(arg, b, sizeof b) ? 0 : E_FAULT;
            }
            if (cmd == 0x4619) { // its own messages: a kind, a length, and more
                u16 b[3] = {};
                if (!get(arg, b, sizeof b)) return E_FAULT;
                if (b[0] == 2) { const u16 whole[] = {0, 0, Gp2x::WIDTH, Gp2x::HEIGHT}; return put(arg + (eabi_ ? 6 : 8), whole, sizeof whole) ? 0 : E_FAULT; }
                m_.framebufferMessage(f.node->kind == Node::FB1, b[0], b[2] & 0xFF);
                return 0; // not on a television, for one
            }
            return cmd >> 8 == 0x46 ? 0 : E_INVAL;
        case Node::CODEC: case Node::SCALER: {
            const bool codec = f.node->kind == Node::CODEC;
            std::vector<u8> in(codec ? Video::decoderSize(cmd) : Video::outputSize(cmd)), out;
            if (!in.empty() && !get(arg, in.data(), in.size())) return E_FAULT;
            const s32 r = codec ? m_.video().decoder(cmd, in) : m_.video().output(cmd, arg, in, out);
            if (codec) wakeAll();
            return !out.empty() && !put(arg, out.data(), out.size()) ? E_FAULT : r;
        }
        case Node::RTC: {
            const u64 ms = m_.now() / (1000 * US);
            const s64 t = epoch_ + static_cast<s64>(ms / 1000);
            if ((cmd & 0xFFFF) == 0x7013) { const u32 b[2] = {static_cast<u32>(t), static_cast<u32>(ms % 1000 * 1024 / 1000)}; return put(arg, b, 8) ? 0 : E_FAULT; }
            if ((cmd & 0xFFFF) == 0x7009) { // as a struct tm
                s64 d = t / 86400, z = d + 719468;
                const u32 s = static_cast<u32>(t % 86400), era = static_cast<u32>(z / 146097), doe = static_cast<u32>(z % 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
                const u32 doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, month = mp < 10 ? mp + 2 : mp - 10;
                const u32 b[9] = {s % 60, s / 60 % 60, s / 3600, doy - (153 * mp + 2) / 5 + 1, month, yoe + era * 400 + (month < 2) - 1900, static_cast<u32>((d + 4) % 7), 0, 0};
                return put(arg, b, sizeof b) ? 0 : E_FAULT;
            }
            return 0;
        }
        case Node::OTHER: return 0;
        case Node::TTY:
            if (cmd == 0x5401) { const u8 b[36] = {0, 5, 0, 0, 5, 0, 0, 0, 0xB2, 0, 0, 0, 0x3B, 0x8A}; return put(arg, b, sizeof b) ? 0 : E_FAULT; }
            if (cmd == 0x5413) { const u16 b[4] = {25, 80, 0, 0}; return put(arg, b, sizeof b) ? 0 : E_FAULT; }
            if (cmd >= 0x5402 && cmd <= 0x5404) return 0;
            return E_NOTTY;
        default: return E_NOTTY;
    }
    char s[80];
    std::snprintf(s, sizeof s, "ioctl %08x on %s", cmd, f.path.c_str());
    m_.note(s);
    return E_INVAL;
}

s32 Linux::stat(const Node& n, u32 va, bool big) {
    const u32 mode = n.kind == Node::DIR ? 040755 : n.kind == Node::FILE ? 0100755 : n.kind == Node::LINK ? 0120777 : 020666;
    const u32 size = n.kind == Node::FILE ? static_cast<u32>(n.length()) : 0, rdev = n.kind == Node::PTS ? 0x8800 + static_cast<u32>(std::atoi(n.name.c_str())) : n.kind == Node::PTMX ? 0x502 : n.kind > Node::LINK ? 0x100 + n.kind : 0; // C libraries check a terminal's
    u8 b[104] = {};
    if (!big) {
        b[0] = 1;
        wr(b + 4, n.inode); wr(b + 8, mode | 1 << 16); wr(b + 16, rdev); wr(b + 20, size); wr(b + 24, 4096); wr(b + 28, (size + 511) / 512);
        wr(b + 32, n.time); wr(b + 40, n.time); wr(b + 48, n.time);
        return put(va, b, 64) ? 0 : E_FAULT;
    }
    // 64-bit fields fall on 8-byte boundaries in the newer ABI only.
    const u32 o = eabi_ ? 4 : 0;
    b[0] = 1;
    wr(b + 12, n.inode); wr(b + 16, mode); wr(b + 20, 1); wr(b + 32, rdev);
    wr(b + 44 + o, size); wr(b + 52 + o, 4096); wr(b + 56 + o * 2, (size + 511) / 512);
    wr(b + 64 + o * 2, n.time); wr(b + 72 + o * 2, n.time); wr(b + 80 + o * 2, n.time); wr(b + 88 + o * 2, n.inode);
    return put(va, b, 96 + o * 2) ? 0 : E_FAULT;
}

s32 Linux::list(Open& f, u32 va, u32 n, bool big) {
    if (f.pipe || f.node->kind != Node::DIR) return E_NOTDIR;
    u32 used = 0;
    u64 i = 0;
    auto add = [&](const std::string& name, u32 inode, u8 type) {
        if (i++ < f.at) return true;
        const u32 head = big ? 19 : 10, len = static_cast<u32>(head + name.size() + 1 + 7) & ~7u;
        if (used + len > n) return false;
        std::vector<u8> b(len);
        wr(b.data(), inode);
        if (big) { wr(b.data() + 8, static_cast<u32>(i)); b[16] = static_cast<u8>(len); b[17] = static_cast<u8>(len >> 8); b[18] = type; }
        else { wr(b.data() + 4, static_cast<u32>(i)); b[8] = static_cast<u8>(len); b[9] = static_cast<u8>(len >> 8); }
        std::memcpy(b.data() + head, name.data(), name.size());
        if (!put(va + used, b.data(), len)) return false;
        used += len;
        f.at = i;
        return true;
    };
    if (!add(".", f.node->inode, 4) || !add("..", f.node->inode, 4)) return used ? static_cast<s32>(used) : E_INVAL;
    for (const auto& [name, c] : f.node->children)
        if (!add(name, c->inode, c->kind == Node::DIR ? 4 : c->kind == Node::FILE ? 8 : c->kind == Node::LINK ? 10 : 2)) return used ? static_cast<s32>(used) : E_INVAL;
    return static_cast<s32>(used);
}

bool Linux::ready(int fd, bool write) {
    const auto f = file(fd);
    if (!f) return true;
    if (f->pipe) return write ? f->pipe->data.size() < 65536 : !f->pipe->data.empty() || !f->pipe->writers;
    if (const Terminal* y = f->tty.get()) return write ? y->out.size() < 65536 : f->writeEnd ? !y->out.empty() || (y->used && !y->slaves) : !y->in.empty() || y->ended || !y->masters;
    if (f->node->kind == Node::DSP) {
        m_.playUntilNow();
        const u32 frame = ((f->at & 1) + 1) * ((f->at >> 1 & 1) + 1), size = static_cast<u32>(f->at >> 8 & 0xFFFFFF);
        return write && m_.soundQueued() * frame + size / 8 <= size;
    }
    return write || f->node->kind != Node::TTY;
}

s32 Linux::poll(u32 fds, u32 n, s32 ms) {
    s32 found = 0;
    for (u32 i = 0; i < std::min(n, 256u); i++) {
        const u32 fd = get32(fds + i * 8), want = get32(fds + i * 8 + 4) & 0xFFFF;
        u32 got = 0;
        if (static_cast<s32>(fd) >= 0) {
            if (!file(static_cast<int>(fd))) got = 0x20;
            else { if ((want & 1) && ready(static_cast<int>(fd), false)) got |= 1; if ((want & 4) && ready(static_cast<int>(fd), true)) got |= 4; }
        }
        put32(fds + i * 8 + 4, want | got << 16);
        found += got != 0;
    }
    if (found || !ms) return found;
    if (ms > 0) { if (!on_->deadline) on_->deadline = sleepUntil(static_cast<u64>(ms) * 1000 * US); if (m_.now() >= on_->deadline) return 0; }
    return block(std::min(ms > 0 ? on_->deadline : ~Time(0), m_.now() + 5000 * US));
}

s32 Linux::select(u32 n, u32 r, u32 w, u32 e, u32 tv) {
    n = std::min(n, 1024u);
    const u32 words = (n + 31) / 32;
    std::vector<u32> in(words), out(words), rr(words), ww(words);
    if (r) get(r, in.data(), words * 4);
    if (w) get(w, out.data(), words * 4);
    s32 found = 0;
    for (u32 i = 0; i < n; i++) {
        const u32 bit = 1u << (i & 31);
        if ((in[i / 32] & bit) && ready(static_cast<int>(i), false)) { rr[i / 32] |= bit; found++; }
        if ((out[i / 32] & bit) && ready(static_cast<int>(i), true)) { ww[i / 32] |= bit; found++; }
    }
    if (!found) {
        Time end = ~Time(0);
        if (tv) {
            const u32 s = std::min(get32(tv), 1000000u), us = get32(tv + 4);
            if (!on_->deadline) on_->deadline = s || us ? sleepUntil(s * Gp2x::SECOND + us * US) : 1;
            end = on_->deadline;
        }
        if (m_.now() < end) return block(n ? std::min(end, m_.now() + 5000 * US) : end);
    }
    if (r) put(r, rr.data(), words * 4);
    if (w) put(w, ww.data(), words * 4);
    if (e) { std::fill(rr.begin(), rr.end(), 0u); put(e, rr.data(), words * 4); }
    return found;
}

// ---------------------------------------------------------------- programs

static u16 rd16(const u8* p) { return static_cast<u16>(p[0] | p[1] << 8); }

bool Linux::loadElf(Memory& m, Node& n, u32 bias, u32& entryPoint, u32& headers, u32& count, std::string& interpreter, u32& end) {
    const std::vector<u8>& d = n.bytes();
    if (d.size() < 52 || std::memcmp(d.data(), "\177ELF\1\1", 6) || rd16(&d[18]) != 40) return false;
    const u32 ph = rd(&d[28]);
    count = rd16(&d[44]);
    entryPoint = rd(&d[24]) + bias;
    if (rd16(&d[42]) != 32 || u64(ph) + count * 32u > d.size()) return false;
    headers = 0;
    for (u32 i = 0; i < count; i++) {
        const u8* p = &d[ph + i * 32];
        const u32 type = rd(p), off = rd(p + 4), va = rd(p + 8) + bias, fileSize = rd(p + 16), memSize = rd(p + 20), fl = rd(p + 24);
        if (type == 3 && fileSize && u64(off) + fileSize <= d.size()) interpreter.assign(reinterpret_cast<const char*>(&d[off]), strnlen(reinterpret_cast<const char*>(&d[off]), fileSize));
        if (type != 1 || !memSize) continue;
        if (u64(off) + fileSize > d.size() || memSize < fileSize || memSize > 64u << 20 || u64(va) + memSize > 0xB0000000u) return false;
        const u32 prot = (fl & 4 ? 1u : 0u) | (fl & 2) | (fl & 1 ? 4u : 0u);
        const u32 s = va & ~(PAGE - 1), e = (va + memSize + PAGE - 1) & ~(PAGE - 1);
        // Segments may share a page; both then use one that's writable.
        for (u32 pg = s; pg < e; pg += PAGE) {
            auto it = m.areas.upper_bound(pg);
            if (it != m.areas.begin() && pg < std::prev(it)->second.end) { std::prev(it)->second.prot |= prot | 2; continue; }
            m.areas[pg] = Area{pg, pg + PAGE, prot | 2, nullptr, 0, false, 0};
        }
        for (u32 done = 0; done < fileSize;) {
            u8* to = at(m, va + done, true);
            if (!to) return false;
            const u32 k = std::min(fileSize - done, PAGE - ((va + done) & (PAGE - 1)));
            std::memcpy(to, &d[off + done], k);
            done += k;
        }
        if (ph >= off && ph + count * 32 <= off + fileSize) headers = va + (ph - off);
        end = std::max(end, va + memSize);
    }
    // Join the single pages up again.
    for (auto it = m.areas.begin(); it != m.areas.end();) {
        const auto nx = std::next(it);
        if (nx == m.areas.end()) break;
        if (!it->second.file && !nx->second.file && !it->second.physical && !nx->second.physical && it->second.end == nx->second.start && it->second.prot == nx->second.prot) {
            it->second.end = nx->second.end;
            m.areas.erase(nx);
        } else it = nx;
    }
    return true;
}

// Programs come in two kinds that differ in where functions leave floating-point results: in
// the FPA's registers, or (a flag in the file says so) in the ARM's. Each needs its own libraries.
void Linux::useLibraries(Node& program) {
    const std::vector<u8>& d = program.bytes();
    if (d.size() >= 52) root_->children["lib"]->target = rd(&d[36]) & 0x200 ? "/gpem/soft" : "/gpem/hard";
}

bool Linux::exec(Task& t, const std::string& path, std::vector<std::string> args, const std::vector<std::string>& env) {
    const bool isMenu = !menu_.empty() && find(menu_) && lookup(*t.cwd, path) == find(menu_);
    if (!load(t, path, std::move(args), env)) return false;
    if (t.pid == main_) {
        if (!isMenu && (inMenu_ || menu_.empty())) { launched_ = m_.now(); missing_.clear(); }
        inMenu_ = isMenu;
    }
    return true;
}

bool Linux::load(Task& t, const std::string& path, std::vector<std::string> args, const std::vector<std::string>& env) {
    NodePtr n = lookup(*t.cwd, path);
    if (isShell(path) && (!n || !n->length())) { // sh -c "commands", or sh file
        if (args.size() > 2 && args[1] == "-c") { const std::string text = args[2]; args.erase(args.begin() + (args.size() > 3 ? 0 : 1), args.begin() + 3); return becomeShell(t, text, args, env); }
        while (args.size() > 1 && args[1][0] == '-') args.erase(args.begin() + 1);
        if (args.size() < 2) {
            if (!becomeShell(t, "", args, env)) return false;
            if (const auto f = t.files->find(0); f != t.files->end() && f->second->tty) t.shell->interactive = true;
            return true;
        }
        args.erase(args.begin());
        n = lookup(*t.cwd, args[0]);
        if (!n || n->kind != Node::FILE) return becomeShell(t, "echo \"sh: can't open $0\"; exit 127", args, env);
        const std::vector<u8>& d = n->bytes();
        return becomeShell(t, std::string(d.begin(), d.end()), args, env);
    }
    if (!n && isCommand(path)) { args.insert(args.begin(), "sh"); if (args.size() > 1) args[1] = path; return becomeShell(t, "\"$@\"", args, env); }
    if (!n || n->kind != Node::FILE) return false;
    if (const std::vector<u8>& d = n->bytes(); d.size() < 4 || std::memcmp(d.data(), "\177ELF", 4)) { // a script, if it's text
        if (d.empty() || std::find(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(d.size(), 512)), u8(0)) != d.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(d.size(), 512))) return false;
        if (args.empty()) args.push_back(path); else args[0] = path;
        return becomeShell(t, std::string(d.begin(), d.end()), args, env);
    }
    auto m = newMemory();
    if (!m) return false;
    u32 start = 0, headers = 0, count = 0, end = 0, base = 0;
    std::string interpreter;
    bool ok = loadElf(*m, *n, 0, start, headers, count, interpreter, end);
    const u32 own = start;
    if (ok && !interpreter.empty()) {
        useLibraries(*n);
        const NodePtr ld = lookup("/", interpreter);
        u32 h = 0, c = 0, e = 0;
        std::string none;
        base = 0x40000000;
        ok = ld && ld->kind == Node::FILE && loadElf(*m, *ld, base, start, h, c, none, e);
        if (!ok) m_.failed("GPem's GP2X libraries are missing");
    }
    if (!ok) { releaseMemory(m); return false; }
    m->brk = m->brkStart = (end + PAGE - 1) & ~(PAGE - 1);

    // The stack: strings at the top, then the tables that lead to them.
    m->areas[STACK_TOP - 0x20000] = Area{STACK_TOP - 0x20000, STACK_TOP, 7, nullptr, 0, false, 0};
    u32 sp = STACK_TOP - 16;
    auto push = [&](const void* p, u32 len) {
        sp -= len;
        for (u32 i = 0; i < len; i++) if (u8* b = at(*m, sp + i, true)) *b = static_cast<const u8*>(p)[i];
        return sp;
    };
    std::vector<u32> table = {static_cast<u32>(args.size())};
    for (const auto& a : args) table.push_back(push(a.c_str(), static_cast<u32>(a.size() + 1)));
    table.push_back(0);
    for (const auto& e : env) table.push_back(push(e.c_str(), static_cast<u32>(e.size() + 1)));
    table.push_back(0);
    const u32 platform = push("v4l", 4);
    for (const u32 v : {3u, headers, 4u, 32u, 5u, count, 6u, PAGE, 7u, base, 8u, 0u, 9u, own, 11u, 0u, 12u, 0u, 13u, 0u, 14u, 0u, 15u, platform, 16u, 7u, 17u, 100u, 0u, 0u}) table.push_back(v);
    sp &= ~7u;
    if (table.size() & 1) sp -= 4;
    push(table.data(), static_cast<u32>(table.size() * 4));

    releaseMemory(t.mem);
    t.shell = nullptr;
    t.blocked = false;
    t.wake = t.deadline = 0;
    t.done = 0;
    t.mem = m;
    m.reset();
    if (mapped_ && on_ == &t) mapped_ = nullptr;
    for (u32& r : t.r) r = 0;
    t.r[13] = sp;
    t.r[15] = start & ~1u;
    t.r[0] = 0;
    t.cpsr = 0x10 | (start & 1 ? 0x20 : 0);
    t.name = args.empty() ? path : args[0];
    t.pending = 0;
    t.fpsr = 0;
    for (double& f : t.f) f = 0;
    auto fresh = std::make_shared<Actions>();
    for (int i = 0; i < 65; i++) if (t.actions->a[i].handler == 1) fresh->a[i].handler = 1;
    t.actions = fresh;
    return true;
}

Linux::Task* Linux::task(int pid) {
    for (auto& t : tasks_) if (t->pid == pid) return t.get();
    return nullptr;
}

s32 Linux::clone(u32 flags, u32 stack) {
    if (tasks_.size() > 200) return E_AGAIN;
    auto t = std::make_unique<Task>(*on_);
    t->pid = nextPid_++;
    t->parent = flags & 0x8000 ? on_->parent : on_->pid;
    t->exitSignal = static_cast<int>(flags & 0xFF);
    t->pending = 0;
    t->blocked = t->restoreMask = false;
    if (!(flags & 0x100)) { t->mem = copyMemory(*on_->mem); if (!t->mem) return E_NOMEM; }
    if (!(flags & 0x400)) t->files = std::make_shared<Files>(*on_->files);
    if (!(flags & 0x200)) t->cwd = std::make_shared<std::string>(*on_->cwd);
    if (!(flags & 0x800)) t->actions = std::make_shared<Actions>(*on_->actions);
    t->group = on_->group;
    for (int i = 0; i < 16; i++) t->r[i] = m_.cpu().reg(i);
    t->cpsr = m_.cpu().cpsr();
    t->r[0] = 0;
    if (stack) t->r[13] = stack;
    const int pid = t->pid;
    tasks_.push_back(std::move(t));
    m_.cpu().stop();
    return pid;
}

s32 Linux::wait(s32 pid, u32 status, u32 options) {
    bool any = false;
    for (size_t i = 0; i < tasks_.size(); i++) {
        Task& t = *tasks_[i];
        if (t.parent != on_->pid || (pid > 0 && t.pid != pid)) continue;
        const bool cloned = t.exitSignal != static_cast<int>(SIG_CHLD);
        if (!(options & 0x40000000) && cloned != !!(options & 0x80000000)) continue; // __WALL, __WCLONE
        any = true;
        if (!t.zombie) continue;
        const int p = t.pid;
        if (status && !put32(status, static_cast<u32>(t.status))) return E_FAULT;
        tasks_.erase(tasks_.begin() + static_cast<std::ptrdiff_t>(i));
        return p;
    }
    return !any ? E_CHILD : options & 1 ? 0 : block();
}

void Linux::exit(Task& t, int status) {
    if (t.zombie) return;
    t.zombie = true;
    t.status = status;
    if (status == 127 << 8 && !t.shell) { // the loader gives up like this, having said why
        static const char* const key = "loading shared libraries: ";
        const std::string& said = m_.allPrinted();
        const size_t a = said.rfind(key);
        const std::string name = a == std::string::npos ? "" : said.substr(a + std::strlen(key), said.find(':', a + std::strlen(key)) - a - std::strlen(key));
        if (!name.empty() && name.size() < 64) m_.failed("It needs " + name + ", which GPem doesn't have");
    }
    t.files.reset();
    t.tty.reset();
    if (on_ == &t) { on_ = nullptr; m_.cpu().stop(); }
    releaseMemory(t.mem);
    for (auto& c : tasks_) if (c->parent == t.pid) { c->parent = 1; }
    if (Task* p = task(t.parent); p && !p->zombie) { if (t.exitSignal) kill(*p, t.exitSignal); }
    else t.parent = 1;
    wakeAll();
}

void Linux::backToMenu() {
    if (Task* t = task(main_); t && t != on_) { on_->parent = 1; exit(*t, 0); }
    if (on_) exit(*on_, 0);
}

void Linux::kill(Task& t, int signal) { if (signal > 0 && signal <= 64 && !t.zombie) { t.pending |= u64(1) << (signal - 1); t.wake = 0; m_.cpu().stop(); } }
s32 Linux::kill(int pid, int signal) {
    if (pid <= 0) { for (auto& t : tasks_) if (pid < 0 ? t->pid == -pid : true) kill(*t, signal); return 0; }
    Task* t = task(pid);
    if (!t) return E_SRCH;
    kill(*t, signal);
    return 0;
}

void Linux::crash(const std::string& why) {
    m_.failed(on_->name + ": " + why);
    if (on_->actions->a[SIG_SEGV].handler > 1 && !(on_->mask >> (SIG_SEGV - 1) & 1)) {
        for (int i = 0; i < 15; i++) on_->r[i] = m_.cpu().reg(i);
        on_->r[15] = m_.cpu().current();
        on_->cpsr = m_.cpu().cpsr();
        kill(*on_, SIG_SEGV);
        on_ = nullptr;
        m_.cpu().stop();
    } else exit(*on_, SIG_SEGV);
}

// Puts the registers a signal interrupted where its handler can see them, and starts it.
bool Linux::deliver(Task& t) {
    for (int s = 1; s <= 64; s++) {
        const u64 bit = u64(1) << (s - 1);
        if (!(t.pending & bit) || ((t.mask & bit) && s != static_cast<int>(SIG_KILL))) continue;
        t.pending &= ~bit;
        Action& a = t.actions->a[s];
        if (s == static_cast<int>(SIG_KILL) || a.handler == 0) {
            if (s == 17 || s == 18 || s == 23 || s == 28 || (s >= 19 && s <= 22)) continue;
            if (s != static_cast<int>(SIG_KILL) && s != 15 && s < 32) m_.failed(t.name + " stopped itself (signal " + std::to_string(s) + ")");
            exit(t, s);
            return false;
        }
        if (a.handler == 1) continue;
        if (t.blocked) { t.r[0] = static_cast<u32>(E_INTR); t.r[15] += t.cpsr & 0x20 ? 2 : 4; t.blocked = false; t.deadline = 0; t.done = 0; }
        const u64 old = t.restoreMask ? t.oldMask : t.mask;
        t.restoreMask = false;
        on_ = &t;
        const bool rt = a.flags & 4;
        u32 c[21] = {14, 0, static_cast<u32>(old)};
        for (int i = 0; i < 16; i++) c[3 + i] = t.r[i];
        c[19] = t.cpsr;
        const u32 size = rt ? 256 : 96, sp = (t.r[13] - size) & ~7u;
        std::vector<u32> f(size / 4);
        u32 ret;
        if (rt) { // siginfo, then a ucontext
            const u32 info = sp + 8, uc = info + 128;
            f[0] = info; f[1] = uc; f[2] = static_cast<u32>(s);
            std::copy(c, c + 21, f.begin() + 34 + 5);
            f[60] = static_cast<u32>(old); f[61] = static_cast<u32>(old >> 32);
            f[62] = 0xEF9000AD;
            ret = sp + 248;
            t.r[1] = info; t.r[2] = uc;
        } else {
            std::copy(c, c + 21, f.begin());
            f[21] = static_cast<u32>(old >> 32);
            f[22] = 0xEF900077;
            ret = sp + 88;
        }
        const bool ok = put(sp, f.data(), size);
        on_ = nullptr;
        if (!ok) { exit(t, static_cast<int>(SIG_SEGV)); return false; }
        t.r[0] = static_cast<u32>(s);
        t.r[13] = sp;
        t.r[14] = a.flags & 0x04000000 ? a.restorer : ret;
        t.r[15] = a.handler & ~1u;
        t.cpsr = (t.cpsr & ~0x20u) | (a.handler & 1 ? 0x20 : 0);
            t.mask = old | a.mask | (a.flags & 0x40000000 ? 0 : bit);
        if (a.flags & 0x80000000) a.handler = 0;
        return true;
    }
    return true;
}

void Linux::signalReturn(bool rt) {
    const u32 sp = m_.cpu().reg(13), at = rt ? sp + 34 * 4 + 20 : sp;
    u32 c[21], high = 0;
    if (!get(at, c, sizeof c)) { exit(*on_, static_cast<int>(SIG_SEGV)); return; }
    high = get32(rt ? sp + 244 : sp + 84);
    on_->mask = static_cast<u64>(high) << 32 | c[2];
    for (int i = 0; i < 16; i++) m_.cpu().setReg(i, c[3 + i]);
    m_.cpu().setCpsr((c[19] & 0xF0000020) | 0x10);
    m_.cpu().stop();
}

// ---------------------------------------------------------------- taking turns

s32 Linux::block(Time until) {
    on_->blocked = true;
    on_->wake = until;
    return AGAIN;
}

// Linux 2.4 wakes sleepers on its clock's ticks, 100 a second, and adds one so as never to be
// early. Programs were paced around that.
Linux::Time Linux::sleepUntil(Time length) const {
    constexpr Time TICK = 10000 * US;
    if (length > Time(1) << 62) return ~Time(0);
    return (m_.now() / TICK + (length + TICK - 1) / TICK + 1) * TICK;
}

bool Linux::schedule(Time& until) {
    if (!terminals_.empty()) clearTerminals();
    // Nobody waits for these any more.
    std::erase_if(tasks_, [&](const auto& t) { return t->zombie && t->parent == 1 && t->pid != main_; });
    for (size_t i = 0; i < tasks_.size(); i++) { // shells first: what they start is then ready to go
        Task& t = *tasks_[i];
        if (t.shell && !t.zombie && (!t.blocked || t.wake <= m_.now() || t.pending)) runShell(t);
    }
    if (Task* t = task(main_); t && t->zombie) { // the program is over: so is anything it left running
        for (auto& x : tasks_) if (!x->zombie) { x->parent = 1; exit(*x, 9); }
        tasks_.clear();
        menuDue_ = !menu_.empty() && !inMenu_;
    }
    const Time now = m_.now();
    Time soonest = ~Time(0);
    Task* go = nullptr;
    size_t ready = 0;
    for (size_t i = 0; i < tasks_.size(); i++) {
        const size_t k = (turn_ + 1 + i) % tasks_.size();
        Task& t = *tasks_[k];
        if (t.zombie) continue;
        if (t.shell) { soonest = std::min(soonest, std::max(t.wake, now + 1)); continue; }
        if ((t.pending & ~t.mask) || (t.pending >> (SIG_KILL - 1) & 1)) { if (!deliver(t)) { until = now + 1; return false; } }
        if (t.blocked && t.wake > now) { soonest = std::min(soonest, t.wake); continue; }
        ready++;
        if (!go) { go = &t; turn_ = k; }
    }
    if (!go) { until = std::max(now + 1, std::min(until, soonest)); return false; }
    if (ready > 1) until = std::min(until, now + 5000 * US);
    until = std::min(until, std::max(soonest, now + 1));
    on_ = go;
    go->blocked = false;
    Arm9& c = m_.cpu();
    c.setCpsr(go->cpsr);
    for (int i = 0; i < 16; i++) c.setReg(i, go->r[i]);
    if (mapped_ != go->mem.get()) { mapped_ = go->mem.get(); c.setPageTables(mapped_->table); }
    return true;
}

void Linux::stopped() {
    if (!on_) return;
    for (int i = 0; i < 16; i++) on_->r[i] = m_.cpu().reg(i);
    on_->cpsr = m_.cpu().cpsr();
    on_ = nullptr;
}

// ---------------------------------------------------------------- system calls

bool Linux::call(u32 number) {
    if (!on_) return false;
    Arm9& c = m_.cpu();
    eabi_ = number < 0x900000;
    u32 n = eabi_ ? c.reg(7) : number - 0x900000;
    if (!eabi_ && n >= 0xF0000) n = n - 0xF0000 + 1000;
    else if (eabi_ && n >= 0xF0000) n = n - 0xF0000 + 1000;
    c.spend(150); // the kernel's own work, roughly
    if (n == 119 || n == 173) { signalReturn(n == 173); return true; }
    u32 a[7];
    for (int i = 0; i < 7; i++) a[i] = c.reg(i);
    const s32 r = system(n, a);
    if (!on_) return true;
    if (r == AGAIN) { c.setReg(15, c.current()); c.stop(); return true; }
    on_->deadline = 0;
    on_->done = 0;
    c.setReg(0, static_cast<u32>(r));
    return true;
}

s32 Linux::system(u32 n, u32* a) {
    auto open = [&](u32 fd) { return file(static_cast<int>(fd)); };
    auto elapsed = [&] { return m_.now() / US; }; // microseconds
    switch (n) {
        case 1: exit(*on_, static_cast<int>(a[0] & 0xFF) << 8); return 0;
        case 248: return E_NOSYS; // came after 2.4: a thread that ends tries this first, meaning only itself
        case 2: case 190: return clone(SIG_CHLD, 0);
        case 120: return clone(a[0], a[1]);
        case 3: { const auto f = open(a[0]); return f ? readFile(*f, a[1], a[2]) : E_BADF; }
        case 4: { const auto f = open(a[0]); return f ? writeFile(*f, a[1], a[2]) : E_BADF; }
        case 5: {
            const s32 fd = openFile(string(a[0]), a[1]);
            if (fd >= 0) if (const auto f = open(static_cast<u32>(fd)); f->node->kind == Node::DSP) { f->at = u64(16384) << 8; m_.playUntilNow(); m_.sound.rate = 8000; }
            return fd;
        }
        case 8: return openFile(string(a[0]), 0x241);
        case 6: return on_->files->erase(static_cast<int>(a[0])) ? (wakeAll(), 0) : E_BADF;
        case 7: case 114: return wait(static_cast<s32>(a[0]), a[1], a[2]);
        case 10: case 40: {
            NodePtr dir; std::string last;
            const NodePtr f = lookup(*on_->cwd, string(a[0]), false, &dir, &last);
            if (!f || last.empty()) return E_NOENT;
            if (n == 10 && f->kind == Node::DIR) return E_ISDIR;
            if (n == 40 && f->kind != Node::DIR) return E_NOTDIR;
            if (!f->children.empty()) return E_NOTEMPTY;
            std::erase_if(dir->children, [&](const auto& c) { return c.second == f; });
            return 0;
        }
        case 11: {
            const std::string path = string(a[0]);
            std::vector<std::string> args, env;
            for (u32 p = a[1], s; p && (s = get32(p)) && args.size() < 512; p += 4) args.push_back(string(s));
            for (u32 p = a[2], s; p && (s = get32(p)) && env.size() < 512; p += 4) env.push_back(string(s));
            if (path.find("gp2xmenu") != std::string::npos) { // back to the menu: finished
                backToMenu();
                return 0;
            }
            if (!lookup(*on_->cwd, path) && !isShell(path) && !isCommand(path)) return E_NOENT;
            Task& t = *on_;
            if (!exec(t, path, args, env)) return E_NOEXEC;
            on_ = nullptr; // its registers are the new program's
            m_.cpu().stop();
            return 0;
        }
        case 12: {
            const std::string p = string(a[0]);
            const NodePtr d = lookup(*on_->cwd, p);
            return !d ? E_NOENT : enter(*on_, p) ? 0 : E_NOTDIR;
        }
        case 13: { const u32 t = static_cast<u32>(epoch_ + static_cast<s64>(elapsed() / 1000000)); if (a[0]) put32(a[0], t); return static_cast<s32>(t); }
        case 19: case 140: {
            const auto f = open(a[0]);
            if (!f) return E_BADF;
            if (f->pipe || f->tty || f->node->kind == Node::DSP || f->node->kind == Node::TTY) return E_SPIPE;
            const s64 off = n == 19 ? static_cast<s32>(a[1]) : static_cast<s64>(static_cast<u64>(a[1]) << 32 | a[2]);
            const u32 whence = n == 19 ? a[2] : a[4];
            const s64 to = off + (whence == 1 ? static_cast<s64>(f->at) : whence == 2 ? static_cast<s64>(f->node->length()) : 0);
            if (to < 0) return E_INVAL;
            f->at = static_cast<u64>(to);
            if (n == 19) return static_cast<s32>(to);
            return put(a[3], &f->at, 8) ? 0 : E_FAULT;
        }
        case 20: case 224: return on_->pid;
        case 64: return on_->parent;
        case 65: case 57: case 147: case 132: return on_->pid == 0 ? 0 : 100;
        case 66: on_->tty = nullptr; return on_->pid;
        case 24: case 47: case 49: case 50: case 199: case 200: case 201: case 202: case 23: case 46: return 0;
        case 33: return lookup(*on_->cwd, string(a[0])) ? 0 : E_NOENT;
        case 34: case 36: case 118: case 144: case 148: case 143: case 97: case 96: case 15: case 94: case 30: case 21: case 22: case 52: case 212: case 207: case 182: case 70: case 71: case 164: case 170: case 203: case 204: case 208: case 210: return 0; // whose it is: all root's
        case 37: return kill(static_cast<int>(a[0]), static_cast<int>(a[1]));
        case 38: {
            NodePtr from, to; std::string x, y;
            const NodePtr f = lookup(*on_->cwd, string(a[0]), false, &from, &x);
            lookup(*on_->cwd, string(a[1]), false, &to, &y);
            if (!f || !to) return E_NOENT;
            std::erase_if(from->children, [&](const auto& c) { return c.second == f; });
            std::erase_if(to->children, [&](const auto& c) { return lower(c.first) == lower(y); });
            f->name = y;
            f->bytes();
            f->changed = true;
            to->children[y] = f;
            return 0;
        }
        case 39: {
            NodePtr dir; std::string last;
            if (lookup(*on_->cwd, string(a[0]), true, &dir, &last)) return E_EXIST;
            if (!dir || dir->kind != Node::DIR) return E_NOENT;
            dir->children[last] = newNode(Node::DIR, last);
            return 0;
        }
        case 41: { const auto f = open(a[0]); return f ? addFd(f) : E_BADF; }
        case 63: { const auto f = open(a[0]); if (!f) return E_BADF; (*on_->files)[static_cast<int>(a[1])] = f; return static_cast<s32>(a[1]); }
        case 42: {
            auto p = std::make_shared<Pipe>();
            u32 fds[2];
            for (int i = 0; i < 2; i++) {
                auto o = std::make_shared<Open>();
                o->pipe = p;
                o->writeEnd = i;
                (i ? p->writers : p->readers)++;
                fds[i] = static_cast<u32>(addFd(o));
            }
            return put(a[0], fds, 8) ? 0 : E_FAULT;
        }
        case 43: { const u32 t[4] = {static_cast<u32>(elapsed() / 10000), 0, 0, 0}; if (a[0]) put(a[0], t, 16); return static_cast<s32>(t[0]); }
        case 45: {
            Memory& m = *on_->mem;
            if (a[0] < m.brkStart) return static_cast<s32>(m.brk);
            const u32 old = (m.brk + PAGE - 1) & ~(PAGE - 1), want = (a[0] + PAGE - 1) & ~(PAGE - 1);
            if (want < old) unmap(m, want, old);
            else if (want > old) {
                if (want > 0x40000000 || (want - old) / PAGE > frames_.size()) return static_cast<s32>(m.brk);
                for (const auto& [s, r] : m.areas) if (s < want && r.end > old) return static_cast<s32>(m.brk);
                auto it = m.areas.lower_bound(old);
                if (it != m.areas.begin() && std::prev(it)->second.end == old && !std::prev(it)->second.file && std::prev(it)->second.prot == 7) std::prev(it)->second.end = want;
                else m.areas[old] = Area{old, want, 7, nullptr, 0, false, 0};
            }
            m.brk = a[0];
            return static_cast<s32>(m.brk);
        }
        case 54: { const auto f = open(a[0]); return f ? control(*f, a[1], a[2]) : E_BADF; }
        case 55: case 221: {
            const auto f = open(a[0]);
            if (!f) return E_BADF;
            switch (a[1]) {
                case 0: return addFd(f, static_cast<int>(a[2]));
                case 3: return static_cast<s32>(f->flags);
                case 4: f->flags = (f->flags & 0x3FF) | (a[2] & ~0x3FFu); return 0;
                default: return 0;
            }
        }
        case 60: return 022;
        case 67: case 174: {
            if (!a[0] || a[0] > 64) return E_INVAL;
            Action& x = on_->actions->a[a[0]];
            const Action old = x;
            u32 b[5] = {};
            if (a[1]) {
                if (!get(a[1], b, n == 67 ? 16 : 20)) return E_FAULT;
                // handler, mask, flags, restorer; the newer call has the mask at the end
                if (n == 67) x = {b[0], b[2], b[3], b[1]}; else x = {b[0], b[1], b[2], static_cast<u64>(b[4]) << 32 | b[3]};
            }
            if (a[2]) {
                const u32 o67[4] = {old.handler, static_cast<u32>(old.mask), old.flags, old.restorer};
                const u32 o174[5] = {old.handler, old.flags, old.restorer, static_cast<u32>(old.mask), static_cast<u32>(old.mask >> 32)};
                if (!(n == 67 ? put(a[2], o67, 16) : put(a[2], o174, 20))) return E_FAULT;
            }
            return 0;
        }
        case 126: case 175: {
            u64 v = 0;
            const size_t k = n == 126 ? 4 : 8;
            const u64 old = on_->mask;
            if (a[1]) {
                if (!get(a[1], &v, k)) return E_FAULT;
                if (a[0] == 0) on_->mask |= v; else if (a[0] == 1) on_->mask &= ~v; else if (a[0] == 2) on_->mask = n == 126 ? (old & ~u64(0xFFFFFFFF)) | v : v; else return E_INVAL;
                on_->mask &= ~(u64(1) << 8 | u64(1) << 18);
                m_.cpu().stop();
            }
            return !a[2] || put(a[2], &old, k) ? 0 : E_FAULT;
        }
        case 73: case 176: { const u64 p = on_->pending & on_->mask; return put(a[0], &p, n == 73 ? 4 : 8) ? 0 : E_FAULT; }
        case 72: case 179: {
            u64 v = 0;
            if (n == 72) v = a[2]; else if (!get(a[0], &v, 8)) return E_FAULT;
            if (!on_->restoreMask) { on_->oldMask = on_->mask; on_->restoreMask = true; on_->mask = v; }
            return block();
        }
        case 29: return block(); // pause
        case 78: {
            const u64 t = elapsed();
            const u32 tv[2] = {static_cast<u32>(epoch_ + static_cast<s64>(t / 1000000)), static_cast<u32>(t % 1000000)}, zone[2] = {0, 0};
            if (a[0] && !put(a[0], tv, 8)) return E_FAULT;
            return !a[1] || put(a[1], zone, 8) ? 0 : E_FAULT;
        }
        case 265: case 263: { const u64 t = elapsed(); const u32 v[2] = {static_cast<u32>(t / 1000000), static_cast<u32>(t % 1000000 * 1000)}; return put(a[1], v, 8) ? 0 : E_FAULT; }
        case 85: {
            const std::string p = string(a[0]);
            std::string t;
            if (p == "/proc/self/exe") t = on_->name[0] == '/' ? on_->name : *on_->cwd + "/" + on_->name;
            else if (p == "/proc/self/cwd") t = *on_->cwd;
            else if (p.rfind("/proc/self/fd/", 0) == 0) { const auto f = file(std::atoi(p.c_str() + 14)); if (!f) return E_NOENT; t = f->tty && !f->writeEnd ? "/dev/pts/" + std::to_string(f->tty->number) : f->path; }
            else { const NodePtr l = lookup(*on_->cwd, p, false); if (!l) return E_NOENT; if (l->kind != Node::LINK) return E_INVAL; t = l->target; }
            const u32 k = std::min(a[2], static_cast<u32>(t.size()));
            return put(a[1], t.data(), k) ? static_cast<s32>(k) : E_FAULT;
        }
        case 90: case 192: {
            u32 v[6];
            if (n == 90) { if (!get(a[0], v, 24)) return E_FAULT; } else { std::copy(a, a + 6, v); v[5] *= PAGE; }
            NodePtr f;
            if (!(v[3] & 0x20)) { const auto o = open(v[4]); if (!o || o->pipe) return E_BADF; f = o->node; }
            return static_cast<s32>(map(*on_->mem, v[0], v[1], v[2], v[3], f, v[5]));
        }
        case 91: unmap(*on_->mem, a[0], (a[0] + a[1] + PAGE - 1) & ~(PAGE - 1)); return 0;
        case 125: {
            Memory& m = *on_->mem;
            const u32 s = a[0], e = (a[0] + a[1] + PAGE - 1) & ~(PAGE - 1);
            std::vector<Area> parts;
            for (auto it = m.areas.begin(); it != m.areas.end();) {
                const Area r = it->second;
                if (r.end <= s || r.start >= e) { ++it; continue; }
                it = m.areas.erase(it);
                auto cut = [&](u32 from, u32 to, u32 prot) { if (from < to) { Area x = r; x.start = from; x.end = to; x.prot = prot; x.offset += from - r.start; x.base += from - r.start; parts.push_back(x); } };
                cut(r.start, std::max(r.start, s), r.prot);
                cut(std::max(r.start, s), std::min(r.end, e), a[2] & 7);
                cut(std::min(r.end, e), r.end, r.prot);
            }
            if (parts.empty()) return E_NOMEM;
            for (const Area& p : parts) m.areas[p.start] = p;
            for (u32 p = s; p < e; p += PAGE) if (u32* x = entry(m, p, false); x && (*x & 3)) *x = (*x & ~0xFF0u) | (a[2] & 2 ? 0xFF0 : a[2] & 5 ? 0xAA0 : 0x550);
            m_.cpu().flushTlb();
            return 0;
        }
        case 163: { // mremap
            Memory& m = *on_->mem;
            const u32 was = (a[1] + PAGE - 1) & ~(PAGE - 1), now = (a[2] + PAGE - 1) & ~(PAGE - 1);
            if (now <= was) { if (now < was) unmap(m, a[0] + now, a[0] + was); return static_cast<s32>(a[0]); }
            auto it = m.areas.upper_bound(a[0]);
            if (it == m.areas.begin() || std::prev(it)->second.end < a[0] + was) return E_FAULT;
            const Area r = std::prev(it)->second;
            if (r.end == a[0] + was && (it == m.areas.end() || it->first >= a[0] + now) && a[0] + now < STACK_TOP - MAX_STACK) { std::prev(it)->second.end = a[0] + now; return static_cast<s32>(a[0]); }
            if (!(a[3] & 1)) return E_NOMEM;
            const u32 to = freeSpace(m, now);
            if (!to) return E_NOMEM;
            Area x = r;
            x.start = to; x.end = to + now; x.offset += a[0] - r.start; x.base += a[0] - r.start;
            m.areas[to] = x;
            for (u32 p = 0; p < was; p += PAGE) if (u32* e = entry(m, a[0] + p, false); e && *e) { const u32 v = *e; if (u32* d = entry(m, to + p, true)) { *d = v; *entry(m, a[0] + p, false) = 0; } }
            unmap(m, a[0], a[0] + was);
            return static_cast<s32>(to);
        }
        case 92: case 193: case 93: case 194: {
            NodePtr f;
            if (n == 92 || n == 193) f = lookup(*on_->cwd, string(a[0])); else if (const auto o = open(a[0]); o && !o->pipe) f = o->node;
            if (!f) return E_NOENT;
            const u32 size = n >= 193 && eabi_ ? a[2] : a[1];
            if (f->kind != Node::FILE || size > 256u << 20) return E_INVAL;
            f->toWrite().resize(size);
            return 0;
        }
        case 99: case 100: case 266: { u32 b[16] = {n != 100 && string(a[0]).rfind("/dev/pts", 0) == 0 ? 0x1CD1u : 0x4D44u, 4096, 65536, 32768, 32768, 0, 0, 0, 0, 255}; return put(a[n == 266 ? 2 : 1], b, 64) ? 0 : E_FAULT; }
        case 106: case 107: case 195: case 196: {
            const NodePtr f = lookup(*on_->cwd, string(a[0]), n == 106 || n == 195);
            return f ? stat(*f, a[1], n >= 195) : E_NOENT;
        }
        case 108: case 197: {
            const auto f = open(a[0]);
            if (!f) return E_BADF;
            static const Node pipe = [] { Node p; p.kind = Node::OTHER; return p; }();
            return stat(f->pipe ? pipe : *f->node, a[1], n == 197);
        }
        case 116: { const u32 b[16] = {static_cast<u32>(elapsed() / 1000000), 0, 0, 0, 31u << 20, static_cast<u32>(frames_.size()) * PAGE, 0, 0, 0, 0, static_cast<u32>(tasks_.size()), 0, 0, 1}; return put(a[0], b, 64) ? 0 : E_FAULT; }
        case 122: {
            char b[6 * 65] = {};
            const char* const s[] = {"Linux", "gp2x", "2.4.25", "#1", "armv4tl", ""};
            for (int i = 0; i < 6; i++) std::strncpy(b + i * 65, s[i], 64);
            return put(a[0], b, sizeof b) ? 0 : E_FAULT;
        }
        case 141: case 217: { const auto f = open(a[0]); return f ? list(*f, a[1], a[2], n == 217) : E_BADF; }
        case 142: return select(a[0], a[1], a[2], a[3], a[4]);
        case 82: { u32 v[5]; return get(a[0], v, 20) ? select(v[0], v[1], v[2], v[3], v[4]) : E_FAULT; }
        case 168: return poll(a[0], a[1], static_cast<s32>(a[2]));
        case 145: case 146: {
            const auto f = open(a[0]);
            if (!f) return E_BADF;
            s32 total = 0;
            for (u32 i = 0; i < std::min(a[2], 1024u); i++) {
                const u32 base = get32(a[1] + i * 8), len = get32(a[1] + i * 8 + 4);
                if (!len) continue;
                if (f->node && f->node->kind == Node::DSP) on_->done = 0;
                const s32 k = n == 145 ? readFile(*f, base, len) : writeFile(*f, base, len);
                if (k == AGAIN && total) { on_->blocked = false; return total; }
                if (k < 0) return total ? total : k;
                total += k;
                if (static_cast<u32>(k) < len) break;
            }
            return total;
        }
        case 149: return E_NOSYS; // sysctl: the C library copes
        case 154: case 156: return 0;
        case 155: return put32(a[1], 0) ? 0 : E_FAULT;
        case 157: return 0;
        case 159: case 160: return n == 159 ? 99 : 1;
        case 158: on_->wake = 0; m_.cpu().spend(1500); m_.cpu().stop(); return 0; // it isn't quick, and programs that wait do it over and over
        case 162: {
            const u32 s = std::min(get32(a[0]), 1000000u), ns = get32(a[0] + 4);
            if (!s && !ns) return 0;
            if (!on_->deadline) on_->deadline = sleepUntil(s * Gp2x::SECOND + ns * 1000ull);
            if (m_.now() >= on_->deadline) { if (a[1]) { const u32 z[2] = {0, 0}; put(a[1], z, 8); } return 0; }
            return block(on_->deadline);
        }
        case 75: case 76: case 191: { const u32 inf = 0x7FFFFFFF, v[2] = {a[0] == 3 ? MAX_STACK : a[0] == 7 ? 1024 : inf, a[0] == 3 ? MAX_STACK : a[0] == 7 ? 1024 : inf}; if (n != 75) return put(a[1], v, 8) ? 0 : E_FAULT; return 0; }
        case 77: { const u32 b[18] = {static_cast<u32>(elapsed() / 1000000), static_cast<u32>(elapsed() % 1000000)}; return put(a[1], b, 72) ? 0 : E_FAULT; }
        case 104: case 105: { const u32 z[4] = {}; if (n == 104 && a[2]) put(a[2], z, 16); if (n == 105) put(a[1], z, 16); return 0; } // setitimer: see below
        case 27: return 0;
        case 172: return 0;
        case 180: case 181: {
            const auto f = open(a[0]);
            if (!f || f->pipe) return E_BADF;
            const u64 keep = f->at;
            f->at = eabi_ ? a[4] : a[3];
            const s32 r = n == 180 ? readFile(*f, a[1], a[2]) : writeFile(*f, a[1], a[2]);
            f->at = keep;
            return r;
        }
        case 183: { const std::string& c = *on_->cwd; if (a[1] < c.size() + 1) return E_RANGE; return put(a[0], c.c_str(), c.size() + 1) ? static_cast<s32>(c.size() + 1) : E_FAULT; }
        case 1002: return 0; // flush the caches: memory here is always up to date
        case 102: return -97; // no network
        case 134: case 135: case 128: case 129: return E_NOSYS;
        default:
            if (!unknown_[n]) { unknown_[n] = true; m_.note(on_->name + ": unknown system call " + std::to_string(n)); }
            return E_NOSYS;
    }
}

} // namespace gpem
