#include "Jobs.h"

#include <algorithm>
#include <cstdio>

#include "Theme.h"

namespace {
std::string seconds(std::chrono::steady_clock::duration d) {
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(d).count();
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.1f s", static_cast<double>(ms) / 1000.0);
    return buf;
}

std::string cleaned(std::string text) {
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    if (!text.empty() && text.back() != '\n') text += '\n';
    return text;
}
} // namespace

Jobs::Jobs(Factory make, Setup init) : make_(std::move(make)), init_(std::move(init)) {}

Jobs::~Jobs() {
    for (auto& j : jobs_) {
        {
            std::lock_guard<std::mutex> lock(j->mu);
            j->stopRequested = true;
            if (j->shell) j->shell->terminate();
        }
        if (j->thread.joinable()) j->thread.join();
    }
}

Jobs::Job* Jobs::find(int id) {
    for (auto& j : jobs_) if (j->id == id) return j.get();
    return nullptr;
}

int Jobs::start(const std::string& command, const std::string& workDir, Live live) {
    std::lock_guard<std::mutex> lock(mu_);
    auto job = std::make_unique<Job>();
    job->live = std::move(live);
    job->id = nextId_++;
    job->command = command;
    job->shell = make_();
    job->shell->setBackground(true);
    job->began = std::chrono::steady_clock::now();
    Job* raw = job.get();
    jobs_.push_back(std::move(job));
    raw->thread = std::thread([this, raw, command, workDir] { work(*raw, command, workDir); });
    return raw->id;
}

void Jobs::work(Job& job, std::string command, std::string workDir) {
    bool ok;
    {
        std::lock_guard<std::mutex> lock(job.mu);
        ok = !job.stopRequested && job.shell->start();
        if (!ok && !job.stopRequested) job.failedToStart = true;
    }
    if (ok) {
        init_(*job.shell);
        if (!workDir.empty()) job.shell->run("cd \"" + workDir + "\"");
        job.shell->run(command, [&job](const std::string& chunk) {
            {
                std::lock_guard<std::mutex> lock(job.mu);
                job.output += chunk;
            }
            if (job.live) job.live(cleaned(chunk));  // outside job.mu: live may take other locks
        });
    }
    job.ended = std::chrono::steady_clock::now();
    if (job.live) {
        bool stopped = job.shell->interrupted() || job.stopRequested;
        std::string state = job.failedToStart ? "could not start" : stopped ? "stopped" : "done";
        job.live("  " + paint(Role::Accent, "[" + std::to_string(job.id) + "]") + " " +
                 paint(stopped || job.failedToStart ? Role::Error : Role::Dim, state) + " " +
                 paint(Role::Dim, seconds(job.ended - job.began)) + "  " + job.command + "\n");
    }
    job.done = true;
}

std::string Jobs::reap() {
    std::lock_guard<std::mutex> lock(mu_);
    std::string report;
    for (auto it = jobs_.begin(); it != jobs_.end();) {
        Job& j = **it;
        if (!j.done) { ++it; continue; }
        if (j.thread.joinable()) j.thread.join();
        if (j.live) { it = jobs_.erase(it); continue; }  // already shown live
        bool stopped = j.shell->interrupted() || j.stopRequested;
        std::string state = j.failedToStart ? "could not start" : stopped ? "stopped" : "done";
        report += "  " + paint(Role::Accent, "[" + std::to_string(j.id) + "]") + " " +
                  paint(stopped || j.failedToStart ? Role::Error : Role::Dim, state) + " " +
                  paint(Role::Dim, seconds(j.ended - j.began)) + "  " + j.command + "\n";
        report += cleaned(j.output);
        it = jobs_.erase(it);
    }
    return report;
}

std::string Jobs::list() {
    std::lock_guard<std::mutex> lock(mu_);
    if (jobs_.empty()) return paint(Role::Dim, "No background jobs. End a command with & (or start it with now) to run it alongside.") + "\n";
    std::string out;
    auto now = std::chrono::steady_clock::now();
    for (auto& j : jobs_) {
        bool done = j->done;
        out += "  " + paint(Role::Accent, "[" + std::to_string(j->id) + "]") + " " +
               paint(Role::Dim, (done ? std::string("finished ") : std::string("running  ")) +
                                    seconds((done ? j->ended : now) - j->began)) +
               "  " + j->command + "\n";
    }
    return out;
}

std::string Jobs::show(int id) {
    std::lock_guard<std::mutex> lock(mu_);
    Job* j = find(id);
    if (!j) return "";
    std::lock_guard<std::mutex> inner(j->mu);
    return j->output.empty() ? paint(Role::Dim, "(no output yet)") + "\n" : cleaned(j->output);
}

bool Jobs::stop(int id) {
    std::lock_guard<std::mutex> lock(mu_);
    Job* j = find(id);
    if (!j) return false;
    std::lock_guard<std::mutex> inner(j->mu);
    j->stopRequested = true;
    if (j->shell) j->shell->terminate();
    return true;
}

size_t Jobs::running() {
    std::lock_guard<std::mutex> lock(mu_);
    size_t n = 0;
    for (auto& j : jobs_) if (!j->done) ++n;
    return n;
}
