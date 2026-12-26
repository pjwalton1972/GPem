// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What the GP2X's kernel offers video players: /dev/dualcpu, where the second processor decodes
// MPEG-4 (Xvid, DivX 4 and 5), and /dev/vpp, which scales the pictures and puts them on the
// screen. The console's decoder is its maker's own, so here Xvid's does the work.
#pragma once
#include "arm9.h"
#include <memory>
#include <string>
#include <vector>

namespace gpem {

class Gp2x;
class StateReader;
class StateWriter;

class Video {
public:
    using Time = u64;
    static constexpr s32 INVALID = -22, FAULT = -14;

    explicit Video(Gp2x& m);
    ~Video();
    void reset();
    // `in` is what the call's argument points to, as much of it as could be read.
    s32 decoder(u32 command, const std::vector<u8>& in);
    s32 output(u32 command, u32 arg, const std::vector<u8>& in, std::vector<u8>& out);
    static u32 decoderSize(u32 command), outputSize(u32 command);
    Time replyAt() const { return replyAt_; } // when there's something to read: maybe never
    std::vector<u8> takeReply();
    void frame(); // vertical sync: a picture that's ready takes the place of the one on show
    template <class S> void state(S& s);

private:
    static constexpr int SLOTS = 4; // pictures that aren't B-frames
    struct Picture { u32 w = 0, h = 0; std::vector<u8> plane[3]; };
    void close();
    bool open();
    int decode(size_t until); // pictures out, 2 at most; or -1
    void run(u32 at);
    void replay();
    void keep();
    void scale();
    void region(int which, const std::vector<u8>& in);

    Gp2x& m_;
    void* codec_ = nullptr;
    Picture pictures_[SLOTS];
    u32 next_ = 0;
    // The stream since its last whole picture, from which a save state can work out the rest.
    std::vector<u8> head_, chunk_;
    std::vector<std::vector<u8>> since_;
    size_t kept_ = 0, at_ = 0; // at: how far through the chunk it is
    bool lost_ = false;        // too much to keep

    u16 offset_[SLOTS][3] = {};
    u16 codecType_ = 0;
    u16 reply_[16] = {};
    Time replyAt_ = ~Time(0);

    u16 from_[3] = {}, srcW_ = 0, srcH_ = 0, dstW_ = 0, dstH_ = 0, dstStride_ = 0; // from: which picture
    u32 dst_ = 0;
    Time scaledAt_ = 0;
    bool scaled_ = false;
    u8 rest_ = 3; // which buffer is spare
};

} // namespace gpem
