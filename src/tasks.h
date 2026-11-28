#pragma once
#include "common.h"
#include <deque>

// 后台任务中心（下载 / 安装 / 解压等）
class TaskCenter {
public:
    struct Task {
        std::string name, status;
        std::atomic<int> percent{ 0 };
        std::atomic<bool> done{ false }, failed{ false }, cancel{ false };
        std::function<void(std::shared_ptr<Task>)> fn;
        std::mutex m;

        void SetStatus(const std::string& s) { std::lock_guard<std::mutex> lk(m); status = s; }
        std::string GetStatus() { std::lock_guard<std::mutex> lk(m); return status; }
        void SetPercent(int p) {
            p = (std::max)(0, (std::min)(100, p));
            percent.store(p);
        }
        bool Cancelled() const { return cancel.load(); }
        using Ptr = std::shared_ptr<Task>;
    };
    using Ptr = Task::Ptr;

    static TaskCenter& I();

    // 立刻在后台线程执行
    Ptr Start(const std::string& name, std::function<void(Ptr)> fn);

    // 排队执行（并发上限 4）
    Ptr Queue(const std::string& name, std::function<void(Ptr)> fn);

    std::vector<Ptr> Snapshot() const;
    size_t ActiveCount() const;
    bool HasActive() const;

private:
    TaskCenter();
    ~TaskCenter();
    mutable std::mutex m_;
    std::vector<Ptr> tasks_;
    std::vector<std::thread> workers_;
    std::deque<Ptr> queue_;
    std::condition_variable cv_;
    bool stop_ = false;
    void Worker();
};
