#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>

namespace easypad
{
    /** @brief 可扩展版本地观察指标快照（仅统计与性能，不包含文档内容/路径等隐私数据）。 */
    struct ObservationSnapshot
    {
        std::uint64_t appStarts = 0;
        std::uint64_t documentsOpened = 0;
        std::uint64_t documentsSaved = 0;
        std::uint64_t saveFailures = 0;
        std::uint64_t previewBuilds = 0;
        std::uint64_t commandsExecuted = 0;
        std::uint64_t remoteImageRetries = 0;
        double totalSaveMs = 0.0;
        double totalPreviewBuildMs = 0.0;
        std::string lastCommandId;
    };

    /**
     * @brief 长期迭代观察数据采集器（单例，线程安全）。
     * @details 只采集聚合计数与耗时，可用于评估启动/保存/预览性能、命令使用频次与稳定性；
     *          通过 SaveToFile 输出 metrics.json 供版本迭代评估使用，不记录文档路径与正文。
     */
    class ObservationMetrics
    {
    public:
        static ObservationMetrics& Instance();

        void RecordAppStart();
        void RecordDocumentOpened();
        void RecordDocumentSaved(double durationMs, bool success);
        void RecordPreviewBuild(double durationMs);
        void RecordCommand(const std::string& commandId);
        void RecordRemoteImageRetry();
        ObservationSnapshot Snapshot() const;
        std::string ToJson() const;
        /** @brief 以临时文件 + 替换的方式写出指标 JSON；失败时返回 false 并填充 error。 */
        bool SaveToFile(const std::filesystem::path& path, std::string* error = nullptr) const;
        void Reset();

    private:
        ObservationMetrics() = default;
        ObservationMetrics(const ObservationMetrics&) = delete;
        ObservationMetrics& operator=(const ObservationMetrics&) = delete;

        mutable std::mutex mutex_;
        ObservationSnapshot snapshot_;
    };
}
