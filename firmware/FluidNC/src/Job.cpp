// Copyright (c) 2024 - Mitch Bradley
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file.

#include "Job.h"
#include "Serial.h"   // allChannels
#include "Logging.h"  // log_error
#include <map>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

std::vector<JobSource*> job;

// The job's channel cannot be deleted here.  unnest() runs on the polling task as soon as the file
// reaches EOF, while protocol_main_loop is usually still executing the last line, holding a
// processing ref and about to call ack() on this channel; abort() can likewise race a queued line.
// Deleting it then sent ack() through a freed vtable (a panic at the end of every job).  Hand it to
// the reaper, which deletes it once no queued line or log message refers to it.  If the kill queue
// is full, leak it rather than risk the use-after-free; never wait for the refs here, because
// Maslow.stop() aborts the job from the task that may hold them.
JobSource::~JobSource() {
    if (!allChannels.kill(_channel)) {
        log_error("Could not queue job channel " << _channel->name() << " for deletion, leaking it");
    }
}

// Guards `job`.  See the note in Job.h.
static SemaphoreHandle_t s_job_mutex = xSemaphoreCreateMutex();

namespace {
    struct JobLock {
        JobLock() { xSemaphoreTake(s_job_mutex, portMAX_DELAY); }
        ~JobLock() { xSemaphoreGive(s_job_mutex); }
    };

    // Unlocked internals; the caller holds s_job_mutex.
    bool active_nl() {
        return !job.empty();
    }
    void save_nl() {
        if (active_nl()) {
            job.back()->save();
        }
    }
    void restore_nl() {
        if (active_nl()) {
            job.back()->restore();
        }
    }
}

bool Job::active() {
    JobLock lock;
    return active_nl();
}

JobSource* Job::source() {
    JobLock lock;
    return job.empty() ? nullptr : job.back();
}

// save() and restore() are use to close/reopen an SD file atop the job stack
// before trying to open a nested SD file.  The reason for that is because
// the number of simultaneously-open SD files is limited to conserve RAM.
void Job::save() {
    JobLock lock;
    save_nl();
}
void Job::restore() {
    JobLock lock;
    restore_nl();
}
// Maslow: a job no longer records the channel that started it (the "leader"). Its output goes to
// every connection (Protocol.cpp), so nothing points at a connection that may have closed.
void Job::nest(Channel* in_channel) {
    JobLock lock;
    auto source = new JobSource(in_channel);
    job.push_back(source);
}
// Caller holds s_job_mutex.
void Job::pop() {
    auto source = job.back();
    job.pop_back();
    delete source;
}
void Job::unnest() {
    JobLock lock;
    if (active_nl()) {
        pop();
        restore_nl();
    }
}

void Job::abort() {
    JobLock lock;
    // Kill all active jobs
    while (active_nl()) {
        // Mark the channel closing now rather than when the polling task next drains the kill
        // queue (which, with cmd_queue full, can be 50 polls later).  The polling task reads one
        // line ahead into cmd_queue, and protocol_main_loop runs that line unless its channel is
        // closing: after a stop from a feed hold, which aborts the job without a reset, the next
        // line of the file ran, and the machine cut on with the spindle stopped (2026-12-11).
        // Closing also stops the polling task taking a new processing ref on the channel.
        // unnest() needs none of this: the polling task reaches EOF only once cmd_queue is empty.
        job.back()->channel()->begin_closing();
        pop();
    }
}

bool Job::get_param(const std::string& name, float& value) {
    JobLock lock;
    return active_nl() && job.back()->get_param(name, value);
}
bool Job::set_param(const std::string& name, float value) {
    JobLock lock;
    return active_nl() && job.back()->set_param(name, value);
}
bool Job::param_exists(const std::string& name) {
    JobLock lock;
    return active_nl() && job.back()->param_exists(name);
}
Channel* Job::channel() {
    JobLock lock;
    return job.empty() ? nullptr : job.back()->channel();
}

const std::vector<JobSource*>& Job::jobs_stack() {
    return job;
}

void list_local_params(Channel& out) {
    const auto& job_stack = Job::jobs_stack();
    if (job_stack.empty()) {
        log_info_to(out, "No active jobs - no local parameters");
        return;
    }

    int depth = 0;
    for (auto source : job_stack) {
        const auto& local_params = source->local_params();
        if (local_params.empty()) {
            log_info_to(out, "Job depth " << depth << " - No local parameters");
        } else {
            log_info_to(out, "Job depth " << depth << " - Local Parameters");
            for (const auto& param : local_params) {
                // Format: parameter_name = value
                log_info_to(out, param.first << " = " << param.second);
            }
        }
        depth++;
    }
}
