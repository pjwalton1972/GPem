// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Stands in for the GP2X's Linux 2.4 kernel: programs run on the emulated CPU, in real page
// tables in the emulated memory, and their system calls are answered here.
#pragma once
#include "arm9.h"
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace gpem {

class Gp2x;
class StateReader;
class StateWriter;

// A file, folder or device.
struct Node {
    enum Kind : u8 { FILE, DIR, LINK, NUL, ZERO, TTY, MEM, FB, GPIO, DSP, MIXER, RANDOM, OTHER, MMUHACK, TOUCH, FB1, CODEC, SCALER, RTC, PTMX, PTS };
    Kind kind = FILE;
    std::string name, target; // target: of a link
    std::map<std::string, std::shared_ptr<Node>> children;
    std::vector<u8> data;
    std::function<std::vector<u8>()> load; // reads data when it's first wanted
    size_t size = 0;                       // until then
    using Part = std::function<size_t(u64 at, u8* to, size_t n)>;
    Part part;                             // for a big file, such as a film: reads a piece, so it needn't all be here
    bool changed = false;                  // since it was last kept
    bool mounted = false;                  // it's from a disc image, and goes when that does
    std::string origin;                    // where it was put on the card, while it's still what was put there
    u32 inode = 0, time = 0;

    std::vector<u8>& bytes() { if (load) { data = load(); load = nullptr; } return data; }
    size_t length() const { return load ? size : data.size(); }
    std::vector<u8>& toWrite() { origin.clear(); changed = true; return bytes(); }
};
using NodePtr = std::shared_ptr<Node>;

class Linux {
public:
    explicit Linux(Gp2x& m) : m_(m) {}
    void reset();

    // The memory card, /mnt/sd. Folders are made as needed; changed files are the ones to keep.
    NodePtr addFile(const std::string& path, std::vector<u8> data);
    // `original`: it's part of the program, so a save state needn't hold it.
    NodePtr addFile(const std::string& path, size_t size, std::function<std::vector<u8>()> load, bool original, Node::Part part = nullptr);
    void addFolder(const std::string& path) { makeDir(path); }
    void addLink(const std::string& path, const std::string& target); // unless there's something there
    NodePtr find(const std::string& path) { return lookup("/", path); }
    void forEachFile(const std::string& dir, const std::function<void(const std::string&, Node&)>& f);

    bool start(const std::string& path); // a .gpe: a program, or a shell script
    bool running() const { return !tasks_.empty(); }
    // A program that others are started from, and which comes back when they end.
    void setMenu(const std::string& path) { menu_ = path; inMenu_ = false; }
    const std::string& menu() const { return menu_; }
    bool menuDue() const { return tasks_.empty() && menuDue_; }
    u64 launched() const { return launched_; } // when the program now running was started from it
    void setTime(s64 t) { epoch_ = t; }
    void passTime(); // before the machine's clock goes back to nothing
    const std::vector<std::string>& missing() const { return missing_; } // the last few files it wanted that aren't on the card

    // Save states (linux_state.cpp). Not while a program is on the CPU.
    void save(StateWriter& s);
    enum class Restored { YES, BAD, OTHER_FILES };
    Restored restore(StateReader& s, int version); // changes nothing unless all's well
    const std::vector<u32>& freeFrames() const { return frames_; }

    // From the CPU
    bool call(u32 number);
    bool floatingPoint(u32 op);
    bool pageFault(u32 va, bool write);
    // From the machine: puts a program that's ready on the CPU, and shortens `until` to when
    // something else may need it. False if all are waiting; `until` is then when to look again.
    bool schedule(u64& until);
    void stopped();

private:
    using Time = u64;
    static constexpr u32 PAGE = 4096, STACK_TOP = 0xBFFF0000, MAX_STACK = 8u << 20;

    struct Area { u32 start, end, prot; NodePtr file; u32 offset; bool physical; u32 base; };
    struct Memory { // an address space
        u32 table = 0, brkStart = 0, brk = 0;
        std::map<u32, Area> areas; // by start
        std::vector<u32> tables;
        ~Memory() = default;
    };
    struct Pipe { std::vector<u8> data; int readers = 0, writers = 0; };
    struct Terminal { // a pseudo-terminal: what's typed goes in at the master, and comes out of the slave
        int number = 0, masters = 0, slaves = 0;
        std::vector<u8> in, out; // to be read by the slave, and by the master
        std::string line;        // still being typed
        u32 iflag = 0x500, oflag = 5, cflag = 0xBF, lflag = 0x8A3B;
        u8 cc[19] = {3, 28, 127, 21, 4, 0, 1, 0, 17, 19, 26, 0, 18, 15, 23, 22};
        u16 size[4] = {25, 80, 0, 0};
        bool ended = false, used = false, asking = false; // asking: GPem's shell is reading each key as it comes
        void print(const std::string& s);
    };
    struct Open { // an open file
        NodePtr node;
        std::shared_ptr<Pipe> pipe;
        std::shared_ptr<Terminal> tty;
        bool writeEnd = false; // or the terminal's master
        u32 flags = 0;
        u64 at = 0;
        std::string path;
        Open() = default;
        Open(const Open&) = delete;
        Open& operator=(const Open&) = delete;
        ~Open() { if (pipe) --(writeEnd ? pipe->writers : pipe->readers); if (tty) --(writeEnd ? tty->masters : tty->slaves); }
    };
    using Files = std::map<int, std::shared_ptr<Open>>;
    struct Action { u32 handler = 0, flags = 0, restorer = 0; u64 mask = 0; };
    struct Actions { Action a[65]; };
    struct Token { enum Kind : u8 { WORD, KEY, OPERATOR, REDIRECT } kind; int fd; std::string text; };
    struct Shell { // a script being run (shell.cpp)
        struct Loop { u32 at, next; bool until; std::string name; std::vector<std::string> words; }; // name: of a for's variable
        std::string text;
        std::vector<std::string> args, env;
        std::vector<Token> tokens; // of the text
        size_t at = 0;             // the next of them
        int status = 0, child = 0; // child: the program it's waiting for
        bool negate = false;
        std::vector<Loop> loops;
        // At a terminal
        bool interactive = false, asking = false;
        std::string line, more; // what's typed so far; what's left to show a page at a time
        size_t cursor = 0, recalled = 0;
        std::vector<std::string> history;
        std::string key; // a key that sends several characters
        void read();
        void skipTo(std::initializer_list<const char*> ends);
        void skipCommand(const char* other);
    };
    struct Task {
        int pid = 0, parent = 0, group = 0, exitSignal = 17, status = 0;
        bool zombie = false, blocked = false, fpUsed = false;
        Time wake = 0, deadline = 0;
        u32 done = 0; // bytes already moved by the call it's in
        u32 r[16] = {}, cpsr = 0x10;
        std::shared_ptr<Memory> mem;
        std::shared_ptr<Files> files;
        std::shared_ptr<std::string> cwd;
        std::shared_ptr<Terminal> tty; // the one it belongs to
        std::shared_ptr<Actions> actions;
        u64 pending = 0, mask = 0, oldMask = 0;
        bool restoreMask = false;
        double f[8] = {};
        u32 fpsr = 0;
        std::string name;
        std::shared_ptr<Shell> shell; // it's a shell running a script, not a program
    };

    // Memory
    u32 newFrame();
    void freeFrame(u32 pa);
    u32* entry(Memory& m, u32 va, bool make);
    void mapPage(Memory& m, u32 va, u32 pa, u32 prot, bool cached);
    bool fault(Memory& m, u32 va, bool write);
    void unmap(Memory& m, u32 start, u32 end);
    u32 map(Memory& m, u32 hint, u32 length, u32 prot, u32 flags, NodePtr file, u32 offset);
    u32 freeSpace(Memory& m, u32 length);
    void releaseMemory(std::shared_ptr<Memory>& m);
    std::shared_ptr<Memory> newMemory();
    std::shared_ptr<Memory> copyMemory(Memory& from);
    u8* at(Memory& m, u32 va, bool write); // host address, to the end of its page
    bool get(u32 va, void* out, size_t n);
    bool put(u32 va, const void* in, size_t n);
    u32 get32(u32 va) { u32 v = 0; get(va, &v, 4); return v; }
    bool put32(u32 va, u32 v) { return put(va, &v, 4); }
    std::string string(u32 va);

    // Files
    NodePtr lookup(const std::string& cwd, const std::string& path, bool follow = true, NodePtr* parent = nullptr, std::string* last = nullptr, int depth = 0);
    NodePtr newNode(Node::Kind k, const std::string& name);
    NodePtr makeDir(const std::string& path);
    std::shared_ptr<Open> file(int fd);
    int addFd(std::shared_ptr<Open> f, int from = 0);
    void cacheUpperMemory();
    s32 openFile(const std::string& path, u32 flags);
    s32 readFile(Open& f, u32 va, u32 n);
    s32 writeFile(Open& f, u32 va, u32 n);
    s32 control(Open& f, u32 cmd, u32 arg);
    s32 stat(const Node& n, u32 va, bool big);
    s32 list(Open& f, u32 va, u32 n, bool big);
    s32 poll(u32 fds, u32 n, s32 ms);
    s32 select(u32 n, u32 r, u32 w, u32 e, u32 tv);
    bool ready(int fd, bool write);

    // Terminals (terminal.cpp)
    void openTerminal(Open& f, u32 flags);
    void typed(Terminal& y, const std::vector<u8>& keys);
    s32 readTerminal(Open& f, u32 va, u32 n);
    s32 writeTerminal(Open& f, u32 va, u32 n);
    s32 controlTerminal(Open& f, u32 cmd, u32 arg);
    void clearTerminals();
    enum class Asked { WAIT, READY, OVER };
    Asked ask(Task& t);
    void complete(Task& t, Terminal& y, const std::string& prompt);
    static std::string columns(const std::vector<std::string>& names, u32 width);

    // Programs
    bool load(Task& t, const std::string& path, std::vector<std::string> args, const std::vector<std::string>& env);
    bool exec(Task& t, const std::string& path, std::vector<std::string> args, const std::vector<std::string>& env);
    bool loadElf(Memory& m, Node& n, u32 bias, u32& entryPoint, u32& headers, u32& count, std::string& interpreter, u32& end);
    void useLibraries(Node& program);
    bool becomeShell(Task& t, const std::string& text, const std::vector<std::string>& args, const std::vector<std::string>& env);
    void runShell(Task& t);
    bool command(Task& t);
    bool builtin(Task& t, const std::vector<std::string>& words, std::string& out, std::string& wrong, int& status);
    std::vector<std::string> expand(Task& t, const std::string& word, bool split = true);
    bool textCommand(Task& t, const std::vector<std::string>& words, std::string& out, std::string& wrong, int& status);
    std::string output(Task& t, const std::string& command);
    bool enter(Task& t, const std::string& path);
    bool mount(Task& t, const std::string& image, const std::string& on);
    void backToMenu();
    static bool isShell(const std::string& path);
    static bool isCommand(const std::string& path);
    Task* task(int pid);
    s32 clone(u32 flags, u32 stack);
    s32 wait(s32 pid, u32 status, u32 options);
    void exit(Task& t, int status);
    void kill(Task& t, int signal);
    s32 kill(int pid, int signal);
    bool deliver(Task& t);
    void signalReturn(bool rt);
    void saveContext(u32 va);
    void loadContext(u32 va);
    void crash(const std::string& why);
    void wakeAll() { for (auto& t : tasks_) t->wake = 0; }
    s32 system(u32 number, u32* a);
    static constexpr s32 AGAIN = -100000; // the call can't finish yet: try it again later
    s32 block(Time until = ~Time(0));
    Time sleepUntil(Time length) const;

    Gp2x& m_;
    std::vector<std::shared_ptr<Terminal>> terminals_;
    Open *from_ = nullptr, *onto_ = nullptr; // where the shell's own command reads and writes
    NodePtr root_;
    struct Original { size_t size; std::function<std::vector<u8>()> load; Node::Part part; };
    std::map<std::string, Original> originals_; // the card's files as they came, by path
    u32 inodes_ = 0;
    std::vector<u32> frames_, tableSlots_;
    std::vector<std::unique_ptr<Task>> tasks_;
    Task* on_ = nullptr; // whose registers are in the CPU
    Memory* mapped_ = nullptr;
    bool switch_ = false, eabi_ = false;
    size_t turn_ = 0;
    int nextPid_ = 100, main_ = 0;
    s64 epoch_ = 1135468800; // Christmas 2005, a month after the GP2X came out
    u32 mixer_ = 100 | 100 << 8;
    int depth_ = 0;
    std::string menu_;
    bool inMenu_ = false, menuDue_ = false;
    Time launched_ = 0;
    std::vector<std::string> missing_;
    std::map<u32, bool> unknown_;
    u32 seed_ = 1;
};

} // namespace gpem
