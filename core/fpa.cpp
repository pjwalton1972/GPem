// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The FPA10 floating-point instructions, which Linux emulated for programs of the GP2X's age.
#include "gp2x.h"
#include <cmath>
#include <cstring>

namespace gpem {

static double fromWords(u32 high, u32 low) { const u64 v = static_cast<u64>(high) << 32 | low; double d; std::memcpy(&d, &v, 8); return d; }
static u64 bitsOf(double d) { u64 v; std::memcpy(&v, &d, 8); return v; }

// 80-bit extended, in three words: sign and exponent, then the whole mantissa.
static void toExtended(double d, u32* w) {
    const u64 b = bitsOf(d), frac = b & 0xFFFFFFFFFFFFFull;
    const u32 sign = static_cast<u32>(b >> 63) << 31, e = static_cast<u32>(b >> 52) & 0x7FF;
    u64 m = frac << 11;
    u32 x = 0;
    if (e == 0x7FF) x = 0x7FFF;
    else if (e) { x = e - 1023 + 16383; m |= u64(1) << 63; }
    else if (frac) { x = 16383 - 1022; while (!(m >> 63)) { m <<= 1; x--; } }
    w[0] = sign | x; w[1] = static_cast<u32>(m >> 32); w[2] = static_cast<u32>(m);
}
static double fromExtended(const u32* w) {
    const u32 x = w[0] & 0x7FFF;
    const u64 m = static_cast<u64>(w[1]) << 32 | w[2];
    double d;
    if (x == 0x7FFF) d = m << 1 ? std::nan("") : HUGE_VAL;
    else d = std::ldexp(static_cast<double>(m), static_cast<int>(x) - 16383 - 63);
    return w[0] >> 31 ? -d : d;
}

static double rounded(double v, u32 mode) {
    switch (mode) {
        case 0: { const double f = std::floor(v), t = v - f; return t > 0.5 || (t == 0.5 && std::fmod(f, 2) != 0) ? f + 1 : f; }
        case 1: return std::ceil(v);
        case 2: return std::floor(v);
        default: return std::trunc(v);
    }
}

bool Linux::floatingPoint(u32 op) {
    if (!on_) return false;
    Arm9& c = m_.cpu();
    double* f = on_->f;
    const u32 cp = op >> 8 & 15;
    auto unknown = [&] {
        char s[64];
        std::snprintf(s, sizeof s, "unknown instruction %08x at %08x", op, c.current());
        crash(s);
        return true;
    };
    c.spend(250); // the kernel was doing this in software

    if ((op >> 25 & 7) == 6 && (cp == 1 || cp == 2)) { // load and store
        const u32 rn = op >> 16 & 15, fd = op >> 12 & 7, off = (op & 0xFF) * 4;
        const bool load = op & 1 << 20, up = op & 1 << 23, pre = op & 1 << 24, back = op & 1 << 21;
        const u32 base = c.reg(static_cast<int>(rn)) + (rn == 15 ? 4 : 0), moved = up ? base + off : base - off;
        const u32 size = (op >> 22 & 1) << 1 | (op >> 15 & 1);
        u32 va = pre ? moved : base;
        const u32 count = cp == 1 ? 1 : size ? size : 4;
        for (u32 i = 0; i < count; i++) {
            double& r = f[(fd + i) & 7];
            u32 w[3] = {};
            const u32 bytes = cp == 2 ? 12 : size == 0 ? 4 : size == 1 ? 8 : 12;
            if (load) {
                if (!get(va, w, bytes)) { crash("bad floating-point load"); return true; }
                if (bytes == 4) { float s; std::memcpy(&s, w, 4); r = s; }
                else r = bytes == 8 ? fromWords(w[0], w[1]) : fromExtended(w);
            } else {
                if (bytes == 4) { const float s = static_cast<float>(r); std::memcpy(w, &s, 4); }
                else if (bytes == 8) { const u64 b = bitsOf(r); w[0] = static_cast<u32>(b >> 32); w[1] = static_cast<u32>(b); }
                else toExtended(r, w);
                if (!put(va, w, bytes)) { crash("bad floating-point store"); return true; }
            }
            va += bytes;
        }
        if (back || !pre) c.setReg(static_cast<int>(rn), moved);
        return true;
    }
    if ((op >> 24 & 15) != 14 || cp != 1) return unknown();

    static const double constants[8] = {0, 1, 2, 3, 4, 5, 0.5, 10};
    const double b = op & 8 ? constants[op & 7] : f[op & 7];
    const u32 code = op >> 20 & 15, round = op >> 5 & 3;
    if (op & 0x10) { // to and from the ARM's registers
        const int rd = static_cast<int>(op >> 12 & 15);
        if ((op & 1 << 20) && rd == 15) { // compare
            const double x = f[op >> 16 & 7], y = op & 1 << 21 ? -b : b;
            u32 flags = 0;
            if (std::isnan(x) || std::isnan(y)) flags = on_->fpsr >> 12 & 1 ? 3 : 1; // V, and C if asked
            else flags = x < y ? 8 : x == y ? 6 : 2;
            c.setCpsr((c.cpsr() & 0x0FFFFFFF) | flags << 28);
            return true;
        }
        switch (code) {
            case 0: { const double v = static_cast<s32>(c.reg(rd)); f[op >> 16 & 7] = op & 1 << 19 || op & 0x80 ? v : static_cast<float>(v); return true; }
            case 1: {
                const double v = rounded(b, round);
                c.setReg(rd, std::isnan(v) ? 0x80000000u : v >= 2147483647.0 ? 0x7FFFFFFFu : v <= -2147483648.0 ? 0x80000000u : static_cast<u32>(static_cast<s32>(v)));
                return true;
            }
            case 2: on_->fpsr = c.reg(rd); return true;
            case 3: c.setReg(rd, 0x01000000 | (on_->fpsr & 0xFFFFFF)); return true;
            case 4: return true;
            case 5: c.setReg(rd, 0); return true;
            default: return unknown();
        }
    }
    const double a = f[op >> 16 & 7];
    double r = 0;
    if (!(op & 0x8000)) switch (code) {
        case 0: r = a + b; break;
        case 1: case 9: r = a * b; break;
        case 2: r = a - b; break;
        case 3: r = b - a; break;
        case 4: case 10: r = a / b; break;
        case 5: case 11: r = b / a; break;
        case 6: r = std::pow(a, b); break;
        case 7: r = std::pow(b, a); break;
        case 8: r = std::remainder(a, b); break;
        case 12: r = std::atan2(b, a); break;
        default: return unknown();
    } else switch (code) {
        case 0: case 15: r = b; break;
        case 1: r = -b; break;
        case 2: r = std::fabs(b); break;
        case 3: case 14: r = rounded(b, round); break;
        case 4: r = std::sqrt(b); break;
        case 5: r = std::log10(b); break;
        case 6: r = std::log(b); break;
        case 7: r = std::exp(b); break;
        case 8: r = std::sin(b); break;
        case 9: r = std::cos(b); break;
        case 10: r = std::tan(b); break;
        case 11: r = std::asin(b); break;
        case 12: r = std::acos(b); break;
        default: r = std::atan(b); break;
    }
    f[op >> 12 & 7] = op & 1 << 19 || op & 0x80 ? r : static_cast<double>(static_cast<float>(r));
    return true;
}

} // namespace gpem
