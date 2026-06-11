#include <iostream>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <functional>
#include <vector>
#include <chrono>

class ThreadPool
{
    std::chrono::;

    std::vector<std::thread> workers;             // pre-created threads
    std::queue<std::function<void()>> task_queue; // pending tasks
    std::mutex mtx;
    std::condition_variable cv;
    bool stop = false;

public:
    // ── constructor: spawn N threads, each waits for work ──
    ThreadPool(size_t num_threads)
    {
        for (size_t i = 0; i < num_threads; i++)
        {
            workers.emplace_back([this]
                                 { worker_loop(); });
        }
    }

    // ── submit a task to the queue ──
    void submit(std::function<void()> task)
    {
        {
            std::lock_guard<std::mutex> lock(mtx);
            task_queue.push(std::move(task));
        }
        cv.notify_one(); // wake ONE waiting thread
    }

    // ── destructor: signal all threads to stop, join them ──
    ~ThreadPool()
    {
        {
            std::lock_guard<std::mutex> lock(mtx);
            stop = true;
        }
        cv.notify_all(); // wake ALL threads so they see stop=true

        for (auto &t : workers)
            t.join(); // wait for all to finish
    }

private:
    void worker_loop()
    {
        while (true)
        {
            std::function<void()> task;

            {
                std::unique_lock<std::mutex> lock(mtx);

                // sleep until there is a task OR stop is signalled
                cv.wait(lock, [this]
                        { return !task_queue.empty() || stop; });

                // stop + empty queue = exit
                if (stop && task_queue.empty())
                    return;

                // grab task from front of queue
                task = std::move(task_queue.front());
                task_queue.pop();
            }
            // execute OUTSIDE the lock — other threads can grab tasks too
            task();
        }
    }
};