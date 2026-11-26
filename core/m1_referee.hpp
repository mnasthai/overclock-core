#pragma once

#include "m1_io.hpp"
#include "m2_engine.hpp"

#include <shellapi.h>
#include <chrono>
#include <iostream>
#include <optional>
#include <utility>

namespace m1::referee {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept {
        reset(std::exchange(other.value_, nullptr));
        return *this;
    }

    HANDLE get() const { return value_; }
    explicit operator bool() const { return value_ && value_ != INVALID_HANDLE_VALUE; }

    void reset(HANDLE value = nullptr) {
        if (*this) CloseHandle(value_);
        value_ = value;
    }

private:
    HANDLE value_;
};

inline std::runtime_error system_error(const std::string& message) {
    return std::runtime_error(message + " (Win32 " + std::to_string(GetLastError()) + ')');
}

inline Handle make_job() {
    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job) throw system_error("cannot create bot job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit = static_cast<SIZE_T>(1) << 30;
    if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        throw system_error("cannot configure bot job");
    }
    return job;
}

struct Pipe {
    Handle parent;
    Handle child;
};

inline Pipe make_pipe(bool read_from_child, SECURITY_ATTRIBUTES& inherit) {
    static unsigned serial = 0;
    const std::wstring name = LR"(\\.\pipe\arena-lab-m1-)" + std::to_wstring(GetCurrentProcessId()) + L'-' +
        std::to_wstring(GetTickCount64()) + L'-' + std::to_wstring(++serial);
    const DWORD direction = read_from_child ? PIPE_ACCESS_INBOUND : PIPE_ACCESS_OUTBOUND;
    Handle parent(CreateNamedPipeW(name.c_str(), direction | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, 65536, 0, nullptr));
    if (!parent) throw system_error("cannot create bot pipe");
    Handle child(CreateFileW(name.c_str(), read_from_child ? GENERIC_WRITE : GENERIC_READ,
        0, &inherit, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!child) throw system_error("cannot open bot pipe");
    return {std::move(parent), std::move(child)};
}

class InheritedHandles {
public:
    explicit InheritedHandles(std::array<HANDLE, 3> handles) : handles_(handles) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        storage_.resize(size);
        list_ = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
        if (!InitializeProcThreadAttributeList(list_, 1, 0, &size)) {
            throw system_error("cannot initialize bot process attributes");
        }
        if (!UpdateProcThreadAttribute(list_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            handles_.data(), sizeof(handles_), nullptr, nullptr)) {
            auto error = system_error("cannot configure bot handle inheritance");
            DeleteProcThreadAttributeList(list_);
            throw error;
        }
    }

    ~InheritedHandles() { DeleteProcThreadAttributeList(list_); }
    InheritedHandles(const InheritedHandles&) = delete;
    InheritedHandles& operator=(const InheritedHandles&) = delete;
    PPROC_THREAD_ATTRIBUTE_LIST get() const { return list_; }

private:
    std::array<HANDLE, 3> handles_;
    std::vector<unsigned char> storage_;
    PPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
};

struct Transfer {
    Handle event{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED operation{};
    bool pending = false;

    OVERLAPPED* begin() {
        ResetEvent(event.get());
        operation = {};
        operation.hEvent = event.get();
        return &operation;
    }

    void cancel(HANDLE pipe) {
        if (!pending) return;
        CancelIoEx(pipe, &operation);
        DWORD count = 0;
        GetOverlappedResult(pipe, &operation, &count, TRUE);
        pending = false;
    }
};

class Bot {
public:
    ~Bot() {
        if (process_) TerminateProcess(process_.get(), 0);
        read_.cancel(output_.get());
        write_.cancel(input_.get());
    }

    void spawn(const std::filesystem::path& executable, const std::filesystem::path& error_path, HANDLE job) {
        if (!read_.event || !write_.event) throw system_error("cannot create bot I/O events");
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        auto input = make_pipe(false, inherit);
        auto output = make_pipe(true, inherit);
        Handle error(CreateFileW(error_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit,
            error_path == L"NUL" ? OPEN_EXISTING : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!error) throw system_error("cannot open bot stderr: " + error_path.u8string());

        InheritedHandles attributes({input.child.get(), output.child.get(), error.get()});
        STARTUPINFOEXW start{};
        start.StartupInfo.cb = sizeof(start);
        start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        start.StartupInfo.hStdInput = input.child.get();
        start.StartupInfo.hStdOutput = output.child.get();
        start.StartupInfo.hStdError = error.get();
        start.lpAttributeList = attributes.get();
        PROCESS_INFORMATION info{};
        const auto full_path = std::filesystem::absolute(executable).native();
        std::wstring command = L'"' + full_path + L'"';
        if (!CreateProcessW(full_path.c_str(), command.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
            nullptr, nullptr, &start.StartupInfo, &info)) {
            throw system_error("cannot launch bot: " + executable.u8string());
        }
        process_.reset(info.hProcess);
        Handle thread(info.hThread);
        if (!AssignProcessToJobObject(job, process_.get())) throw system_error("cannot assign bot to job");
        if (ResumeThread(thread.get()) == static_cast<DWORD>(-1)) throw system_error("cannot start bot thread");
        input_ = std::move(input.parent);
        output_ = std::move(output.parent);
    }

    void request(int step, std::string observation,bool core_actions) {
        core_actions_=core_actions;
        step_ = step;
        action = {};
        waiting = true;
        sending_ = true;
        frame_ = std::move(observation);
        budget_ = Milliseconds(step == 0 ? io::init_wall_ms : io::step_wall_ms);
        deadline = Clock::now() + budget_;
    }

    void check_exit() {
        if (!exited && WaitForSingleObject(process_.get(), 0) == WAIT_OBJECT_0) disconnect();
    }

    void poll() {
        check_exit();
        if (!waiting) return;
        if (Clock::now() >= deadline) {
            ++timeouts;
            finish();
            return;
        }
        if (sending_) send_frame();
        if (waiting && !sending_) read_reply();
    }

    void wait_events(std::vector<HANDLE>& events) const {
        if (!exited) events.push_back(process_.get());
        if (!waiting) return;
        if (sending_ && write_.pending) events.push_back(write_.event.get());
        if (!sending_ && read_.pending) events.push_back(read_.event.get());
    }

    bool has_ready_read() const { return waiting && !sending_ && !read_.pending; }
    bool forfeited() const { return exited || timeouts >= io::timeout_limit; }

    Action action{};
    int timeouts = 0;
    int64_t max_us = 0;
    bool waiting = false;
    bool exited = false;
    Clock::time_point deadline{};

private:
    bool core_actions_=false;
    void finish() {
        if (!sending_ && step_ > 0) {
            using Microseconds = std::chrono::microseconds;
            const auto elapsed = std::chrono::duration_cast<Microseconds>(Clock::now() - response_start_).count();
            max_us = std::max<int64_t>(max_us, elapsed);
        }
        waiting = false;
    }

    void disconnect() {
        exited = true;
        if (waiting) finish();
    }

    void start_reply_window() {
        sending_ = false;
        response_start_ = Clock::now();
        deadline = response_start_ + budget_;
    }

    void send_frame() {
        if (write_.pending) {
            DWORD count = 0;
            if (!GetOverlappedResult(input_.get(), &write_.operation, &count, FALSE)) {
                if (GetLastError() == ERROR_IO_INCOMPLETE) return;
                write_.pending = false;
                disconnect();
                return;
            }
            write_.pending = false;
            if (count != writing_.size()) {
                disconnect();
                return;
            }
            if (writing_step_ == step_) {
                start_reply_window();
                return;
            }
        }

        // An older in-flight write is allowed to finish before replacing its storage.
        // A bot with a full stdin pipe still accrues misses instead of blocking its opponent.
        if (!discard_early_replies()) return;
        writing_ = std::move(frame_);
        writing_step_ = step_;
        DWORD count = 0;
        if (WriteFile(input_.get(), writing_.data(), static_cast<DWORD>(writing_.size()), &count, write_.begin())) {
            if (count == writing_.size()) start_reply_window();
            else disconnect();
        } else if (GetLastError() == ERROR_IO_PENDING) {
            write_.pending = true;
        } else {
            disconnect();
        }
    }

    void consume_reply_bytes(bool accept_current) {
        for (; cursor_ < available_; ++cursor_) {
            const char byte = reply_bytes_[cursor_];
            if (byte == '\n') {
                if (accept_current && waiting && !overlong_ && Clock::now() < deadline &&
                    io::parse_action(line_, step_, action,core_actions_)) {
                    finish();
                }
                line_.clear();
                overlong_ = false;
            } else if (line_.size() < 128) {
                line_.push_back(byte);
            } else {
                overlong_ = true;
            }
        }
    }

    bool discard_early_replies() {
        // Any complete reply already queued before this observation is unsolicited.
        if (read_.pending) {
            CancelIoEx(output_.get(), &read_.operation);
            available_ = 0;
            if (!GetOverlappedResult(output_.get(), &read_.operation, &available_, TRUE) &&
                GetLastError() != ERROR_OPERATION_ABORTED) {
                read_.pending = false;
                disconnect();
                return false;
            }
            read_.pending = false;
            cursor_ = 0;
        }
        consume_reply_bytes(false);
        DWORD queued = 0;
        if (!PeekNamedPipe(output_.get(), nullptr, 0, nullptr, &queued, nullptr)) {
            disconnect();
            return false;
        }
        while (queued) {
            const DWORD chunk = std::min<DWORD>(queued, static_cast<DWORD>(reply_bytes_.size()));
            cursor_ = 0;
            available_ = 0;
            if (!ReadFile(output_.get(), reply_bytes_.data(), chunk, &available_, read_.begin()) &&
                (GetLastError() != ERROR_IO_PENDING ||
                 !GetOverlappedResult(output_.get(), &read_.operation, &available_, TRUE))) {
                disconnect();
                return false;
            }
            if (available_ == 0) break;
            queued -= available_;
            consume_reply_bytes(false);
        }
        if (!line_.empty()) overlong_ = true;
        return true;
    }

    void read_reply() {
        // Keep unsolicited output from occupying the referee past the other seat's deadline.
        for (int chunk = 0; chunk < 4; ++chunk) {
            if (Clock::now() >= deadline) return;
            if (read_.pending) {
                if (!GetOverlappedResult(output_.get(), &read_.operation, &available_, FALSE)) {
                    if (GetLastError() == ERROR_IO_INCOMPLETE) return;
                    read_.pending = false;
                    disconnect();
                    return;
                }
                read_.pending = false;
                cursor_ = 0;
            }
            consume_reply_bytes(true);
            if (!waiting) return;
            cursor_ = 0;
            available_ = 0;
            if (!ReadFile(output_.get(), reply_bytes_.data(), static_cast<DWORD>(reply_bytes_.size()),
                          &available_, read_.begin())) {
                if (GetLastError() == ERROR_IO_PENDING) read_.pending = true;
                else disconnect();
                return;
            }
        }
    }

    Handle process_;
    Handle input_;
    Handle output_;
    Transfer read_;
    Transfer write_;
    int step_ = 0;
    int writing_step_ = -1;
    bool sending_ = false;
    bool overlong_ = false;
    DWORD cursor_ = 0;
    DWORD available_ = 0;
    std::array<char, 4096> reply_bytes_{};
    std::string line_;
    std::string frame_;
    std::string writing_;
    Milliseconds budget_{};
    Clock::time_point response_start_{};
};

inline void collect(std::vector<Bot>& bots) {
    std::vector<HANDLE> events;
    events.reserve(bots.size() * 2);
    for (;;) {
        events.clear();
        auto deadline = Clock::time_point::max();
        bool readable = false;
        for (auto& bot : bots) {
            if (!bot.waiting) continue;
            bot.poll();
            if (!bot.waiting) continue;
            bot.wait_events(events);
            deadline = std::min(deadline, bot.deadline);
            readable |= bot.has_ready_read();
        }
        if (deadline == Clock::time_point::max()) break;
        if (readable) continue;
        const auto millis = std::chrono::ceil<Milliseconds>(deadline - Clock::now()).count();
        WaitForMultipleObjects(static_cast<DWORD>(events.size()), events.data(), FALSE, static_cast<DWORD>(std::max<int64_t>(0, millis)));
    }
    for (auto& bot : bots) bot.check_exit();
}

struct Options {
    std::array<std::filesystem::path, 4> executables;
    std::array<std::string, 4> names, kits;
    std::array<std::optional<Vec>, 4> spawns;
    std::array<bool,4> sparring{};
    std::filesystem::path loadouts;
    std::filesystem::path map = "maps/arena_01_deck.txt";
    std::filesystem::path replay;
    uint32_t seed = 1;
    int max_steps = Config{}.max_steps;
    bool fixture = false, m2 = false, seed_spawns = false;
    int count = 2;
};

inline std::string utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const int length = static_cast<int>(text.size());
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (!count) throw system_error("invalid UTF-16 command line text");
    std::string result(count, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, result.data(), count, nullptr, nullptr);
    return result;
}

inline Options arguments(int argc, wchar_t** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view key = argv[i];
        auto next = [&]() -> std::wstring_view {
            if (i + 1 == argc) throw std::runtime_error("missing argument after " + utf8(key));
            ++i;
            return argv[i];
        };
        auto seat_key = [&](std::wstring_view prefix) {
            return key.size() == prefix.size()+1 && key.substr(0, prefix.size()) == prefix &&
                   key.back() >= L'0' && key.back() <= L'3';
        };
        if (seat_key(L"--p")) options.executables[key.back() - L'0'] = next();
        else if (seat_key(L"--name")) options.names[key.back() - L'0'] = utf8(next());
        else if (seat_key(L"--sparring")) options.sparring[key.back() - L'0'] = true;
        else if (seat_key(L"--kit")) options.kits[key.back() - L'0'] = utf8(next());
        else if (key == L"--m2") options.m2 = true;
        else if (key == L"--loadouts") options.loadouts = next();
        else if (key == L"--replay") options.replay = next();
        else if (key == L"--map") options.map = next();
        else if (key == L"--fixture") options.fixture = true;
        else if (key == L"--seed-spawns") options.seed_spawns = true;
        else if (key == L"--seed") {
            if (!io::read_integer(utf8(next()), options.seed)) throw std::runtime_error("invalid seed");
        } else if (key == L"--max-steps") {
            options.max_steps = io::require_integer(utf8(next()), "max-steps");
            if (options.max_steps <= 0 || options.max_steps > Config{}.max_steps) {
                throw std::runtime_error("max-steps outside M1 range");
            }
        } else if (seat_key(L"--spawn")) {
            const int x = io::require_integer(utf8(next()), "spawn x");
            const int y = io::require_integer(utf8(next()), "spawn y");
            options.spawns[key.back() - L'0'] = Vec{x, y};
        } else throw std::runtime_error("unknown option: " + utf8(key));
    }
    if (!options.executables[2].empty() || !options.executables[3].empty()) options.count = 4;
    const bool named_kits = std::any_of(options.kits.begin(), options.kits.end(), [](const auto& s){ return !s.empty(); });
    if (!options.m2 && (options.count == 4 || named_kits || !options.loadouts.empty() ||
                        std::any_of(options.sparring.begin(),options.sparring.end(),[](bool b){return b;})))
        throw std::runtime_error("four seats and custom loadouts require --m2");
    if (options.m2 && options.fixture) throw std::runtime_error("--fixture selects the fixed M1 duel");
    if (named_kits && !options.loadouts.empty()) throw std::runtime_error("choose --loadouts or --kitN");
    for (int seat = 0; seat < 4; ++seat) {
        if (seat >= options.count) {
            if (!options.names[seat].empty() || !options.kits[seat].empty() || options.spawns[seat] || options.sparring[seat])
                throw std::runtime_error("option supplied for an unused seat");
            continue;
        }
        if (options.executables[seat].empty()) throw std::runtime_error("missing --p"+std::to_string(seat));
        auto& name = options.names[seat];
        if (name.empty()) name = options.executables[seat].stem().u8string();
        if (name.empty() || name.front() == ' ' || name.back() == ' ' ||
            name.find_first_of("\t\r\n\v\f") != std::string::npos) {
            throw std::runtime_error("invalid display name for seat " + std::to_string(seat));
        }
    }
    return options;
}

template<size_t N, class Engine>
int play(const Options& options, const Map& map, const Config& config, Engine& world,
         const std::string& loadouts) {
    const Handle job = make_job();
    std::vector<Bot> bots(options.count);
    std::vector<int> max_ap;
    for (int seat = 0; seat < options.count; ++seat) {
        max_ap.push_back(world.now().units[seat].ap);
        const auto suffix = L".p" + std::to_wstring(seat) + L".err";
        const auto err_path = options.replay.empty() ? std::filesystem::path(L"NUL")
            : std::filesystem::path(options.replay.native() + suffix);
        bots[seat].spawn(options.executables[seat], err_path, job.get());
    }

    std::ofstream replay;
    if (!options.replay.empty()) {
        replay.exceptions(std::ios::failbit | std::ios::badbit);
        replay.imbue(std::locale::classic());
        replay.open(options.replay, std::ios::binary);
        const std::vector<std::string> names(options.names.begin(), options.names.begin()+options.count);
        io::write_replay_header(replay, map, config, options.seed, names, max_ap,
                                options.m2 ? "overclock-m2" : "overclock-m1", loadouts);
        io::write_replay_frame(replay, world.now());
    }

    while (!world.done) {
        const int step = world.now().t;
        std::array<std::string, N> observations;
        for (int seat = 0; seat < options.count; ++seat) {
            if (!world.now().units[seat].alive) continue;
            if (step == 0) observations[seat] = io::bot_header(map, config, seat, options.count, loadouts);
            observations[seat] += io::observe(world, seat);
        }
        for (int seat = 0; seat < options.count; ++seat) {
            if (!observations[seat].empty()) bots[seat].request(step, std::move(observations[seat]),options.m2);
        }
        collect(bots);
        std::array<Action, N> commands{};
        std::array<bool, N> forfeits{};
        for (int seat = 0; seat < options.count; ++seat) {
            commands[seat] = bots[seat].action;
            forfeits[seat] = world.now().units[seat].alive && bots[seat].forfeited();
        }
        world.advance(commands, forfeits);
        if (replay.is_open()) io::write_replay_frame(replay, world.now());
    }

    const auto& final = world.now();
    if (replay.is_open()) {
        replay << "END " << final.t << ' ' << world.winner << ' ' << world.reason << '\n';
        replay.close();
    }
    std::cout << std::boolalpha << "RESULT {\"winner\":" << world.winner << ",\"steps\":" << final.t
              << ",\"reason\":\"" << world.reason << '"';
    auto field = [&](const char* key, auto value) {
        std::cout << ",\"" << key << "\":[";
        for (int seat=0; seat<options.count; ++seat) std::cout << (seat ? "," : "") << value(seat);
        std::cout << ']';
    };
    field("ap", [&](int i){ return final.units[i].ap; });
    field("timeouts", [&](int i){ return bots[i].timeouts; });
    field("exited", [&](int i){ return bots[i].exited; });
    field("max_us", [&](int i){ return bots[i].max_us; });
    if constexpr (N==4) {
        field("out_at", [&](int i){ return world.out_at(i); });
        field("kills", [&](int i){ return world.kills(i); });
        if (options.count==4) field("ffa_score_twice", [&](int i){ return world.ffa_score_twice(i); });
    }
    std::cout << "}\n";
    return 0;
}

inline std::vector<m2::Loadout> read_kits(const Options& options) {
    std::vector<m2::Loadout> kits;
    std::ifstream file;
    if (!options.loadouts.empty()) {
        file.open(options.loadouts);
        if (!file) throw std::runtime_error("cannot open loadouts: " + options.loadouts.u8string());
    }
    std::string line;
    for (int seat=0; seat<options.count; ++seat) {
        if (!file.is_open()) {
            const auto& id = options.kits[seat];
            kits.push_back(m2::preset(id.empty() ? (options.sparring[seat] ? "sparring" : "starter") : id));
        } else {
            if (!std::getline(file, line)) throw std::runtime_error("missing LOADOUT record");
            kits.push_back(m2::parse_loadout(line, seat));
        }
        const auto& kit=kits.back();
        bool f=kit.frame==m2::Frame::STD_FRAME, b=kit.booster==m2::Booster::STD_BOOSTER,
             c=kit.chip==m2::Chip::BALANCED_CHIP;
        if (options.sparring[seat] ? !(f && b && c) : (f || b || c))
            throw std::runtime_error("seat "+std::to_string(seat)+": balanced hardware requires a designated sparring seat and all three balanced parts");
    }
    if (file.is_open() && std::getline(file, line)) throw std::runtime_error("extra LOADOUT record");
    return kits;
}

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

inline std::vector<Vec> sample_symmetric_spawns(const Map& map, int count, uint32_t seed,
                                                const std::vector<Vec>& fallback) {
    if (seed == 1) return fallback;
    const int rows = static_cast<int>(map.grid.size());
    const int cols = static_cast<int>(map.grid.front().size());
    const int cell = map.cell;
    const int W = cols * cell;
    const int H = rows * cell;
    const int safe_r = 700;

    auto is_safe = [&](Vec p) -> bool {
        if (p.x - safe_r < 0 || p.x + safe_r >= W || p.y - safe_r < 0 || p.y + safe_r >= H) return false;
        const int ccx = p.x / cell, ccy = p.y / cell;
        if (map.grid[ccy][ccx] != '.') return false;
        if (map.waves[ccy][ccx] == '0') return false;
        const int x0 = (p.x - safe_r) / cell, x1 = (p.x + safe_r) / cell;
        const int y0 = (p.y - safe_r) / cell, y1 = (p.y + safe_r) / cell;
        for (int cy = y0; cy <= y1; ++cy) {
            for (int cx = x0; cx <= x1; ++cx) {
                const char ch = map.grid[cy][cx];
                if (ch == '#' || ch == '~') return false;
            }
        }
        return true;
    };

    std::vector<std::vector<Vec>> candidates;
    if (count == 2) {
        const int64_t min_dist2 = 8000LL * 8000LL;
        for (int cy = 0; cy < rows; ++cy) {
            for (int cx = 0; cx < cols / 2; ++cx) {
                const Vec p0{cx * cell + cell / 2, cy * cell + cell / 2};
                const Vec p1{W - p0.x, H - p0.y};
                const int64_t dx = p1.x - p0.x, dy = p1.y - p0.y;
                if (dx * dx + dy * dy < min_dist2) continue;
                if (is_safe(p0) && is_safe(p1)) candidates.push_back({p0, p1});
            }
        }
    } else if (count == 4) {
        for (int cy = 0; cy < rows / 2; ++cy) {
            for (int cx = 0; cx < cols / 2; ++cx) {
                const Vec p0{cx * cell + cell / 2, cy * cell + cell / 2};
                const Vec p1{W - p0.x, p0.y};
                const Vec p2{W - p0.x, H - p0.y};
                const Vec p3{p0.x, H - p0.y};
                if (p1.x - p0.x < 6000 || p3.y - p0.y < 5000) continue;
                if (is_safe(p0) && is_safe(p1) && is_safe(p2) && is_safe(p3)) {
                    candidates.push_back({p0, p1, p2, p3});
                }
            }
        }
    }
    if (candidates.empty()) return fallback;
    const uint64_t h = splitmix64(uint64_t(seed) * 0x517cc1b727220a95ULL ^ uint64_t(count) * 0x9e3779b9ULL);
    return candidates[static_cast<size_t>(h % candidates.size())];
}

inline int run(const Options& options) {
    auto map = io::load_map(options.map);
    const bool ffa = options.count == 4;
    if (!(map.modes & (ffa ? 2u : 1u))) throw std::runtime_error("map does not support this mode");
    if (options.fixture) map.spawn = {Vec{1000, 4000}, Vec{4400, 4000}};
    auto spawns = ffa ? map.ffa_spawn : std::vector<Vec>(map.spawn.begin(), map.spawn.end());
    if (options.seed_spawns && !options.fixture) {
        spawns = sample_symmetric_spawns(map, options.count, options.seed, spawns);
    }
    for (int seat=0; seat<options.count; ++seat) {
        if (options.spawns[seat]) spawns[seat] = *options.spawns[seat];
    }
    io::check_spawns(map, spawns);
    Config config=options.m2 ? m2::match_config() : Config{};
    config.max_steps = options.max_steps;
    // --fixture reproduces the published M1 reference duel from the protocol spec.
    if (options.fixture) config.direct_num = 24;
    if (options.m2) {
        auto kits = read_kits(options);
        std::string records;
        for (int seat=0; seat<options.count; ++seat) records += m2::loadout_line(kits[seat], seat) + '\n';
        m2::World world(map, kits, spawns, config);
        return play<4>(options, map, config, world, records);
    }
    std::copy(spawns.begin(), spawns.end(), map.spawn.begin());
    World world(map, config);
    return play<2>(options, map, config, world, io::fixed_loadouts());
}

inline int main() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        std::cerr << system_error("cannot read command line").what() << '\n';
        return 2;
    }
    struct CommandLine {
        wchar_t** argv;
        ~CommandLine() { LocalFree(argv); }
    } command_line{argv};

    if (argc == 1 || (argc == 2 && std::wstring_view(argv[1]) == L"--help")) {
        std::cout << "arena.exe --p0 BOT --p1 BOT [--seed N] [--seed-spawns] [--replay PATH] [--map PATH]\n"
                     "          [--max-steps N] [--fixture] [--spawn0 X Y] [--spawn1 X Y]\n"
                     "          [--name0 NAME] [--name1 NAME]\n"
                     "M2: --m2 --p0 BOT --p1 BOT [--p2 BOT --p3 BOT] [--loadouts FILE | --kit0 ID ...]\n"
                     "    Use --sparringN (N=seat) for the official balanced sparring hardware.\n"
                     "    Presets: starter, pile, ricochet, breach, gravity, missile_well, rail, trail. Default: starter.\n"
                     "Add --legacy to run ARENA-REPLAY 1 bots.\n";
        return argc == 1 ? 2 : 0;
    }
    try {
        return run(arguments(argc, argv));
    } catch (const std::exception& error) {
        std::cerr << "arena: " << error.what() << '\n';
        return 2;
    }
}

}  // namespace m1::referee
