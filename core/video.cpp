// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "video.h"
#include "gp2x.h"
#include "state.h"
#include "../third_party/xvid/decore.h"
#include <algorithm>
#include <cstring>
#include <mutex>

namespace gpem {

static constexpr u64 US = 1000000; // in picoseconds
static constexpr size_t MOST = 8u << 20, CHUNK_MOST = 1u << 20;
static constexpr size_t PAD = 16; // the decoder reads ahead

static u16 half(const std::vector<u8>& b, size_t at) { return at + 2 <= b.size() ? static_cast<u16>(b[at] | b[at + 1] << 8) : 0; }
static u32 word(const std::vector<u8>& b, size_t at) { return half(b, at) | static_cast<u32>(half(b, at + 2)) << 16; }
static size_t startCode(const std::vector<u8>& b, size_t at, u8 from, u8 to) {
    for (; at + 4 <= b.size(); at++) if (!b[at] && !b[at + 1] && b[at + 2] == 1 && b[at + 3] >= from && b[at + 3] <= to) return at;
    return b.size();
}

Video::Video(Gp2x& m) : m_(m) {}
Video::~Video() { close(); }

void Video::reset() {
    close();
    for (Picture& p : pictures_) p = {};
    std::memset(offset_, 0, sizeof offset_);
    std::memset(reply_, 0, sizeof reply_);
    std::memset(from_, 0, sizeof from_);
    replyAt_ = ~Time(0);
    codecType_ = srcW_ = srcH_ = dstW_ = dstH_ = dstStride_ = 0;
    dst_ = 0;
    scaledAt_ = 0;
    scaled_ = false;
    rest_ = 3;
}

// ---------------------------------------------------------------- the decoder

void Video::close() {
    if (codec_) xvid_decore(codec_, XVID_DEC_DESTROY, nullptr, nullptr);
    codec_ = nullptr;
    head_.clear();
    chunk_.clear();
    since_.clear();
    kept_ = at_ = 0;
    lost_ = false;
    next_ = 0;
}

bool Video::open() {
    if (codec_) return true;
    static std::once_flag once;
    std::call_once(once, xvid_decoder_init);
    xvid_dec_create_t c{};
    c.version = XVID_VERSION;
    if (xvid_decore(nullptr, XVID_DEC_CREATE, &c, nullptr) < 0) return false;
    codec_ = c.handle;
    return true;
}

int Video::decode(size_t until) {
    if (!open()) return -1;
    int out = 0;
    const size_t end = chunk_.size();
    chunk_.resize(end + PAD);
    for (int i = 0; i < 64 && out < 2 && at_ < until; i++) {
        xvid_dec_frame_t f{};
        xvid_dec_stats_t s{};
        f.version = s.version = XVID_VERSION;
        f.bitstream = &chunk_[at_];
        f.length = static_cast<int>(end - at_);
        f.output.csp = XVID_CSP_INTERNAL; // it gives its own, but only if there's something here first
        f.output.plane[0] = this;
        f.output.stride[0] = 1 << 16;
        const int used = xvid_decore(codec_, XVID_DEC_DECODE, &f, &s);
        if (used < 0) { at_ = end; out = out ? out : -1; break; }
        at_ = std::min(end, at_ + std::max(used, 1));
        if (s.type == XVID_TYPE_VOL) { srcW_ = static_cast<u16>(s.data.vol.width); srcH_ = static_cast<u16>(s.data.vol.height); continue; }
        if (s.type <= 0 || f.output.plane[0] == this || !srcW_ || !srcH_) continue;
        Picture& p = pictures_[next_];
        next_ = (next_ + 1) % SLOTS;
        p.w = srcW_;
        p.h = srcH_;
        for (int k = 0; k < 3; k++) {
            const u32 w = k ? (p.w + 1) / 2 : p.w, h = k ? (p.h + 1) / 2 : p.h;
            p.plane[k].resize(size_t(w) * h);
            for (u32 y = 0; y < h; y++) std::memcpy(&p.plane[k][size_t(y) * w], static_cast<const u8*>(f.output.plane[k]) + ptrdiff_t(y) * f.output.stride[k], w);
        }
        out++;
    }
    chunk_.resize(end);
    return out;
}

void Video::keep() {
    const size_t picture = startCode(chunk_, 0, 0xB6, 0xB6);
    if (startCode(chunk_, 0, 0x20, 0x2F) < picture) head_.assign(chunk_.begin(), chunk_.begin() + static_cast<ptrdiff_t>(picture));
    if (picture + 4 < chunk_.size() && !(chunk_[picture + 4] >> 6)) { since_.clear(); kept_ = 0; lost_ = false; } // it's whole
    if (lost_ || (kept_ += chunk_.size()) > MOST) { lost_ = true; since_.clear(); return; }
    since_.push_back(chunk_);
}

void Video::replay() {
    const u32 last = next_;
    const size_t stop = at_;
    std::vector<std::vector<u8>> all;
    all.swap(since_);
    next_ = 0;
    chunk_ = head_;
    at_ = 0;
    decode(chunk_.size());
    for (size_t i = 0; i < all.size(); i++) {
        chunk_ = all[i];
        at_ = 0;
        const size_t until = i + 1 == all.size() ? std::min(stop, chunk_.size()) : chunk_.size();
        while (at_ < until) decode(until);
    }
    if (all.empty()) { chunk_.clear(); at_ = 0; }
    since_.swap(all);
    std::rotate(pictures_, pictures_ + (next_ + SLOTS - last) % SLOTS, pictures_ + SLOTS);
    next_ = last;
}

void Video::run(u32 at) {
    if (at_ >= chunk_.size()) { // or else it's to carry on with the last
        // Players leave 2K of zeros after the data, and don't say how much there is.
        const u8* p = m_.ram();
        const size_t end = std::min<size_t>(size_t(at) + CHUNK_MOST, Gp2x::RAM_SIZE);
        size_t i = at, zeros = 0;
        for (; i < end && zeros < 1024; i++) zeros = p[i] ? 0 : zeros + 1;
        chunk_.assign(p + std::min<size_t>(at, end), p + std::max<size_t>(std::min<size_t>(at, end), i - zeros));
        at_ = 0;
        keep();
    }
    const u32 first = next_;
    const int n = codecType_ ? -1 : decode(chunk_.size());
    const bool more = n == 2 && startCode(chunk_, at_, 0xB6, 0xB6) < chunk_.size();
    if (!more) at_ = chunk_.size();
    std::memset(reply_, 0, sizeof reply_);
    reply_[0] = n < 0 ? 15 : 17; // failed, or a picture to show
    reply_[1] = more;
    reply_[2] = static_cast<u16>(std::max(n, 0));
    for (int i = 0; i < n; i++) std::memcpy(&reply_[4 + i * 4], offset_[(first + static_cast<u32>(i)) % SLOTS], 6);
    const u32 blocks = (srcW_ + 15u) / 16 * ((srcH_ + 15u) / 16);
    replyAt_ = m_.now() + (500 + 20 * u64(blocks) * std::max(n, 1)) * US; // about as quick as it was
}

u32 Video::decoderSize(u32 command) { const u32 n = command >> 16 & 0x3FFF; return (command >> 8 & 0xFF) == 'd' ? std::min(n, 64u) : 0; }

s32 Video::decoder(u32 command, const std::vector<u8>& in) {
    if ((command >> 8 & 0xFF) != 'd') return INVALID;
    const auto acknowledge = [&] { std::memset(reply_, 0, sizeof reply_); reply_[0] = 5; replyAt_ = m_.now() + 100 * US; };
    switch (command & 0xFF) {
        case 1: // start
            close();
            for (Picture& p : pictures_) p = {};
            codecType_ = half(in, 2);
            srcW_ = std::min<u16>(half(in, 4), 1024);
            srcH_ = std::min<u16>(half(in, 6), 1024);
            if (codecType_) m_.note("a video in a format that GPem's decoder doesn't know");
            acknowledge();
            return 1;
        case 2: // where a picture goes
            if (half(in, 2) == 1 && half(in, 4) < SLOTS) for (int i = 0; i < 3; i++) offset_[half(in, 4)][i] = half(in, 6 + static_cast<size_t>(i) * 2);
            acknowledge();
            return 1;
        case 3: run(half(in, 12) | static_cast<u32>(half(in, 14)) << 16); return 1;
        case 4: close(); acknowledge(); return 1;
        default: return INVALID;
    }
}

std::vector<u8> Video::takeReply() {
    std::vector<u8> b(sizeof reply_);
    for (size_t i = 0; i < 16; i++) { b[i * 2] = static_cast<u8>(reply_[i]); b[i * 2 + 1] = static_cast<u8>(reply_[i] >> 8); }
    replyAt_ = ~Time(0);
    return b;
}

// ---------------------------------------------------------------- the scaler

// To Y U Y V, smoothly
void Video::scale() {
    scaled_ = true;
    scaledAt_ = m_.now() + 3000 * US;
    const Picture* p = nullptr;
    for (int i = 0; i < SLOTS; i++) if (offset_[i][0] == from_[0]) p = &pictures_[i];
    if (!p || !p->w || !dstW_ || !dstH_ || dstW_ > 1024 || dstH_ > 1024) return;
    const size_t bytes = size_t(dstStride_) * (dstH_ - 1u) + dstW_ * 2u;
    if (dst_ >= Gp2x::RAM_SIZE || bytes > Gp2x::RAM_SIZE - dst_) return;
    struct Step { u32 a, b, f; };
    const auto steps = [](u32 from, u32 to) {
        std::vector<Step> v(to);
        for (u32 i = 0; i < to; i++) {
            const s64 at = std::clamp<s64>(((2 * s64(i) + 1) * from * 128 / to) - 128, 0, (s64(from) - 1) * 256);
            v[i] = {static_cast<u32>(at >> 8), std::min(static_cast<u32>(at >> 8) + 1, from - 1), static_cast<u32>(at & 255)};
        }
        return v;
    };
    const u32 w = p->w, h = p->h, cw = (w + 1) / 2, ch = (h + 1) / 2;
    const auto x = steps(w, dstW_), y = steps(h, dstH_), cx = steps(cw, (dstW_ + 1u) / 2), cy = steps(ch, dstH_);
    const auto dot = [](const u8* above, const u8* below, const Step& s, u32 f) {
        return static_cast<u8>(((above[s.a] * (256 - s.f) + above[s.b] * s.f) * (256 - f) + (below[s.a] * (256 - s.f) + below[s.b] * s.f) * f + 32768) >> 16);
    };
    for (u32 row = 0; row < dstH_; row++) {
        u8* out = m_.ram() + dst_ + size_t(row) * dstStride_;
        const u8 *a = &p->plane[0][size_t(y[row].a) * w], *b = &p->plane[0][size_t(y[row].b) * w];
        for (u32 i = 0; i < dstW_; i++) out[i * 2] = dot(a, b, x[i], y[row].f);
        for (int k = 1; k < 3; k++) {
            const u8 *ca = &p->plane[k][size_t(cy[row].a) * cw], *cb = &p->plane[k][size_t(cy[row].b) * cw];
            for (u32 i = 0; i < dstW_ / 2u; i++) out[i * 4 + static_cast<u32>(k) * 2 - 1] = dot(ca, cb, cx[i], cy[row].f);
        }
    }
    m_.wrote(dst_, bytes);
}

void Video::frame() {
    if (!scaled_ || m_.now() < scaledAt_) return;
    scaled_ = false;
    m_.videoAt(static_cast<u16>(dst_ >> 16));
    const u32 spare = rest_ == 1 ? 0x0320 : 0x0340;
    rest_ = rest_ == 1 ? 2 : 1;
    dst_ = (dst_ & 0xFFFF) | spare << 16;
}

void Video::region(int which, const std::vector<u8>& in) {
    const u32 r = which ? 0x28B0 : 0x2886;
    u16 v[11];
    for (size_t i = 0; i < 10; i++) v[i] = half(in, 6 + i * 2); // width, height, their size on screen, and bytes a line: for the top, then the bottom
    const u16 x0 = half(in, 26), y0 = half(in, 28), x1 = half(in, 30), y1 = half(in, 32), bottom = half(in, 34);
    const bool split = y1 != bottom;
    for (u32 b = 0; b < 2; b++) {
        const u16* s = v + b * 5;
        const u32 down = s[3] ? (u32(s[1]) * s[4] >> 1) / s[3] : 0, at = word(in, 36 + b * 4);
        m_.display(r + 12 + b * 2, static_cast<u16>(s[4] >> 1));
        m_.display(r + b * 2, static_cast<u16>(s[2] ? u32(s[0]) * 1024 / s[2] : 0));
        m_.display(r + 4 + b * 4, static_cast<u16>(down));
        m_.display(r + 6 + b * 4, static_cast<u16>(down >> 16));
        for (u32 field = 0; field < 2; field++) {
            m_.display(r + 0x1A + b * 8 + field * 4, static_cast<u16>(at));
            m_.display(r + 0x1C + b * 8 + field * 4, static_cast<u16>(at >> 16));
        }
    }
    m_.display(r + 0x10, x0);
    m_.display(r + 0x12, static_cast<u16>(x1 - 1));
    m_.display(r + 0x14, y0);
    m_.display(r + 0x16, static_cast<u16>(y1 - 1));
    m_.display(r + 0x18, static_cast<u16>(bottom - 1));
    // In: across and down for the top, then the bottom, one byte each, after two others
    const u16 effect = static_cast<u16>(split << 4 | (in.size() > 5 ? (in[3] ? 8 : 0) | (in[2] ? 4 : 0) | (in[5] ? 2 : 0) | (in[4] ? 1 : 0) : 0));
    const int shift = which ? 5 : 0;
    m_.display(0x2882, static_cast<u16>((m_.display(0x2882) & ~(31 << shift)) | effect << shift));
    m_.display(0x2884, static_cast<u16>((m_.display(0x2884) & ~0x400) | (in.size() > 1 && in[1] ? 0x400 : 0)));
}

u32 Video::outputSize(u32 command) { const u32 n = command >> 16 & 0x3FFF; return (command >> 8 & 0xFF) == 'v' && (command & 0xFF) != 0x0A && (command & 0xFF) != 0x09 ? std::min(n, 64u) : 0; }

s32 Video::output(u32 command, u32 arg, const std::vector<u8>& in, std::vector<u8>& out) {
    if ((command >> 8 & 0xFF) != 'v') return INVALID;
    const u16 layers = m_.display(0x2880);
    switch (command & 0xFF) {
        case 0x00: for (size_t i = 0; i < 3; i++) from_[i] = half(in, 16 + i * 2); return 0;
        case 0x01: for (size_t i = 0; i < 3; i++) from_[i] = half(in, i * 2); return 0;
        case 0x02: case 0x03: return 0;
        case 0x08:
            dstW_ = half(in, 16);
            dstH_ = half(in, 18);
            dstStride_ = half(in, 20);
            dst_ = word(in, 32);
            return 0;
        case 0x09: return 0;
        case 0x0A: scale(); return 0;
        case 0x0B: return m_.now() < scaledAt_;
        case 0x0C: return 0;
        case 0x10: region(0, in); return 0;
        case 0x11: region(1, in); return 0;
        case 0x12: m_.display(0x2880, layers | 1); return 0;
        case 0x13: m_.display(0x2880, layers & ~1); return 0;
        case 0x14: m_.display(0x2880, layers | 2); return 0;
        case 0x15: m_.display(0x2880, layers & ~2); return 0;
        case 0x16: { // the largest that fits
            const u32 w = half(in, 0), h = half(in, 2), ww = half(in, 4), wh = half(in, 6);
            if (!w || !h) return INVALID;
            const u32 k = std::min((ww << 15) / w, (wh << 15) / h);
            out = in;
            out.resize(12);
            const u32 a = (k * w + (1 << 14)) >> 15 & ~1u, b = (k * h + (1 << 14)) >> 15 & ~1u;
            out[8] = static_cast<u8>(a); out[9] = static_cast<u8>(a >> 8); out[10] = static_cast<u8>(b); out[11] = static_cast<u8>(b >> 8);
            return 0;
        }
        case 0x18: { const u32 t = static_cast<u32>(m_.now() / (10000 * US)); out.resize(4); std::memcpy(out.data(), &t, 4); return 0; }
        case 0x20: if (arg > 4) return INVALID; m_.display(0x2880, static_cast<u16>(layers | 4 << arg)); return 0;
        case 0x21: if (arg > 4) return INVALID; m_.display(0x2880, static_cast<u16>(layers & ~(4 << arg))); return 0;
        case 0x30: case 0x31: return 0;
        default: return INVALID;
    }
}

// ---------------------------------------------------------------- save states

template <class S> void Video::state(S& s) {
    constexpr bool loading = std::is_same_v<S, StateReader>;
    if constexpr (loading) reset();
    s(offset_); s(codecType_); s(reply_); s(replyAt_);
    s(from_); s(srcW_); s(srcH_); s(dstW_); s(dstH_); s(dstStride_); s(dst_); s(scaledAt_); s(scaled_); s(rest_);
    bool open = codec_ != nullptr;
    s(open); s(next_);
    u64 at = at_;
    s(at);
    s.list(head_);
    u32 n = static_cast<u32>(since_.size());
    s(n);
    if constexpr (loading) {
        if (!s.must(n <= 100000 && next_ < SLOTS && head_.size() <= CHUNK_MOST && srcW_ <= 1024 && srcH_ <= 1024 && rest_ >= 1 && rest_ <= 3)) { reset(); return; }
        for (; n && s.ok(); n--) { s.list(since_.emplace_back()); s.must(since_.back().size() <= CHUNK_MOST); kept_ += since_.back().size(); s.must(kept_ <= MOST); }
        at_ = static_cast<size_t>(at);
        if (!s.ok()) { reset(); return; }
        if (open) replay();
    } else for (const auto& c : since_) s.list(c);
}
template void Video::state(StateWriter&);
template void Video::state(StateReader&);

} // namespace gpem
