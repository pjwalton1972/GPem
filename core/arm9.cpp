// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "arm9.h"
#include "jit.h"
#include <array>
#include <cstring>
#include <utility>
#ifdef GPEM_TRACE
#include <cstdio>
#include <cstdlib>
#include <string>
#endif

namespace gpem {

static inline u32 ror(u32 v, u32 n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }

// ---------------------------------------------------------------- state

const u8 Arm9::noLines[32] = {};

Arm9::Arm9(Bus& bus, Model model) : bus_(bus), model_(model) { reset(); useRecompiler(true); }
Arm9::~Arm9() { useRecompiler(false); }

void Arm9::useRecompiler(bool on) {
    CodeWatch* w = bus_.codeWatch();
    if (on == (jit_ != nullptr) || !w) return;
    if (on) {
#ifdef GPEM_JIT
        w->has.resize(bus_.memoryPages());
        jit_ = Jit::make(*this, *w);
        if (jit_) w->cpus.push_back(this);
#endif
    } else {
        std::erase(w->cpus, this);
        jit_.reset();
    }
}

void Arm9::forgetCode() { if (jit_) jit_->forget(); }

void CodeWatch::dropped(size_t page, size_t at, size_t bytes) {
    const size_t start = page << 10, from = at > start ? at - start : 0, to = at + bytes - start;
    bool left = false;
    for (Arm9* c : cpus) left |= c->jit_->changed(page, from, to < 1024 ? to : 1024);
    if (left) return;
    has[page] = 0;
    for (Arm9* c : cpus) c->jit_->writable(page);
}

void Arm9::reset() {
    for (u32& r : r_) r = 0;
    for (int i = 0; i < 6; i++) bank13_[i] = bank14_[i] = spsr_[i] = 0;
    for (int i = 0; i < 5; i++) usr8_[i] = fiq8_[i] = 0;
    n_ = z_ = c_ = v_ = 0;
    thumb_ = halted_ = false;
    ifMask_ = 0xC0;
    mode_ = SVC;
    bank_ = bankOf(SVC);
    control_ = 0x78; // bits 3-6 read as one; little-endian, low vectors, MMU off
    ttb_ = dacr_ = dfsr_ = ifsr_ = far_ = pid_ = bufferable_ = 0;
    for (int i = 0; i < 2; i++) {
        lockdown_[i] = cacheable_[i] = mpuPerm_[i] = 0;
        for (u32& x : mpuRegion_[i]) x = 0;
    }
    next_ = cur_ = 0;
    cycles_ = 0;
    lines_.assign(size_t(bus_.memoryPages()) * 32, 0);
    for (auto& c : victims_) for (auto& set : c) for (int& v : set) v = -1;
    std::memset(next_way_, 0, sizeof next_way_);
    flushTlb();
    forgetCode();
    updateInterrupts();
}

int Arm9::bankOf(u32 mode) {
    switch (mode) {
        case FIQ: return 1;
        case IRQ: return 2;
        case SVC: return 3;
        case ABT: return 4;
        case UND: return 5;
        default: return 0;
    }
}

void Arm9::switchMode(u32 mode) {
    if (mode == mode_) return;
    const int to = bankOf(mode);
    if (to != bank_) {
        bank13_[bank_] = r_[13];
        bank14_[bank_] = r_[14];
        if (bank_ == 1 || to == 1) {
            u32* out = bank_ == 1 ? fiq8_ : usr8_;
            u32* in = to == 1 ? fiq8_ : usr8_;
            for (int i = 0; i < 5; i++) { out[i] = r_[8 + i]; r_[8 + i] = in[i]; }
        }
        r_[13] = bank13_[to];
        r_[14] = bank14_[to];
        bank_ = to;
    }
    if ((mode == USR) != (mode_ == USR)) fetchTag_ = ~0u; // permissions differ
    mode_ = mode;
}

u32 Arm9::cpsr() const {
    return n_ << 31 | z_ << 30 | c_ << 29 | v_ << 28 | ifMask_ | (thumb_ ? 0x20u : 0u) | mode_;
}

void Arm9::setCpsr(u32 v) {
    n_ = v >> 31; z_ = v >> 30 & 1; c_ = v >> 29 & 1; v_ = v >> 28 & 1;
    ifMask_ = v & 0xC0;
    thumb_ = v >> 5 & 1;
    switchMode(v & 0x1F);
    updateInterrupts();
}

u32 Arm9::userReg(int n) const {
    if (bank_ == 1 && n >= 8 && n <= 12) return usr8_[n - 8];
    if (bank_ != 0 && n == 13) return bank13_[0];
    if (bank_ != 0 && n == 14) return bank14_[0];
    return r_[n];
}

void Arm9::setUserReg(int n, u32 v) {
    if (bank_ == 1 && n >= 8 && n <= 12) usr8_[n - 8] = v;
    else if (bank_ != 0 && n == 13) bank13_[0] = v;
    else if (bank_ != 0 && n == 14) bank14_[0] = v;
    else r_[n] = v;
}

void Arm9::raise(Vector vec, u32 mode, u32 lr) {
    const u32 old = cpsr();
    switchMode(mode);
    spsr_[bank_] = old;
    r_[14] = lr;
    thumb_ = false;
    ifMask_ |= vec == V_FIQ ? 0xC0 : 0x80;
    cycles_ += 2;
    updateInterrupts();
    next_ = (control_ & 0x2000 ? 0xFFFF0000u : 0u) + vec;
}

// ---------------------------------------------------------------- memory

void Arm9::flushTlb() {
    for (auto& p : tlb_) for (auto& k : p) for (TlbEntry& e : k) e.tag = ~0u;
    fetchTag_ = ~0u;
    epoch_++;
}

static bool permitted(u32 ap, bool write, bool priv, u32 control) {
    switch (ap) {
        case 0: {
            if (write) return false;
            const u32 sr = control >> 8 & 3; // bit 0 = S, bit 1 = R
            return sr == 1 ? priv : sr == 2;
        }
        case 1: return priv;
        case 2: return priv || !write;
        default: return true;
    }
}

bool Arm9::translateMmu(u32 mva, Access kind, bool priv, u32& pa, u32& status, u32& cb) {
    const u32 l1 = bus_.read((ttb_ & ~0x3FFFu) | (mva >> 20) << 2, 4);
    const u32 type = l1 & 3, domain = l1 >> 5 & 15;
    const u32 dac = dacr_ >> (domain * 2) & 3;
    const bool write = kind == WRITE;
    if (type == 0) { status = 0x5; return false; }
    if (type == 2) {
        if (!(dac & 1)) { status = domain << 4 | 0x9; return false; }
        if (dac == 1 && !permitted(l1 >> 10 & 3, write, priv, control_)) { status = domain << 4 | 0xD; return false; }
        pa = (l1 & 0xFFF00000u) | (mva & 0xFFFFF);
        cb = l1 >> 2 & 3;
        return true;
    }
    const u32 l2 = type == 1 ? bus_.read((l1 & ~0x3FFu) | (mva >> 12 & 0xFF) << 2, 4)
                             : bus_.read((l1 & ~0xFFFu) | (mva >> 10 & 0x3FF) << 2, 4);
    u32 ap;
    cb = l2 >> 2 & 3;
    switch (l2 & 3) {
        case 1: pa = (l2 & 0xFFFF0000u) | (mva & 0xFFFF); ap = l2 >> (4 + (mva >> 14 & 3) * 2) & 3; break;
        case 2: pa = (l2 & 0xFFFFF000u) | (mva & 0xFFF); ap = l2 >> (4 + (mva >> 10 & 3) * 2) & 3; break;
        case 3: pa = (l2 & 0xFFFFFC00u) | (mva & 0x3FF); ap = l2 >> 4 & 3; break;
        default: status = domain << 4 | 0x7; return false;
    }
    if (!(dac & 1)) { status = domain << 4 | 0xB; return false; }
    if (dac == 1 && !permitted(ap, write, priv, control_)) { status = domain << 4 | 0xF; return false; }
    return true;
}

bool Arm9::checkMpu(u32 va, Access kind, bool priv, u32& cb) const {
    const int side = kind == EXEC;
    for (int i = 7; i >= 0; i--) { // highest-numbered matching region wins
        const u32 rg = mpuRegion_[side][i];
        if (!(rg & 1)) continue;
        const u32 mask = static_cast<u32>((u64(2) << (rg >> 1 & 31)) - 1);
        if ((va ^ rg) & ~mask & 0xFFFFF000u) continue;
        const u32 ap = mpuPerm_[side] >> (i * 2) & 3;
        cb = (cacheable_[side] >> i & 1) << 1 | (bufferable_ >> i & 1);
        return ap != 0 && permitted(ap, kind == WRITE, priv, 0);
    }
    return false;
}

bool Arm9::translate(u32 va, Access kind, bool priv, u32& pa, u32& status, u32& cb) {
    cb = kind == EXEC ? 2 : 0; // with no translation, only code is cached
    if (model_ == Model::ARM940T) {
        pa = va;
        status = 0;
        return !(control_ & 1) || checkMpu(va, kind, priv, cb);
    }
    const u32 mva = va < 0x02000000u ? va | pid_ : va;
    if (!(control_ & 1)) { pa = mva; return true; }
    return translateMmu(mva, kind, priv, pa, status, cb);
}

bool Arm9::fill(TlbEntry& e, u32 va, Access kind, bool priv) {
    u32 pa = 0, status = 0, cb = 0;
    if (!translate(va, kind, priv, pa, status, cb) && !(bus_.pageFault(va, kind == WRITE) && translate(va, kind, priv, pa, status, cb))) {
        dataAbort(va, status);
        return false;
    }
    describe(e, va, pa, kind, cb);
    return true;
}

void Arm9::describe(TlbEntry& e, u32 va, u32 pa, Access kind, u32 cb) {
    e.pa = pa & ~0x3FFu;
    u8* host = bus_.hostPage(e.pa, kind == WRITE);
    const Bus::Timing t = bus_.timing(e.pa);
    // Writing where code was translated from has to go through the bus, which keeps watch.
    if (kind == WRITE && jit_ && t.page >= 0 && jit_->watching(static_cast<u32>(t.page))) host = nullptr;
    e.tag = (va & ~0x3FFu) | (host ? 0 : NO_HOST);
    e.host = host ? host - (va & ~0x3FFu) : nullptr;
    const bool cached = (cb & 2) && t.page >= 0 && (control_ & (kind == EXEC ? 0x1000 : 4)) && (kind != WRITE || (cb & 1));
    e.lines = cached ? &lines_[static_cast<size_t>(t.page) * 32] : const_cast<u8*>(noLines); // never written: no flag is set
    e.cost4 = static_cast<u8>(t.write * ratio_);
    e.cost2 = static_cast<u8>((t.write + 1) / 2 * ratio_);
    e.read = t.read;
    e.next = t.next;
    e.fill = t.fill;
    e.plain = host && !cached ? static_cast<u8>(t.read * ratio_) : 0;
}

void Arm9::cacheMiss(u8* flags, bool data, u32 fill) {
    const int line = static_cast<int>(flags - lines_.data());
    u8& way = next_way_[data][line & 7];
    int& victim = victims_[data][line & 7][way];
    way = (way + 1) & 63;
    cycles_ += u64(fill) * ratio_;
    if (victim >= 0) {
        u8& old = lines_[victim];
        if (data && (old & DIRTY)) cycles_ += u64(fill) * ratio_; // written back first
        old &= data ? ~(IN_DATA | DIRTY) : ~IN_CODE;
    }
    victim = line;
    lines_[line] |= data ? IN_DATA : IN_CODE;
}

void Arm9::emptyCaches(bool code, bool data) {
    for (int c = 0; c < 2; c++) {
        if (!(c ? data : code)) continue;
        for (auto& set : victims_[c]) for (int& v : set) {
            if (v >= 0) lines_[v] &= c ? ~(IN_DATA | DIRTY) : ~IN_CODE;
            v = -1;
        }
    }
    fetchLine_ = ~0u;
}

// A register just loaded isn't ready for the next instruction: that waits if it needs it.
inline void Arm9::loadUse(u32 rd, u32 stall) {
    if (!fetchHost_ || next_ >> 10 != fetchTag_) return;
    u32 op = 0;
    std::memcpy(&op, fetchHost_ + (next_ & 0x3FF), thumb_ ? 2 : 4);
    if (uses(thumb_, op, rd)) cycles_ += stall;
}

inline bool Arm9::uses(bool thumb, u32 op, u32 rd) {
    if (thumb)
        return op < 0x2000 ? (op >> 3 & 7) == rd || (op >= 0x1800 && !(op & 0x400) && (op >> 6 & 7) == rd)
             : op < 0x4000 ? (op >> 8 & 7) == rd && op >= 0x2800
             : op < 0xA000 && ((op >> 3 & 7) == rd || (op & 7) == rd);
    const u32 k = op >> 25 & 7;
    return k < 5 && ((op >> 16 & 15) == rd || ((k == 0 || k == 3) && ((op & 15) == rd || ((op & 0x10) && (op >> 8 & 15) == rd))));
}

void Arm9::undefined() {
    u32 op = 0;
    if (fetchHost_ && !thumb_ && cur_ >> 10 == fetchTag_) std::memcpy(&op, fetchHost_ + (cur_ & 0x3FC), 4);
    if (!bus_.undefinedInstruction(op)) raise(V_UND, UND, next_);
}

void Arm9::dataAbort(u32 va, u32 status) {
    dfsr_ = status;
    far_ = va < 0x02000000u ? va | pid_ : va;
    raise(V_DABT, ABT, cur_ + 8);
}

// ARM9 ignores the low address bits; LDR's rotation is applied by the caller.
template <int B, bool Burst> inline bool Arm9::load(u32 va, u32& out, bool priv) {
    if (B > 1 && (va & (B - 1))) {
        if ((control_ & 2) && model_ == Model::ARM920T) { dataAbort(va, 1); return false; }
        va &= ~u32(B - 1);
    }
    TlbEntry& e = tlb_[priv][READ][va >> 10 & (TLB_SIZE - 1)];
    if (!e.hits(va) && !fill(e, va, READ, priv)) return false;
    if (e.lines != noLines) {
        u8* l = e.lines + (va >> 5 & 31);
        if (!(*l & IN_DATA)) cacheMiss(l, true, e.fill);
    } else {
        cycles_ += u64(Burst ? e.next : e.read) * ratio_;
    }
    if (e.direct()) {
        if (B == 4) std::memcpy(&out, e.host + va, 4);
        else if (B == 2) { u16 t; std::memcpy(&t, e.host + va, 2); out = t; }
        else out = e.host[va];
    } else {
        out = bus_.read(e.pa | (va & 0x3FF), B);
    }
    return true;
}

template <int B> inline bool Arm9::store(u32 va, u32 v, bool priv) {
    if (B > 1 && (va & (B - 1))) {
        if ((control_ & 2) && model_ == Model::ARM920T) { dataAbort(va, 1); return false; }
        va &= ~u32(B - 1);
    }
    TlbEntry& e = tlb_[priv][WRITE][va >> 10 & (TLB_SIZE - 1)];
    if (!e.hits(va) && !fill(e, va, WRITE, priv)) return false;
    if (u8& l = e.lines[va >> 5 & 31]; l & IN_DATA) l |= DIRTY;
    else cycles_ += B == 4 ? e.cost4 : e.cost2; // through the write buffer
    if (e.direct()) std::memcpy(e.host + va, &v, B); // little-endian hosts only
    else bus_.write(e.pa | (va & 0x3FF), B == 4 ? v : v & ((1u << (B * 8 % 32)) - 1), B);
    return true;
}

bool Arm9::refillFetch(u32 va) {
    TlbEntry& e = tlb_[privileged()][EXEC][va >> 10 & (TLB_SIZE - 1)];
    if (!e.hits(va)) {
        u32 pa = 0, status = 0, cb = 0;
        if (!translate(va, EXEC, privileged(), pa, status, cb) && !(bus_.pageFault(va, false) && translate(va, EXEC, privileged(), pa, status, cb))) {
            ifsr_ = status;
            raise(V_PABT, ABT, va + 4);
            return false;
        }
        describe(e, va, pa, EXEC, cb);
    }
    fetchCached_ = e.lines == noLines ? nullptr : e.lines;
    fetchRead_ = e.read;
    fetchFill_ = e.fill;
    fetchLine_ = ~0u;
    fetchTag_ = va >> 10;
    fetchPa_ = e.pa;
    fetchHost_ = e.direct() ? e.host + (va & ~0x3FFu) : nullptr;
    return true;
}

// ---------------------------------------------------------------- idle loops

// Called after a short backward branch. If a whole pass of a loop that writes nothing
// leaves every register and flag as it was, the next pass can't differ either until
// something outside the CPU changes, so time can jump ahead to then.
void Arm9::loopedBack() {
    if (next_ != loopTo_ || cur_ != loopFrom_) {
        loopTo_ = next_;
        loopFrom_ = cur_;
        loopCount_ = 0;
        return;
    }
    if (loopCount_ >= GIVE_UP || ++loopCount_ < SETTLE) return;
    if (loopCount_ == SETTLE && !onlyWaits(next_, cur_)) { loopCount_ = GIVE_UP; return; }
    const u32 flags = cpsr();
    bool same = loopCount_ > SETTLE && loopRegs_[15] == flags;
    for (int i = 0; i < 15; i++) {
        same = same && loopRegs_[i] == r_[i];
        loopRegs_[i] = r_[i];
    }
    loopRegs_[15] = flags;
    const u64 limit = bus_.idleLimit();
    if (same) {
        loopCount_ = SETTLE + 1;
        if (stopAt_ > cycles_) cycles_ += limit < stopAt_ - cycles_ ? limit : stopAt_ - cycles_;
    } else if (loopCount_ > SETTLE + 64) {
        loopCount_ = GIVE_UP; // it's counting or searching, not waiting
    }
}

// Which registers an instruction may write, as a mask. (Not r15.)
u32 Arm9::writes(bool thumb, u32 op) {
    if (thumb) {
        const u32 low = 1u << (op & 7), h = 1u << (op >> 8 & 7);
        if (op < 0x2000) return low;
        if (op < 0x4000) return op >> 11 == 5 ? 0 : h;
        if (op < 0x4400) { const u32 k = op >> 6 & 15; return k == 8 || k == 10 || k == 11 ? 0 : low; }
        if (op < 0x4800) return op >> 9 == 0x22 || op >> 8 == 0x46 ? (1u << ((op & 7) | (op >> 4 & 8))) & 0x7FFF : 0;
        if (op < 0x5000) return h;
        if (op < 0xA000) return op >> 12 == 9 ? h : low;
        if (op < 0xB000) return h;
        if (op < 0xC000) return 0x2000 | (op & 0xFF);
        if (op < 0xD000) return h | (op & 0xFF);
        return op >> 12 == 15 ? 0x4000 : op >> 8 == 0xDF ? ~0u : 0;
    }
    const u32 k = op >> 25 & 7, rd = 1u << (op >> 12 & 15), rn = 1u << (op >> 16 & 15);
    if (k == 0 && (op & 0x90) == 0x90) return rd | rn; // multiplies, swaps and halfwords
    if (k < 2) return (op >> 23 & 3) == 2 ? (op & 1 << 20 ? 0 : rd) : rd; // compares don't
    if (k < 4) return rn | (op & 1 << 20 ? rd : 0);
    if (k == 4) return rn | (op & 0xFFFF);
    return k == 5 ? (op & 1 << 24 ? 0x4000 : 0) : ~0u;
}

// The register that it always moves on by a constant, if any, as a mask.
u32 Arm9::steps(bool thumb, u32 op) {
    if (thumb) return op >= 0x3000 && op < 0x4000 && (op & 0xFF) ? 1u << (op >> 8 & 7) : 0;
    if (op >> 28 != 14) return 0;
    const u32 rd = op >> 12 & 15, rn = op >> 16 & 15, code = op >> 21 & 15;
    if ((op >> 25 & 7) == 1) return rd == rn && (code == 2 || code == 4) && (op & 0xFF) ? 1u << rd : 0; // SUB, ADD
    return (op >> 25 & 7) == 2 && !(op & 1 << 24) && (op & 0xFFF) && rd != rn ? 1u << rn : 0;          // LDR r, [rn], n
}

bool Arm9::onlyWaits(u32 from, u32 to) const {
    if (!fetchHost_ || from >> 10 != fetchTag_ || to >> 10 != fetchTag_) return false;
    u32 once = 0, twice = 0, step = 0;
    for (u32 a = from; a <= to; a += thumb_ ? 2 : 4) {
        u32 op = 0;
        std::memcpy(&op, fetchHost_ + (a & 0x3FF), thumb_ ? 2 : 4);
        const u32 w = writes(thumb_, op);
        twice |= once & w;
        once |= w;
        step |= steps(thumb_, op);
        if (thumb_) {
            const u32 t = op >> 11;
            if ((op >> 9 >= 0x28 && op >> 9 <= 0x2A) || t == 12 || t == 14 || t == 16 || t == 18 || t == 22 || t == 24 ||
                t >= 29 || op >> 8 == 0xDF || op >> 8 == 0x47) return false;
        } else {
            const u32 k = op >> 25 & 7;
            const bool isLoad = op >> 20 & 1;
            if ((k == 0 && (op & 0x90) == 0x90 && !isLoad) || (k >= 2 && k <= 4 && !isLoad) || k >= 6 ||
                (k == 5 && op & 1 << 24)) return false;
        }
    }
    return !(step & ~twice); // if a register counts, no two passes are alike
}

// ---------------------------------------------------------------- CP15

u32 Arm9::cp15Read(u32 op) {
    const u32 crn = op >> 16 & 15, crm = op & 15, op2 = op >> 5 & 7;
    const bool mpu = model_ == Model::ARM940T;
    const u32 side = op2 & 1;
    switch (crn) {
        case 0: return op2 == 1 ? (mpu ? 0x0F0D2112u : 0x0D172172u) : (mpu ? 0x41029400u : 0x41129200u);
        case 1: return control_;
        case 2: return mpu ? cacheable_[side] : ttb_;
        case 3: return mpu ? bufferable_ : dacr_;
        case 5: return mpu ? mpuPerm_[side] : (side ? ifsr_ : dfsr_);
        case 6: return mpu ? mpuRegion_[side][crm & 7] : far_;
        case 9: return lockdown_[side];
        case 13: return pid_;
        default: return 0;
    }
}

void Arm9::cp15Write(u32 op, u32 v) {
    const u32 crn = op >> 16 & 15, crm = op & 15, op2 = op >> 5 & 7;
    const bool mpu = model_ == Model::ARM940T;
    const u32 side = op2 & 1;
    switch (crn) {
        case 1: control_ = (v & 0xC000737Fu & ~0x78u) | 0x78; if (!mpu) control_ |= v & 0x80; flushTlb(); break;
        case 2: if (mpu) cacheable_[side] = v; else { ttb_ = v & ~0x3FFFu; flushTlb(); } break;
        case 3: if (mpu) bufferable_ = v; else { dacr_ = v; flushTlb(); } break;
        case 5: if (mpu) { mpuPerm_[side] = v; flushTlb(); } else (side ? ifsr_ : dfsr_) = v & 0xFF; break;
        case 6: if (mpu) { mpuRegion_[side][crm & 7] = v; flushTlb(); } else far_ = v; break;
        case 7:
            if ((crm == 0 && op2 == 4) || (crm == 8 && op2 == 2)) halted_ = true; // wait for an interrupt
            else if (op2 == 0 && crm >= 5 && crm <= 7) emptyCaches(crm != 6, crm != 5);
            break;
        case 8: if (!mpu) flushTlb(); break;
        case 9: lockdown_[side] = v; break;
        case 13: if (!mpu) { pid_ = v & 0xFE000000u; flushTlb(); } break;
        case 15: if (mpu && crm == 8 && op2 == 2) halted_ = true; break;
        default: break;
    }
}

// ---------------------------------------------------------------- ARM instructions

struct Ops {
    using C = Arm9;

    static void und(C& c, u32) { c.undefined(); }

    static inline u32 add(C& c, u32 a, u32 b, u32 carry, bool flags) {
        const u64 t = u64(a) + b + carry;
        const u32 res = static_cast<u32>(t);
        if (flags) {
            c.c_ = static_cast<u32>(t >> 32);
            c.v_ = (~(a ^ b) & (a ^ res)) >> 31;
            nz(c, res);
        }
        return res;
    }
    static inline u32 sub(C& c, u32 a, u32 b, u32 carry, bool flags) { return add(c, a, ~b, carry, flags); }
    static inline void nz(C& c, u32 v) { c.n_ = v >> 31; c.z_ = v == 0; }

    // type: 0 LSL, 1 LSR, 2 ASR, 3 ROR. Immediate form: amount 0 is special.
    static inline u32 shiftImm(u32 type, u32 v, u32 n, u32& carry) {
        switch (type) {
            case 0: if (n) { carry = v >> (32 - n) & 1; v <<= n; } return v;
            case 1: if (!n) { carry = v >> 31; return 0; } carry = v >> (n - 1) & 1; return v >> n;
            case 2: if (!n) n = 32; carry = v >> (n - 1) & 1; return static_cast<u32>(static_cast<s32>(v) >> (n == 32 ? 31 : n));
            default:
                if (!n) { const u32 old = carry; carry = v & 1; return old << 31 | v >> 1; }
                carry = v >> (n - 1) & 1;
                return ror(v, n);
        }
    }
    static inline u32 shiftReg(u32 type, u32 v, u32 n, u32& carry) {
        if (!n) return v;
        switch (type) {
            case 0: if (n < 32) { carry = v >> (32 - n) & 1; return v << n; } carry = n == 32 ? v & 1 : 0; return 0;
            case 1: if (n < 32) { carry = v >> (n - 1) & 1; return v >> n; } carry = n == 32 ? v >> 31 : 0; return 0;
            case 2: if (n < 32) { carry = v >> (n - 1) & 1; return static_cast<u32>(static_cast<s32>(v) >> n); }
                    carry = v >> 31; return static_cast<u32>(static_cast<s32>(v) >> 31);
            default: v = ror(v, n); carry = v >> 31; return v;
        }
    }

    // SH: 0 rotated immediate, 1-4 shift by immediate, 5-8 shift by register
    template <int OP, bool S, int SH> static void dp(C& c, u32 i) {
        const u32 rn = i >> 16 & 15, rd = i >> 12 & 15, rm = i & 15;
        u32 a = c.r_[rn], b, carry = c.c_;
        if constexpr (SH == 0) {
            const u32 rot = i >> 7 & 30;
            b = ror(i & 0xFF, rot);
            if (rot) carry = b >> 31;
        } else if constexpr (SH <= 4) {
            b = shiftImm(SH - 1, c.r_[rm], i >> 7 & 31, carry);
        } else {
            if (rn == 15) a += 4;
            c.cycles_++;
            b = shiftReg(SH - 5, c.r_[rm] + (rm == 15 ? 4 : 0), c.r_[i >> 8 & 15] & 0xFF, carry);
        }
        u32 res;
        constexpr bool logical = OP < 2 || OP == 8 || OP == 9 || OP >= 12;
        const bool f = S && !(rd == 15 && (OP < 8 || OP > 11));
        switch (OP) {
            case 0: case 8: res = a & b; break;
            case 1: case 9: res = a ^ b; break;
            case 2: case 10: res = sub(c, a, b, 1, f); break;
            case 3: res = sub(c, b, a, 1, f); break;
            case 4: case 11: res = add(c, a, b, 0, f); break;
            case 5: res = add(c, a, b, c.c_, f); break;
            case 6: res = sub(c, a, b, c.c_, f); break;
            case 7: res = sub(c, b, a, c.c_, f); break;
            case 12: res = a | b; break;
            case 13: res = b; break;
            case 14: res = a & ~b; break;
            default: res = ~b; break;
        }
        if (logical && f) { nz(c, res); c.c_ = carry; }
        if constexpr (OP < 8 || OP > 11) {
            if (rd == 15) {
                if (S) c.restoreCpsr();
                c.branch(res);
                c.cycles_ += 2;
            } else {
                c.r_[rd] = res;
            }
        }
    }

    // The multiplier takes 8 bits of the second operand a clock, stopping when only sign is left.
    static u32 multiplyTime(u32 v, bool sign) {
        if (sign && v >> 31) v = ~v;
        return v < 0x100 ? 1 : v < 0x10000 ? 2 : v < 0x1000000 ? 3 : 4;
    }
    static void mul(C& c, u32 i) {
        c.cycles_ += 1 + multiplyTime(c.r_[i >> 8 & 15], true);
        const u32 rd = i >> 16 & 15;
        u32 v = c.r_[i & 15] * c.r_[i >> 8 & 15];
        if (i & 1 << 21) v += c.r_[i >> 12 & 15];
        if (rd != 15) c.r_[rd] = v;
        if (i & 1 << 20) nz(c, v);
    }
    static void mull(C& c, u32 i) {
        const u32 hi = i >> 16 & 15, lo = i >> 12 & 15, a = c.r_[i & 15], b = c.r_[i >> 8 & 15];
        c.cycles_ += 2 + multiplyTime(b, i & 1 << 22);
        u64 v = i & 1 << 22 ? static_cast<u64>(s64(s32(a)) * s32(b)) : u64(a) * b;
        if (i & 1 << 21) v += u64(c.r_[hi]) << 32 | c.r_[lo];
        c.r_[lo] = static_cast<u32>(v);
        c.r_[hi] = static_cast<u32>(v >> 32);
        if (i & 1 << 20) { c.n_ = static_cast<u32>(v >> 63); c.z_ = v == 0; }
    }
    static void swp(C& c, u32 i) {
        const u32 a = c.r_[i >> 16 & 15], src = c.r_[i & 15];
        const bool p = c.privileged();
        c.cycles_++;
        u32 v;
        if (i & 1 << 22) {
            if (!c.load<1>(a, v, p) || !c.store<1>(a, src, p)) return;
        } else {
            if (!c.load<4>(a, v, p) || !c.store<4>(a, src, p)) return;
            v = ror(v, (a & 3) * 8);
        }
        c.r_[i >> 12 & 15] = v;
    }

    static void mrs(C& c, u32 i) {
        c.r_[i >> 12 & 15] = (i & 1 << 22) && c.bank_ ? c.spsr_[c.bank_] : c.cpsr();
    }
    static void msr(C& c, u32 i) {
        const u32 v = i & 1 << 25 ? ror(i & 0xFF, i >> 7 & 30) : c.r_[i & 15];
        if (i & 0x70000) c.cycles_ += 2;
        u32 mask = i & 1 << 19 ? 0xF0000000u : 0;
        if (i & 1 << 22) {
            if (i & 1 << 16) mask |= 0xFF;
            if (c.bank_) c.spsr_[c.bank_] = (c.spsr_[c.bank_] & ~mask) | (v & mask);
        } else {
            if ((i & 1 << 16) && c.privileged()) mask |= 0xDF; // T only changes via BX or exception return
            c.setCpsr((c.cpsr() & ~mask) | (v & mask));
        }
    }
    static void bx(C& c, u32 i) {
        const u32 a = c.r_[i & 15];
        c.thumb_ = a & 1;
        c.branch(a);
        c.cycles_ += 2;
    }

    // F = bits 25-20: I P U B W L
    template <int F> static void ldst(C& c, u32 i) {
        constexpr bool I = F & 32, P = F & 16, U = F & 8, B = F & 4, W = F & 2, L = F & 1;
        const u32 rn = i >> 16 & 15, rd = i >> 12 & 15, base = c.r_[rn];
        u32 off = i & 0xFFF;
        if (I) { u32 cy = c.c_; off = shiftImm(i >> 5 & 3, c.r_[i & 15], i >> 7 & 31, cy); }
        const u32 moved = U ? base + off : base - off, a = P ? moved : base;
        const bool priv = (P || !W) && c.privileged(); // LDRT/STRT use user permissions
        if (L) {
            u32 v;
            if (B) { if (!c.load<1>(a, v, priv)) return; }
            else { if (!c.load<4>(a, v, priv)) return; v = ror(v, (a & 3) * 8); }
            if ((!P || W) && rn != 15) c.r_[rn] = moved;
            if (rd == 15) { c.branch(v); c.cycles_ += 4; } else { c.r_[rd] = v; c.loadUse(rd, B ? 2 : 1); }
        } else {
            const u32 v = c.r_[rd] + (rd == 15 ? 4 : 0);
            if (!(B ? c.store<1>(a, v, priv) : c.store<4>(a, v, priv))) return;
            if ((!P || W) && rn != 15) c.r_[rn] = moved;
        }
    }

    static void ldsth(C& c, u32 i) {
        const bool P = i & 1 << 24, U = i & 1 << 23, W = i & 1 << 21, L = i & 1 << 20;
        const u32 rn = i >> 16 & 15, rd = i >> 12 & 15, base = c.r_[rn];
        const u32 off = i & 1 << 22 ? (i >> 4 & 0xF0) | (i & 15) : c.r_[i & 15];
        const u32 moved = U ? base + off : base - off, a = P ? moved : base;
        const bool priv = c.privileged();
        u32 v = 0;
        if (L) {
            switch (i >> 5 & 3) {
                case 1: if (!c.load<2>(a, v, priv)) return; break;
                case 2: if (!c.load<1>(a, v, priv)) return; v = static_cast<u32>(static_cast<int8_t>(v)); break;
                default: if (!c.load<2>(a, v, priv)) return; v = static_cast<u32>(static_cast<int16_t>(v)); break;
            }
        } else if (!c.store<2>(a, c.r_[rd] + (rd == 15 ? 4 : 0), priv)) {
            return;
        }
        if ((!P || W) && rn != 15) c.r_[rn] = moved;
        if (L) { if (rd == 15) { c.branch(v); c.cycles_ += 4; } else { c.r_[rd] = v; c.loadUse(rd, 2); } }
    }

    static void ldm(C& c, u32 i) {
        const bool P = i & 1 << 24, U = i & 1 << 23, S = i & 1 << 22, W = i & 1 << 21, L = i & 1 << 20;
        const u32 rn = i >> 16 & 15, base = c.r_[rn];
        u32 list = i & 0xFFFF, count = 0;
        for (u32 t = list; t; t &= t - 1) count++;
        if (!list) { list = 0x8000; count = 16; } // ARMv4: transfers r15 only, steps by 0x40
        const u32 moved = U ? base + count * 4 : base - count * 4;
        u32 a = U ? base + (P ? 4 : 0) : moved + (P ? 0 : 4);
        const bool user = S && !(L && (list & 0x8000));
        c.cycles_ += count > 1 ? count - 1 : 1;
        if (L) {
            u32 tmp[16];
            bool burst = false;
            for (int r = 0; r < 16; r++) if (list >> r & 1) {
                if (!(burst ? c.load32<true>(a, tmp[r]) : c.load32<false>(a, tmp[r]))) return;
                a += 4;
                burst = true;
            }
            if (W && rn != 15) c.r_[rn] = moved;
            for (int r = 0; r < 15; r++) if (list >> r & 1) { if (user) c.setUserReg(r, tmp[r]); else c.r_[r] = tmp[r]; }
            // If the base is loaded too, ARM9 keeps the stepped address, unless it was the last
            // or only register. (Confirmed on GP32s. Thumb always keeps the loaded value.)
            if (W && !c.thumb_ && !user && (list >> rn & 1) && (list == 1u << rn || list >> rn > 1)) c.r_[rn] = moved;
            if (list & 0x8000) { if (S) c.restoreCpsr(); c.branch(tmp[15]); c.cycles_ += 3; }
        } else {
            bool first = true;
            for (int r = 0; r < 16; r++) if (list >> r & 1) {
                u32 v = user ? c.userReg(r) : c.r_[r];
                if (r == 15) v += c.thumb_ ? 2 : 4;
                else if (W && !first && static_cast<u32>(r) == rn) v = moved; // ARMv4 stores the new base
                if (!c.store32(a, v)) return;
                a += 4;
                first = false;
            }
            if (W && rn != 15) c.r_[rn] = moved;
        }
    }

    static void b(C& c, u32 i) {
        if (i & 1 << 24) c.r_[14] = c.next_;
        c.cycles_ += 2;
        const s32 off = static_cast<s32>(i << 8) >> 6;
        c.branch(c.r_[15] + static_cast<u32>(off));
        if (off < -8 && off > -72) c.loopedBack();
    }
    static void swi(C& c, u32 i) { if (!c.bus_.softwareInterrupt(i & 0xFFFFFF)) c.raise(C::V_SWI, C::SVC, c.next_); }
    static void cp(C& c, u32 i) {
        if ((i >> 8 & 15) != 15 || !c.privileged()) { c.undefined(); return; }
        const u32 rd = i >> 12 & 15;
        if (i & 1 << 20) {
            const u32 v = c.cp15Read(i);
            if (rd == 15) { c.n_ = v >> 31; c.z_ = v >> 30 & 1; c.c_ = v >> 29 & 1; c.v_ = v >> 28 & 1; }
            else c.r_[rd] = v;
        } else {
            c.cp15Write(i, c.r_[rd]);
        }
    }

    using Fn = C::ArmFn;
    template <size_t... N> static constexpr std::array<Fn, sizeof...(N)> dpTable(std::index_sequence<N...>) {
        return {{&dp<int(N / 18), (N / 9) % 2 != 0, int(N % 9)>...}};
    }
    template <size_t... N> static constexpr std::array<Fn, sizeof...(N)> memTable(std::index_sequence<N...>) {
        return {{&ldst<int(N)>...}};
    }

    // Indexed by instruction bits 27-20 and 7-4.
    static std::array<Fn, 4096> build() {
        constexpr auto dps = dpTable(std::make_index_sequence<288>{});
        constexpr auto mem = memTable(std::make_index_sequence<64>{});
        std::array<Fn, 4096> t{};
        for (u32 x = 0; x < 4096; x++) {
            const u32 hi = x >> 4, lo = x & 15;
            const bool status = (hi & 0x19) == 0x10; // TST/TEQ/CMP/CMN without S
            Fn f = und;
            switch (hi >> 5) {
                case 0:
                    if (lo == 9) f = (hi & 0xFC) == 0 ? mul : (hi & 0xF8) == 8 ? mull : (hi & 0xFB) == 0x10 ? swp : und;
                    else if ((lo & 9) == 9) f = (hi & 1) || lo == 0xB ? ldsth : und;
                    else if (status) f = lo == 0 ? (hi & 2 ? msr : mrs) : lo == 1 && hi == 0x12 ? bx : und;
                    else f = dps[(hi & 31) * 9 + (lo & 1 ? 5 : 1) + (lo >> 1 & 3)];
                    break;
                case 1: f = status ? (hi & 2 ? msr : und) : dps[(hi & 31) * 9]; break;
                case 2: f = mem[hi & 63]; break;
                case 3: f = lo & 1 ? und : mem[hi & 63]; break;
                case 4: f = ldm; break;
                case 5: f = b; break;
                case 7: f = hi & 0x10 ? swi : lo & 1 ? cp : und; break;
                default: break;
            }
            t[x] = f;
        }
        return t;
    }
    static const std::array<Fn, 4096> table;
};
const std::array<Ops::Fn, 4096> Ops::table = Ops::build();

// ---------------------------------------------------------------- Thumb

static inline bool condition(u32 cc, u32 n, u32 z, u32 c, u32 v) {
    switch (cc) {
        case 0: return z;
        case 1: return !z;
        case 2: return c;
        case 3: return !c;
        case 4: return n;
        case 5: return !n;
        case 6: return v;
        case 7: return !v;
        case 8: return c && !z;
        case 9: return !c || z;
        case 10: return n == v;
        case 11: return n != v;
        case 12: return !z && n == v;
        case 13: return z || n != v;
        case 14: return true;
        default: return false;
    }
}

void Arm9::execThumb(u32 op) {
    u32* r = r_;
    const u32 d = op & 7, s = op >> 3 & 7, o = op >> 6 & 7, imm5 = op >> 6 & 31, imm8 = op & 0xFF, h = op >> 8 & 7;
    const bool priv = privileged();
    u32 v;
    static const u8 extra[32] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 2};
    cycles_ += extra[op >> 11];
    switch (op >> 11) {
        case 0: case 1: case 2: r[d] = Ops::shiftImm(op >> 11, r[s], imm5, c_); Ops::nz(*this, r[d]); break;
        case 3: {
            const u32 b = op & 0x400 ? o : r[o];
            r[d] = op & 0x200 ? Ops::sub(*this, r[s], b, 1, true) : Ops::add(*this, r[s], b, 0, true);
            break;
        }
        case 4: r[h] = imm8; Ops::nz(*this, imm8); break;
        case 5: Ops::sub(*this, r[h], imm8, 1, true); break;
        case 6: r[h] = Ops::add(*this, r[h], imm8, 0, true); break;
        case 7: r[h] = Ops::sub(*this, r[h], imm8, 1, true); break;
        case 8:
            if (op & 0x400) { // high registers / BX
                const u32 rd = d | (op >> 4 & 8), a = r[op >> 3 & 15];
                switch (op >> 8 & 3) {
                    case 0: if (rd == 15) { branch(r[15] + a); cycles_ += 2; } else r[rd] += a; break;
                    case 1: Ops::sub(*this, r[rd], a, 1, true); break;
                    case 2: if (rd == 15) { branch(a); cycles_ += 2; } else r[rd] = a; break;
                    default:
                        if (op & 0x80) { undefined(); break; } // BLX is ARMv5
                        thumb_ = a & 1;
                        branch(a);
                        cycles_ += 2;
                }
                break;
            }
            switch (op >> 6 & 15) {
                case 0: Ops::nz(*this, r[d] &= r[s]); break;
                case 1: Ops::nz(*this, r[d] ^= r[s]); break;
                case 2: cycles_++; r[d] = Ops::shiftReg(0, r[d], r[s] & 0xFF, c_); Ops::nz(*this, r[d]); break;
                case 3: cycles_++; r[d] = Ops::shiftReg(1, r[d], r[s] & 0xFF, c_); Ops::nz(*this, r[d]); break;
                case 4: cycles_++; r[d] = Ops::shiftReg(2, r[d], r[s] & 0xFF, c_); Ops::nz(*this, r[d]); break;
                case 5: r[d] = Ops::add(*this, r[d], r[s], c_, true); break;
                case 6: r[d] = Ops::sub(*this, r[d], r[s], c_, true); break;
                case 7: cycles_++; r[d] = Ops::shiftReg(3, r[d], r[s] & 0xFF, c_); Ops::nz(*this, r[d]); break;
                case 8: Ops::nz(*this, r[d] & r[s]); break;
                case 9: r[d] = Ops::sub(*this, 0, r[s], 1, true); break;
                case 10: Ops::sub(*this, r[d], r[s], 1, true); break;
                case 11: Ops::add(*this, r[d], r[s], 0, true); break;
                case 12: Ops::nz(*this, r[d] |= r[s]); break;
                case 13: cycles_ += 1 + Ops::multiplyTime(r[d], true); Ops::nz(*this, r[d] *= r[s]); break;
                case 14: Ops::nz(*this, r[d] &= ~r[s]); break;
                default: Ops::nz(*this, r[d] = ~r[s]); break;
            }
            break;
        case 9: if (load<4>((r[15] & ~3u) + imm8 * 4, v, priv)) { r[h] = v; loadUse(h, 1); } break;
        case 10: case 11: {
            const u32 a = r[s] + r[o];
            switch (op >> 9 & 7) {
                case 0: store<4>(a, r[d], priv); break;
                case 1: store<2>(a, r[d], priv); break;
                case 2: store<1>(a, r[d], priv); break;
                case 3: if (load<1>(a, v, priv)) r[d] = static_cast<u32>(static_cast<int8_t>(v)); break;
                case 4: if (load<4>(a, v, priv)) r[d] = ror(v, (a & 3) * 8); break;
                case 5: if (load<2>(a, v, priv)) r[d] = v; break;
                case 6: if (load<1>(a, v, priv)) r[d] = v; break;
                default: if (load<2>(a, v, priv)) r[d] = static_cast<u32>(static_cast<int16_t>(v)); break;
            }
            break;
        }
        case 12: store<4>(r[s] + imm5 * 4, r[d], priv); break;
        case 13: { const u32 a = r[s] + imm5 * 4; if (load<4>(a, v, priv)) { r[d] = ror(v, (a & 3) * 8); loadUse(d, 1); } break; }
        case 14: store<1>(r[s] + imm5, r[d], priv); break;
        case 15: if (load<1>(r[s] + imm5, v, priv)) { r[d] = v; loadUse(d, 2); } break;
        case 16: store<2>(r[s] + imm5 * 2, r[d], priv); break;
        case 17: if (load<2>(r[s] + imm5 * 2, v, priv)) { r[d] = v; loadUse(d, 2); } break;
        case 18: store<4>(r[13] + imm8 * 4, r[h], priv); break;
        case 19: { const u32 a = r[13] + imm8 * 4; if (load<4>(a, v, priv)) { r[h] = ror(v, (a & 3) * 8); loadUse(h, 1); } break; }
        case 20: r[h] = (r[15] & ~3u) + imm8 * 4; break;
        case 21: r[h] = r[13] + imm8 * 4; break;
        case 22:
            if ((op & 0xF00) == 0) { const u32 n = (op & 0x7F) * 4; r[13] += op & 0x80 ? 0 - n : n; }
            else if ((op & 0x600) == 0x400) Ops::ldm(*this, 0x092D0000 | imm8 | (op & 0x100 ? 0x4000 : 0)); // PUSH
            else undefined();
            break;
        case 23:
            if ((op & 0x600) == 0x400) Ops::ldm(*this, 0x08BD0000 | imm8 | (op & 0x100 ? 0x8000 : 0)); // POP
            else undefined();
            break;
        case 24: Ops::ldm(*this, 0x08A00000 | h << 16 | imm8); break;
        case 25: Ops::ldm(*this, 0x08B00000 | h << 16 | imm8); break;
        case 26: case 27: {
            const u32 cc = op >> 8 & 15;
            if (cc == 15) { if (!bus_.softwareInterrupt(op & 0xFF)) raise(V_SWI, SVC, next_); }
            else if (cc == 14) undefined();
            else if (condition(cc, n_, z_, c_, v_)) {
                cycles_ += 2;
                const s32 off = static_cast<s32>(op << 24) >> 23;
                branch(r[15] + static_cast<u32>(off));
                if (off < -4 && off > -40) loopedBack();
            }
            break;
        }
        case 28: {
            const s32 off = static_cast<s32>(op << 21) >> 20;
            branch(r[15] + static_cast<u32>(off));
            if (off < -4 && off > -40) loopedBack();
            break;
        }
        case 29: undefined(); break; // BLX suffix is ARMv5
        case 30: r[14] = r[15] + static_cast<u32>(static_cast<s32>(op << 21) >> 9); break;
        default: { const u32 ret = next_ | 1; branch(r[14] + (op & 0x7FF) * 2); r[14] = ret; }
    }
}

// ---------------------------------------------------------------- main loop

inline void Arm9::one() {
#ifdef GPEM_TRACE
    trace();
#endif
    cycles_++;
    cur_ = next_;
    if (cur_ >> 10 != fetchTag_ && !refillFetch(cur_)) return;
    const u32 at = cur_ & 0x3FF;
    if (cur_ >> 5 != fetchLine_) {
        fetchLine_ = cur_ >> 5;
        if (fetchCached_ && !(fetchCached_[at >> 5] & IN_CODE)) cacheMiss(fetchCached_ + (at >> 5), false, fetchFill_);
    }
    if (!fetchCached_) cycles_ += u64(fetchRead_) * ratio_;
    if (thumb_) {
        u32 op;
        if (fetchHost_) { u16 t; std::memcpy(&t, fetchHost_ + at, 2); op = t; }
        else op = bus_.read(fetchPa_ | at, 2);
        next_ = cur_ + 2;
        r_[15] = cur_ + 4;
        execThumb(op);
    } else {
        u32 op;
        if (fetchHost_) std::memcpy(&op, fetchHost_ + at, 4);
        else op = bus_.read(fetchPa_ | at, 4);
        next_ = cur_ + 4;
        r_[15] = cur_ + 8;
        const u32 cc = op >> 28;
        if (cc == 14 || condition(cc, n_, z_, c_, v_)) Ops::table[(op >> 16 & 0xFF0) | (op >> 4 & 15)](*this, op);
    }
}

void Arm9::takeInterrupt() {
    if (fiqLine_ && !(ifMask_ & 0x40)) raise(V_FIQ, FIQ, next_ + 4);
    else raise(V_IRQ, IRQ, next_ + 4);
}

#ifdef GPEM_TRACE
void Arm9::trace() { // for tests/compare_traces.cpp
    static const char* name = std::getenv("GPEM_TRACE");
    if (!name) return;
    static FILE* files[2] = {std::fopen((std::string(name) + ".interpreter").c_str(), "wb"), std::fopen((std::string(name) + ".recompiler").c_str(), "wb")};
    FILE* f = files[jit_ != nullptr];
    u32 v[20] = {static_cast<u32>(cycles_), static_cast<u32>(cycles_ >> 32) | (model_ == Model::ARM940T ? 0x80000000u : 0), next_, cpsr()};
    for (int i = 0; i < 15; i++) v[4 + i] = r_[i];
    for (int i = 0; i < 8; i++) v[19] = v[19] * 5 + next_way_[1][i] + next_way_[0][i] * 1000;
    std::fwrite(v, 4, 20, f);
}
#endif

void Arm9::run(u64 count) {
    stopAt_ = cycles_ + count;
    while (cycles_ < stopAt_) {
        if (halted_) {
            if (!irqLine_ && !fiqLine_) { cycles_ = stopAt_; return; }
            halted_ = false;
        }
        if (intr_) takeInterrupt();
#ifdef GPEM_JIT
#ifdef GPEM_TRACE
        if (jit_) trace();
#endif
        if (jit_) { jit_->advance(); continue; }
#endif
        one();
    }
}

#ifdef GPEM_JIT
#include "jit_arm64.inc" // here, to use what is inline above
#endif

} // namespace gpem
