#include "ExtensionRegistry.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

namespace easypad
{
    struct ExtensionRegistry::Impl
    {
        std::mutex mutex;
        std::map<std::string, ExtensionDescriptor> extensions;
        std::map<std::string, CommandDescriptor> commands;
    };

    ExtensionRegistry::Impl& ExtensionRegistry::Data()
    {
        static Impl* impl = new Impl();
        return *impl;
    }

    bool IsValidExtensionId(const std::string& id)
    {
        if (id.empty() || id.size() > 64)
        {
            return false;
        }
        for (const char ch : id)
        {
            const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                || (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == '-';
            if (!ok)
            {
                return false;
            }
        }
        return true;
    }

    bool IsValidExtensionVersion(const std::string& version)
    {
        if (version.empty() || version.size() > 32)
        {
            return false;
        }
        int segments = 0;
        std::size_t start = 0;
        while (start <= version.size())
        {
            const std::size_t dot = version.find('.', start);
            const std::string part = dot == std::string::npos
                ? version.substr(start) : version.substr(start, dot - start);
            if (part.empty())
            {
                return false;
            }
            for (const char ch : part)
            {
                if (ch < '0' || ch > '9')
                {
                    return false;
                }
            }
            ++segments;
            if (dot == std::string::npos)
            {
                break;
            }
            start = dot + 1;
        }
        return segments == 3;
    }

    ExtensionRegistry& ExtensionRegistry::Instance()
    {
        static ExtensionRegistry registry;
        return registry;
    }

    bool ExtensionRegistry::RegisterExtension(ExtensionDescriptor descriptor, std::string* error)
    {
        if (!IsValidExtensionId(descriptor.id))
        {
            if (error != nullptr)
            {
                *error = "扩展 id 非法：仅允许字母、数字、下划线、点、短横线且长度不超过 64。";
            }
            return false;
        }
        if (!IsValidExtensionVersion(descriptor.version))
        {
            if (error != nullptr)
            {
                *error = "扩展版本号非法：应为 主.次.修订（如 1.0.0）。";
            }
            return false;
        }
        if (descriptor.name.empty())
        {
            descriptor.name = descriptor.id;
        }
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        if (data.extensions.find(descriptor.id) != data.extensions.end())
        {
            if (error != nullptr)
            {
                *error = "扩展 id 已存在：" + descriptor.id;
            }
            return false;
        }
        std::vector<std::string> unique;
        for (const std::string& capability : descriptor.capabilities)
        {
            if (!capability.empty()
                && std::find(unique.begin(), unique.end(), capability) == unique.end())
            {
                unique.push_back(capability);
            }
        }
        descriptor.capabilities = std::move(unique);
        data.extensions.emplace(descriptor.id, std::move(descriptor));
        return true;
    }

    bool ExtensionRegistry::UnregisterExtension(const std::string& id)
    {
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        return data.extensions.erase(id) > 0;
    }

    const ExtensionDescriptor* ExtensionRegistry::FindExtension(const std::string& id) const
    {
        // 返回内部稳定 map 节点指针；调用方应在单线程/短生命周期内使用。
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        const auto found = data.extensions.find(id);
        return found == data.extensions.end() ? nullptr : &found->second;
    }

    std::vector<ExtensionDescriptor> ExtensionRegistry::Extensions() const
    {
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        std::vector<ExtensionDescriptor> result;
        result.reserve(data.extensions.size());
        for (const auto& item : data.extensions)
        {
            result.push_back(item.second);
        }
        return result;
    }

    std::vector<ExtensionDescriptor> ExtensionRegistry::ExtensionsWithCapability(
        const std::string& capability) const
    {
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        std::vector<ExtensionDescriptor> result;
        for (const auto& item : data.extensions)
        {
            if (std::find(item.second.capabilities.begin(), item.second.capabilities.end(),
                    capability) != item.second.capabilities.end())
            {
                result.push_back(item.second);
            }
        }
        return result;
    }

    bool ExtensionRegistry::RegisterCommand(CommandDescriptor descriptor, std::string* error)
    {
        if (!IsValidExtensionId(descriptor.id))
        {
            if (error != nullptr)
            {
                *error = "命令 id 非法：仅允许字母、数字、下划线、点、短横线且长度不超过 64。";
            }
            return false;
        }
        if (descriptor.title.empty())
        {
            if (error != nullptr)
            {
                *error = "命令标题不能为空。";
            }
            return false;
        }
        if (descriptor.category.empty())
        {
            descriptor.category = "其他";
        }
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        if (data.commands.find(descriptor.id) != data.commands.end())
        {
            if (error != nullptr)
            {
                *error = "命令 id 已存在：" + descriptor.id;
            }
            return false;
        }
        data.commands.emplace(descriptor.id, std::move(descriptor));
        return true;
    }

    bool ExtensionRegistry::UnregisterCommand(const std::string& id)
    {
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        return data.commands.erase(id) > 0;
    }

    const CommandDescriptor* ExtensionRegistry::FindCommand(const std::string& id) const
    {
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        const auto found = data.commands.find(id);
        return found == data.commands.end() ? nullptr : &found->second;
    }

    std::vector<CommandDescriptor> ExtensionRegistry::Commands() const
    {
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        std::vector<CommandDescriptor> result;
        result.reserve(data.commands.size());
        for (const auto& item : data.commands)
        {
            result.push_back(item.second);
        }
        return result;
    }

    std::string ExtensionRegistry::ToJson() const
    {
        const std::vector<ExtensionDescriptor> extensions = Extensions();
        const std::vector<CommandDescriptor> commands = Commands();
        nlohmann::ordered_json root;
        root["schemaVersion"] = 1;
        nlohmann::ordered_json extensionArray = nlohmann::ordered_json::array();
        for (const ExtensionDescriptor& extension : extensions)
        {
            nlohmann::ordered_json item;
            item["id"] = extension.id;
            item["name"] = extension.name;
            item["version"] = extension.version;
            item["description"] = extension.description;
            item["enabled"] = extension.enabled;
            item["capabilities"] = extension.capabilities;
            extensionArray.push_back(std::move(item));
        }
        root["extensions"] = std::move(extensionArray);
        nlohmann::ordered_json commandArray = nlohmann::ordered_json::array();
        for (const CommandDescriptor& command : commands)
        {
            nlohmann::ordered_json item;
            item["id"] = command.id;
            item["title"] = command.title;
            item["category"] = command.category;
            item["shortcut"] = command.shortcut;
            item["enabled"] = command.enabled;
            commandArray.push_back(std::move(item));
        }
        root["commands"] = std::move(commandArray);
        return root.dump(2);
    }

    void ExtensionRegistry::Clear()
    {
        Impl& data = Data();
        std::lock_guard<std::mutex> lock(data.mutex);
        data.extensions.clear();
        data.commands.clear();
    }
}
