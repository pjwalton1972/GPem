// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// JNI bridge: runs the console on its own thread, paced by the sound card, and
// draws straight into the app's Surface.
#include "../../../../core/cardimage.h"
#include "../../../../core/console.h"
#include "../../../../core/radio.h"
#include "../../../../core/rewind.h"
#include "../../../../core/gp2x_files.h"
#include "../../../../core/gp32.h"
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <jni.h>
#include <memory>
#include <mutex>
#include <string>
#include <sys/resource.h>
#include <thread>
#include <unistd.h>

using namespace gpem;
using Clock = std::chrono::steady_clock;

namespace {

std::vector<u8> slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

bool spit(const std::string& p, const std::vector<u8>& d) {
    const std::string tmp = p + ".tmp"; // so that a crash can't leave half a save
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(d.data(), 1, d.size(), f) == d.size();
    ok = std::fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
    ok = std::fclose(f) == 0 && ok;
    return ok && std::rename(tmp.c_str(), p.c_str()) == 0;
}

// Single producer (emulator), single consumer (audio callback).
class Ring {
public:
    static constexpr u32 SIZE = 16384; // stereo frames
    u32 queued() const { return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire); }
    void push(const int16_t* s, u32 n) {
        n = std::min(n, SIZE - queued());
        const u32 h = head_.load(std::memory_order_relaxed);
        for (u32 i = 0; i < n; i++) std::memcpy(&data_[((h + i) % SIZE) * 2], s + i * 2, 4);
        head_.store(h + n, std::memory_order_release);
    }
    void pull(int16_t* out, u32 n) {
        const u32 have = std::min(n, queued()), t = tail_.load(std::memory_order_relaxed);
        for (u32 i = 0; i < have; i++) std::memcpy(out + i * 2, &data_[((t + i) % SIZE) * 2], 4);
        std::memset(out + have * 2, 0, (n - have) * 4);
        tail_.store(t + have, std::memory_order_release);
    }

private:
    int16_t data_[SIZE * 2] = {};
    std::atomic<u32> head_{0}, tail_{0};
};

struct Engine {
    std::unique_ptr<Gp32> gp = std::make_unique<Gp32>();
    Radio radio;                              // the GP32's wireless link
    std::unique_ptr<Gp2x> x2;                 // the GP2X, while one of its programs is in
    Places x2Places;
    std::unique_ptr<Console> cart;            // any of the consoles that take cartridges, while one's in
    const ConsoleType* cartType = nullptr;
    std::string keepAt;                       // where what it keeps with the power off goes
    std::vector<u8> kept;                     // and what's there now
    Rewind past;                              // of the cartridge's play
    std::string instruments;                  // for the GP2X's music
    bool recompile = true;                    // where it can
    std::mutex machine;                       // guards gp, x2, cart, original and the paths
    std::string cardPath, eepromPath;
    std::vector<u8> original;                 // a GamePark firmware dump, if there is one
    bool real = false;                        // the original is in use
    std::vector<u8> savedEeprom;
    std::mutex saving;

    std::mutex state;
    std::condition_variable wake;
    bool running = false;
    std::atomic<bool> stop{false};
    std::thread thread;

    std::mutex windowLock;
    ANativeWindow* window = nullptr;
    int windowScale = 0, windowW = 0, windowH = 0;
    std::atomic<int> scale{1};

    std::atomic<u32> buttons{0};
    std::atomic<u64> playerTwo{0}; // the second player's, and above them whether there's one
    std::atomic<int> touch{-1}, tap{-1};      // on the console's screen, x | y << 16; and where a new one began
    std::atomic<bool> touchable{false};
    std::atomic<int> holdFrames{0};
    bool canRewind = false;                   // the loop's own; as are these
    int tapped = -1, tapFor = 0;
    std::atomic<bool> fast{false}, rewinding{false}, audioLost{false};
    std::atomic<float> frameMs{0}, fps{0};
    Ring ring;
    AAudioStream* stream = nullptr;

    Engine() { thread = std::thread([this] { loop(); }); }

    static aaudio_data_callback_result_t onAudio(AAudioStream*, void* self, void* out, int32_t n) {
        static_cast<Engine*>(self)->ring.pull(static_cast<int16_t*>(out), u32(n));
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    static void onError(AAudioStream*, void* self, aaudio_result_t) { static_cast<Engine*>(self)->audioLost = true; }

    void openAudio() {
        AAudioStreamBuilder* b = nullptr;
        if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return;
        AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setChannelCount(b, 2);
        AAudioStreamBuilder_setSampleRate(b, int(Gp32::AUDIO_RATE));
        AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME);
        AAudioStreamBuilder_setDataCallback(b, onAudio, this);
        AAudioStreamBuilder_setErrorCallback(b, onError, this);
        if (AAudioStreamBuilder_openStream(b, &stream) == AAUDIO_OK) {
            AAudioStream_setBufferSizeInFrames(stream, AAudioStream_getFramesPerBurst(stream) * 2);
            if (AAudioStream_requestStart(stream) != AAUDIO_OK) closeAudio();
        } else {
            stream = nullptr;
        }
        AAudioStreamBuilder_delete(b);
    }
    void closeAudio() {
        if (stream) { AAudioStream_requestStop(stream); AAudioStream_close(stream); }
        stream = nullptr;
    }

    struct Picture { int w = 0, h = 0; std::vector<u32> dots; };
    bool dark = false; // nothing's on: a console with no cartridge
    Picture picture() const { // of whichever machine is on; with the machine held
        if (dark) return {160, 160, std::vector<u32>(160 * 160)};
        if (cart) return {cart->width(), cart->height(), cart->frame()};
        return {Gp32::WIDTH, Gp32::HEIGHT, x2 ? x2->frame() : gp->frame()};
    }
    void present(const Picture& p) {
        std::lock_guard<std::mutex> l(windowLock);
        if (!window) return;
        const int k = scale, w = p.w, h = p.h;
        if (k != windowScale || w != windowW || h != windowH) {
            ANativeWindow_setBuffersGeometry(window, w * k, h * k, WINDOW_FORMAT_RGBX_8888);
            windowScale = k;
            windowW = w;
            windowH = h;
        }
        ANativeWindow_Buffer b;
        if (ANativeWindow_lock(window, &b, nullptr) != 0) return;
        if (b.width >= w * k && b.height >= h * k) {
            u32* out = static_cast<u32*>(b.bits);
            for (int y = 0; y < h; y++) {
                u32* row = out;
                const u32* in = &p.dots[size_t(y) * size_t(w)];
                for (int x = 0; x < w; x++) {
                    const u32 c = in[x], v = 0xFF000000u | (c & 0xFF) << 16 | (c & 0xFF00) | c >> 16;
                    for (int i = 0; i < k; i++) *row++ = v;
                }
                for (int i = 1; i < k; i++) std::memcpy(out + size_t(i) * b.stride, out, size_t(w) * k * 4);
                out += size_t(b.stride) * k;
            }
        }
        ANativeWindow_unlockAndPost(window);
    }

    void loop() {
        setpriority(PRIO_PROCESS, 0, -10);
        const auto period = std::chrono::nanoseconds(16666667);
        auto due = Clock::now(), second = Clock::now();
        int frames = 0;
        double spent = 0;
        Picture shown;
        while (!stop) {
            {
                std::unique_lock<std::mutex> l(state);
                if (!running) {
                    l.unlock();
                    closeAudio();
                    l.lock();
                    wake.wait(l, [this] { return stop || running; });
                    if (stop) break;
                    l.unlock();
                    openAudio();
                    due = second = Clock::now();
                    frames = 0;
                    spent = 0;
                }
            }
            if (audioLost.exchange(false)) { closeAudio(); openAudio(); }
            const bool quick = fast && !(rewinding && canRewind);
            if (!quick) {
                if (stream) {
                    // The sound card is the clock: keep about 45 ms queued.
                    for (int i = 0; i < 100 && ring.queued() > Gp32::AUDIO_RATE * 45 / 1000; i++)
                        std::this_thread::sleep_for(std::chrono::microseconds(500));
                } else {
                    due += period;
                    if (due < Clock::now() - period * 4) due = Clock::now();
                    std::this_thread::sleep_until(due);
                }
            }
            const auto t0 = Clock::now();
            {
                std::lock_guard<std::mutex> l(machine);
                u32 b = buttons;
                if (holdFrames > 0) { holdFrames--; b |= Gp32::B; }
                if (cart && rewinding) {
                    if (frames % 2 == 0) if (const std::vector<u8> was = past.back(); !was.empty()) cart->loadState(was);
                    cart->audio().assign(Console::AUDIO_RATE / 60 * 2, 0); // no sound, but it keeps the time
                }
                else if (cart) {
                    if (const int began = tap.exchange(-1); began >= 0) { tapped = began; tapFor = 6; } // a game might look only so often
                    const int at = touch >= 0 ? touch.load() : tapFor > 0 ? tapped : -1;
                    if (tapFor > 0) tapFor--;
                    cart->setTouch(at < 0 ? -1 : at & 0xFFFF, at < 0 ? -1 : at >> 16);
                    cart->setButtons(b);
                    const u64 other = playerTwo;
                    cart->setSecond(other >> 32, u32(other));
                    cart->runFrame();
                    if (past.due()) past.add(cart->saveState());
                }
                else if (x2) {
                    const int began = tap.exchange(-1), at = began >= 0 ? began : touch.load(); // however quick, it's seen
                    x2->setTouch(at >= 0, at & 0xFFFF, at >> 16);
                    x2->setButtons(Gp2x::fromPad(b));
                    x2->runFrame();
                }
                else { gp->setButtons(b); gp->runFrame(); radio.exchange(*gp); }
                if (x2 || cart) radio.leave();
                auto& a = cart ? cart->audio() : x2 ? x2->audio() : gp->audio();
                canRewind = cart != nullptr;
                if (!quick || ring.queued() < 2000) ring.push(a.data(), u32(a.size() / 2));
                a.clear();
                (x2 ? x2->trace : gp->trace).clear();
                touchable = cart ? cart->touched() : x2 && x2->usesTouch();
                shown = picture();
            }
            spent += std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            if (!quick || frames % 4 == 0) present(shown);
            frames++;
            const double elapsed = std::chrono::duration<double>(Clock::now() - second).count();
            if (elapsed >= 1) {
                fps = float(frames / elapsed);
                frameMs = float(spent / frames);
                frames = 0;
                spent = 0;
                second = Clock::now();
            }
        }
        closeAudio();
    }

    // Writes the card (if the console changed it) and the console's own memory.
    bool save() {
        std::lock_guard<std::mutex> s(saving);
        std::vector<u8> card, eeprom, mine;
        std::string cp, ep, mp;
        {
            std::lock_guard<std::mutex> l(machine);
            cp = cardPath;
            ep = eepromPath;
            if (gp->card().present() && gp->card().dirty() && !cp.empty()) { card = gp->card().image(); gp->card().clearDirty(); }
            if (gp->eeprom() != savedEeprom) eeprom = gp->eeprom();
            if (cart) if (mine = cart->memory(), mp = keepAt; mine == kept) mine.clear();
        }
        bool ok = true;
        { std::lock_guard<std::mutex> l(machine); if (x2) ok = saveChanges(*x2, x2Places); }
        if (!card.empty() && !spit(cp, card)) {
            ok = false;
            std::lock_guard<std::mutex> l(machine);
            if (cardPath == cp) gp->card().markDirty();
        }
        if (!mine.empty() && !mp.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path(mp).parent_path(), ec);
            if (!spit(mp, mine)) ok = false;
            else { std::lock_guard<std::mutex> l(machine); if (keepAt == mp) kept = mine; }
        }
        if (!eeprom.empty() && !ep.empty()) { if (spit(ep, eeprom)) savedEeprom = eeprom; else ok = false; }
        return ok;
    }
};

Engine& engine() { static Engine* e = new Engine; return *e; }

std::string text(JNIEnv* env, jstring s) {
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r(c);
    env->ReleaseStringUTFChars(s, c);
    return r;
}

} // namespace

#define JNI(type, name) extern "C" JNIEXPORT type JNICALL Java_uk_kilobyte_console_Native_##name

JNI(jboolean, loadFirmware)(JNIEnv* env, jobject, jstring path) {
    Engine& e = engine();
    std::vector<u8> d = slurp(text(env, path));
    if (d.size() != 0x80000) return false;
    std::lock_guard<std::mutex> l(e.machine);
    e.original = std::move(d);
    return true;
}

// Makes a card image from files. names[i] is where files[i] goes on the card; "" is an empty file.
JNI(jboolean, makeCard)(JNIEnv* env, jobject, jobjectArray names, jobjectArray files, jstring out) {
    std::vector<CardFile> list;
    for (jsize i = 0; i < env->GetArrayLength(names); i++) {
        auto n = static_cast<jstring>(env->GetObjectArrayElement(names, i));
        auto f = static_cast<jstring>(env->GetObjectArrayElement(files, i));
        const std::string from = text(env, f);
        list.push_back({text(env, n), from.empty() ? std::vector<u8>() : slurp(from)});
        env->DeleteLocalRef(n);
        env->DeleteLocalRef(f);
    }
    const std::vector<u8> card = makeCard(list);
    return !card.empty() && spit(text(env, out), card);
}

JNI(void, loadEeprom)(JNIEnv* env, jobject, jstring path) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    e.eepromPath = text(env, path);
    std::vector<u8> d = slurp(e.eepromPath);
    if (d.size() == e.gp->eeprom().size()) e.gp->eeprom() = d;
    e.savedEeprom = e.gp->eeprom();
}

// Loads a card image; changes are written to savePath, never to path.
JNI(jboolean, insertCard)(JNIEnv* env, jobject, jstring path, jstring savePath) {
    Engine& e = engine();
    e.save();
    std::vector<u8> d = slurp(text(env, path));
    std::lock_guard<std::mutex> l(e.machine);
    if (!e.gp->card().load(std::move(d))) return false;
    e.cardPath = text(env, savePath);
    return true;
}

// Whether the card has one of GamePark's own games on it, and there's no GamePark firmware to run it with
JNI(jboolean, needsFirmware)(JNIEnv*, jobject) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    return e.original.empty() && e.gp->card().hasProtectedGame();
}

JNI(void, removeCard)(JNIEnv*, jobject) {
    Engine& e = engine();
    e.save();
    std::lock_guard<std::mutex> l(e.machine);
    e.gp->card().eject();
    e.cardPath.clear();
}

// Switches on. firmware: 0 whichever suits the card, 1 GPem's own, 2 the original.
// Returns whether the original is in use.
JNI(jboolean, reset)(JNIEnv*, jobject, jint firmware, jint y, jint mo, jint d, jint h, jint mi, jint s, jint holdB) {
    Engine& e = engine();
    e.save();
    std::lock_guard<std::mutex> l(e.machine);
    e.x2.reset();
    e.cart.reset();
    e.dark = false;
    e.past.clear();
    const bool real = !e.original.empty() && (firmware == 2 || (firmware == 0 && e.gp->card().hasProtectedGame()));
    if (!real || !e.gp->loadFirmware(e.original)) e.gp->useOwnFirmware();
    e.real = real;
    e.gp->reset();
    e.gp->setTime(y, mo, d, h, mi, s);
    e.holdFrames = real ? holdB : 0;
    return real;
}

namespace {
bool begin(Engine& e, std::unique_ptr<Gp2x> g, const std::string& program, Places places) {
    addInstruments(*g, e.instruments);
    g->setTime(localTime());
    const bool ok = g->start(program);
    std::lock_guard<std::mutex> l(e.machine);
    e.x2 = std::move(g);
    e.cart.reset();
    e.dark = false;
    e.x2Places = std::move(places);
    return ok;
}
std::unique_ptr<Gp2x> newGp2x(Engine& e, const std::string& libraries) {
    e.save();
    auto g = std::make_unique<Gp2x>();
    if (!e.recompile) g->useRecompiler(false);
    addLibraries(*g, libraries);
    e.instruments = (std::filesystem::path(libraries).parent_path() / "gp2xtimidity").string();
    return g;
}
std::string plain(std::string s) { for (char& c : s) if (static_cast<unsigned char>(c) >= 127) c = '?'; return s; }
std::string folderFor(const Places& places, const std::string& missing) { // made, so that it's easy to find
    if (missing.empty()) return "";
    const std::filesystem::path p = outside(places, missing).parent_path();
    std::error_code ec;
    if (!p.empty()) std::filesystem::create_directories(p, ec);
    return p.string();
}
}

// The consoles that take cartridges, each a name, then its files' extensions, then who made it, then about its BIOS, then what it calls its buttons, then about the maker's own BIOS, then 1 if there's something to do with nothing in it, with tabs between
JNI(jobjectArray, consoles)(JNIEnv* env, jobject) {
    const auto& all = consoleTypes();
    jobjectArray a = env->NewObjectArray(static_cast<jsize>(all.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < all.size(); i++) env->SetObjectArrayElement(a, static_cast<jsize>(i), env->NewStringUTF((std::string(all[i].name) + "\t" + all[i].extensions + "\t" + all[i].about + "\t" + all[i].bios + "\t" + all[i].buttons + "\t" + all[i].more + "\t" + (all[i].alone ? "1" : "")).c_str()));
    return a;
}

// Puts in a cartridge and switches on. What it keeps goes in a folder for its console, in saves. Name is the file's own; likely, the console chosen. Returns the console's name; or nothing, and changes nothing, if it's for none. With no path, it's the console by itself.
JNI(jstring, startCart)(JNIEnv* env, jobject, jstring path, jstring name, jstring likely, jstring saves) {
    Engine& e = engine();
    const std::string from = text(env, path), chosen = text(env, likely);
    std::vector<u8> d = from.empty() ? std::vector<u8>() : slurp(from);
    const ConsoleType* t = consoleFor(text(env, name), d, chosen);
    if (from.empty()) for (const ConsoleType& c : consoleTypes()) if (c.name == chosen && c.alone) t = &c;
    const std::filesystem::path file = std::filesystem::path(text(env, name)).filename();
    if (!t) return env->NewStringUTF("");
    std::unique_ptr<Console> c = t->make(std::move(d));
    e.save(); // the last one's, which might be this one's too
    const std::string at = (std::filesystem::path(text(env, saves)) / t->name / (from.empty() ? t->name : file.stem())).string() + ".sav";
    if (const std::vector<u8> had = slurp(at); !had.empty()) c->setMemory(had);
    Engine::Picture p;
    { std::lock_guard<std::mutex> l(e.machine); e.cartType = t; e.keepAt = at; e.kept = c->memory(); e.cart = std::move(c); e.dark = false; e.past.clear(); e.x2.reset(); p = e.picture(); }
    e.present(p);
    return env->NewStringUTF(t->name);
}

// A maker's own BIOS, or a part of one. Returns the console that it's for; or nothing, if it isn't one
JNI(jstring, giveBios)(JNIEnv* env, jobject, jstring path) {
    Engine& e = engine();
    const std::vector<u8> d = slurp(text(env, path));
    std::lock_guard<std::mutex> l(e.machine);
    return env->NewStringUTF(giveBios(d));
}
JNI(jboolean, hasBios)(JNIEnv* env, jobject, jstring console) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    return hasBios(text(env, console));
}
JNI(void, preferBios)(JNIEnv* env, jobject, jstring console, jboolean theirs) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    preferBios(text(env, console), theirs);
}

JNI(jboolean, isCart)(JNIEnv* env, jobject, jstring path, jstring name) { return consoleFor(text(env, name), slurp(text(env, path))) != nullptr; }

// Takes out whatever's in, and leaves the screen dark: for a console with no cartridge yet
JNI(void, blank)(JNIEnv*, jobject) {
    Engine& e = engine();
    e.save();
    Engine::Picture p;
    { std::lock_guard<std::mutex> l(e.machine); e.cart.reset(); e.past.clear(); e.x2.reset(); e.dark = true; p = e.picture(); }
    e.present(p);
}

// What the console calls its buttons, with this in it
JNI(jstring, names)(JNIEnv* env, jobject) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    if (!e.cart) return env->NewStringUTF("");
    const std::string s = e.cart->names();
    return env->NewStringUTF(s.empty() ? e.cartType->buttons : s.c_str());
}

// -1 if it has no motor to shake with, or whether it's on
JNI(jint, rumble)(JNIEnv*, jobject) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    return !e.cart || !e.cart->shakes() ? -1 : e.cart->rumble();
}

// Its screen's width and height, and which buttons it has
JNI(jintArray, shape)(JNIEnv* env, jobject) {
    Engine& e = engine();
    jint v[3] = {Gp32::WIDTH, Gp32::HEIGHT, 0x3FF};
    { std::lock_guard<std::mutex> l(e.machine); if (e.dark) { v[0] = v[1] = 160; v[2] = 0x36F; } else if (e.cart) { v[0] = e.cart->width(); v[1] = e.cart->height(); v[2] = static_cast<jint>(e.cart->has()); } else if (e.x2) v[2] = 0xFFF; }
    jintArray a = env->NewIntArray(3);
    env->SetIntArrayRegion(a, 0, 3, v);
    return a;
}

// Runs a GP2X program, with the folder or the zip it's in; what they change is kept in saves.
JNI(jboolean, startGp2x)(JNIEnv* env, jobject, jstring file, jstring entry, jstring saves, jstring libraries) {
    Engine& e = engine();
    auto g = newGp2x(e, text(env, libraries));
    Places places;
    const std::string program = addProgram(*g, text(env, file), text(env, entry), text(env, saves), places);
    return begin(e, std::move(g), program, std::move(places));
}

// Runs the GP2X's menu, with all these programs in it.
JNI(jboolean, startMenu)(JNIEnv* env, jobject, jobjectArray files, jobjectArray entries, jstring saves, jstring libraries, jstring menu) {
    Engine& e = engine();
    auto g = newGp2x(e, text(env, libraries));
    std::vector<Found> found;
    for (jsize i = 0, n = env->GetArrayLength(files); i < n; i++) {
        auto f = static_cast<jstring>(env->GetObjectArrayElement(files, i)), z = static_cast<jstring>(env->GetObjectArrayElement(entries, i));
        found.push_back({text(env, f), text(env, z)});
        env->DeleteLocalRef(f);
        env->DeleteLocalRef(z);
    }
    Places places = addMenu(*g, text(env, menu), text(env, saves), found);
    const std::string program = g->os().menu();
    return begin(e, std::move(g), program, std::move(places));
}

// Why the last program started from the menu didn't last, and the folder for what it lacked.
// What the GP32's wireless link has to say, once
JNI(jstring, takeNews)(JNIEnv* env, jobject) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    return env->NewStringUTF(e.radio.takeNews().c_str());
}

JNI(jobjectArray, takeNotice)(JNIEnv* env, jobject) {
    Engine& e = engine();
    std::string s, at;
    { std::lock_guard<std::mutex> l(e.machine); if (e.x2) { s = plain(e.x2->takeNotice(&at)); at = folderFor(e.x2Places, at); } }
    jobjectArray a = env->NewObjectArray(2, env->FindClass("java/lang/String"), nullptr);
    env->SetObjectArrayElement(a, 0, env->NewStringUTF(s.c_str()));
    env->SetObjectArrayElement(a, 1, env->NewStringUTF(at.c_str()));
    return a;
}

JNI(jstring, missingFolder)(JNIEnv* env, jobject) {
    Engine& e = engine();
    std::string s;
    { std::lock_guard<std::mutex> l(e.machine); if (e.x2) s = folderFor(e.x2Places, e.x2->missingAt()); }
    return env->NewStringUTF(s.c_str());
}

// Returns whether it's on, which it can't be on every device.
JNI(jboolean, setRecompiler)(JNIEnv*, jobject, jboolean on) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    e.recompile = on;
    e.gp->cpu().useRecompiler(on);
    if (e.x2) e.x2->useRecompiler(on);
    return e.gp->cpu().recompiling();
}

JNI(void, setTouch)(JNIEnv*, jobject, jint x, jint y) {
    Engine& e = engine();
    const int at = x < 0 ? -1 : x | y << 16;
    if (e.touch.exchange(at) < 0 && at >= 0) e.tap = at;
}

JNI(jboolean, usesTouch)(JNIEnv*, jobject) { return engine().touchable; }

JNI(jboolean, gp2xRunning)(JNIEnv*, jobject) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    return e.x2 && e.x2->os().running();
}

JNI(jstring, problem)(JNIEnv* env, jobject) {
    Engine& e = engine();
    std::string s;
    { std::lock_guard<std::mutex> l(e.machine); if (e.x2) s = e.x2->problem(); }
    for (char& c : s) if (static_cast<unsigned char>(c) >= 127) c = '?';
    return env->NewStringUTF(s.c_str());
}

JNI(jstring, lastWords)(JNIEnv* env, jobject) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    return env->NewStringUTF(e.x2 ? e.x2->lastWords().c_str() : "");
}

JNI(jstring, missingFiles)(JNIEnv* env, jobject) {
    Engine& e = engine();
    std::string s;
    { std::lock_guard<std::mutex> l(e.machine); if (e.x2) s = e.x2->missingFiles(); }
    for (char& c : s) if (static_cast<unsigned char>(c) >= 127) c = '?';
    return env->NewStringUTF(s.c_str());
}

// What's on its screen: the width, the height, and then the dots
JNI(jintArray, picture)(JNIEnv* env, jobject) {
    Engine& e = engine();
    Engine::Picture p;
    { std::lock_guard<std::mutex> l(e.machine); p = e.picture(); }
    std::vector<jint> v = {p.w, p.h};
    for (u32 c : p.dots) v.push_back(static_cast<jint>(c | 0xFF000000u));
    jintArray a = env->NewIntArray(static_cast<jsize>(v.size()));
    env->SetIntArrayRegion(a, 0, static_cast<jsize>(v.size()), v.data());
    return a;
}

JNI(jboolean, saveState)(JNIEnv* env, jobject, jstring path) {
    Engine& e = engine();
    std::vector<u8> d;
    { std::lock_guard<std::mutex> l(e.machine); d = e.cart ? e.cart->saveState() : e.x2 ? e.x2->saveState() : e.gp->saveState(); }
    return !d.empty() && spit(text(env, path), d);
}

// 0 or 1: loaded, on GPem's firmware or the original. -1: needs a firmware we don't have. -2: no good. -3: for other files.
JNI(jint, loadState)(JNIEnv* env, jobject, jstring path) {
    Engine& e = engine();
    const std::vector<u8> d = slurp(text(env, path));
    Engine::Picture picture;
    int real = 0;
    bool done = false;
    {
        std::lock_guard<std::mutex> l(e.machine);
        if (e.cart) {
            const Console::Load r = e.cart->loadState(d);
            if (r != Console::Load::Done) return r == Console::Load::OtherGame ? -3 : -2;
            done = true;
        } else if (e.x2) {
            const Gp2x::Load r = e.x2->loadState(d);
            if (r != Gp2x::Load::Done) return r == Gp2x::Load::OtherFiles ? -3 : -2;
            done = true;
        }
        if (!done) {
            Gp32::Load r = e.gp->loadState(d);
            real = e.real;
            if (r == Gp32::Load::OtherFirmware) { // then it was saved on the other one
                real = !e.real;
                if (real && e.original.empty()) return -1;
                if (real) e.gp->loadFirmware(e.original); else e.gp->useOwnFirmware();
                r = e.gp->loadState(d);
                if (r != Gp32::Load::Done) { if (e.real) e.gp->loadFirmware(e.original); else e.gp->useOwnFirmware(); }
            }
            if (r != Gp32::Load::Done) return r == Gp32::Load::Bad ? -2 : -1;
            e.real = real;
            e.holdFrames = 0;
            const std::time_t t = std::time(nullptr);
            std::tm now{};
            localtime_r(&t, &now);
            e.gp->setTime(now.tm_year + 1900, now.tm_mon + 1, now.tm_mday, now.tm_hour, now.tm_min, now.tm_sec);
        }
        picture = e.picture();
    }
    e.present(picture);
    return real;
}

JNI(void, setRunning)(JNIEnv*, jobject, jboolean on) {
    Engine& e = engine();
    { std::lock_guard<std::mutex> l(e.state); e.running = on; }
    e.wake.notify_all();
}

JNI(void, setSurface)(JNIEnv* env, jobject, jobject surface) {
    Engine& e = engine();
    Engine::Picture picture;
    { std::lock_guard<std::mutex> l(e.machine); picture = e.picture(); }
    {
        std::lock_guard<std::mutex> l(e.windowLock);
        if (e.window) ANativeWindow_release(e.window);
        e.window = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
        e.windowScale = 0;
    }
    e.present(picture); // so the picture is there even when paused
}

JNI(void, setScale)(JNIEnv*, jobject, jint k) { engine().scale = std::max(1, std::min(10, int(k))); }
JNI(void, setButtons)(JNIEnv*, jobject, jint b) { engine().buttons = u32(b); }
JNI(void, setSecond)(JNIEnv*, jobject, jboolean there, jint b) { engine().playerTwo = u64(there ? 1 : 0) << 32 | u32(b); }
JNI(jint, players)(JNIEnv*, jobject) {
    Engine& e = engine();
    std::lock_guard<std::mutex> l(e.machine);
    return e.cart ? e.cart->players() : 1;
}
JNI(void, setRewind)(JNIEnv*, jobject, jboolean on) { engine().rewinding = on; }
JNI(void, setFast)(JNIEnv*, jobject, jboolean on) { engine().fast = on; }
JNI(jboolean, save)(JNIEnv*, jobject) { return engine().save(); }
JNI(jfloat, fps)(JNIEnv*, jobject) { return engine().fps; }
JNI(jfloat, frameMs)(JNIEnv*, jobject) { return engine().frameMs; }
