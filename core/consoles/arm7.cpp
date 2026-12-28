// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "arm7.h"
#include <bit>
#include <cstring>
#include <utility>

namespace gpem {

void Arm7::reset() {
    std::memset(r, 0, sizeof r);
    std::memset(sp_, 0, sizeof sp_); std::memset(lr_, 0, sizeof lr_); std::memset(spsr_, 0, sizeof spsr_);
    std::memset(low_, 0, sizeof low_); std::memset(fast_, 0, sizeof fast_);
    n_ = z_ = c_ = v_ = thumb_ = false;
    noIrq_ = noFiq_ = true;
    mode_ = SVC;
    fill();
}

void Arm7::fill() {
    r[15] &= thumb_ ? ~1u : ~3u;
    const u32 n = thumb_ ? 2 : 4;
    pipe_[0] = bus_.fetch(r[15], thumb_, false);
    pipe_[1] = bus_.fetch(r[15] += n, thumb_, true);
    next_ = true;
}

void Arm7::bank(u32 to) {
    const u32 a = bankOf(mode_), b = bankOf(to);
    if (a != b) {
        sp_[a] = r[13]; lr_[a] = r[14]; r[13] = sp_[b]; r[14] = lr_[b];
        if (a == 1 || b == 1) for (u32 i = 0; i < 5; i++) { (a == 1 ? fast_ : low_)[i] = r[8 + i]; r[8 + i] = (b == 1 ? fast_ : low_)[i]; }
    }
    mode_ = to;
}
u32& Arm7::user(u32 n) {
    const u32 b = bankOf(mode_);
    if (b && (n == 13 || n == 14)) return n == 13 ? sp_[0] : lr_[0];
    if (b == 1 && n >= 8 && n < 13) return low_[n - 8];
    return r[n];
}

void Arm7::setCpsr(u32 v) {
    bank((v & 0x1F) | 0x10);
    n_ = v >> 31; z_ = v >> 30 & 1; c_ = v >> 29 & 1; v_ = v >> 28 & 1;
    noIrq_ = v >> 7 & 1; noFiq_ = v >> 6 & 1; thumb_ = v >> 5 & 1;
}

void Arm7::enter(u32 mode, u32 vector, u32 back) {
    const u32 was = cpsr();
    bank(mode);
    spsr_[bankOf(mode)] = was;
    r[14] = back;
    thumb_ = false;
    noIrq_ = true;
    r[15] = vector;
    fill();
}

bool Arm7::passes(u32 cond) const {
    switch (cond) {
        case 0: return z_; case 1: return !z_; case 2: return c_; case 3: return !c_; case 4: return n_; case 5: return !n_; case 6: return v_; case 7: return !v_;
        case 8: return c_ && !z_; case 9: return !c_ || z_; case 10: return n_ == v_; case 11: return n_ != v_; case 12: return !z_ && n_ == v_; case 13: return z_ || n_ != v_;
        case 14: return true; default: return false;
    }
}

void Arm7::step(bool interrupt) {
    if (interrupt && !noIrq_) {
        bus_.fetch(r[15] + (thumb_ ? 2 : 4), thumb_, next_);
        enter(IRQ, 0x18, thumb_ ? r[15] + 2 : r[15]);
        return;
    }
    const u32 op = pipe_[0];
    pipe_[0] = pipe_[1];
    r[15] += thumb_ ? 2 : 4;
    pipe_[1] = bus_.fetch(r[15], thumb_, next_);
    next_ = true;
    if (thumb_) thumb(op); else if (op >> 28 == 14 || passes(op >> 28)) arm(op);
}

u32 Arm7::shifted(u32 kind, u32 v, u32 by, bool fixed, bool& carry) const {
    if (!by) {
        if (!fixed || !kind) return v;
        if (kind == 3) { const u32 x = v >> 1 | u32(c_) << 31; carry = v & 1; return x; }
        by = 32;
    }
    switch (kind) {
        case 0: if (by > 32) { carry = false; return 0; } carry = v >> (32 - by) & 1; return by == 32 ? 0 : v << by;
        case 1: if (by > 32) { carry = false; return 0; } carry = v >> (by - 1) & 1; return by == 32 ? 0 : v >> by;
        case 2: if (by > 31) { carry = v >> 31; return carry ? ~0u : 0; } carry = v >> (by - 1) & 1; return static_cast<u32>(static_cast<s32>(v) >> by);
        default: by &= 31; if (by) v = std::rotr(v, static_cast<int>(by)); carry = v >> 31; return v;
    }
}

u32 Arm7::add(u32 a, u32 b, u32 c, bool flags) {
    const u64 w = u64(a) + b + c;
    const u32 v = static_cast<u32>(w);
    if (flags) { nz(v); c_ = w >> 32; v_ = (~(a ^ b) & (a ^ v)) >> 31; }
    return v;
}

void Arm7::sums(u32 op, bool flags, u32 rd, u32 a, u32 b, bool carry) {
    u32 v = 0;
    const bool f = flags && rd != 15;
    switch (op) {
        case 0: case 8: v = a & b; break;
        case 1: case 9: v = a ^ b; break;
        case 2: case 10: v = add(a, ~b, 1, f || op == 10); break;
        case 3: v = add(b, ~a, 1, f); break;
        case 4: case 11: v = add(a, b, 0, f || op == 11); break;
        case 5: v = add(a, b, c_, f); break;
        case 6: v = add(a, ~b, c_, f); break;
        case 7: v = add(b, ~a, c_, f); break;
        case 12: v = a | b; break;
        case 13: v = b; break;
        case 14: v = a & ~b; break;
        default: v = ~b; break;
    }
    const bool tests = op >= 8 && op < 12;
    if ((f || tests) && (0xF303 >> op & 1)) { nz(v); c_ = carry; }
    if (flags && rd == 15) { if (const u32 k = bankOf(mode_)) setCpsr(spsr_[k]); }
    if (tests) return;
    r[rd] = v;
    if (rd == 15) fill();
}

void Arm7::times(u32 by, bool sign) {
    u32 n = 4;
    for (u32 i = 1; i < 4; i++) { const u32 top = by >> (i * 8); if (!top || (sign && top == ~0u >> (i * 8))) { n = i; break; } }
    bus_.idle(n);
}

void Arm7::many(u32 op) {
    const u32 rn = op >> 16 & 15;
    const bool load = op >> 20 & 1, back = op >> 21 & 1, s = op >> 22 & 1, up = op >> 23 & 1, before = op >> 24 & 1;
    u32 list = op & 0xFFFF;
    const u32 base = r[rn], bytes = list ? static_cast<u32>(std::popcount(list)) * 4 : 0x40;
    if (!list) list = 0x8000;
    u32 at = up ? base : base - bytes;
    if (before == up) at += 4;
    const u32 after = up ? base + bytes : base - bytes;
    const bool users = s && !(load && list & 0x8000);
    bool first = true;
    if (load && back) r[rn] = after;
    for (u32 i = 0; i < 16; i++) if (list >> i & 1) {
        if (load) { const u32 v = bus_.load(at, 4, !first); (users ? user(i) : r[i]) = v; }
        else { bus_.store(at, i == 15 ? r[15] + 4 : users ? user(i) : r[i], 4, !first); if (first && back) r[rn] = after; }
        first = false;
        at += 4;
    }
    next_ = false;
    if (!load) return;
    bus_.idle(1);
    if (list & 0x8000) { if (s) if (const u32 k = bankOf(mode_)) setCpsr(spsr_[k]); fill(); }
}

void Arm7::arm(u32 op) {
    const u32 rn = op >> 16 & 15, rd = op >> 12 & 15, rm = op & 15;
    switch (op >> 25 & 7) {
        case 0:
            if ((op & 0x0FFFFFF0) == 0x012FFF10) { const u32 to = r[rm]; thumb_ = to & 1; r[15] = to; fill(); return; } // BX
            if ((op & 0x90) == 0x90) {
                if ((op & 0x60) == 0) {
                    if (!(op & 0x01000000)) { // the sums that multiply
                        const u32 a = r[rm], b = r[op >> 8 & 15];
                        const bool f = op >> 20 & 1;
                        if (!(op & 0x00800000)) {
                            u32 v = a * b;
                            if (op & 0x00200000) { v += r[rd]; bus_.idle(1); }
                            times(b, true);
                            r[rn] = v;
                            if (f) nz(v);
                        } else {
                            const bool sign = op >> 22 & 1;
                            u64 v = sign ? static_cast<u64>(s64(static_cast<s32>(a)) * static_cast<s32>(b)) : u64(a) * b;
                            if (op & 0x00200000) { v += u64(r[rn]) << 32 | r[rd]; bus_.idle(1); }
                            times(b, sign);
                            bus_.idle(1);
                            r[rd] = static_cast<u32>(v); r[rn] = static_cast<u32>(v >> 32);
                            if (f) { n_ = v >> 63; z_ = !v; }
                        }
                        next_ = false;
                        return;
                    }
                    const u32 a = r[rn], from = r[rm]; // SWP
                    if (op & 0x00400000) { const u32 v = bus_.load(a, 1, false) & 0xFF; bus_.store(a, from, 1, false); r[rd] = v; }
                    else { const u32 v = word(a); bus_.store(a, from, 4, false); r[rd] = v; }
                    bus_.idle(1);
                    next_ = false;
                    return;
                }
                // Halves, and those with a sign
                const u32 by = op & 0x00400000 ? (op >> 4 & 0xF0) | (op & 15) : r[rm];
                const bool up = op >> 23 & 1, before = op >> 24 & 1, load = op >> 20 & 1, back = !before || op >> 21 & 1;
                const u32 base = r[rn], moved = up ? base + by : base - by, a = before ? moved : base;
                if (load) {
                    const u32 k = op >> 5 & 3;
                    const u32 v = k == 1 ? half(a) : k == 2 ? static_cast<u32>(static_cast<int8_t>(bus_.load(a, 1, false))) : signedHalf(a);
                    if (back) r[rn] = moved;
                    bus_.idle(1);
                    r[rd] = v;
                    next_ = false;
                    if (rd == 15 || (back && rn == 15)) fill();
                } else {
                    if ((op >> 5 & 3) == 1) bus_.store(a, rd == 15 ? r[15] + 4 : r[rd], 2, false);
                    if (back) r[rn] = moved;
                    next_ = false;
                    if (back && rn == 15) fill();
                }
                return;
            }
            [[fallthrough]];
        case 1: {
            const u32 what = op >> 21 & 15;
            const bool f = op >> 20 & 1;
            if (!f && what >= 8 && what < 12) { // the status
                const bool saved = op >> 22 & 1;
                const u32 k = bankOf(mode_);
                if (!(op & 0x00200000)) { r[rd] = saved && k ? spsr_[k] : cpsr(); return; }
                const u32 v = op & 0x02000000 ? std::rotr(op & 0xFF, static_cast<int>(op >> 7 & 30)) : r[rm];
                u32 mask = (op & 0x00080000 ? 0xFF000000 : 0) | (op & 0x00010000 ? 0xFF : 0);
                if (saved) { if (k) spsr_[k] = (spsr_[k] & ~mask) | (v & mask); return; }
                if (mode_ == USR) mask &= 0xFF000000;
                const bool t = thumb_;
                setCpsr((cpsr() & ~mask) | (v & mask));
                thumb_ = t;
                return;
            }
            bool carry = c_;
            u32 a = r[rn], b;
            if (op & 0x02000000) { const u32 by = op >> 7 & 30; b = std::rotr(op & 0xFF, static_cast<int>(by)); if (by) carry = b >> 31; }
            else if (op & 0x10) {
                bus_.idle(1);
                next_ = false;
                const u32 v = r[rm] + (rm == 15 ? 4 : 0);
                if (rn == 15) a += 4;
                b = shifted(op >> 5 & 3, v, r[op >> 8 & 15] & 0xFF, false, carry);
            } else b = shifted(op >> 5 & 3, r[rm], op >> 7 & 31, true, carry);
            sums(what, f, rd, a, b, carry);
            return;
        }
        case 2: case 3: {
            if ((op & 0x02000010) == 0x02000010) { enter(UND, 4, r[15] - 4); return; }
            bool ignored = false;
            const u32 by = op & 0x02000000 ? shifted(op >> 5 & 3, r[rm], op >> 7 & 31, true, ignored) : op & 0xFFF;
            const bool up = op >> 23 & 1, before = op >> 24 & 1, load = op >> 20 & 1, byte = op >> 22 & 1, back = !before || op >> 21 & 1;
            const u32 base = r[rn], moved = up ? base + by : base - by, a = before ? moved : base;
            if (load) {
                const u32 v = byte ? bus_.load(a, 1, false) & 0xFF : word(a);
                if (back) r[rn] = moved;
                bus_.idle(1);
                r[rd] = v;
                next_ = false;
                if (rd == 15 || (back && rn == 15)) fill();
            } else {
                bus_.store(a, rd == 15 ? r[15] + 4 : r[rd], byte ? 1 : 4, false);
                if (back) r[rn] = moved;
                next_ = false;
                if (back && rn == 15) fill();
            }
            return;
        }
        case 4: many(op); return;
        case 5:
            if (op & 0x01000000) r[14] = r[15] - 4;
            r[15] += static_cast<u32>(static_cast<s32>(op << 8) >> 6);
            fill();
            return;
        case 6: enter(UND, 4, r[15] - 4); return;
        default:
            if (op & 0x01000000) { if (!bus_.call(op >> 16 & 0xFF)) enter(SVC, 8, r[15] - 4); return; }
            enter(UND, 4, r[15] - 4);
            return;
    }
}

void Arm7::thumb(u32 op) {
    const u32 d = op & 7, s = op >> 3 & 7, o = op >> 6 & 7;
    const auto got = [&](u32 rd, u32 v) { bus_.idle(1); r[rd] = v; next_ = false; };
    switch (op >> 12) {
        case 0: case 1:
            if ((op >> 11 & 3) == 3) {
                const u32 b = op & 0x400 ? o : r[o];
                r[d] = op & 0x200 ? add(r[s], ~b, 1, true) : add(r[s], b, 0, true);
            } else { bool c = c_; r[d] = shifted(op >> 11 & 3, r[s], op >> 6 & 31, true, c); c_ = c; nz(r[d]); }
            return;
        case 2: case 3: {
            const u32 x = op >> 8 & 7, v = op & 0xFF;
            switch (op >> 11 & 3) { case 0: r[x] = v; nz(v); break; case 1: add(r[x], ~v, 1, true); break; case 2: r[x] = add(r[x], v, 0, true); break; default: r[x] = add(r[x], ~v, 1, true); break; }
            return;
        }
        case 4:
            if (op & 0x800) { const u32 x = op >> 8 & 7; got(x, word((r[15] & ~2u) + (op & 0xFF) * 4)); return; }
            if (op & 0x400) {
                const u32 hd = d | (op >> 4 & 8), hs = op >> 3 & 15, v = r[hs];
                switch (op >> 8 & 3) {
                    case 0: r[hd] += v; if (hd == 15) fill(); break;
                    case 1: add(r[hd], ~v, 1, true); break;
                    case 2: r[hd] = v; if (hd == 15) fill(); break;
                    default: thumb_ = v & 1; r[15] = v; fill(); break;
                }
                return;
            }
            switch (op >> 6 & 15) {
                case 0: r[d] &= r[s]; nz(r[d]); break;
                case 1: r[d] ^= r[s]; nz(r[d]); break;
                case 2: case 3: case 4: case 7: { const u32 k = op >> 6 & 15; bool c = c_; r[d] = shifted(k == 7 ? 3 : k - 2, r[d], r[s] & 0xFF, false, c); c_ = c; nz(r[d]); bus_.idle(1); next_ = false; break; }
                case 5: r[d] = add(r[d], r[s], c_, true); break;
                case 6: r[d] = add(r[d], ~r[s], c_, true); break;
                case 8: nz(r[d] & r[s]); break;
                case 9: r[d] = add(0, ~r[s], 1, true); break;
                case 10: add(r[d], ~r[s], 1, true); break;
                case 11: add(r[d], r[s], 0, true); break;
                case 12: r[d] |= r[s]; nz(r[d]); break;
                case 13: times(r[d], true); r[d] *= r[s]; nz(r[d]); next_ = false; break;
                case 14: r[d] &= ~r[s]; nz(r[d]); break;
                default: r[d] = ~r[s]; nz(r[d]); break;
            }
            return;
        case 5: {
            const u32 a = r[s] + r[o];
            switch (op >> 9 & 7) {
                case 0: bus_.store(a, r[d], 4, false); next_ = false; break;
                case 1: bus_.store(a, r[d], 2, false); next_ = false; break;
                case 2: bus_.store(a, r[d], 1, false); next_ = false; break;
                case 3: got(d, static_cast<u32>(static_cast<int8_t>(bus_.load(a, 1, false)))); break;
                case 4: got(d, word(a)); break;
                case 5: got(d, half(a)); break;
                case 6: got(d, bus_.load(a, 1, false) & 0xFF); break;
                default: got(d, signedHalf(a)); break;
            }
            return;
        }
        case 6: case 7: {
            const bool byte = op >> 12 & 1;
            const u32 a = r[s] + (op >> 6 & 31) * (byte ? 1 : 4);
            if (op & 0x800) got(d, byte ? bus_.load(a, 1, false) & 0xFF : word(a)); else { bus_.store(a, r[d], byte ? 1 : 4, false); next_ = false; }
            return;
        }
        case 8: { const u32 a = r[s] + (op >> 6 & 31) * 2; if (op & 0x800) got(d, half(a)); else { bus_.store(a, r[d], 2, false); next_ = false; } return; }
        case 9: { const u32 x = op >> 8 & 7, a = r[13] + (op & 0xFF) * 4; if (op & 0x800) got(x, word(a)); else { bus_.store(a, r[x], 4, false); next_ = false; } return; }
        case 10: r[op >> 8 & 7] = (op & 0x800 ? r[13] : r[15] & ~2u) + (op & 0xFF) * 4; return;
        case 11:
            if (!(op & 0x0F00)) { r[13] += op & 0x80 ? 0 - (op & 0x7F) * 4 : (op & 0x7F) * 4; return; }
            if ((op & 0x0600) == 0x0400) {
                const bool load = op & 0x800;
                u32 list = (op & 0xFF) | (op & 0x100 ? (load ? 0x8000u : 0x4000u) : 0);
                const u32 bytes = list ? static_cast<u32>(std::popcount(list)) * 4 : 0x40;
                if (!list) list = 0x8000;
                u32 at = load ? r[13] : r[13] - bytes;
                r[13] = load ? r[13] + bytes : at;
                bool first = true;
                for (u32 i = 0; i < 16; i++) if (list >> i & 1) { if (load) r[i] = bus_.load(at, 4, !first); else bus_.store(at, i == 15 ? r[15] + 2 : r[i], 4, !first); first = false; at += 4; }
                next_ = false;
                if (load) { bus_.idle(1); if (list & 0x8000) fill(); }
                return;
            }
            enter(UND, 4, r[15] - 2);
            return;
        case 12: {
            const u32 x = op >> 8 & 7;
            const bool load = op & 0x800;
            u32 list = op & 0xFF;
            const u32 base = r[x], after = base + (list ? static_cast<u32>(std::popcount(list)) * 4 : 0x40);
            if (!list) list = 0x8000;
            u32 at = base;
            bool first = true;
            if (load) r[x] = after;
            for (u32 i = 0; i < 16; i++) if (list >> i & 1) { if (load) r[i] = bus_.load(at, 4, !first); else { bus_.store(at, i == 15 ? r[15] + 2 : r[i], 4, !first); if (first) r[x] = after; } first = false; at += 4; }
            next_ = false;
            if (load) { bus_.idle(1); if (list & 0x8000) fill(); }
            return;
        }
        case 13: {
            const u32 cond = op >> 8 & 15;
            if (cond == 15) { if (!bus_.call(op & 0xFF)) enter(SVC, 8, r[15] - 2); return; }
            if (cond == 14) { enter(UND, 4, r[15] - 2); return; }
            if (passes(cond)) { r[15] += static_cast<u32>(static_cast<int8_t>(op & 0xFF) * 2); fill(); }
            return;
        }
        case 14: if (op & 0x800) { enter(UND, 4, r[15] - 2); return; } r[15] += static_cast<u32>(static_cast<s32>(op << 21) >> 20); fill(); return;
        default:
            if (!(op & 0x800)) r[14] = r[15] + static_cast<u32>(static_cast<s32>(op << 21) >> 9);
            else { const u32 to = r[14] + (op & 0x7FF) * 2; r[14] = (r[15] - 2) | 1; r[15] = to; fill(); }
            return;
    }
}

} // namespace gpem
