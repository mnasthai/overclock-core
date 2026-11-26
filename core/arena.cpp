// arena.exe —— 决斗场裁判：起两个 bot 子进程、跑一局、写回放。
//   arena.exe --p0 bot0.exe --p1 bot1.exe --seed 1 --replay replays/g1.txt [--max-steps 600]
// 输出一行 RESULT ... 给跑批脚本解析。
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

#include "../core/engine.hpp"
#include "m1_referee.hpp"

using namespace arena;

// ---------------- 子进程 + 管道 ----------------
struct BotProc {
    HANDLE hIn = INVALID_HANDLE_VALUE;    // 我们写（孩子的 stdin）
    HANDLE hOut = INVALID_HANDLE_VALUE;   // 我们读（孩子的 stdout）
    PROCESS_INFORMATION pi{};
    std::string name;
    long long time_sum_us = 0, time_max_us = 0;
    int timeouts = 0;
    bool dead = false;
    std::string err;                      // 崩溃/超时说明
};

static HANDLE g_job = nullptr;

static bool spawn_bot(const std::string& exe, BotProc& bp, const std::string& errpath) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE cInR = nullptr, cInW = nullptr, cOutR = nullptr, cOutW = nullptr;
    if (!CreatePipe(&cInR, &cInW, &sa, 0)) return false;
    if (!CreatePipe(&cOutR, &cOutW, &sa, 0)) return false;
    SetHandleInformation(cInW, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(cOutR, HANDLE_FLAG_INHERIT, 0);

    HANDLE hErr = CreateFileA(errpath.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                              &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = cInR;
    si.hStdOutput = cOutW;
    si.hStdError = (hErr != INVALID_HANDLE_VALUE) ? hErr : GetStdHandle(STD_ERROR_HANDLE);

    std::string cmd = "\"" + exe + "\"";
    std::vector<char> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    BOOL ok = CreateProcessA(nullptr, buf.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &bp.pi);
    CloseHandle(cInR);
    CloseHandle(cOutW);
    if (hErr != INVALID_HANDLE_VALUE) CloseHandle(hErr);
    if (!ok) {
        CloseHandle(cInW);
        CloseHandle(cOutR);
        return false;
    }
    bp.hIn = cInW;
    bp.hOut = cOutR;
    if (g_job) AssignProcessToJobObject(g_job, bp.pi.hProcess);
    return true;
}

static void kill_bot(BotProc& bp) {
    if (bp.pi.hProcess) {
        TerminateProcess(bp.pi.hProcess, 0);
        CloseHandle(bp.pi.hProcess);
        CloseHandle(bp.pi.hThread);
        bp.pi.hProcess = nullptr;
        bp.pi.hThread = nullptr;
    }
    if (bp.hIn != INVALID_HANDLE_VALUE) { CloseHandle(bp.hIn); bp.hIn = INVALID_HANDLE_VALUE; }
    if (bp.hOut != INVALID_HANDLE_VALUE) { CloseHandle(bp.hOut); bp.hOut = INVALID_HANDLE_VALUE; }
}

// 写一行并刷新（管道无缓冲）
static bool send_line(BotProc& bp, const std::string& line) {
    if (bp.dead) return false;
    std::string s = line + "\n";
    DWORD wrote = 0;
    if (!WriteFile(bp.hIn, s.data(), (DWORD)s.size(), &wrote, nullptr) || wrote != s.size()) {
        bp.dead = true;
        bp.err = "写入失败（进程可能已退出）";
        return false;
    }
    return true;
}

// 读一行，带超时（用 PeekNamedPipe 轮询；超时返回 false）
static bool read_line(BotProc& bp, std::string& out, int timeout_ms, long long& elapsed_us) {
    out.clear();
    if (bp.dead) return false;
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    DWORD deadline = GetTickCount() + (DWORD)timeout_ms;
    char ch;
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(bp.hOut, nullptr, 0, nullptr, &avail, nullptr)) {
            bp.dead = true; bp.err = "管道断开"; return false;
        }
        if (avail > 0) {
            DWORD got = 0;
            if (!ReadFile(bp.hOut, &ch, 1, &got, nullptr) || got != 1) {
                bp.dead = true; bp.err = "管道断开"; return false;
            }
            if (ch == '\n') {
                QueryPerformanceCounter(&b);
                elapsed_us = (b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart;
                if (!out.empty() && out.back() == '\r') out.pop_back();
                return true;
            }
            if (out.size() < 4096) out.push_back(ch);
            continue;
        }
        if (GetTickCount() > deadline) {
            QueryPerformanceCounter(&b);
            elapsed_us = (b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart;
            out.clear();
            return false;
        }
        Sleep(0);
    }
}

// ---------------- 动作解析 ----------------
static Action parse_action(const std::string& s) {
    Action a;
    if (s.empty()) return a;
    char cmd = s[0];
    long long rx = 0, ry = 0;
    if (cmd == 'N' || cmd == 'n') return a;
    if (cmd == 'M' || cmd == 'm') a.kind = ACT_MOVE;
    else if (cmd == 'A' || cmd == 'a') a.kind = ACT_ATTACK;
    else if (cmd == 'D' || cmd == 'd') a.kind = ACT_DASH;
    else return a;              // 不认识的动作 = 不动
    if (sscanf_s(s.c_str() + 1, "%lld %lld", &rx, &ry) < 2) return a;
    // 方向只取角度：先限幅防止溢出，再归一化（不按分量截断，否则大向量会被掰弯）
    if (rx < -1000000) rx = -1000000;
    if (rx > 1000000) rx = 1000000;
    if (ry < -1000000) ry = -1000000;
    if (ry > 1000000) ry = 1000000;
    int dx = (int)rx, dy = (int)ry;
    World::normalize(dx, dy);
    a.dx = dx; a.dy = dy;
    return a;
}

// ---------------- 观测 ----------------
static std::string observe(const World& w, int me) {
    char buf[512];
    const Player& a = w.p[0];
    const Player& b = w.p[1];
    int opp = 1 - me;
    const Player& s = w.p[me];
    const Player& o = w.p[opp];
    (void)a; (void)b;
    snprintf(buf, sizeof(buf), "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d",
             w.t, me, s.x, s.y, s.hp, s.mode, o.x, o.y, o.hp, o.mode,
             w.zx0, w.zy0, w.zx1, w.zy1, s.ph, o.ph);
    return buf;
}

// ---------------- 回放 ----------------
static void write_header(FILE* f, const Config& c, uint32_t seed, const std::string& n0, const std::string& n1) {
    fprintf(f, "ARENA-REPLAY 1\n");
    fprintf(f, "ENGINE arena-v1\n");
    fprintf(f, "CFG W=%d H=%d BODY_R=%d SPEED=%d MAX_STEPS=%d HP=%d "
               "ATK_PRE=%d ATK_HIT=%d ATK_POST=%d ATK_CD=%d ATK_REACH=%d ATK_COS=%d KB=%d "
               "DASH_PRE=%d DASH_T=%d DASH_POST=%d DASH_CD=%d DASH_SPEED=%d "
               "SHRINK_START=%d SHRINK_EVERY=%d SHRINK_AMT=%d ZONE_MIN_W=%d ZONE_MIN_H=%d\n",
            c.W, c.H, c.BODY_R, c.SPEED, c.MAX_STEPS, c.HP,
            c.ATK_PRE, c.ATK_HIT, c.ATK_POST, c.ATK_CD, c.ATK_REACH, c.ATK_COS, c.KB,
            c.DASH_PRE, c.DASH_T, c.DASH_POST, c.DASH_CD, c.DASH_SPEED,
            c.SHRINK_START, c.SHRINK_EVERY, c.SHRINK_AMT, c.ZONE_MIN_W, c.ZONE_MIN_H);
    fprintf(f, "SEED %u\n", seed);
    fprintf(f, "MODE duel\n");
    fprintf(f, "PLAYER 0 %s\n", n0.c_str());
    fprintf(f, "PLAYER 1 %s\n", n1.c_str());
    fprintf(f, "STEPS\n");
}

static void write_state(FILE* f, const World& w) {
    const Player& a = w.p[0];
    const Player& b = w.p[1];
    fprintf(f, "S %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n",
            w.t, a.x, a.y, a.hp, a.mode, a.ph, b.x, b.y, b.hp, b.mode, b.ph,
            w.zx0, w.zy0, w.zx1, w.zy1);
}

static int legacy_main(int argc, char** argv) {
    std::string p0, p1, replay;
    uint32_t seed = 1;
    int max_steps = 0;
    for (int i = 1; i < argc; i++) {
        std::string k = argv[i];
        auto next = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : std::string(); };
        if (k == "--p0") p0 = next();
        else if (k == "--p1") p1 = next();
        else if (k == "--seed") seed = (uint32_t)atoi(next().c_str());
        else if (k == "--replay") replay = next();
        else if (k == "--max-steps") max_steps = atoi(next().c_str());
    }
    if (p0.empty() || p1.empty()) {
        fprintf(stderr, "用法: arena.exe --p0 bot0.exe --p1 bot1.exe --seed 1 --replay out.txt\n");
        return 2;
    }

    World w;
    if (max_steps > 0) w.c.MAX_STEPS = max_steps;
    w.init(seed);

    // Job Object：进程退出时全部杀掉；单进程内存上限 1 GB
    g_job = CreateJobObjectA(nullptr, nullptr);
    if (g_job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        li.ProcessMemoryLimit = (SIZE_T)1 << 30;
        li.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof(li));
    }

    BotProc bots[2];
    bots[0].name = "p0"; bots[1].name = "p1";
    std::string base = replay.empty() ? std::string("replay") : replay;
    if (!spawn_bot(p0, bots[0], base + ".p0.err") || !spawn_bot(p1, bots[1], base + ".p1.err")) {
        fprintf(stderr, "起不来 bot 进程\n");
        return 3;
    }

    FILE* rf = nullptr;
    if (!replay.empty()) {
        fopen_s(&rf, replay.c_str(), "wb");
        if (rf) write_header(rf, w.c, seed, p0, p1);
    }

    const int STEP_TIMEOUT_MS = 100;      // 单步预算（正式 10ms，跑批时留余量）
    const int FIRST_TIMEOUT_MS = 3000;    // 第 0 步含进程启动，给宽一点
    const int MAX_TIMEOUTS = 20;
    int step_timeouts[2] = {0, 0};
    size_t ev_written = 0;
    int exit_code = 0;

    for (;;) {
        if (w.over) break;

        // 观测 → 动作
        Action acts[2];
        for (int i = 0; i < 2; i++) {
            BotProc& b = bots[i];
            if (b.dead) { acts[i] = Action(); continue; }
            if (!send_line(b, observe(w, i))) { acts[i] = Action(); continue; }
        }
        for (int i = 0; i < 2; i++) {
            BotProc& b = bots[i];
            if (b.dead) continue;
            std::string line;
            long long us = 0;
            int budget = (w.t == 0) ? FIRST_TIMEOUT_MS : STEP_TIMEOUT_MS;
            if (!read_line(b, line, budget, us)) {
                if (!b.dead) {
                    step_timeouts[i]++;
                    if (w.t > 0) {
                        b.time_sum_us += us;
                        if (us > b.time_max_us) b.time_max_us = us;
                    }
                    if (step_timeouts[i] >= MAX_TIMEOUTS) {
                        b.dead = true;
                        b.err = "累计超时 20 次";
                    }
                }
                acts[i] = Action();
                continue;
            }
            if (w.t > 0) {                 // 第 0 步含启动开销，不计入用时统计
                b.time_sum_us += us;
                if (us > b.time_max_us) b.time_max_us = us;
            }
            acts[i] = parse_action(line);
        }

        // 一方进程已经挂了：直接判它输
        if (bots[0].dead || bots[1].dead) {
            w.over = true;
            w.over_t = w.t;
            if (bots[0].dead && bots[1].dead) w.winner = -1;
            else if (bots[0].dead) w.winner = 1;
            else w.winner = 0;
            break;
        }

        w.step(acts);

        if (rf) {
            write_state(rf, w);
            for (; ev_written < w.ev.size(); ev_written++) {
                const Event& e = w.ev[ev_written];
                fprintf(rf, "E %d %d %d %d %d %d\n", e.t, e.type, e.a, e.b, e.x, e.y);
            }
        }

        if (w.t > w.c.MAX_STEPS + 1) break;   // 保险
    }

    if (rf) {
        int steps = w.over_t + 1;
        const char* why = "";
        if (!w.p[0].alive || !w.p[1].alive) why = "ko";
        else why = "time";
        fprintf(rf, "END %d %d %s\n", steps, w.winner, why);
        fprintf(rf, "RESULT %d %d %d %d %d\n", w.p[0].hits, w.p[1].hits, w.p[0].kills, w.p[1].kills, step_timeouts[0] + step_timeouts[1]);
        fclose(rf);
    }

    // 给跑批脚本的一行结果
    printf("RESULT winner=%d steps=%d p0_hits=%d p1_hits=%d "
           "p0_max_us=%lld p1_max_us=%lld p0_to=%d p1_to=%d "
           "p0_err=\"%s\" p1_err=\"%s\"\n",
           w.winner, w.over_t + 1,
           w.p[0].hits, w.p[1].hits,
           bots[0].time_max_us, bots[1].time_max_us,
           step_timeouts[0], step_timeouts[1],
           bots[0].err.c_str(), bots[1].err.c_str());

    kill_bot(bots[0]);
    kill_bot(bots[1]);
    if (g_job) CloseHandle(g_job);
    return exit_code;
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--legacy") == 0) return legacy_main(argc, argv);
    }
    return m1::referee::main();
}
