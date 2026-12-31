#pragma once

#include "MarkdownPreview.h"
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <thread>

namespace easypad
{
    // One running parse and at most one queued request. Only the owning
    // preview keeps the future, so retired results never reach a new view.
    class MarkdownPrefetch
    {
    public:
        struct Result
        {
            MarkdownPreviewChunkModel chunk;
            MarkdownFootnoteState footnotes;
        };

        std::future<Result> Submit(std::shared_ptr<const std::string> source,
            MarkdownPreviewChunkRange range, MarkdownRenderOptions options,
            int block, int quote, MarkdownFootnoteState footnotes)
        {
            Task task([source = std::move(source), range, options = std::move(options),
                block, quote, notes = std::move(footnotes)]() mutable
            {
                auto chunk = buildMarkdownPreviewChunk(*source, range.start, range.end,
                    options, block, quote, &notes);
                return Result{std::move(chunk), std::move(notes)};
            });
            auto result = task.get_future();
            {
                std::lock_guard lock(mutex_);
                pending_ = std::move(task);
            }
            ready_.notify_one();
            return result;
        }

    private:
        using Task = std::packaged_task<Result()>;
        std::mutex mutex_;
        std::condition_variable_any ready_;
        Task pending_;
        // Declared last so shutdown stops and joins before destroying the queue.
        std::jthread worker_{[this](std::stop_token stop)
        {
            while (!stop.stop_requested())
            {
                Task task;
                {
                    std::unique_lock lock(mutex_);
                    if (!ready_.wait(lock, stop, [this] { return pending_.valid(); })) return;
                    task = std::move(pending_);
                }
                task();
            }
        }};
    };
}
