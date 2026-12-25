// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// GPem - ARM9TDMI-family CPU core (ARMv4T): ARM920T (MMU) and ARM940T (MPU).
// No globals: the GP32 uses one ARM920T, the GP2X an ARM920T plus an ARM940T.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

// The recompiler (jit_arm64.inc) is for 64-bit ARM. Elsewhere the interpreter does it all.
#if (defined(__aarch64__) && !defined(_WIN32)) && !defined(GPEM_NO_JIT)
#define GPEM_JIT 1
#endif

namespace gpem {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s32 = int32_t;
using s64 = int64_t;

class Arm9;

// Which 1 KB pages of memory have had code translated from them, by the CPUs that share it.
struct CodeWatch {
    std::vector<u8> has;
    std::vector<Arm9*> cpus;
    // Whoever writes to memory other than through a CPU's own store must say so.
    void changed(size_t at, size_t bytes) {
        if (!has.empty() && bytes) for (size_t p = at >> 10; p <= (at + bytes - 1) >> 10; p++) if (p < has.size() && has[p]) dropped(p, at, bytes);
    }
    void dropped(size_t page, size_t at, size_t bytes);
};

// What a CPU sees on its physical side. Each console supplies one of these.
struct Bus {
    virtual ~Bus() = default;
    virtual u32 read(u32 pa, int bytes) = 0;
    virtual void write(u32 pa, u32 value, int bytes) = 0;
    // Host address of the 1 KB page holding pa, or nullptr if accesses must go
    // through read()/write() (I/O, or writes to ROM).
    virtual u8* hostPage(u32 pa, bool forWrite) { (void)pa; (void)forWrite; return nullptr; }
    // What an access costs, in bus clocks. Memory that can be cached says which of
    // memoryPages() 1 KB pages it is; the rest gives -1.
    struct Timing { int page = -1; u8 read = 1, next = 1, write = 1, fill = 1; }; // next: in a burst
    virtual Timing timing(u32 pa) { (void)pa; return {}; }
    virtual u32 memoryPages() const { return 0; }
    // Shared by the CPUs that share memory. It counts pages as timing() does.
    virtual CodeWatch* codeWatch() { return nullptr; }
    // The CPU is in a loop that only waits. Returns how many cycles may pass before
    // anything the loop has read (since the last call) could change by itself.
    virtual u64 idleLimit() { return 0; }
    // For consoles whose operating system is emulated from outside. Each returns true if it
    // dealt with the matter: the call was carried out, the instruction was emulated, or the
    // page is mapped now and the access can be tried again.
    virtual bool softwareInterrupt(u32 number) { (void)number; return false; }
    virtual bool undefinedInstruction(u32 op) { (void)op; return false; }
    virtual bool pageFault(u32 va, bool write) { (void)va; (void)write; return false; }
};

class Arm9 {
public:
    enum class Model { ARM920T, ARM940T };
    enum Mode : u32 { USR = 0x10, FIQ = 0x11, IRQ = 0x12, SVC = 0x13, ABT = 0x17, UND = 0x1B, SYS = 0x1F };

    Arm9(Bus& bus, Model model);
    ~Arm9();
    Arm9(const Arm9&) = delete;
    Arm9& operator=(const Arm9&) = delete;

    void reset();
    // Runs for at least `count` CPU clocks.
    void run(u64 count);
    void step() { run(1); }
    // CPU clocks in each bus clock.
    void setBusRatio(u32 n) { if (n != ratio_) { ratio_ = n; flushTlb(); } }
    // Makes run() return after the current instruction (called by devices from inside the bus).
    void stop() { stopAt_ = 0; }

    void setIrq(bool level) { irqLine_ = level; updateInterrupts(); }
    void setFiq(bool level) { fiqLine_ = level; updateInterrupts(); }

    u32 reg(int n) const { return n == 15 ? next_ : r_[n]; } // r15 = next instruction
    void setReg(int n, u32 v) { if (n == 15) next_ = v; else r_[n] = v; }
    u32 cpsr() const;
    void setCpsr(u32 v);
    u32 spsr() const { return spsr_[bank_]; }
    void setSpsr(u32 v) { spsr_[bank_] = v; }
    u32 current() const { return cur_; } // the instruction being carried out
    // Switches to another set of page tables, with the MMU and caches on.
    void setPageTables(u32 ttb) { ttb_ = ttb; dacr_ = 1; control_ |= 0x1005; flushTlb(); }
    void spend(u32 clocks) { cycles_ += clocks; }
    u64 cycles() const { return cycles_; }
    bool halted() const { return halted_; }
    u32 faultStatus() const { return dfsr_; }
    u32 faultAddress() const { return far_; }

    template <class S> void state(S& s) {
        s(r_); s(next_); s(cur_); s(n_); s(z_); s(c_); s(v_); s(thumb_); s(halted_); s(irqLine_); s(fiqLine_);
        s(ifMask_); s(mode_); s(cycles_); s(bank13_); s(bank14_); s(spsr_); s(usr8_); s(fiq8_);
        s(control_); s(ttb_); s(dacr_); s(dfsr_); s(ifsr_); s(far_); s(pid_);
        s(lockdown_); s(cacheable_); s(bufferable_); s(mpuPerm_); s(mpuRegion_);
        s(loopTo_); s(loopFrom_); s(loopCount_); s(loopRegs_);
    }
    template <class S> void cacheState(S& s) { s.block(lines_.data(), lines_.size()); s(victims_); s(next_way_); s(fetchLine_); }
    // After loading: whatever a file says, every position has to be a real one.
    void checkCaches() {
        for (auto& c : victims_) for (auto& set : c) for (int& v : set) if (v < -1 || v >= static_cast<int>(lines_.size())) v = -1;
        for (auto& c : next_way_) for (u8& w : c) w &= 63;
    }
    void forgetCaches() { emptyCaches(true, true); }
    void stateLoaded() { bank_ = bankOf(mode_); flushTlb(); updateInterrupts(); }

    // Call if a device changes what hostPage() returns.
    void flushTlb();

    // Translating to the host's own instructions, where that's possible. It gives the same
    // results to the clock, only sooner.
    void useRecompiler(bool on);
    bool recompiling() const { return jit_ != nullptr; }
    void forgetCode(); // after replacing memory wholesale

private:
    using ArmFn = void (*)(Arm9&, u32);
    friend struct Ops;
    friend struct Jit;
    friend struct Translator;
    friend struct CodeWatch;

    enum Access { READ = 0, WRITE = 1, EXEC = 2 };
    enum Vector { V_UND = 0x04, V_SWI = 0x08, V_PABT = 0x0C, V_DABT = 0x10, V_IRQ = 0x18, V_FIQ = 0x1C };
    // The recompiler's code relies on this layout.
    struct TlbEntry {
        u32 tag = ~0u;       // the page's address, plus NO_HOST if host can't be used
        u32 pa = 0;
        u8* host = nullptr;  // less the page's address, so host + va is the byte
        u8* lines = nullptr; // flags for its 32 lines, or noLines if not cached (or, for writes, not write-back)
        u8 cost4 = 1, cost2 = 1;          // to write a word or less, in CPU clocks
        u8 read = 1, next = 1, fill = 1;  // in bus clocks
        u8 plain = 0;                   // CPU clocks to read uncached memory, 0 if it's cached or there's no host
        bool hits(u32 va) const { return (tag & ~NO_HOST) == (va & ~0x3FFu); }
        bool direct() const { return !(tag & NO_HOST); }
    };
    static constexpr u32 NO_HOST = 4;
    static const u8 noLines[32];
    static constexpr u32 TLB_SIZE = 1024;

    bool privileged() const { return mode_ != USR; }
    static int bankOf(u32 mode);
    void switchMode(u32 mode);
    void updateInterrupts() { intr_ = (irqLine_ && !(ifMask_ & 0x80)) || (fiqLine_ && !(ifMask_ & 0x40)); }
    void raise(Vector v, u32 mode, u32 lr);
    void undefined();
    void branch(u32 a) { next_ = a & (thumb_ ? ~1u : ~3u); }
    void restoreCpsr() { if (bank_) setCpsr(spsr_[bank_]); }
    u32 userReg(int n) const;
    void setUserReg(int n, u32 v);

    bool translate(u32 va, Access kind, bool priv, u32& pa, u32& status, u32& cb);
    bool translateMmu(u32 mva, Access kind, bool priv, u32& pa, u32& status, u32& cb);
    bool checkMpu(u32 va, Access kind, bool priv, u32& cb) const;
    void describe(TlbEntry& e, u32 va, u32 pa, Access kind, u32 cb);
    void cacheMiss(u8* line, bool data, u32 fill);
    void emptyCaches(bool code, bool data);
    void loadUse(u32 rd, u32 stall);
    static bool uses(bool thumb, u32 op, u32 rd);
    void one();
    void takeInterrupt();
    void trace();
    bool fill(TlbEntry& e, u32 va, Access kind, bool priv);
    void dataAbort(u32 va, u32 status);
    template <int B, bool Burst = false> bool load(u32 va, u32& out, bool priv);
    template <int B> bool store(u32 va, u32 v, bool priv);
    template <bool Burst> bool load32(u32 va, u32& out) { return load<4, Burst>(va, out, privileged()); }
    bool store32(u32 va, u32 v) { return store<4>(va, v, privileged()); }
    bool refillFetch(u32 va);
    void loopedBack();
    static constexpr u32 SETTLE = 16, GIVE_UP = 0x80000000u; // for loopCount_
    bool onlyWaits(u32 from, u32 to) const;
    static u32 writes(bool thumb, u32 op);
    static u32 steps(bool thumb, u32 op);

    void execThumb(u32 op);
    u32 cp15Read(u32 op);
    void cp15Write(u32 op, u32 v);

    Bus& bus_;
    const Model model_;

    u32 r_[16] = {};
    u32 next_ = 0, cur_ = 0;
    u32 n_ = 0, z_ = 0, c_ = 0, v_ = 0;
    bool thumb_ = false, intr_ = false, halted_ = false, irqLine_ = false, fiqLine_ = false;
    u32 ifMask_ = 0xC0, mode_ = SVC;
    int bank_ = 0;
    u64 cycles_ = 0, stopAt_ = 0;

    // Banks: 0 usr/sys, 1 fiq, 2 irq, 3 svc, 4 abt, 5 und
    u32 bank13_[6] = {}, bank14_[6] = {}, spsr_[6] = {};
    u32 usr8_[5] = {}, fiq8_[5] = {};

    // CP15
    u32 control_ = 0, ttb_ = 0, dacr_ = 0, dfsr_ = 0, ifsr_ = 0, far_ = 0, pid_ = 0;
    u32 lockdown_[2] = {}, cacheable_[2] = {}, bufferable_ = 0, mpuPerm_[2] = {}, mpuRegion_[2][8] = {};

    // Idle-loop detection (loopedBack)
    u32 loopTo_ = ~0u, loopFrom_ = 0, loopCount_ = 0, loopRegs_[16] = {};

    u32 fetchTag_ = ~0u, fetchPa_ = 0;
    u8* fetchHost_ = nullptr;
    TlbEntry tlb_[2][3][TLB_SIZE];

    // Caches, for timing only (memory is always up to date): 8 sets of 64 lines each,
    // replaced in turn. lines_ has flags for every 32 bytes of cacheable memory.
    enum : u8 { IN_CODE = 1, IN_DATA = 2, DIRTY = 4 };
    std::vector<u8> lines_;
    int victims_[2][8][64];
    u8 next_way_[2][8] = {};
    u32 fetchLine_ = ~0u, ratio_ = 1;
    u8* fetchCached_ = nullptr;
    u8 fetchRead_ = 1, fetchFill_ = 1;
    u32 epoch_ = 0; // counts flushTlb()
    std::unique_ptr<struct Jit> jit_;
};

} // namespace gpem
