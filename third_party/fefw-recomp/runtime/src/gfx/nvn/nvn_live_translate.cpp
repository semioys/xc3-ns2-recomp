// SPDX-License-Identifier: GPL-3.0-or-later
// [nvn] live_translate (NXRT_NVN_LIVE_TRANSLATE, default true): translating shader blocks the cache lacks while the game runs.
//
// About 11% of XC3's shaders exist in no file: the game builds them at run time. Before this, such a block was only written into
// [nvn] dump_missing and translated by the launcher after the game exited (launcher play.rs fill_missing_shaders), so every draw of its
// program was skipped for the rest of the session (the program stays unlinked: api_program.cpp). Here the block is copied when
// ShaderCache::load finds no .spv, and one background thread runs the same translator the launcher uses (spirv_harness --batch, with
// spirv-val) on the blocks queued so far, below normal priority and without a window. Its output goes into the cache the way the launcher's
// fill puts it there (<hash>.spv and a results.tsv line: ShaderCache::install), so it is kept for the next run as well, and the listener
// (api_program.cpp) links the programs that were waiting for it. The render thread never waits for any of this: until the program is
// linked its draws are skipped exactly as before. A block the translator rejects is not tried again in the same run.
//
// The translator: [nvn] live_translate_harness (NXRT_NVN_LIVE_TRANSLATE_HARNESS), else app\tools\spirv_harness\spirv_harness.exe or
// tools\spirv_harness\spirv_harness.exe beside the executable (the package layout); spirv-val from ..\spirv-val\ beside it, as the launcher
// passes it. Work folder: live_translate\ beside the cache folder (emptied for every batch).
// Logged: `live_translate: ...` once at the first request (the translator, or why it is off) and a counter line after every batch.
#include "nvn_shaders.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <nxrt/config.h>
#include <nxrt/log.h>

namespace nxrt::nvn::be {
namespace {
namespace fs = std::filesystem;

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Job {
    std::string hash;
    std::string code, control;   // copies: the game may reuse its memory while the job waits
    std::string row;             // manifest.tsv row
    double queued_ms = 0;
};

// Leaked on purpose: the thread is never joined, and the process may end while it waits for the translator.
struct State {
    std::mutex mu;
    std::condition_variable cv;
    std::deque<Job> queue;
    std::unordered_set<std::string> seen;   // requested this run (queued, translated or rejected)
    bool started = false;
    size_t (*listener)(const std::vector<std::string>&) = nullptr;
    // counters for the log line (translator thread only)
    uint64_t requested = 0, installed = 0, rejected = 0, linked = 0, batches = 0;
    double harness_ms = 0, worst_wait_ms = 0;
};
State& st() {
    static State* s = new State();
    return *s;
}

fs::path utf8_path(const std::string& s) { return fs::path(reinterpret_cast<const char8_t*>(s.c_str())); }

fs::path exe_dir() {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return fs::path(buf).parent_path();
}

struct Tool {
    bool on = false;
    fs::path harness, spirv_val, work;
};

const Tool& tool() {
    static const Tool t = [] {
        Tool t;
        if (!nxrt::config_get_bool("nvn", "live_translate", true)) {
            NXLOG_I("nvn", "live_translate: off ([nvn] live_translate = 0): shaders the cache lacks stay missing until the launcher translates them after the game exits");
            return t;
        }
        std::error_code ec;
        const std::string configured = nxrt::config_get_str("nvn", "live_translate_harness", "");
        std::vector<fs::path> cand;
        if (!configured.empty()) cand.push_back(utf8_path(configured));
        else if (fs::path e = exe_dir(); !e.empty()) {
            cand.push_back(e / "app" / "tools" / "spirv_harness" / "spirv_harness.exe");
            cand.push_back(e / "tools" / "spirv_harness" / "spirv_harness.exe");
        }
        for (const fs::path& c : cand)
            if (fs::is_regular_file(c, ec)) {
                t.harness = c;
                break;
            }
        const std::string cache = shader_cache().dir();
        if (t.harness.empty() || cache.empty()) {
            NXLOG_W("nvn", "live_translate: off: %s; shaders the cache lacks stay missing until the launcher translates them after the game exits",
                    cache.empty() ? "no shader cache" : "no spirv_harness.exe (set [nvn] live_translate_harness)");
            return t;
        }
        const fs::path val = t.harness.parent_path().parent_path() / "spirv-val" / "spirv-val.exe";
        if (fs::is_regular_file(val, ec)) t.spirv_val = val;
        t.work = utf8_path(cache).parent_path() / "live_translate";
        t.on = true;
        NXLOG_I("nvn", "live_translate: on: shaders the cache lacks are translated in the background by %s%s and kept in %s",
                t.harness.string().c_str(), t.spirv_val.empty() ? " (no spirv-val beside it: unvalidated)" : " (validated by spirv-val)", cache.c_str());
        return t;
    }();
    return t;
}

std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> out;
    size_t i = 0;
    for (;;) {
        const size_t t = line.find('\t', i);
        out.push_back(line.substr(i, t == std::string::npos ? std::string::npos : t - i));
        if (t == std::string::npos) return out;
        i = t + 1;
    }
}

bool write_file(const fs::path& p, const std::string& bytes) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(f);
}

bool read_all(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

// Runs the translator on `in` (a corpus folder), output in `out`; its own console output goes to `log`. Exit code, or -1.
int run_harness(const Tool& t, const fs::path& in, const fs::path& out, const fs::path& log, size_t jobs) {
    std::wstring cmd = L"\"" + t.harness.wstring() + L"\" --batch \"" + in.wstring() + L"\" --out \"" + out.wstring() + L"\" --jobs " +
                       std::to_wstring(std::clamp<size_t>(jobs, 1, 4));
    if (!t.spirv_val.empty()) cmd += L" --spirv-val \"" + t.spirv_val.wstring() + L"\"";
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE lf = CreateFileW(log.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    if (lf != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = lf;
        si.hStdError = lf;
    }
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> line(cmd.begin(), cmd.end());
    line.push_back(0);
    const BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, lf != INVALID_HANDLE_VALUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                                   nullptr, t.harness.parent_path().wstring().c_str(), &si, &pi);
    if (lf != INVALID_HANDLE_VALUE) CloseHandle(lf);
    if (!ok) {
        NXLOG_W("nvn", "live_translate: cannot start %s (error %lu)", t.harness.string().c_str(), static_cast<unsigned long>(GetLastError()));
        return -1;
    }
    CloseHandle(pi.hThread);
    DWORD code = static_cast<DWORD>(-1);
    if (WaitForSingleObject(pi.hProcess, 120000) != WAIT_OBJECT_0) {   // a hung translator must not keep the thread forever
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 5000);
        NXLOG_W("nvn", "live_translate: the translator took over 120 s and was stopped");
    } else {
        GetExitCodeProcess(pi.hProcess, &code);
    }
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

// One translator run over `jobs`; installs what came out. Translator thread.
void run_batch(const Tool& t, std::vector<Job>& jobs) {
    State& s = st();
    const double t0 = now_ms();
    std::error_code ec;
    const fs::path in = t.work / "in", out = t.work / "out";
    fs::remove_all(t.work, ec);
    fs::create_directories(in, ec);
    fs::create_directories(out, ec);
    std::string manifest = kBlockManifestHeader;
    bool written = true;
    for (const Job& j : jobs) {
        written = written && write_file(in / ("code_" + j.hash + ".bin"), j.code) && write_file(in / ("ctrl_" + j.hash + ".bin"), j.control);
        manifest += j.row;
    }
    written = written && write_file(in / "manifest.tsv", manifest);
    const double h0 = now_ms();
    const int rc = written ? run_harness(t, in, out, t.work / "harness.log", jobs.size()) : -1;
    const double h1 = now_ms();
    if (!written) NXLOG_W("nvn", "live_translate: cannot write the blocks into %s", in.string().c_str());

    // The harness's results.tsv, mapped onto the cache's columns by name (the same translator writes both, so normally 1:1).
    std::unordered_map<std::string, std::vector<std::string>> rows;   // hash -> cells in the cache's column order
    std::string text;
    if (rc == 0 && read_all(out / "results.tsv", text)) {
        const std::vector<std::string> mine = split_tabs(shader_cache().results_header());
        std::vector<std::string> head;
        size_t pos = 0;
        int status_col = -1;
        while (pos < text.size()) {
            size_t nl = text.find('\n', pos);
            if (nl == std::string::npos) nl = text.size();
            std::string line = text.substr(pos, nl - pos);
            pos = nl + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            std::vector<std::string> cells = split_tabs(line);
            if (head.empty()) {
                head = std::move(cells);
                for (size_t i = 0; i < head.size(); ++i)
                    if (head[i] == "status") status_col = static_cast<int>(i);
                continue;
            }
            if (status_col >= 0 && (static_cast<size_t>(status_col) >= cells.size() || cells[status_col] != "ok")) continue;
            std::vector<std::string> mapped(mine.size());
            for (size_t c = 0; c < mine.size(); ++c)
                for (size_t i = 0; i < head.size() && i < cells.size(); ++i)
                    if (head[i] == mine[c]) {
                        mapped[c] = cells[i];
                        break;
                    }
            if (!mapped.empty() && !mapped[0].empty()) rows[mapped[0]] = std::move(mapped);
        }
    }
    std::vector<std::string> installed;
    std::string rejected_list;
    double worst = 0;
    for (const Job& j : jobs) {
        auto r = rows.find(j.hash);
        std::string spv;
        bool ok = r != rows.end() && read_all(out / (j.hash + ".spv"), spv) && !spv.empty() && spv.size() % 4 == 0;
        if (ok) {
            std::string row;
            for (size_t c = 0; c < r->second.size(); ++c) row += (c ? "\t" : "") + r->second[c];
            ok = shader_cache().install(j.hash, spv, row);
        }
        if (ok) {
            installed.push_back(j.hash);
            worst = std::max(worst, now_ms() - j.queued_ms);
        } else {
            rejected_list += (rejected_list.empty() ? "" : ",") + j.hash;
        }
    }
    size_t (*listener)(const std::vector<std::string>&) = nullptr;
    uint64_t requested_snapshot = 0;
    {
        std::lock_guard lk(s.mu);
        listener = s.listener;
        requested_snapshot = s.requested;
    }
    const size_t linked = (!installed.empty() && listener) ? listener(installed) : 0;
    s.batches++;
    s.installed += installed.size();
    s.rejected += jobs.size() - installed.size();
    s.linked += linked;
    s.harness_ms += h1 - h0;
    s.worst_wait_ms = std::max(s.worst_wait_ms, worst);
    NXLOG_I("nvn", "live_translate: %zu block%s in %.0f ms (translator %.0f ms, exit %d): %zu installed, %zu rejected%s%s, %zu programs linked; "
                   "this run: %llu requested, %llu installed, %llu rejected, %llu programs linked, %llu batches, translator %.0f ms, worst miss-to-installed %.0f ms",
            jobs.size(), jobs.size() == 1 ? "" : "s", now_ms() - t0, h1 - h0, rc, installed.size(), jobs.size() - installed.size(),
            rejected_list.empty() ? "" : " ", rejected_list.c_str(), linked, static_cast<unsigned long long>(requested_snapshot),
            static_cast<unsigned long long>(s.installed), static_cast<unsigned long long>(s.rejected), static_cast<unsigned long long>(s.linked),
            static_cast<unsigned long long>(s.batches), s.harness_ms, s.worst_wait_ms);
    fs::remove_all(t.work, ec);
}

void worker() {
    log_set_thread_name("nvn-live-xlate");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    const Tool& t = tool();
    State& s = st();
    for (;;) {
        std::vector<Job> jobs;
        {
            std::unique_lock lk(s.mu);
            s.cv.wait(lk, [&] { return !s.queue.empty(); });
        }
        // The stages of one program (and the programs of one effect) come within microseconds of each other: one translator run for them.
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        {
            std::lock_guard lk(s.mu);
            while (!s.queue.empty() && jobs.size() < 64) {
                jobs.push_back(std::move(s.queue.front()));
                s.queue.pop_front();
            }
        }
        run_batch(t, jobs);
    }
}
}  // namespace

namespace live_translate {
bool enabled() { return tool().on; }

void set_listener(size_t (*fn)(const std::vector<std::string>&)) {
    std::lock_guard lk(st().mu);
    st().listener = fn;
}

void request(const std::string& hash, const uint8_t* code, uint32_t code_size, const uint8_t* control) {
    if (!code || !control || hash.empty() || !enabled()) return;
    State& s = st();
    Job j;
    j.hash = hash;
    j.code.assign(reinterpret_cast<const char*>(code), code_size);
    j.control.assign(reinterpret_cast<const char*>(control), control_bytes(control));
    j.row = block_manifest_row(hash, control, code_size);
    j.queued_ms = now_ms();
    {
        std::lock_guard lk(s.mu);
        if (!s.seen.insert(hash).second) return;
        s.requested++;
        s.queue.push_back(std::move(j));
        if (!s.started) {
            s.started = true;
            std::thread(worker).detach();
        }
    }
    s.cv.notify_one();
}
}  // namespace live_translate

}  // namespace nxrt::nvn::be
