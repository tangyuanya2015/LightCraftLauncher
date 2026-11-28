#include "tasks.h"
#include <deque>

TaskCenter::TaskCenter() {
    for (int i = 0; i < 4; i++) workers_.emplace_back([this] { Worker(); });
}

TaskCenter::~TaskCenter() {
    stop_ = true;
    cv_.notify_all();
    for (auto& t : workers_) if (t.joinable()) t.detach();
}

void TaskCenter::Worker() {
    for (;;) {
        Ptr t;
        {
            std::unique_lock<std::mutex> lk(m_);
            cv_.wait(lk, [&] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            if (queue_.empty()) continue;
            t = queue_.front();
            queue_.pop_front();
        }
        try {
            if (t->fn) t->fn(t);
            t->done.store(true);
        } catch (...) {
            t->failed.store(true);
            t->done.store(true);
        }
        t->SetPercent(100);
    }
}

TaskCenter& TaskCenter::I() {
    static TaskCenter c;
    return c;
}

TaskCenter::Ptr TaskCenter::Start(const std::string& name, std::function<void(Ptr)> fn) {
    auto t = std::make_shared<Task>();
    t->name = name;
    t->status = "准备中...";
    t->fn = fn;
    {
        std::lock_guard<std::mutex> lk(m_);
        tasks_.push_back(t);
        if (tasks_.size() > 60) tasks_.erase(tasks_.begin(), tasks_.begin() + (tasks_.size() - 60));
    }
    std::thread th([t]() {
        try {
            if (t->fn) t->fn(t);
        } catch (...) {
            t->failed.store(true);
        }
        t->done.store(true);
        t->SetPercent(100);
    });
    th.detach();
    return t;
}

TaskCenter::Ptr TaskCenter::Queue(const std::string& name, std::function<void(Ptr)> fn) {
    auto t = std::make_shared<Task>();
    t->name = name;
    t->status = "排队中...";
    t->fn = fn;
    {
        std::lock_guard<std::mutex> lk(m_);
        tasks_.push_back(t);
        if (tasks_.size() > 60) tasks_.erase(tasks_.begin(), tasks_.begin() + (tasks_.size() - 60));
        queue_.push_back(t);
    }
    cv_.notify_one();
    return t;
}

std::vector<TaskCenter::Ptr> TaskCenter::Snapshot() const {
    std::lock_guard<std::mutex> lk(m_);
    return tasks_;
}

size_t TaskCenter::ActiveCount() const {
    auto v = Snapshot();
    size_t n = 0;
    for (auto& t : v) if (!t->done.load()) n++;
    return n;
}

bool TaskCenter::HasActive() const { return ActiveCount() > 0; }
