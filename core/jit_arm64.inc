// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The recompiler for 64-bit ARM hosts. Part of arm9.cpp; see jit.h.

} // namespace gpem
#include <sys/mman.h>
#ifdef __APPLE__
#include <pthread.h>
#endif
namespace gpem {

// Host registers. x0 to x7 are for passing use, x18 belongs to the system.
//   x9-x17, x19-x24  guest r0-r14
//   x25  guest flags, as NZCV in the top bits
//   x26  clocks left before stopAt_
//   x27  the TLB for the current privilege, reads then writes
//   x28  the Arm9        x8  jumps_
enum : u32 { FLAGS = 25, LEFT = 26, TLB = 27, CPU = 28, JUMP = 8, SP = 31, ZR = 31 };
static constexpr u32 host(u32 guest) { return guest <= 8 ? 9 + guest : 10 + guest; }

struct Label {
    u32* at = nullptr;
    std::vector<u32*> from;
};

struct Emitter {
    u32* p;
    void w(u32 v) { *p++ = v; }

    static u32 aim(u32 op, s64 d) { // puts a distance, in instructions, into a branch
        if ((op & 0x7C000000) == 0x14000000) return op | (static_cast<u32>(d) & 0x3FFFFFF);
        if ((op & 0x7E000000) == 0x36000000) return op | (static_cast<u32>(d) & 0x3FFF) << 5;
        return op | (static_cast<u32>(d) & 0x7FFFF) << 5;
    }
    void to(u32 op, Label& l) {
        if (l.at) { w(aim(op, l.at - p)); return; }
        l.from.push_back(p);
        w(op);
    }
    void to(u32 op, const u32* at) { w(aim(op, at - p)); }
    void bind(Label& l) {
        l.at = p;
        for (u32* f : l.from) *f = aim(*f, p - f);
        l.from.clear();
    }
    void b(Label& l) { to(0x14000000, l); }
    void bcc(u32 cc, Label& l) { to(0x54000000 | cc, l); }
    void cbnz(u32 r, Label& l) { to(0x35000000 | r, l); }
    void cbnzx(u32 r, Label& l) { to(0xB5000000 | r, l); }
    void tbz(u32 r, u32 bit, Label& l) { to(0x36000000 | bit << 19 | r, l); }

    // op: 0 ADD 1 ADDS 2 SUB 3 SUBS
    void addImm(u32 op, u32 d, u32 n, u32 k, bool x = false) { // k: up to 12 bits, or 24 with the low 12 clear
        const bool high = k > 0xFFF;
        w(0x11000000 | u32(x) << 31 | op << 29 | (high ? 1u << 22 | k >> 12 << 10 : k << 10) | n << 5 | d);
    }
    void addReg(u32 op, u32 d, u32 n, u32 m, u32 sh = 0, u32 amt = 0, bool x = false) { w(0x0B000000 | u32(x) << 31 | op << 29 | sh << 22 | m << 16 | amt << 10 | n << 5 | d); }
    // op: 0 AND 1 ORR 2 EOR 3 ANDS
    void logic(u32 op, u32 d, u32 n, u32 m, u32 sh = 0, u32 amt = 0, bool invert = false, bool x = false) {
        w(0x0A000000 | u32(x) << 31 | op << 29 | sh << 22 | u32(invert) << 21 | m << 16 | amt << 10 | n << 5 | d);
    }
    // Immediates for those are a run of ones, rotated, and perhaps repeated.
    static bool pattern(u32 v, u32& bits) {
        if (!v || v == ~0u) return false;
        u32 size = 32;
        while (size > 2) {
            const u32 half = size / 2, m = (1u << half) - 1;
            if ((v & m) != (v >> half & m)) break;
            size = half;
        }
        const u32 m = size == 32 ? ~0u : (1u << size) - 1;
        const u32 e = v & m;
        for (u32 r = 0; r < size; r++) {
            const u32 t = ((e << r) | (r ? e >> (size - r) : 0)) & m; // e rotated left by r
            if (t & (t + 1)) continue;
            const u32 ones = static_cast<u32>(__builtin_popcount(t));
            bits = r << 16 | ((~(size * 2 - 1) & 0x3F) | (ones - 1)) << 10;
            return true;
        }
        return false;
    }
    bool logicImm(u32 op, u32 d, u32 n, u32 k) {
        u32 bits;
        if (!pattern(k, bits)) return false;
        w(0x12000000 | op << 29 | bits | n << 5 | d);
        return true;
    }
    void mov(u32 d, u32 m) { if (d != m) logic(1, d, ZR, m); }
    void imm(u32 d, u32 v) {
        if (!(v >> 16)) w(0x52800000 | v << 5 | d);
        else if (!(~v >> 16)) w(0x12800000 | (~v & 0xFFFF) << 5 | d);
        else if (!(v & 0xFFFF)) w(0x52A00000 | (v >> 16) << 5 | d);
        else { w(0x52800000 | (v & 0xFFFF) << 5 | d); w(0x72A00000 | (v >> 16) << 5 | d); }
    }
    void ubfx(u32 d, u32 n, u32 lsb, u32 width) { w(0x53000000 | lsb << 16 | (lsb + width - 1) << 10 | n << 5 | d); }
    void bfi(u32 d, u32 n, u32 lsb, u32 width) { w(0x33000000 | ((32 - lsb) & 31) << 16 | (width - 1) << 10 | n << 5 | d); }
    void lsrx(u32 d, u32 n, u32 k) { w(0xD340FC00 | k << 16 | n << 5 | d); }
    void csel(u32 d, u32 n, u32 m, u32 cc, bool x = false) { w(0x1A800000 | u32(x) << 31 | m << 16 | cc << 12 | n << 5 | d); }
    void shiftBy(u32 type, u32 d, u32 n, u32 m, bool x) { w(0x1AC02000 | u32(x) << 31 | m << 16 | type << 10 | n << 5 | d); }

    bool good = true; // or the block can't be used
    void fits(u32 off, u32 size, u32 most) { if (off % size || off / size > most) good = false; }
    void ldrw(u32 t, u32 n, u32 off) { fits(off, 4, 4095); w(0xB9400000 | off / 4 << 10 | n << 5 | t); }
    void strw(u32 t, u32 n, u32 off) { fits(off, 4, 4095); w(0xB9000000 | off / 4 << 10 | n << 5 | t); }
    void ldrx(u32 t, u32 n, u32 off) { fits(off, 8, 4095); w(0xF9400000 | off / 8 << 10 | n << 5 | t); }
    void strx(u32 t, u32 n, u32 off) { fits(off, 8, 4095); w(0xF9000000 | off / 8 << 10 | n << 5 | t); }
    void ldrb(u32 t, u32 n, u32 off) { fits(off, 1, 4095); w(0x39400000 | off << 10 | n << 5 | t); }
    void strb(u32 t, u32 n, u32 off) { fits(off, 1, 4095); w(0x39000000 | off << 10 | n << 5 | t); }
    void ldpw(u32 a, u32 b, u32 n, u32 off) { fits(off, 4, 63); w(0x29400000 | (off / 4 & 127) << 15 | b << 10 | n << 5 | a); }
    void stpw(u32 a, u32 b, u32 n, u32 off) { fits(off, 4, 63); w(0x29000000 | (off / 4 & 127) << 15 | b << 10 | n << 5 | a); }
    void ldpx(u32 a, u32 b, u32 n, u32 off) { fits(off, 8, 63); w(0xA9400000 | (off / 8 & 127) << 15 | b << 10 | n << 5 | a); }
    void stpx(u32 a, u32 b, u32 n, u32 off) { fits(off, 8, 63); w(0xA9000000 | (off / 8 & 127) << 15 | b << 10 | n << 5 | a); }
    void literal(u32 t, const u32* at) { w(0x58000000 | (static_cast<u32>(at - p) & 0x7FFFF) << 5 | t); }
    void readFlags(u32 t) { w(0xD53B4200 | t); }
    void setFlags(u32 t) { w(0xD51B4200 | t); }
};

// ---------------------------------------------------------------- one block

struct Translator : Emitter {
    enum : u8 { V = 1, C = 2, Z = 4, N = 8, ALL = 15 };
    enum Kind : u8 { DP, MUL, MULL, LOAD, STORE, LDM, STM, BRANCH, BX, BLTAIL, READ_CPSR, SET_FLAGS, OTHER, END };
    struct In {
        u32 va = 0, op = 0, k = 0;       // k: a constant, an offset, or where a branch goes
        Kind kind = OTHER;
        u8 cc = 14, dp = 0, rd = 0, rn = 0, rm = 0, rs = 0, sh = 0, amt = 0, bytes = 4;
        int8_t carry = -1;                   // what a rotated constant makes of the carry
        bool s = false, imm = false, byReg = false, pre = true, up = true, wb = false, sign = false, link = false, add = false, loops = false;
        u16 list = 0;
        u8 reads = 0, writes = 0, live = 0; // flags. live: needed afterwards
        u16 cost = 0, worst = 0;         // clocks, beyond the fetch
        bool line = false;
    };

    Jit& j;
    Arm9& c;
    const bool thumb;
    const u32 size, fetchCost;
    const u8* page;                      // the code
    u32 *pool, poolUsed = 1;             // constants; the first is where the cache's flags are
    std::vector<In> code;
    u8 hostHas = 0;                      // guest flags that the host's own hold too
    u32 used = 0, worst = 0, most = 0;   // clocks so far, at most, and at most when the last one starts

    struct Later { Label from, back; int what; u32 a; Later* other = nullptr; u32 b = 0; };
    std::vector<std::unique_ptr<Later>> later;

    Translator(Jit& j, u32 cost) : Emitter{.p = j.at_}, j(j), c(j.c_), thumb(j.c_.thumb_), size(thumb ? 2 : 4), fetchCost(cost), page(j.c_.fetchHost_) {}

    u32 off(const void* field) const { return static_cast<u32>(static_cast<const char*>(field) - reinterpret_cast<const char*>(&c)); }

    // ------------------------------------------------ decoding

    static u8 conditionReads(u32 cc) {
        static const u8 t[16] = {Z, Z, C, C, N, N, V, V, C | Z, C | Z, N | V, N | V, N | Z | V, N | Z | V, 0, 0};
        return t[cc];
    }

    u32 fetch(u32 va) const { u32 op = 0; std::memcpy(&op, page + (va & 0x3FF), size); return op; }
    u16 stall(const In& i, u32 rd, u32 clocks) const {
        const u32 next = i.va + size;
        return next >> 10 == i.va >> 10 && Arm9::uses(thumb, fetch(next), rd) ? static_cast<u16>(clocks) : 0;
    }
    static bool logical(u32 op) { return op < 2 || op == 8 || op == 9 || op >= 12; }
    static bool compares(u32 op) { return op >= 8 && op <= 11; }

    void dpFlags(In& i) const {
        const bool rrx = !i.imm && !i.byReg && i.sh == 3 && !i.amt;
        if ((i.dp >= 5 && i.dp <= 7) || rrx) i.reads |= C;
        if (!i.s) return;
        if (!logical(i.dp)) { i.writes = ALL; return; }
        i.writes = N | Z;
        if (i.imm ? i.carry >= 0 : i.byReg || i.sh || i.amt) i.writes |= C;
        if (i.byReg) i.reads |= C; // it stays as it was if the amount is 0
    }

    void decodeArm(In& i) const {
        const u32 op = i.op, hi = op >> 20 & 0xFF, lo = op >> 4 & 15;
        i.cc = op >> 28;
        i.rn = op >> 16 & 15; i.rd = op >> 12 & 15; i.rm = op & 15; i.rs = op >> 8 & 15;
        if (i.cc == 15) { i.kind = END; return; }
        const bool status = (hi & 0x19) == 0x10;
        switch (hi >> 5) {
            case 0:
                if (lo == 9) {
                    if ((hi & 0xFC) == 0) { // rd and rn change places
                        std::swap(i.rd, i.rn);
                        if (i.rd == 15 || i.rn == 15 || i.rm == 15 || i.rs == 15) return;
                        i.kind = MUL; i.add = hi & 2; i.s = hi & 1; i.sign = true;
                        i.cost = i.worst = 5;
                        if (i.s) i.writes = N | Z;
                    } else if ((hi & 0xF8) == 8) {
                        if (i.rd == 15 || i.rn == 15 || i.rm == 15 || i.rs == 15) return;
                        i.kind = MULL; i.sign = hi & 4; i.add = hi & 2; i.s = hi & 1;
                        i.cost = i.worst = 6;
                        if (i.s) i.writes = N | Z;
                    } else if ((hi & 0xFB) != 0x10) i.kind = END;
                    return;
                }
                if ((lo & 9) == 9) {
                    if (!(hi & 1) && lo != 0xB) { i.kind = END; return; }
                    i.pre = hi & 16; i.up = hi & 8; i.wb = !i.pre || (hi & 2);
                    if (i.rd == 15 || (i.rn == 15 && i.wb)) { i.kind = i.rd == 15 && (hi & 1) ? END : OTHER; return; }
                    i.imm = hi & 4;
                    i.k = (op >> 4 & 0xF0) | (op & 15);
                    if (!i.imm && i.rm == 15) return;
                    i.sh = i.amt = 0;
                    i.kind = hi & 1 ? LOAD : STORE;
                    i.bytes = lo == 0xD ? 1 : 2;
                    i.sign = lo != 0xB;
                    if (i.kind == LOAD) i.cost = i.worst = stall(i, i.rd, 2);
                    return;
                }
                if (status) {
                    if (hi == 0x10 && lo == 0 && i.rd != 15) i.kind = READ_CPSR;
                    else if (hi == 0x12 && lo == 0 && (op >> 16 & 15) == 8 && i.rm != 15) { i.kind = SET_FLAGS; i.writes = ALL; }
                    else if (lo == 0) i.kind = hi & 2 ? END : OTHER;
                    else if (lo == 1 && hi == 0x12) { i.kind = BX; i.cost = i.worst = 2; }
                    else i.kind = END;
                    return;
                }
                i.byReg = lo & 1;
                if (i.byReg && i.rs == 15) { i.kind = i.rd == 15 && !compares(hi >> 1 & 15) ? END : OTHER; return; }
                i.sh = lo >> 1 & 3;
                i.amt = op >> 7 & 31;
                break;
            case 1:
                if (status) { i.kind = END; return; }
                i.imm = true;
                i.k = ror(op & 0xFF, op >> 7 & 30);
                if (op >> 7 & 30) i.carry = static_cast<int8_t>(i.k >> 31);
                break;
            case 2: case 3: {
                if ((hi >> 5) == 3 && (lo & 1)) { i.kind = END; return; }
                const bool load = hi & 1;
                i.pre = hi & 16; i.up = hi & 8; i.wb = !i.pre || (hi & 2);
                i.bytes = hi & 4 ? 1 : 4;
                i.imm = !(hi & 32);
                i.k = op & 0xFFF;
                i.sh = op >> 5 & 3; i.amt = op >> 7 & 31;
                const bool user = !i.pre && (hi & 2);
                if (user || (i.rn == 15 && i.wb) || (load && i.rd == 15 && i.bytes == 1) || (!i.imm && (i.rm == 15 || (i.sh == 3 && !i.amt)))) {
                    i.kind = load && i.rd == 15 ? END : OTHER;
                    return;
                }
                i.kind = load ? LOAD : STORE;
                if (load) i.cost = i.worst = i.rd == 15 ? 4 : stall(i, i.rd, i.bytes == 1 ? 2 : 1);
                return;
            }
            case 4: multiple(i, op); return;
            case 5: {
                const s32 d = static_cast<s32>(op << 8) >> 6;
                i.kind = BRANCH;
                i.link = hi & 16;
                i.k = (i.va + 8 + static_cast<u32>(d)) & ~3u;
                i.loops = d < -8 && d > -72;
                if (i.link && i.loops) { i.kind = END; return; }
                i.cost = i.worst = 2;
                return;
            }
            case 6: i.kind = OTHER; return; // floating point, perhaps
            default: i.kind = (hi & 0x10) ? END : lo & 1 ? (i.rs == 15 ? END : OTHER) : OTHER; return;
        }
        i.dp = hi >> 1 & 15;
        i.s = (hi & 1);
        i.kind = DP;
        if (i.rd == 15 && !compares(i.dp)) {
            if (i.s) { i.kind = END; return; }
            i.cost = 2;
        }
        if (i.byReg) i.cost++;
        i.worst = i.cost;
        dpFlags(i);
    }

    // LDM and STM, in ARM's form
    void multiple(In& i, u32 op) const {
        const bool load = op & 1 << 20, s = op & 1 << 22;
        i.rn = op >> 16 & 15;
        i.list = static_cast<u16>(op);
        i.pre = op & 1 << 24; i.up = op & 1 << 23; i.wb = op & 1 << 21;
        i.kind = OTHER;
        if (load && (!i.list || i.list & 0x8000)) i.kind = END;
        if (s || !i.list || i.rn == 15 || (i.wb && (i.list >> i.rn & 1)) || (!load && (i.list & 0x8000))) return;
        i.kind = load ? LDM : STM;
        const u32 n = static_cast<u32>(__builtin_popcount(i.list));
        i.cost = i.worst = static_cast<u16>((n > 1 ? n - 1 : 1) + (i.list & 0x8000 ? 3 : 0));
    }

    void decodeThumb(In& i, const In* before) const {
        const u32 op = i.op, d = op & 7, s = op >> 3 & 7, o = op >> 6 & 7, imm5 = op >> 6 & 31, imm8 = op & 0xFF, h = op >> 8 & 7;
        const u32 pc = i.va + 4;
        auto dp = [&](u32 code, bool flags, u32 rd, u32 rn) { i.kind = DP; i.dp = static_cast<u8>(code); i.s = flags; i.rd = static_cast<u8>(rd); i.rn = static_cast<u8>(rn); };
        auto constant = [&](u32 k) { i.imm = true; i.k = k; };
        auto mem = [&](bool load, u32 bytes, u32 rd, u32 rn, u32 k) {
            i.kind = load ? LOAD : STORE; i.bytes = static_cast<u8>(bytes); i.rd = static_cast<u8>(rd); i.rn = static_cast<u8>(rn); constant(k);
            if (load) i.cost = i.worst = stall(i, rd, bytes == 4 ? 1 : 2);
        };
        switch (op >> 11) {
            case 0: case 1: case 2: dp(13, true, d, 0); i.rm = static_cast<u8>(s); i.sh = static_cast<u8>(op >> 11); i.amt = static_cast<u8>(imm5); break;
            case 3: dp(op & 0x200 ? 2 : 4, true, d, s); if (op & 0x400) constant(o); else i.rm = static_cast<u8>(o); break;
            case 4: dp(13, true, h, 0); constant(imm8); break;
            case 5: dp(10, true, 0, h); constant(imm8); break;
            case 6: dp(4, true, h, h); constant(imm8); break;
            case 7: dp(2, true, h, h); constant(imm8); break;
            case 8:
                if (op & 0x400) {
                    const u32 rd = d | (op >> 4 & 8);
                    i.rm = op >> 3 & 15;
                    switch (op >> 8 & 3) {
                        case 0: dp(4, false, rd, rd); break;
                        case 1: dp(10, true, 0, rd); break;
                        case 2: dp(13, false, rd, 0); break;
                        default: i.kind = op & 0x80 ? END : BX; i.cost = i.worst = 2; return;
                    }
                    if (i.dp != 10 && rd == 15) i.cost = i.worst = 2;
                    break;
                }
                i.rm = static_cast<u8>(s);
                switch (op >> 6 & 15) {
                    case 0: dp(0, true, d, d); break;
                    case 1: dp(1, true, d, d); break;
                    case 2: case 3: case 4: case 7:
                        dp(13, true, d, 0);
                        i.byReg = true; i.rs = static_cast<u8>(s); i.rm = static_cast<u8>(d);
                        i.sh = (op >> 6 & 15) == 7 ? 3 : static_cast<u8>((op >> 6 & 15) - 2);
                        i.cost = i.worst = 1;
                        break;
                    case 5: dp(5, true, d, d); break;
                    case 6: dp(6, true, d, d); break;
                    case 8: dp(8, true, 0, d); break;
                    case 9: dp(3, true, d, s); constant(0); break;
                    case 10: dp(10, true, 0, d); break;
                    case 11: dp(11, true, 0, d); break;
                    case 12: dp(12, true, d, d); break;
                    case 13: i.kind = MUL; i.s = i.sign = true; i.rd = i.rs = static_cast<u8>(d); i.writes = N | Z; i.cost = i.worst = 5; return;
                    case 14: dp(14, true, d, d); break;
                    default: dp(15, true, d, 0); break;
                }
                break;
            case 9: mem(true, 4, h, 15, 0); i.k = ((pc & ~3u) + imm8 * 4) - pc; return;
            case 10: case 11: {
                static const u8 bytes[8] = {4, 2, 1, 1, 4, 2, 1, 2};
                const u32 k = op >> 9 & 7;
                mem(k >= 3, bytes[k], d, s, 0);
                i.imm = false; i.rm = static_cast<u8>(o); i.sign = k == 3 || k == 7;
                i.cost = i.worst = 0;
                return;
            }
            case 12: mem(false, 4, d, s, imm5 * 4); return;
            case 13: mem(true, 4, d, s, imm5 * 4); return;
            case 14: mem(false, 1, d, s, imm5); return;
            case 15: mem(true, 1, d, s, imm5); return;
            case 16: mem(false, 2, d, s, imm5 * 2); return;
            case 17: mem(true, 2, d, s, imm5 * 2); return;
            case 18: mem(false, 4, h, 13, imm8 * 4); return;
            case 19: mem(true, 4, h, 13, imm8 * 4); return;
            case 20: dp(13, false, h, 0); constant((pc & ~3u) + imm8 * 4); break;
            case 21: dp(4, false, h, 13); constant(imm8 * 4); break;
            case 22:
                if ((op & 0xF00) == 0) { dp(op & 0x80 ? 2 : 4, false, 13, 13); constant((op & 0x7F) * 4); break; }
                if ((op & 0x600) == 0x400) multiple(i, 0x092D0000 | imm8 | (op & 0x100 ? 0x4000 : 0)); else i.kind = END;
                return;
            case 23: if ((op & 0x600) == 0x400) multiple(i, 0x08BD0000 | imm8 | (op & 0x100 ? 0x8000 : 0)); else i.kind = END; return;
            case 24: multiple(i, 0x08A00000 | h << 16 | imm8); return;
            case 25: multiple(i, 0x08B00000 | h << 16 | imm8); return;
            case 26: case 27: {
                if ((op >> 8 & 15) >= 14) { i.kind = END; return; }
                const s32 far = static_cast<s32>(op << 24) >> 23;
                i.kind = BRANCH; i.cc = op >> 8 & 15; i.k = (pc + static_cast<u32>(far)) & ~1u;
                i.loops = far < -4 && far > -40;
                i.cost = i.worst = 2;
                return;
            }
            case 28: {
                const s32 far = static_cast<s32>(op << 21) >> 20;
                i.kind = BRANCH; i.k = (pc + static_cast<u32>(far)) & ~1u;
                i.loops = far < -4 && far > -40;
                i.cost = i.worst = 2;
                return;
            }
            case 29: i.kind = END; return;
            case 30: dp(13, false, 14, 0); constant(pc + static_cast<u32>(static_cast<s32>(op << 21) >> 9)); break;
            default:
                i.cost = i.worst = 2;
                i.kind = BLTAIL;
                i.k = (op & 0x7FF) * 2;
                if (before && before->op >> 11 == 30) { i.kind = BRANCH; i.link = true; i.k = (before->k + i.k) & ~1u; }
                return;
        }
        if (i.kind == DP) dpFlags(i);
    }

    static bool ends(const In& i) {
        switch (i.kind) {
            case END: case BLTAIL: return true;
            case BRANCH: case BX: return i.cc == 14;
            case DP: return i.rd == 15 && !compares(i.dp) && i.cc == 14;
            case LOAD: return i.rd == 15 && i.cc == 14;
            case LDM: return (i.list & 0x8000) && i.cc == 14;
            default: return false;
        }
    }

    void decode(u32 va) {
        for (int n = 0; n < Jit::MOST; n++, va += size) {
            In i;
            i.va = va;
            i.op = fetch(va);
            if (thumb) decodeThumb(i, code.empty() ? nullptr : &code.back()); else decodeArm(i);
            i.line = fetchCost == 0 && (n == 0 || !(va & 31));
            i.reads |= conditionReads(i.cc);
            // Anything that can leave the block, or be handed over, needs them all right.
            if (i.line || (i.kind != DP && i.kind != MUL && i.kind != MULL && i.kind != SET_FLAGS)) i.reads = ALL;
            if (i.kind == DP && i.rd == 15 && !compares(i.dp)) i.reads = ALL;
            if (i.kind == STORE) i.worst = static_cast<u16>(i.worst + 12);
            code.push_back(i);
            if (ends(i) || !((va + size) & 0x3FF)) break;
        }
        u8 live = ALL;
        for (size_t n = code.size(); n--;) {
            In& i = code[n];
            i.live = live;
            if (i.cc == 14) live &= ~i.writes;
            live |= i.reads;
        }
        for (const In& i : code) { most = worst; worst += 1 + fetchCost + i.worst; }
    }

    // ------------------------------------------------ pieces

    void hostFlags(u8 need) { if (need & ~hostHas) { setFlags(FLAGS); hostHas = ALL; } }
    u32 reg(u32 n, const In& i, u32 spare) {
        if (n != 15) return host(n);
        imm(spare, i.va + size * 2 + (i.byReg ? 4 : 0));
        return spare;
    }
    void spend(u32 clocks) { if (clocks) addImm(2, LEFT, LEFT, clocks, true); }

    Later& postpone(int what, u32 a) {
        later.push_back(std::make_unique<Later>());
        later.back()->what = what;
        later.back()->a = a;
        return *later.back();
    }
    u32 site(const In& i, bool line, bool end) {
        // `used` is up to and including its fetch, and a conditional instruction's own cost is left out of it.
        const u32 after = used + (i.cc == 14 ? i.cost : 0);
        j.sites_.push_back({i.va, i.op, static_cast<u16>(used), static_cast<u16>(after), static_cast<u16>(most > worst ? most - worst : 0), static_cast<u8>(size), line, end});
        return static_cast<u32>(j.sites_.size() - 1);
    }
    enum { HAND_OVER, THROUGH, RELOOP, UNCACHED, COUNT, FILL, THROUGH_MANY };
    // What must be left, beyond the cost, to do something that isn't allowed for and carry on.
    u32 needed(const In& i, const Later& slow) const {
        const Jit::Site& s = j.sites_[slow.a];
        return s.after + s.rest + 1u + (i.cc == 14 ? 0u : i.cost);
    }

    // To an address and state: w0 has them, as a key.
    void dispatch() { to(0x14000000, j.dispatch_); }
    void go(u32 key) {
        if (key >> 10 == code[0].va >> 10) { // in this page, so whatever is there can be reached directly
            j.links_.push_back(p);
            const u32 id = static_cast<u32>(j.links_.size() - 1);
            Label stub;
            b(stub); // changed later
            bind(stub);
            imm(0, key);
            imm(1, id + 2);
            to(0x14000000, j.leave_);
        } else {
            imm(0, key);
            dispatch();
        }
    }
    void keyFrom(u32 r) { // from an address that keeps the state as it is
        if (thumb) logicImm(1, 0, r, 1); else logicImm(0, 0, r, ~3u);
    }

    // New N and Z are in the host's flags; and, if asked, the carry is bit 0 of `carry`.
    void keepNZ(const In& i, u32 carry) {
        const u8 want = i.live & i.writes;
        if (want & (N | Z)) {
            if (i.live & ~(N | Z)) { readFlags(1); w(0xD35EFC00 | 1 << 5 | 1); bfi(FLAGS, 1, 30, 2); }
            else readFlags(FLAGS);
        }
        if (want & C) bfi(FLAGS, carry, 29, 1);
        hostHas = want & (N | Z);
    }

    // ------------------------------------------------ instructions

    struct Operand { bool imm = false; u32 k = 0, r = 0, sh = 0, amt = 0; };

    Operand shifter(const In& i, bool wantCarry) { // leaves the carry in w3
        Operand o;
        if (i.imm) {
            o.imm = true; o.k = i.k;
            if (wantCarry) imm(3, static_cast<u32>(i.carry));
            return o;
        }
        const u32 m = reg(i.rm, i, 6);
        o.r = m;
        if (!i.byReg) {
            o.sh = i.sh; o.amt = i.amt;
            switch (i.sh) {
                case 0: if (wantCarry && i.amt) ubfx(3, m, 32 - i.amt, 1); break;
                case 1: case 2:
                    if (wantCarry) ubfx(3, m, i.amt ? i.amt - 1 : 31, 1);
                    if (!i.amt) { if (i.sh == 1) { o.r = ZR; o.sh = 0; } else o.amt = 31; }
                    break;
                default:
                    if (wantCarry) ubfx(3, m, i.amt ? i.amt - 1 : 0, 1);
                    if (!i.amt) { ubfx(1, FLAGS, 29, 1); w(0x13800000 | m << 16 | 1 << 10 | 1 << 5 | 1); o.r = 1; o.sh = 0; } // the carry comes in
            }
            return o;
        }
        logicImm(0, 4, host(i.rs), 0xFF);
        if (i.sh != 3) { // amounts of 32 and more push everything out
            imm(5, 63);
            addImm(3, ZR, 4, 63);
            csel(4, 5, 4, 8); // higher
            hostHas = 0;
        }
        switch (i.sh) {
            case 0: mov32(5, m); shiftBy(0, 1, 5, 4, true); if (wantCarry) lsrx(3, 1, 32); break;
            case 1: mov32(5, m); shiftBy(1, 1, 5, 4, true); if (wantCarry) { addReg(0, 3, ZR, 5, 0, 1, true); shiftBy(1, 3, 3, 4, true); } break;
            case 2: w(0x93407C00 | m << 5 | 5); shiftBy(2, 1, 5, 4, true); if (wantCarry) { addReg(0, 3, ZR, 5, 0, 1, true); shiftBy(2, 3, 3, 4, true); } break;
            default: shiftBy(3, 1, m, 4, false); if (wantCarry) ubfx(3, 1, 31, 1); break;
        }
        if (wantCarry) {
            ubfx(5, FLAGS, 29, 1);
            addImm(3, ZR, 4, 0);
            csel(3, 5, 3, 0); // no shift, no change
            hostHas = 0;
        }
        mov32(1, 1);
        o.r = 1;
        return o;
    }
    void mov32(u32 d, u32 m) { logic(1, d, ZR, m); } // clears the top half
    u32 plain(const Operand& o, u32 spare) { // in a register, unshifted
        if (o.imm) { imm(spare, o.k); return spare; }
        if (!o.amt) return o.r;
        logic(1, spare, ZR, o.r, o.sh, o.amt);
        return spare;
    }

    void dp(const In& i) {
        const u8 want = i.s ? i.live & i.writes : 0;
        if (compares(i.dp) && !want) return;
        const bool onlyCarry = compares(i.dp) && logical(i.dp) && !(want & (N | Z));
        const u32 d = compares(i.dp) ? u32(ZR) : i.rd == 15 ? 0 : host(i.rd);
        const Operand o = shifter(i, logical(i.dp) && (want & C));
        const bool f = want & (logical(i.dp) ? N | Z : ALL);
        const u32 a = i.dp == 13 || i.dp == 15 ? u32(ZR) : reg(i.rn, i, 5);
        switch (i.dp) {
            case 2: case 10: case 4: case 11: {
                const bool minus = i.dp == 2 || i.dp == 10;
                const auto fits = [](u32 k) { return k < 0x1000 || (!(k & 0xFFF) && k < 0x1000000); };
                if (o.imm && fits(o.k)) addImm((minus ? 2 : 0) | f, d, a, o.k);
                else if (o.imm && fits(0 - o.k)) addImm((minus ? 0 : 2) | f, d, a, 0 - o.k); // the same, flags too, as it isn't 0
                else if (o.imm || o.sh == 3) addReg((minus ? 2 : 0) | f, d, a, plain(o, 2));
                else addReg((minus ? 2 : 0) | f, d, a, o.r, o.sh, o.amt);
                break;
            }
            case 3: addReg(2 | f, d, plain(o, 2), a); break;
            case 5: case 6: case 7: {
                const u32 b = plain(o, 2);
                hostFlags(C);
                w((i.dp == 5 ? 0x1A000000 : 0x5A000000) | u32(f) << 29 | (i.dp == 7 ? a : b) << 16 | (i.dp == 7 ? b : a) << 5 | d);
                break;
            }
            case 13: case 15:
                if (o.imm) imm(d, i.dp == 13 ? o.k : ~o.k);
                else logic(1, d, ZR, o.r, o.sh, o.amt, i.dp == 15);
                break;
            default: {
                if (onlyCarry) break;
                const u32 op = i.dp == 1 || i.dp == 9 ? 2 : i.dp == 12 ? 1 : 0; // EOR, ORR, AND
                const u32 to = i.dp == 9 ? 0 : d;
                const u32 kind = op == 0 && f ? 3 : op;
                if (!(o.imm && logicImm(kind, to, a, i.dp == 14 ? ~o.k : o.k))) {
                    if (o.imm) logic(kind, to, a, plain(o, 2), 0, 0, i.dp == 14);
                    else logic(kind, to, a, o.r, o.sh, o.amt, i.dp == 14);
                }
            }
        }
        if (logical(i.dp) && want) {
            const bool done = i.dp == 0 || i.dp == 8 || i.dp == 14;
            const u32 r = i.dp == 9 ? 0 : d;
            if (f && !done) logic(3, ZR, r, r);
            if (!f) hostHas &= ~C;
            keepNZ(i, 3);
        } else if (f) {
            readFlags(FLAGS);
            hostHas = ALL;
        }
        if (i.rd == 15 && !compares(i.dp)) { keyFrom(0); leave(i); dispatch(); }
    }

    // Before leaving for good: everything up to and including this instruction.
    void leave(const In& i) { spend(used + i.cost); }

    void multiplyClocks(u32 r, bool sign) { // gives back what the multiplier didn't need
        if (sign) { logic(2, 1, r, r, 2, 31); logicImm(1, 1, 1, 1); } else logicImm(1, 1, r, 1);
        w(0x5AC01000 | 1 << 5 | 1); // CLZ
        addReg(0, LEFT, LEFT, 1, 1, 3, true);
    }
    void mul(const In& i) {
        multiplyClocks(host(i.rs), true);
        w(0x1B000000 | host(i.rs) << 16 | (i.add ? host(i.rn) : u32(ZR)) << 10 | host(i.rm) << 5 | host(i.rd));
        if (i.s && (i.live & i.writes)) { logic(3, ZR, host(i.rd), host(i.rd)); keepNZ(i, 0); }
    }
    void mull(const In& i) { // rn is the high half, rd the low
        multiplyClocks(host(i.rs), i.sign);
        u32 a = ZR;
        if (i.add) { mov32(2, host(i.rd)); w(0xB3607C00 | host(i.rn) << 5 | 2); a = 2; } // BFI x2, high, 32, 32
        w((i.sign ? 0x9B200000 : 0x9BA00000) | host(i.rs) << 16 | a << 10 | host(i.rm) << 5 | 2);
        mov32(host(i.rd), 2);
        lsrx(host(i.rn), 2, 32);
        if (i.s && (i.live & i.writes)) { logic(3, ZR, 2, 2, 0, 0, false, true); keepNZ(i, 0); }
    }

    // Finds the page: x4 is its memory, x5 its lines, x1 the entry. Hands over if it isn't there,
    // or the address isn't aligned.
    void lookUp(u32 va, bool write, u32 bytes, Label& slow, u32 last = ZR) {
        ubfx(1, va, 10, 10);
        addReg(0, 1, TLB, 1, 0, 5, true);
        if (write) addImm(0, 1, 1, sizeof(Arm9::TlbEntry) * Arm9::TLB_SIZE, true);
        logicImm(0, 2, va, 0xFFFFFC00 | (bytes - 1));
        ldrw(3, 1, 0);
        logic(2, 2, 2, 3);
        if (last != ZR) { logicImm(0, 7, last, 0xFFFFFC00); logic(2, 7, 7, 3); logic(1, 2, 2, 7); }
        cbnz(2, slow);
        ldpx(4, 5, 1, 8);
    }
    void addOffset(const In& i, u32 d, u32 n) {
        if (i.imm) { if (i.k || d != n) addImm(i.up ? 0 : 2, d, n, i.k); return; }
        u32 m = host(i.rm), sh = i.sh, amt = i.amt;
        if (sh && !amt) { if (sh == 1) { m = ZR; sh = 0; } else amt = 31; }
        if (sh == 3) { logic(1, 1, ZR, m, 3, amt); m = 1; sh = amt = 0; }
        addReg(i.up ? 0 : 2, d, n, m, sh, amt);
    }

    void memory(const In& i, Later& slow) {
        const bool load = i.kind == LOAD;
        u32 va = 0;
        const u32 base = i.rn == 15 ? 0 : host(i.rn);
        if (i.rn == 15) {
            if (i.imm) imm(0, i.va + size * 2 + (i.up ? i.k : 0 - i.k));
            else { imm(0, i.va + size * 2); addOffset(i, 0, 0); }
        } else if (i.pre && !(i.imm && !i.k)) addOffset(i, 0, base);
        else va = base;
        lookUp(va, !load, i.bytes, slow.from);
        ubfx(2, va, 5, 5);
        w(0x38606800 | 2 << 16 | 5 << 5 | 3); // LDRB w3, [x5, x2]
        u32 r = i.rd == 15 ? 7 : host(i.rd);
        const bool movedFirst = !i.pre && !i.imm && load && i.rm == i.rd;
        if (load) {
            Later& uncached = postpone(UNCACHED, needed(i, slow));
            uncached.other = &slow;
            tbz(3, 1, uncached.from);
            bind(uncached.back);
            if (movedFirst) addOffset(i, 6, base);
            static const u32 ops[2][5] = {{0, 0x38604800, 0x78604800, 0, 0xB8604800}, {0, 0x38E04800, 0x78E04800, 0, 0}};
            w(ops[i.sign][i.bytes] | va << 16 | 4 << 5 | (i.wb && i.rd == i.rn && i.rd != 15 ? 7 : r));
        } else {
            if (i.rd == 15) imm(7, i.va + 12);
            Later& through = postpone(THROUGH, i.bytes);
            tbz(3, 1, through.from);
            logicImm(1, 3, 3, Arm9::DIRTY);
            w(0x38206800 | 2 << 16 | 5 << 5 | 3); // STRB
            bind(through.back);
            static const u32 ops[5] = {0, 0x38204800, 0x78204800, 0, 0xB8204800};
            w(ops[i.bytes] | va << 16 | 4 << 5 | r);
        }
        if (i.wb) {
            if (i.pre) { if (va == 0) mov(base, 0); }
            else if (movedFirst) mov(base, 6);
            else if (!(load && i.rd == i.rn)) addOffset(i, base, base);
            if (load && i.rd == i.rn && i.rd != 15) mov(r, 7);
        }
        if (load && i.rd == 15) { keyFrom(7); leave(i); dispatch(); }
    }

    void many(const In& i, Later& slow) {
        const bool load = i.kind == LDM;
        const u32 n = static_cast<u32>(__builtin_popcount(i.list)), base = host(i.rn);
        // The lowest address
        if (i.up) { if (i.pre) addImm(0, 0, base, 4); else mov(0, base); }
        else addImm(2, 0, base, i.pre ? n * 4 : n * 4 - 4);
        if (n > 1) addImm(0, 6, 0, n * 4 - 4);
        lookUp(0, !load, 4, slow.from, n > 1 ? 6u : u32(ZR));
        Later* through = nullptr;
        if (!load) {
            through = &postpone(THROUGH_MANY, needed(i, slow));
            through->b = n;
            through->other = &slow;
        }
        for (u32 part = 0; part < 3; part++) { // the lines it covers, in order
            if ((part == 2 && n == 1) || (part == 1 && n <= 8)) continue;
            u32 at = part == 2 ? 6 : 0;
            if (part == 1) { addImm(0, 7, 0, 32); at = 7; }
            Label again;
            bind(again);
            ubfx(2, at, 5, 5);
            w(0x38606800 | 2 << 16 | 5 << 5 | 3);
            if (load) {
                Later& miss = postpone(FILL, needed(i, slow));
                miss.other = &slow;
                miss.back.at = again.at;
                tbz(3, 1, miss.from);
            } else tbz(3, 1, part ? slow.from : through->from);
            if (!load) { logicImm(1, 3, 3, Arm9::DIRTY); w(0x38206800 | 2 << 16 | 5 << 5 | 3); }
        }
        if (through) bind(through->back);
        w(0x8B204000 | 0 << 16 | 4 << 5 | 4); // ADD x4, x4, w0, UXTW
        u32 regs[16], count = 0;
        for (u32 r = 0; r < 16; r++) if (i.list >> r & 1) regs[count++] = r == 15 ? 7 : host(r);
        for (u32 k = 0; k < count; k += 2) {
            if (k + 1 < count) { if (load) ldpw(regs[k], regs[k + 1], 4, k * 4); else stpw(regs[k], regs[k + 1], 4, k * 4); }
            else if (load) ldrw(regs[k], 4, k * 4); else strw(regs[k], 4, k * 4);
        }
        if (i.wb) addImm(i.up ? 0 : 2, base, base, n * 4);
        if (load && (i.list & 0x8000)) { keyFrom(7); leave(i); dispatch(); }
    }

    void branch(const In& i) {
        if (i.loops) {
            // The interpreter looks out for loops that only wait. It has done with this one
            // if it's the last it saw, and it has given up on it.
            const u32 where = off(&c.loopTo_), count = off(&c.loopCount_);
            const u32* wanted = constant(u64(i.va) << 32 | i.k);
            Later& other = postpone(RELOOP, static_cast<u32>(wanted - pool));
            // One that does more than wait is only counted until then. (Its code can't change
            // without this being dropped: see translate.)
            const bool waits = c.onlyWaits(i.k, i.va);
            Later& slow = postpone(COUNT, waits ? Arm9::SETTLE - 1 : Arm9::SETTLE);
            slow.other = &postpone(HAND_OVER, site(i, false, true));
            addImm(0, 1, CPU, where, true);
            ldpw(1, 2, 1, 0);
            w(0xB3607C00 | 2 << 5 | 1);
            literal(2, wanted);
            logic(2, 1, 1, 2, 0, 0, false, true);
            cbnzx(1, other.from);
            ldrw(1, CPU, count);
            tbz(1, 31, slow.from);
            bind(other.back);
            bind(slow.back);
        }
        if (i.link) imm(host(14), thumb ? (i.va + 2) | 1 : i.va + 4);
        leave(i);
        go(i.k | (thumb ? 1 : 0));
    }
    const u32* constant(u64 v) {
        u32* at = pool + poolUsed++ * 2;
        std::memcpy(at, &v, 8);
        return at;
    }

    void one(const In& i) {
        Label skip;
        used += 1 + fetchCost;
        worst += 1 + fetchCost + i.worst;
        if (i.line) {
            Later& miss = postpone(HAND_OVER, site(i, true, ends(i)));
            literal(0, pool);
            ldrb(0, 0, i.va >> 5 & 31);
            tbz(0, 0, miss.from);
            missed = &miss;
        }
        const bool loops = i.kind == BRANCH && i.loops && poolUsed >= 8;
        if (i.kind == OTHER || i.kind == END || loops) { // it checks the condition too
            const u32 s = site(i, false, ends(i));
            imm(0, s);
            to(0x94000000, j.slow_);
            hostHas = ALL;
            if (i.cc == 14) used += i.cost;
            return;
        }
        if (i.cc != 14) { hostFlags(conditionReads(i.cc)); bcc(i.cc ^ 1, skip); }
        const u8 held = hostHas;
        switch (i.kind) {
            case DP: dp(i); break;
            case MUL: mul(i); break;
            case MULL: mull(i); break;
            case READ_CPSR:
                ldrw(1, CPU, off(&c.ifMask_));
                ldrw(2, CPU, off(&c.mode_));
                logic(1, 1, 1, FLAGS);
                logic(1, host(i.rd), 1, 2);
                break;
            case SET_FLAGS: logicImm(0, FLAGS, host(i.rm), 0xF0000000); hostHas = 0; break;
            case LOAD: case STORE: case LDM: case STM: {
                Later& slow = postpone(HAND_OVER, site(i, false, ends(i)));
                if (i.kind == LOAD || i.kind == STORE) memory(i, slow); else many(i, slow);
                if (i.cc != 14 && !leaves(i)) spend(i.cost);
                bind(slow.back);
                break;
            }
            case BRANCH: branch(i); break;
            case BX: {
                const u32 r = i.rm == 15 ? 0 : host(i.rm);
                if (i.rm == 15) imm(0, i.va + size * 2);
                logicImm(0, 1, r, 1);
                strb(1, CPU, off(&c.thumb_));
                logicImm(2, 1, 1, 1);                  // for ARM, bit 1 goes too
                logic(0, 0, r, 1, 0, 1, true);
                leave(i);
                dispatch();
                break;
            }
            case BLTAIL:
                addImm(0, 0, host(14), i.k);
                logicImm(1, 0, 0, 1);
                imm(host(14), (i.va + 2) | 1);
                leave(i);
                dispatch();
                break;
            default: break;
        }
        if (i.cc != 14) {
            if (i.kind != LOAD && i.kind != STORE && i.kind != LDM && i.kind != STM && !leaves(i)) spend(i.cost);
            bind(skip);
            hostHas = leaves(i) ? held : static_cast<u8>(held & (i.writes || i.byReg ? 0 : hostHas));
        } else {
            used += i.cost;
        }
    }
    void fill(Later& l) { // x1: the entry, x5 its lines, x2 the one that's needed
        ldrb(3, 1, offsetof(Arm9::TlbEntry, plain)); // uncached memory of several words is left to the interpreter,
        to(0x35000000 | 3, l.other->from);
        to(0x94000000, j.miss_);
        addImm(2, 3, LEFT, l.a, true);
        if (l.a > 0xFFF) good = false;
        to(0xB7000000 | 31u << 19 | 3, l.other->from); // and so is this if time's too short: it's there now, and paid for
    }
    static bool leaves(const In& i) { In t = i; t.cc = 14; return ends(t); }
    Later* missed = nullptr;

    // Returns where to enter it.
    const u32* run(const u8* lines, Jit::Block& out) {
        const u32 key = c.next_ | (thumb ? 1 : 0);
        if (reinterpret_cast<size_t>(p) & 4) w(0);
        pool = p;
        p += 16;
        std::memcpy(pool, &lines, 8);
        decode(c.next_);
        out.key = key;
        out.code = p;
        const u32 whole = most;
        worst = 0;
        Label tooShort;
        // Every instruction must start with time left, or the interpreter wouldn't have run it.
        addImm(2, 0, LEFT, whole + 1, true);
        to(0x37000000 | 1u << 31 | 31u << 19 | 0, tooShort); // TBNZ x0, 63
        for (size_t n = 0; n < code.size(); n++) {
            missed = nullptr;
            one(code[n]);
            if (missed) bind(missed->back);
        }
        const In& last = code.back();
        if (!ends(last)) { spend(used); go((last.va + size) | (thumb ? 1 : 0)); }
        for (size_t n = 0; n < later.size(); n++) {
            Later& l = *later[n];
            if (l.from.from.empty()) continue; // those that others lead to come later in the list, or have been led to already
            bind(l.from);
            switch (l.what) {
                case HAND_OVER: imm(0, l.a); to(0x94000000, j.slow_); break;
                case THROUGH:
                    ldrb(3, 1, l.a == 4 ? offsetof(Arm9::TlbEntry, cost4) : offsetof(Arm9::TlbEntry, cost2));
                    addReg(2, LEFT, LEFT, 3, 0, 0, true);
                    break;
                case UNCACHED: { // or cached, but not there yet
                    Label miss;
                    ldrb(3, 1, offsetof(Arm9::TlbEntry, plain));
                    to(0x34000000 | 3, miss);
                    addReg(2, 7, LEFT, 3, 0, 0, true);
                    addImm(2, 7, 7, l.a, true);
                    if (l.a > 0xFFF) good = false;
                    to(0xB7000000 | 31u << 19 | 7, l.other->from); // not enough time left for that
                    addReg(2, LEFT, LEFT, 3, 0, 0, true);
                    b(l.back);
                    bind(miss);
                    fill(l);
                    break;
                }
                case FILL: fill(l); break;
                case THROUGH_MANY: { // none of its lines is there: w3 has the first one's flags, w6 the last word
                    const u32 n = l.b;
                    if (n > 8) { addImm(0, 7, 0, 32); ubfx(2, 7, 5, 5); w(0x38606800 | 2 << 16 | 5 << 5 | 3); to(0x37000000 | 1 << 19 | 3, l.other->from); }
                    if (n > 1) { ubfx(2, 6, 5, 5); w(0x38606800 | 2 << 16 | 5 << 5 | 3); to(0x37000000 | 1 << 19 | 3, l.other->from); }
                    ldrb(3, 1, offsetof(Arm9::TlbEntry, cost4));
                    imm(2, n);
                    w(0x9BA08000 | 2 << 16 | LEFT << 10 | 3 << 5 | 7); // UMSUBL x7, w3, w2, LEFT
                    addImm(2, 2, 7, l.a, true);
                    if (l.a > 0xFFF) good = false;
                    to(0xB7000000 | 31u << 19 | 2, l.other->from);
                    logic(1, LEFT, ZR, 7, 0, 0, false, true);
                    break;
                }
                case COUNT: // w1: how many times round so far
                    addImm(0, 1, 1, 1);
                    addImm(3, ZR, 1, l.a);
                    bcc(8, l.other->from); // the interpreter watches from here
                    if (l.a == Arm9::SETTLE) { imm(2, Arm9::GIVE_UP); csel(1, 1, 2, 3); }
                    strw(1, CPU, off(&c.loopCount_));
                    break;
                case RELOOP:
                    literal(2, pool + l.a);
                    lsrx(3, 2, 32);
                    addImm(0, 1, CPU, off(&c.loopTo_), true);
                    stpw(2, 3, 1, 0);
                    strw(ZR, CPU, off(&c.loopCount_));
                    break;
            }
            if (l.back.at) b(l.back);
        }
        bind(tooShort);
        imm(1, 1);
        w(0x14000002);
        out.gone = p;
        imm(1, 0);
        imm(0, key);
        to(0x14000000, j.leave_);
        return out.code;
    }
};

// ---------------------------------------------------------------- what they share

bool Jit::thunks() {
    Emitter e{.p = at_};
    auto off = [&](const void* f) { return static_cast<u32>(static_cast<const char*>(f) - reinterpret_cast<const char*>(&c_)); };
    const u32 regs = off(&c_.r_[0]);
    auto store = [&] {
        for (u32 r = 0; r < 14; r += 2) e.stpw(host(r), host(r + 1), CPU, regs + r * 4);
        e.strw(host(14), CPU, regs + 56);
        e.ubfx(2, FLAGS, 31, 1); e.ubfx(3, FLAGS, 30, 1); e.stpw(2, 3, CPU, off(&c_.n_));
        e.ubfx(2, FLAGS, 29, 1); e.ubfx(3, FLAGS, 28, 1); e.stpw(2, 3, CPU, off(&c_.c_));
        e.ldrx(2, CPU, off(&c_.stopAt_));
        e.addReg(2, 2, 2, LEFT, 0, 0, true);
        e.strx(2, CPU, off(&c_.cycles_));
    };
    auto load = [&] {
        for (u32 r = 0; r < 14; r += 2) e.ldpw(host(r), host(r + 1), CPU, regs + r * 4);
        e.ldrw(host(14), CPU, regs + 56);
        e.ldpw(2, 3, CPU, off(&c_.n_)); e.ldpw(4, 5, CPU, off(&c_.c_));
        e.logic(1, FLAGS, ZR, 2, 0, 31); e.logic(1, FLAGS, FLAGS, 3, 0, 30);
        e.logic(1, FLAGS, FLAGS, 4, 0, 29); e.logic(1, FLAGS, FLAGS, 5, 0, 28);
        e.ldrx(2, CPU, off(&c_.stopAt_)); e.ldrx(3, CPU, off(&c_.cycles_));
        e.addReg(2, LEFT, 2, 3, 0, 0, true);
        e.setFlags(FLAGS);
    };
    // u32 enter(Arm9*, jumps, tlb, code)
    enter_ = e.p;
    e.w(0xA9800000 | (128 - 14) << 15 | 30 << 10 | SP << 5 | 29); // STP x29, x30, [sp, -112]!
    for (u32 r = 19; r < 29; r += 2) e.stpx(r, r + 1, SP, 16 + (r - 19) * 8);
    e.logic(1, CPU, ZR, 0, 0, 0, false, true);
    e.logic(1, JUMP, ZR, 1, 0, 0, false, true);
    e.logic(1, TLB, ZR, 2, 0, 0, false, true);
    e.logic(1, 7, ZR, 3, 0, 0, false, true);
    e.strx(JUMP, SP, 104);
    load();
    e.w(0xD61F0000 | 7 << 5);

    // w0: the key of where it has got to; w1: what to return
    leave_ = e.p;
    e.logicImm(0, 2, 0, ~1u);
    e.strw(2, CPU, off(&c_.next_));
    e.logicImm(0, 2, 0, 1);
    e.strb(2, CPU, off(&c_.thumb_));
    store();
    Label out;
    e.bind(out);
    for (u32 r = 19; r < 29; r += 2) e.ldpx(r, r + 1, SP, 16 + (r - 19) * 8);
    e.mov(0, 1);
    e.w(0xA8C00000 | 14 << 15 | 30 << 10 | SP << 5 | 29); // LDP x29, x30, [sp], 112
    e.w(0xD65F03C0);

    // w0: a site
    Label self, helper;
    slow_ = e.p;
    e.strx(30, SP, 96);
    e.mov(1, 0);
    store();
    u32* literals = e.p; // filled in below, once it's known where they go
    e.p += 2;
    e.w(0xD63F0000 | 2 << 5);
    Label stay;
    e.cbnzx(0, stay);
    e.imm(1, 0);
    e.b(out);
    e.bind(stay);
    load();
    e.ldrx(JUMP, SP, 104);
    e.ldrx(30, SP, 96);
    e.w(0xD65F03C0);

    // x1: a TLB entry, x5 its lines, x2 which. Keeps all but x3 and x30.
    miss_ = e.p;
    e.w(0xA9800000 | (128 - 20) << 15 | 1 << 10 | SP << 5 | 0); // STP x0, x1, [sp, -160]!
    e.stpx(2, 4, SP, 16); e.stpx(5, 6, SP, 32); e.stpx(7, 8, SP, 48);
    e.stpx(9, 10, SP, 64); e.stpx(11, 12, SP, 80); e.stpx(13, 14, SP, 96); e.stpx(15, 16, SP, 112); e.stpx(17, 30, SP, 128);
    e.logic(1, 0, ZR, CPU, 0, 0, false, true);
    e.ldrb(3, 1, offsetof(Arm9::TlbEntry, fill));
    e.addReg(0, 1, 5, 2, 0, 0, true);
    e.mov(2, 3);
    u32* dataLiteral = e.p++;
    e.w(0xD63F0000 | 3 << 5);
    e.addReg(2, LEFT, LEFT, 0, 0, 0, true);
    e.ldpx(2, 4, SP, 16); e.ldpx(5, 6, SP, 32); e.ldpx(7, 8, SP, 48);
    e.ldpx(9, 10, SP, 64); e.ldpx(11, 12, SP, 80); e.ldpx(13, 14, SP, 96); e.ldpx(15, 16, SP, 112); e.ldpx(17, 30, SP, 128);
    e.w(0xA8C00000 | 20 << 15 | 1 << 10 | SP << 5 | 0); // LDP x0, x1, [sp], 160
    e.setFlags(FLAGS);
    e.w(0xD65F03C0);

    // w0: a key
    dispatch_ = e.p;
    e.ubfx(1, 0, 1, 12);
    e.addReg(0, 1, JUMP, 1, 0, 4, true);
    e.ldpx(2, 3, 1, 8);
    e.ldrx(4, JUMP, 0);
    e.logic(2, 2, 2, 4, 0, 0, false, true);
    e.logic(2, 2, 2, 0, 0, 0, false, true);
    Label found;
    e.to(0xB4000000 | 2, found);
    e.imm(1, 0);
    e.to(0x14000000, leave_);
    e.bind(found);
    e.w(0xD61F0000 | 3 << 5);

    if (reinterpret_cast<size_t>(e.p) & 4) e.w(0);
    const u64 values[3] = {reinterpret_cast<u64>(this), reinterpret_cast<u64>(&Jit::takeOver), reinterpret_cast<u64>(&Jit::fetchLine)};
    std::memcpy(e.p, values, 24);
    Emitter f{.p = literals};
    f.literal(0, e.p);
    f.literal(2, e.p + 2);
    f.p = dataLiteral;
    f.literal(3, e.p + 4);
    e.p += 6;
    if (!e.good) return false;
    ready(at_, e.p);
    start_ = at_ = e.p;
    return true;
}

std::unique_ptr<Jit> Jit::make(Arm9& c, CodeWatch& w) {
    static_assert(sizeof(Arm9::TlbEntry) == 32 && sizeof(Jump) == 16);
#ifdef __APPLE__
    const int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT;
#else
    const int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#endif
    void* m = mmap(nullptr, CODE_WORDS * 4, PROT_READ | PROT_WRITE | PROT_EXEC, flags, -1, 0);
    if (m == MAP_FAILED) return nullptr; // not allowed here: the interpreter will do
    std::unique_ptr<Jit> j(new Jit(c, w, static_cast<u32*>(m)));
    j->writing(true);
    const bool good = j->thunks();
    j->writing(false);
    if (!good) return nullptr;
    return j;
}

Jit::~Jit() { munmap(code_, CODE_WORDS * 4); }

void Jit::writing(bool on) const {
#ifdef __APPLE__
    pthread_jit_write_protect_np(!on);
#else
    (void)on;
#endif
}

void Jit::ready(u32* from, u32* to) { __builtin___clear_cache(reinterpret_cast<char*>(from), reinterpret_cast<char*>(to)); }

void Jit::forget() {
    for (size_t p = 0; p < pages_.size(); p++) if (!pages_[p].blocks.empty() || pages_[p].drops) pages_[p] = {};
    blocks_.clear();
    sites_.clear();
    links_.clear();
    for (Jump& b : jumps_.jump) b = {};
    std::memset(warm_, 0, sizeof warm_);
    at_ = start_;
    linkKey_ = ~u64(0);
    generation_++;
}

void Jit::drop(size_t page) {
    Page& p = pages_[page];
    writing(true);
    for (Block& b : p.blocks) { // anything still going there turns back
        *b.code = Emitter::aim(0x14000000, b.gone - b.code);
        ready(b.code, b.code + 1);
        jumps_.jump[b.key >> 1 & (JUMPS - 1)] = {}; // so that it's looked for again
    }
    writing(false);
    p.blocks.clear();
    std::memset(p.words, 0, sizeof p.words);
    if (p.drops < GIVE_UP) p.drops++;
    std::erase_if(blocks_, [&](const auto& b) { return b.second.page == page; });
    generation_++;
}

bool Jit::changed(size_t page, size_t from, size_t to) {
    Page& p = pages_[page];
    if (p.blocks.empty()) return false;
    for (size_t w = from / 4; w <= (to - 1) / 4; w++) if (p.words[w / 8] >> (w & 7) & 1) { drop(page); return false; }
    return true;
}

void Jit::writable(size_t page) { unmapWrites(page); }

void Jit::unmapWrites(size_t page) {
    for (auto& priv : c_.tlb_) for (Arm9::TlbEntry& e : priv[Arm9::WRITE])
        if (e.tag != ~0u && c_.bus_.timing(e.pa).page == static_cast<int>(page)) e.tag = ~0u;
}

// ---------------------------------------------------------------- running

// From translated code: the interpreter carries out one instruction. Returns whether the
// block can go on after it.
u64 Jit::takeOver(Jit* j, u32 n) {
    const Site s = j->sites_[n];
    Arm9& c = j->c_;
    const u32 was = j->generation_, mode = c.mode_;
    c.cycles_ += s.before;
    c.cur_ = s.va;
    if (s.va >> 10 != c.fetchTag_ && !c.refillFetch(s.va)) return 0;
    if (s.line) {
        u8* l = c.fetchCached_ + (s.va >> 5 & 31);
        if (!(*l & Arm9::IN_CODE)) c.cacheMiss(l, false, c.fetchFill_);
    }
    c.fetchLine_ = ~0u;
    c.next_ = s.va + s.size;
    c.r_[15] = s.va + s.size * 2;
    if (s.size == 2) c.execThumb(s.op);
    else if (const u32 cc = s.op >> 28; cc == 14 || condition(cc, c.n_, c.z_, c.c_, c.v_)) Ops::table[(s.op >> 16 & 0xFF0) | (s.op >> 4 & 15)](c, s.op);
    // (An exception's address can happen to be the next instruction's.)
    if (s.end || c.next_ != s.va + s.size || c.thumb_ != (s.size == 2) || c.mode_ != mode || c.cycles_ + s.rest >= c.stopAt_ || c.intr_ || c.halted_ || c.fetchTag_ != s.va >> 10 || j->generation_ != was) return 0;
    c.cycles_ -= s.after;
    return 1;
}

// A line of data comes into the cache. Returns what that costs.
u64 Jit::fetchLine(Arm9* c, u8* line, u32 fill) {
    const u64 before = c->cycles_;
    c->cacheMiss(line, true, fill);
    const u64 cost = c->cycles_ - before;
    c->cycles_ = before;
    return cost;
}

const u32* Jit::find() {
    const u32 key = c_.next_ | (c_.thumb_ ? 1 : 0);
    Jump& jump = jumps_.jump[key >> 1 & (JUMPS - 1)];
    const u64 whole = jumps_.epoch | key;
    if (jump.key == whole) return jump.code;
    if (!c_.fetchHost_) return nullptr;
    const u32 cost = c_.fetchCached_ ? 0 : c_.fetchRead_ * c_.ratio_;
    const Id id{c_.fetchHost_ + (c_.next_ & 0x3FF), c_.fetchCached_, key, cost};
    const auto it = blocks_.find(id);
    const u32* code = it != blocks_.end() ? it->second.code : nullptr;
    if (!code) {
        u8& w = warm_[(key >> 1 ^ key >> 13) & 4095];
        if (w < 3) { w++; return nullptr; }
        code = translate(id);
        if (!code) return nullptr;
    }
#ifndef GPEM_TRACE
    jump = {whole, code};
#endif
    return code;
}

const u32* Jit::translate(const Id& id) {
    const int page = c_.bus_.timing(c_.fetchPa_).page;
    if (page < 0 || pages_[static_cast<size_t>(page)].drops >= GIVE_UP) return nullptr;
    if (at_ + ROOM > code_ + CODE_WORDS || sites_.size() + 1024 > MAX_SITES) forget();
    Page& p = pages_[static_cast<size_t>(page)];
    if (!watch_.has[static_cast<size_t>(page)]) {
        watch_.has[static_cast<size_t>(page)] = 1;
        for (Arm9* c : watch_.cpus) c->jit_->unmapWrites(static_cast<size_t>(page));
    }
    writing(true);
    Translator t(*this, id.cost);
    Block b;
    t.run(id.lines, b);
    if (t.good) ready(at_, t.p);
    writing(false);
    if (!t.good) { p.drops = GIVE_UP; return nullptr; }
#ifdef GPEM_TRACE
    if (const char* d = std::getenv("GPEM_DUMP"); d && std::strtoul(d, nullptr, 16) == id.key) {
        FILE* f = std::fopen("/tmp/block.bin", "wb");
        std::fwrite(b.code, 4, static_cast<size_t>(t.p - b.code), f);
        std::fclose(f);
        std::printf("thunks: slow %lx leave %lx dispatch %lx, block %lx\n", (long)slow_, (long)leave_, (long)dispatch_, (long)b.code);
    }
#endif
    at_ = t.p;
    p.blocks.push_back(b);
    for (const auto& i : t.code) { const u32 w = i.va >> 2 & 255; p.words[w / 8] |= static_cast<u8>(1 << (w & 7)); }
    for (const auto& i : t.code) if (i.kind == Translator::BRANCH && i.loops) // and onlyWaits looked at these
        for (u32 a = i.k; a < i.va && a >> 10 == i.va >> 10; a += 4) { const u32 w = a >> 2 & 255; p.words[w / 8] |= static_cast<u8>(1 << (w & 7)); }
    // The word after the last can matter too: whether it uses a register just loaded.
    if (const u32 after = t.code.back().va + t.size; after >> 10 == c_.next_ >> 10) { const u32 w = after >> 2 & 255; p.words[w / 8] |= static_cast<u8>(1 << (w & 7)); }
    blocks_[id] = {b.code, static_cast<size_t>(page)};
    return b.code;
}

void Jit::advance() {
    Arm9& c = c_;
    if (c.cycles_ >= c.stopAt_) { c.one(); return; } // an interrupt took the last of the time
    if (c.next_ >> 10 != c.fetchTag_) {
        c.cycles_++; // as it would be if this doesn't work
        c.cur_ = c.next_;
        if (!c.refillFetch(c.next_)) return;
        c.cycles_--;
    }
    jumps_.epoch = epoch() << 32;
    if (const u32* code = find()) {
#ifndef GPEM_TRACE
        if (linkKey_ == (jumps_.epoch | c.next_ | (c.thumb_ ? 1 : 0))) { // the branch that led here can come straight here from now on
            writing(true);
            *links_[link_] = Emitter::aim(0x14000000, code - links_[link_]);
            ready(links_[link_], links_[link_] + 1);
            writing(false);
        }
#endif
        linkKey_ = ~u64(0);
        using Enter = u32 (*)(Arm9*, void*, void*, const void*);
        Enter enter;
        std::memcpy(&enter, &enter_, sizeof enter);
        const u32 r = enter(&c, &jumps_, c.tlb_[c.privileged()], code);
        if (r >= 2) { linkKey_ = jumps_.epoch | c.next_ | (c.thumb_ ? 1 : 0); link_ = r - 2; }
        if (r != 1) return;
        while (c.cycles_ < c.stopAt_ && !c.intr_ && !c.halted_) c.one();
        return;
    }
    u32 next;
    do {
        next = c.next_ + (c.thumb_ ? 2 : 4);
        c.one();
    } while (c.next_ == next && c.cycles_ < c.stopAt_ && !c.intr_ && !c.halted_);
}
