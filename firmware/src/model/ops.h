#pragma once

// Queue of user actions waiting for the bridge (offline first).
//
// An action is applied to the local copy at once, then queued with a unique
// id and persisted in /data/ops.json, so it survives a restart or a network
// outage. The network task sends the queue before each sync; the bridge
// applies each id only once (see docs/architecture.md, POST /v1/ops).

#include <string>
#include <vector>

namespace ops {

struct Op {
    std::string id;
    std::string op;   // "task.done" | "task.reopen"
    std::string key;  // provider key of the task
    std::string at;   // ISO 8601 local time, or "" if the clock is not set
};

void init();

// Ticks or unticks a task: updates the local copy and queues the action.
void set_task_done(const std::string &key, bool done);

// Snapshot of the queue (oldest first).
std::vector<Op> pending();

// Drops the whole queue (the device left its account).
void clear();

// Removes acknowledged actions.
void remove(const std::vector<std::string> &ids);

// Re-applies queued actions on top of fresh data from the bridge, so a sync
// that arrives before the bridge has the action does not undo it on screen.
void reapply_pending();

// JSON body for POST /v1/ops.
std::string request_body();

}  // namespace ops
