#ifndef EOSR_PLATFORM_AUDIO_THREAD_H
#define EOSR_PLATFORM_AUDIO_THREAD_H

#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace eosr {
namespace platform {

// Own audio API resources on one long-lived thread. In particular, Windows COM initialization
// and its matching cleanup must not migrate between temporary helper threads or the game's UI.
class audio_thread {
public:
    audio_thread() : stopping_(false), thread_(&audio_thread::work, this) {}

    ~audio_thread() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        ready_.notify_one();
        thread_.join();
    }

    audio_thread(const audio_thread&) = delete;
    audio_thread& operator=(const audio_thread&) = delete;

    void run(const std::function<void()>& action) {
        if (std::this_thread::get_id() == thread_.get_id()) {
            action();
            return;
        }
        std::shared_ptr<std::packaged_task<void()>> task(
            new std::packaged_task<void()>(action));
        std::future<void> done = task->get_future();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) {
                throw std::logic_error("audio thread has stopped");
            }
            tasks_.push_back(task);
        }
        ready_.notify_one();
        done.get();
    }

private:
    void work() {
        for (;;) {
            std::shared_ptr<std::packaged_task<void()>> task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                ready_.wait(lock, [this]() { return stopping_ || !tasks_.empty(); });
                if (tasks_.empty()) {
                    return;
                }
                task = tasks_.front();
                tasks_.pop_front();
            }
            (*task)();
        }
    }

    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::shared_ptr<std::packaged_task<void()>>> tasks_;
    bool stopping_;
    std::thread thread_;
};

} // namespace platform
} // namespace eosr

#endif
