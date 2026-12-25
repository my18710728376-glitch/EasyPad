#include "ObservationMetrics.h"

#include <fstream>
#include <system_error>

#include <nlohmann/json.hpp>

namespace easypad
{
    ObservationMetrics& ObservationMetrics::Instance()
    {
        static ObservationMetrics metrics;
        return metrics;
    }

    void ObservationMetrics::RecordAppStart()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++snapshot_.appStarts;
    }

    void ObservationMetrics::RecordDocumentOpened()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++snapshot_.documentsOpened;
    }

    void ObservationMetrics::RecordDocumentSaved(double durationMs, bool success)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (success)
        {
            ++snapshot_.documentsSaved;
            snapshot_.totalSaveMs += durationMs > 0.0 ? durationMs : 0.0;
        }
        else
        {
            ++snapshot_.saveFailures;
        }
    }

    void ObservationMetrics::RecordPreviewBuild(double durationMs)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++snapshot_.previewBuilds;
        snapshot_.totalPreviewBuildMs += durationMs > 0.0 ? durationMs : 0.0;
    }

    void ObservationMetrics::RecordCommand(const std::string& commandId)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++snapshot_.commandsExecuted;
        snapshot_.lastCommandId = commandId;
    }

    void ObservationMetrics::RecordRemoteImageRetry()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++snapshot_.remoteImageRetries;
    }

    ObservationSnapshot ObservationMetrics::Snapshot() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return snapshot_;
    }

    std::string ObservationMetrics::ToJson() const
    {
        const ObservationSnapshot snapshot = Snapshot();
        nlohmann::ordered_json root;
        root["schemaVersion"] = 1;
        root["appStarts"] = snapshot.appStarts;
        root["documentsOpened"] = snapshot.documentsOpened;
        root["documentsSaved"] = snapshot.documentsSaved;
        root["saveFailures"] = snapshot.saveFailures;
        root["previewBuilds"] = snapshot.previewBuilds;
        root["commandsExecuted"] = snapshot.commandsExecuted;
        root["remoteImageRetries"] = snapshot.remoteImageRetries;
        root["totalSaveMs"] = snapshot.totalSaveMs;
        root["totalPreviewBuildMs"] = snapshot.totalPreviewBuildMs;
        root["lastCommandId"] = snapshot.lastCommandId;
        return root.dump(2);
    }

    bool ObservationMetrics::SaveToFile(const std::filesystem::path& path, std::string* error) const
    {
        std::error_code ec;
        if (path.has_parent_path())
        {
            std::filesystem::create_directories(path.parent_path(), ec);
            if (ec)
            {
                if (error != nullptr)
                {
                    *error = ec.message();
                }
                return false;
            }
        }
        const std::filesystem::path tempPath = path.wstring() + L".tmp";
        {
            std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
            if (!out)
            {
                if (error != nullptr)
                {
                    *error = "无法创建指标临时文件。";
                }
                return false;
            }
            const std::string json = ToJson();
            out.write(json.data(), static_cast<std::streamsize>(json.size()));
            out.flush();
            if (!out.good())
            {
                out.close();
                std::filesystem::remove(tempPath, ec);
                if (error != nullptr)
                {
                    *error = "写入指标文件失败。";
                }
                return false;
            }
        }
        std::filesystem::rename(tempPath, path, ec);
        if (ec)
        {
            std::error_code copyError;
            std::filesystem::copy_file(tempPath, path,
                std::filesystem::copy_options::overwrite_existing, copyError);
            std::filesystem::remove(tempPath, ec);
            if (copyError)
            {
                if (error != nullptr)
                {
                    *error = copyError.message();
                }
                return false;
            }
        }
        return true;
    }

    void ObservationMetrics::Reset()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_ = ObservationSnapshot{};
    }
}
