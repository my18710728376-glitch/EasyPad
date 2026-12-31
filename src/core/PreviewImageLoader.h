#pragma once

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace easypad
{
    // Small, fixed entry budgets: keep hits allocation-free and evict only on insert.
    template<class Value>
    class ImageCache
    {
        struct Entry { Value value; std::size_t bytes; std::uint64_t used; };
        std::unordered_map<std::wstring, Entry> items_;
        std::size_t budget_, limit_, bytes_ = 0;
        std::uint64_t tick_ = 0;

    public:
        ImageCache(std::size_t budget, std::size_t limit) : budget_(budget), limit_(limit) {}
        Value Find(const std::wstring& key)
        {
            auto it = items_.find(key);
            if (it == items_.end()) return {};
            it->second.used = ++tick_;
            return it->second.value;
        }

        void Put(const std::wstring& key, Value value, std::size_t size)
        {
            if (auto it = items_.find(key); it != items_.end())
            {
                bytes_ -= it->second.bytes;
                items_.erase(it);
            }
            if (!limit_ || size > budget_) return;
            while (items_.size() >= limit_ || bytes_ > budget_ - size)
            {
                auto oldest = std::min_element(items_.begin(), items_.end(),
                    [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
                bytes_ -= oldest->second.bytes;
                items_.erase(oldest);
            }
            items_.emplace(key, Entry{std::move(value), size, ++tick_});
            bytes_ += size;
        }
    };

    template<class Bitmap>
    class PreviewImageLoader
    {
    public:
        using Bytes = std::vector<unsigned char>;
        using Fetch = std::function<Bytes(const std::wstring&, std::stop_token)>;
        using Decode = std::function<Bitmap(const Bytes&)>;
        using Clock = std::chrono::steady_clock;
        struct Result { std::wstring url; Bitmap image; };

        PreviewImageLoader(Fetch fetch, Decode decode, std::function<void()> notify)
            : fetch_(std::move(fetch)), decode_(std::move(decode)), notify_(std::move(notify))
        {
            for (int i = 0; i < 4; ++i)
                workers_.emplace_back([this](std::stop_token stop) { Run(stop); });
        }
        ~PreviewImageLoader()
        {
            for (auto& worker : workers_) worker.request_stop();
        }

        bool Failed(const std::wstring& url)
        {
            std::lock_guard lock(mutex_);
            return failures_.Find(url).retry > Clock::now();
        }

        void RetryFailures()
        {
            std::lock_guard lock(mutex_);
            failures_ = ImageCache<Failure>(256, 256);
        }

        void ClearPending()
        {
            std::lock_guard lock(mutex_);
            for (const auto& url : queue_) active_.erase(url);
            queue_.clear();
        }

        bool Request(const std::wstring& url, Clock::time_point now = Clock::now())
        {
            std::lock_guard lock(mutex_);
            if (active_.contains(url) || failures_.Find(url).retry > now) return false;
            active_.insert(url);
            queue_.push_back(url);
            changed_.notify_all();
            return true;
        }

        bool Take(Result& result)
        {
            std::lock_guard lock(mutex_);
            if (ready_.empty()) return false;
            result = std::move(ready_.front());
            ready_.pop_front();
            active_.erase(result.url);
            changed_.notify_all();
            return true;
        }

    private:
        struct Failure { int attempts = 0; Clock::time_point retry{}; };
        Fetch fetch_;
        Decode decode_;
        std::function<void()> notify_;
        std::mutex mutex_;
        std::condition_variable_any changed_;
        std::deque<std::wstring> queue_;
        std::unordered_set<std::wstring> active_;
        std::deque<Result> ready_;
        std::size_t running_ = 0;
        ImageCache<std::shared_ptr<const Bytes>> compressed_{64u << 20, 128};
        ImageCache<Failure> failures_{256, 256};
        std::vector<std::jthread> workers_;

        void Run(std::stop_token stop)
        {
            while (!stop.stop_requested())
            {
                std::wstring url;
                std::shared_ptr<const Bytes> bytes;
                {
                    std::unique_lock lock(mutex_);
                    if (!changed_.wait(lock, stop, [this] { return !queue_.empty() && ready_.size() + running_ < 4; }))
                        return;
                    ++running_;
                    url = std::move(queue_.front());
                    queue_.pop_front();
                    bytes = compressed_.Find(url);
                }
                Bitmap image{};
                try
                {
                    if (!bytes) bytes = std::make_shared<const Bytes>(fetch_(url, stop));
                    if (stop.stop_requested()) return;
                    if (!bytes->empty()) image = decode_(*bytes);
                }
                catch (const std::exception&) { image = Bitmap{}; }
                if (stop.stop_requested()) return;
                {
                    std::lock_guard lock(mutex_);
                    --running_;
                    if (!image)
                    {
                        auto failure = failures_.Find(url);
                        failure.attempts = (std::min)(4, failure.attempts + 1);
                        failure.retry = Clock::now() + std::chrono::seconds(3 * failure.attempts);
                        failures_.Put(url, failure, 1);
                    }
                    else
                    {
                        failures_.Put(url, {}, 1);
                        compressed_.Put(url, bytes, bytes->capacity());
                    }
                    ready_.push_back({std::move(url), std::move(image)});
                }
                notify_();
            }
        }
    };
}
