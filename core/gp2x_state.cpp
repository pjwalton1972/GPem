// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The GP2X's save states. A state may be damaged, or come from anyone: nothing in it is trusted.
#include "gp2x.h"
#include "state.h"
#include <cmath>
#include <set>

namespace gpem {

// ---------------------------------------------------------------- Linux

static constexpr u32 NONE = ~0u;

// Things that several others share are written once, and then known by number.
template <class T> struct Pool {
    std::vector<T*> all;
    u32 of(T* p) {
        if (!p) return NONE;
        const auto it = std::find(all.begin(), all.end(), p);
        if (it != all.end()) return static_cast<u32>(it - all.begin());
        all.push_back(p);
        return static_cast<u32>(all.size() - 1);
    }
};

static void words(StateWriter& s, const std::vector<std::string>& v) { s(static_cast<u32>(v.size())); for (const std::string& t : v) s.list(t); }
static void words(StateReader& s, std::vector<std::string>& v) { for (u32 i = s.count(1 << 20); i-- && s.ok();) s.list(v.emplace_back()); }

void Linux::save(StateWriter& s) {
    s(inodes_); s(main_); s(nextPid_); s(epoch_); s(mixer_); s(seed_); s(eabi_); s(static_cast<u64>(turn_));
    s.list(menu_); s(inMenu_); s(launched_);
    s.list(frames_);
    s.list(tableSlots_);
    s(static_cast<u32>(unknown_.size()));
    for (const auto& [n, b] : unknown_) { s(n); s(b); }

    // Files: those in folders, and those that are only still open or mapped
    std::map<const Node*, u32> number;
    std::vector<Node*> nodes;
    const std::function<void(Node*)> note = [&](Node* n) {
        if (!n || !number.emplace(n, static_cast<u32>(nodes.size())).second) return;
        nodes.push_back(n);
        for (const auto& [name, c] : n->children) note(c.get());
    };
    note(root_.get());
    Pool<Memory> memories;
    Pool<Files> files;
    Pool<std::string> folders;
    Pool<Actions> actions;
    Pool<Open> opens;
    Pool<Pipe> pipes;
    for (const auto& t : tasks_) { memories.of(t->mem.get()); files.of(t->files.get()); folders.of(t->cwd.get()); actions.of(t->actions.get()); }
    for (Files* f : files.all) for (const auto& [fd, o] : *f) opens.of(o.get());
    for (Open* o : opens.all) { note(o->node.get()); pipes.of(o->pipe.get()); }
    Pool<Terminal> ttys;
    for (const auto& y : terminals_) ttys.of(y.get());
    for (Memory* m : memories.all) for (const auto& [at, a] : m->areas) note(a.file.get());

    s(static_cast<u32>(nodes.size()));
    for (Node* n : nodes) {
        s(n->kind); s(n->inode); s(n->time); s(n->changed); s(n->mounted);
        s.list(n->name); s.list(n->target);
        s.list(n->origin);
        if (!n->origin.empty()) s(static_cast<u64>(originals_.at(n->origin).size));
        else s.list(n->bytes());
        s(static_cast<u32>(n->children.size()));
        for (const auto& [name, c] : n->children) { s.list(name); s(number.at(c.get())); }
    }
    s(static_cast<u32>(pipes.all.size()));
    for (Pipe* p : pipes.all) s.list(p->data);
    s(static_cast<u32>(ttys.all.size()));
    for (Terminal* y : ttys.all) { s(y->number); s.list(y->in); s.list(y->out); s.list(y->line); s(y->iflag); s(y->oflag); s(y->cflag); s(y->lflag); s(y->cc); s(y->size); s(y->ended); s(y->used); s(y->asking); }
    s(static_cast<u32>(opens.all.size()));
    for (Open* o : opens.all) {
        s(o->node ? number.at(o->node.get()) : NONE); s(pipes.of(o->pipe.get())); s(ttys.of(o->tty.get()));
        s(o->writeEnd); s(o->flags); s(o->at); s.list(o->path);
    }
    s(static_cast<u32>(files.all.size()));
    for (Files* f : files.all) { s(static_cast<u32>(f->size())); for (const auto& [fd, o] : *f) { s(fd); s(opens.of(o.get())); } }
    s(static_cast<u32>(folders.all.size()));
    for (std::string* f : folders.all) s.list(*f);
    s(static_cast<u32>(actions.all.size()));
    for (Actions* a : actions.all) for (const Action& x : a->a) { s(x.handler); s(x.flags); s(x.restorer); s(x.mask); }
    s(static_cast<u32>(memories.all.size()));
    for (Memory* m : memories.all) {
        s(m->table); s(m->brkStart); s(m->brk);
        s.list(m->tables);
        s(static_cast<u32>(m->areas.size()));
        for (const auto& [at, a] : m->areas) { s(a.start); s(a.end); s(a.prot); s(a.file ? number.at(a.file.get()) : NONE); s(a.offset); s(a.physical); s(a.base); }
    }
    s(static_cast<u32>(tasks_.size()));
    for (const auto& t : tasks_) {
        s(t->pid); s(t->parent); s(t->group); s(t->exitSignal); s(t->status); s(t->zombie); s(t->blocked); s(t->fpUsed);
        s(t->wake); s(t->deadline); s(t->done); s(t->r); s(t->cpsr);
        s(memories.of(t->mem.get())); s(files.of(t->files.get())); s(folders.of(t->cwd.get())); s(actions.of(t->actions.get()));
        s(t->pending); s(t->mask); s(t->oldMask); s(t->restoreMask); s(t->f); s(t->fpsr); s.list(t->name);
        s(ttys.of(t->tty.get()));
        s(static_cast<bool>(t->shell));
        if (const Shell* x = t->shell.get()) {
            s(x->interactive); s(x->asking); s.list(x->line); s.list(x->more); s.list(x->key); s(static_cast<u32>(x->cursor)); s(static_cast<u32>(x->recalled)); words(s, x->history);
            s.list(x->text); words(s, x->args); words(s, x->env);
            s(static_cast<u32>(std::min(x->at, x->tokens.size()))); s(x->status); s(x->child); s(x->negate);
            s(static_cast<u32>(x->loops.size()));
            for (const Shell::Loop& l : x->loops) { s(l.at); s(l.next); s(l.until); s.list(l.name); words(s, l.words); }
        }
    }
}

// A true or false, which mustn't be read as anything else.
static void flag(StateReader& s, bool& b) { const u8 v = s.get<u8>(); s.must(v < 2); b = v == 1; }

Linux::Restored Linux::restore(StateReader& s, int version) {
    constexpr u32 PAGE = 4096, POOL_START = 0x00100000, POOL_END = 0x02000000, TABLES = 0x00010000;
    Linux n(m_); // it's all put together here first
    const auto pages = [&](const std::vector<u32>& v, u32 from, u32 to, u32 size) {
        std::set<u32> seen;
        for (u32 a : v) if (!s.must(a >= from && a < to && !(a % size) && seen.insert(a).second)) return;
    };
    s(n.inodes_); s(n.main_); s(n.nextPid_); s(n.epoch_); s(n.mixer_); s(n.seed_); flag(s, n.eabi_);
    n.turn_ = static_cast<size_t>(s.get<u64>() % 1024);
    if (version >= 3) { s.list(n.menu_); flag(s, n.inMenu_); s(n.launched_); } // versions before the menu
    s.list(n.frames_);
    pages(n.frames_, POOL_START, POOL_END, PAGE);
    s.list(n.tableSlots_);
    pages(n.tableSlots_, TABLES, POOL_START, 0x4000);
    s.must(n.epoch_ > -(s64(1) << 40) && n.epoch_ < s64(1) << 40);
    for (u32 i = s.count(100000); i-- && s.ok();) { const u32 k = s.get<u32>(); flag(s, n.unknown_[k]); }

    bool other = false; // the files aren't the ones it was saved with
    std::vector<NodePtr> nodes(s.count(1 << 20));
    std::vector<std::vector<std::pair<std::string, u32>>> inside(nodes.size());
    for (size_t i = 0; i < nodes.size() && s.ok(); i++) {
        auto x = std::make_shared<Node>();
        nodes[i] = x;
        s(x->kind); s(x->inode); s(x->time); flag(s, x->changed); flag(s, x->mounted);
        s.must(x->kind <= Node::PTS);
        s.list(x->name); s.list(x->target);
        s.list(x->origin);
        if (!x->origin.empty()) {
            const u64 size = s.get<u64>();
            const auto it = originals_.find(x->origin);
            if (it == originals_.end() || it->second.size != size) { other = true; x->origin.clear(); }
            else { x->size = it->second.size; x->load = it->second.load; x->part = it->second.part; }
        } else s.list(x->data);
        for (u32 k = s.count(1 << 20); k-- && s.ok();) { std::string name; s.list(name); inside[i].push_back({name, s.get<u32>()}); }
    }
    // Every folder is in one other at most, and what's in it comes later: so there can be no circles.
    std::vector<bool> placed(nodes.size());
    for (size_t i = 0; i < nodes.size() && s.ok(); i++) for (const auto& [name, k] : inside[i]) {
        if (!s.must(nodes[i]->kind == Node::DIR && k > i && k < nodes.size() && !placed[k])) break;
        placed[k] = true;
        nodes[i]->children[name] = nodes[k];
    }
    if (!s.must(!nodes.empty() && nodes[0] && nodes[0]->kind == Node::DIR)) return Restored::BAD;
    n.root_ = nodes[0];
    { // what every start expects to find
        const auto lib = n.root_->children.find("lib");
        const NodePtr dev = n.find("/dev/tty");
        if (!s.must(lib != n.root_->children.end() && dev)) return Restored::BAD;
    }

    const auto pick = [&](auto& from, bool must) -> typename std::decay_t<decltype(from)>::value_type {
        const u32 k = s.get<u32>();
        if (k == NONE) { s.must(!must); return nullptr; }
        return s.must(k < from.size()) ? from[k] : nullptr;
    };
    std::vector<std::shared_ptr<Pipe>> pipes(s.count(1 << 16));
    for (auto& p : pipes) { p = std::make_shared<Pipe>(); s.list(p->data); }
    std::vector<std::shared_ptr<Terminal>> ttys(version >= 4 ? s.count(64) : 0);
    for (auto& y : ttys) {
        y = std::make_shared<Terminal>();
        s(y->number); s.list(y->in); s.list(y->out); s.list(y->line); s(y->iflag); s(y->oflag); s(y->cflag); s(y->lflag); s(y->cc); s(y->size); flag(s, y->ended); flag(s, y->used); flag(s, y->asking);
        s.must(y->number >= 0 && y->number < 64);
    }
    n.terminals_ = ttys;
    std::vector<std::shared_ptr<Open>> opens(s.count(1 << 16));
    for (auto& o : opens) {
        o = std::make_shared<Open>();
        o->node = pick(nodes, false);
        const auto pipe = pick(pipes, false);
        const auto tty = version >= 4 ? pick(ttys, false) : nullptr;
        flag(s, o->writeEnd); s(o->flags); s(o->at); s.list(o->path);
        if (!s.must((o->node || pipe) && !(pipe && tty) && o->at < u64(1) << 62)) break;
        if (pipe) { o->pipe = pipe; ++(o->writeEnd ? pipe->writers : pipe->readers); }
        if (tty) { o->tty = tty; ++(o->writeEnd ? tty->masters : tty->slaves); }
    }
    std::vector<std::shared_ptr<Files>> files(s.count(1 << 16));
    for (auto& f : files) {
        f = std::make_shared<Files>();
        for (u32 k = s.count(1 << 16); k-- && s.ok();) { const int fd = s.get<int>(); s.must(fd >= 0); (*f)[fd] = pick(opens, true); }
    }
    std::vector<std::shared_ptr<std::string>> folders(s.count(1 << 16));
    for (auto& f : folders) { f = std::make_shared<std::string>(); s.list(*f); }
    std::vector<std::shared_ptr<Actions>> actions(s.count(1 << 16));
    for (auto& a : actions) { a = std::make_shared<Actions>(); for (Action& x : a->a) { s(x.handler); s(x.flags); s(x.restorer); s(x.mask); } }
    std::vector<std::shared_ptr<Memory>> memories(s.count(256));
    std::vector<u32> slots, frames;
    for (auto& m : memories) {
        m = std::make_shared<Memory>();
        s(m->table); s(m->brkStart); s(m->brk);
        slots.push_back(m->table);
        s.list(m->tables);
        frames.insert(frames.end(), m->tables.begin(), m->tables.end());
        u64 end = 0;
        for (u32 k = s.count(1 << 16); k-- && s.ok();) {
            Area a{};
            s(a.start); s(a.end); s(a.prot);
            a.file = pick(nodes, false);
            s(a.offset); flag(s, a.physical); s(a.base);
            // In order, apart, and in whole pages
            s.must(a.start < a.end && a.start >= end && a.end <= 0xFFFFF000u && !((a.start | a.end | a.base) & (PAGE - 1)) && (!a.file || a.file->kind == Node::FILE));
            end = a.end;
            m->areas[a.start] = a;
        }
    }
    slots.insert(slots.end(), n.tableSlots_.begin(), n.tableSlots_.end());
    pages(slots, TABLES, POOL_START, 0x4000);
    frames.insert(frames.end(), n.frames_.begin(), n.frames_.end());
    pages(frames, POOL_START, POOL_END, PAGE);
    for (u32 k = s.count(256); k-- && s.ok();) {
        auto t = std::make_unique<Task>();
        s(t->pid); s(t->parent); s(t->group); s(t->exitSignal); s(t->status); flag(s, t->zombie); flag(s, t->blocked); flag(s, t->fpUsed);
        s(t->wake); s(t->deadline); s(t->done); s(t->r); s(t->cpsr);
        t->cpsr = (t->cpsr & 0xF0000020) | 0x10; // it's a program, and no more than that
        t->mem = pick(memories, false); t->files = pick(files, !t->zombie); t->cwd = pick(folders, !t->zombie); t->actions = pick(actions, !t->zombie);
        s(t->pending); s(t->mask); s(t->oldMask); flag(s, t->restoreMask); s(t->f); s(t->fpsr); s.list(t->name);
        if (version >= 4) t->tty = pick(ttys, false);
        bool shell = false;
        flag(s, shell);
        s.must(t->zombie || shell != !!t->mem);
        if (shell && s.ok()) {
            t->shell = std::make_shared<Shell>();
            Shell& x = *t->shell;
            if (version >= 4) {
                flag(s, x.interactive); flag(s, x.asking); s.list(x.line); s.list(x.more); s.list(x.key);
                x.cursor = s.get<u32>(); x.recalled = s.get<u32>(); words(s, x.history);
                s.must(x.cursor <= x.line.size() && x.history.size() <= 100 && x.recalled <= 101);
            }
            s.list(x.text); words(s, x.args); words(s, x.env);
            s.must(x.text.size() <= 1u << 20);
            if (s.ok()) x.read();
            x.at = s.get<u32>(); s(x.status); s(x.child); flag(s, x.negate);
            s.must(x.at <= x.tokens.size());
            for (u32 i = s.count(64); i-- && s.ok();) {
                Shell::Loop& l = x.loops.emplace_back();
                s(l.at); s(l.next); flag(s, l.until); s.list(l.name); words(s, l.words);
                s.must(l.at <= x.tokens.size());
            }
        }
        n.tasks_.push_back(std::move(t));
    }
    if (!s.must(!n.tasks_.empty())) return Restored::BAD;
    if (other) return Restored::OTHER_FILES;

    // What has been kept in the saves folder must be put back as it was, where it differs.
    forEachFile("/mnt/sd", [&](const std::string& path, Node& now) {
        if (!now.origin.empty()) return;
        if (const NodePtr was = n.find(path); was && was->kind == Node::FILE) was->changed = true;
    });
    n.forEachFile("/mnt/sd", [&](const std::string&, Node& x) { if (x.origin.empty() && !x.mounted) x.changed = true; });

    on_ = nullptr;
    mapped_ = nullptr;
    switch_ = false;
    root_ = n.root_;
    inodes_ = n.inodes_; main_ = n.main_; nextPid_ = n.nextPid_; epoch_ = n.epoch_; mixer_ = n.mixer_; seed_ = n.seed_; eabi_ = n.eabi_;
    menu_ = n.menu_; inMenu_ = n.inMenu_; launched_ = n.launched_; menuDue_ = false;
    missing_.clear();
    turn_ = n.turn_;
    frames_.swap(n.frames_); tableSlots_.swap(n.tableSlots_);
    unknown_.swap(n.unknown_); tasks_.swap(n.tasks_); terminals_.swap(n.terminals_);
    return Restored::YES;
}

// ---------------------------------------------------------------- the rest of the console

template <class S> void Gp2x::state(S& s, int version) {
    // Pages that Linux has free are cleared before use, so what's in them needn't be kept.
    std::vector<bool> spare(RAM_SIZE / 4096);
    for (u32 f : linux_.freeFrames()) spare[f / 4096] = true;
    for (size_t p = 0; p < spare.size(); p++) {
        if (!spare[p]) s.block(&ram_[p * 4096], 4096);
        else if constexpr (std::is_same_v<S, StateReader>) std::memset(&ram_[p * 4096], 0, 4096);
    }
    s.block(reinterpret_cast<u8*>(io_.data()), io_.size() * 2);
    s.block(reinterpret_cast<u8*>(frame_.data()), frame_.size() * 4);
    s(palette_); s(paletteAt_); s(blitter_); s(tcountLatch_);
    s.list(blitFifo_);
    s(time_); s(psPerCycle_); s(frameStart_); s(sliceCycles_);
    s(irq2Source_); s(irq2Fiq_); s(irq2Mask_);
    s(touchUsed_);
    s(sound.rate); s(sound.volume); s.list(sound.queue); { u64 at = sound.at; s(at); sound.at = static_cast<size_t>(at); } s(sound.phase); s(sound.made); s(sound.left); s(sound.right);
    cpu_.state(s);
    cpu_.cacheState(s);
    s(second_.bank); s(second_.running); s(second_.psPerCycle); s(second_.time);
    second_.cpu.state(s);
    second_.cpu.cacheState(s);
    if (version >= 4) video_.state(s); else video_.reset();
}

bool Gp2x::sane() const {
    // Clocks that are far apart would take for ever to catch up with each other.
    const auto clock = [](u64 ps) { return ps >= 500 && ps <= 100000000; };
    if (time_ > NEVER / 4 || !clock(psPerCycle_) || cpu_.cycles() < sliceCycles_ || cpu_.cycles() - sliceCycles_ > NEVER / 4 / psPerCycle_) return false;
    const auto near = [t = now()](Time a) { return a <= NEVER / 2 && a <= t + SECOND && a + SECOND >= t; };
    return near(frameStart_) && near(sound.made) && (!second_.running || near(second_.time)) &&
        clock(second_.psPerCycle) && second_.bank < 128 && blitFifo_.size() <= 1u << 21 &&
        sound.rate >= 1000 && sound.rate <= 48000 && sound.volume <= 100 && sound.at <= sound.queue.size() && sound.phase < AUDIO_RATE && paletteAt_ < 0x20000;
}

static u64 hash(const u8* p, size_t n) {
    u64 h = 0xCBF29CE484222325u;
    for (; n >= 8; p += 8, n -= 8) { u64 w; std::memcpy(&w, p, 8); h = (h ^ w) * 0x100000001B3u; h ^= h >> 29; }
    while (n--) h = (h ^ *p++) * 0x100000001B3u;
    return h;
}

// Header: name and version, then a check on everything after the header.
static const char NAME[8] = {'G', 'P', '2', 'X', 'S', 't', 'a', '4'};
static constexpr size_t HEADER = 16;

std::vector<u8> Gp2x::saveState() {
    if (!linux_.running()) return {};
    StateWriter w;
    w(NAME);
    w(u64(0));
    linux_.save(w);
    state(w);
    const u64 check = hash(w.out.data() + HEADER, w.out.size() - HEADER);
    std::memcpy(&w.out[8], &check, 8);
    return std::move(w.out);
}

Gp2x::Load Gp2x::loadState(const std::vector<u8>& d) {
    if (d.size() < HEADER || std::memcmp(d.data(), NAME, 7) || d[7] < '2' || d[7] > '4') return Load::Bad;
    u64 check;
    std::memcpy(&check, &d[8], 8);
    if (check != hash(d.data() + HEADER, d.size() - HEADER)) return Load::Bad;
    StateReader r(d.data() + HEADER, d.size() - HEADER);
    const Linux::Restored l = linux_.restore(r, d[7] - '0');
    if (l != Linux::Restored::YES) return l == Linux::Restored::BAD ? Load::Bad : Load::OtherFiles;
    state(r, d[7] - '0');
    const bool good = r.finished() && sane();
    if (!good) { // it passed the check, so somebody made it this way: just stop
        reset();
        return Load::Bad;
    }
    for (Arm9* c : {&cpu_, &second_.cpu}) { c->checkCaches(); c->stateLoaded(); c->forgetCode(); }
    cpu_.setBusRatio(1);
    touching_ = touchLifted_ = false;
    problem_.clear();
    printed_.clear();
    trace.clear();
    audio_.clear();
    return Load::Done;
}

} // namespace gpem
