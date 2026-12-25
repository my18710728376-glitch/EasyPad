#pragma once

#include <string>
#include <vector>

namespace easypad
{
    /**
     * @brief 稳定扩展点标识（后续插件/脚本/内置模块统一按能力声明）。
     * @details 能力字符串采用 `领域.能力` 命名，例如 markdown.math、export.html。
     */
    namespace extension
    {
        inline constexpr const char* kCapabilityDocumentFormat = "document.format";
        inline constexpr const char* kCapabilityMarkdownBlock = "markdown.block";
        inline constexpr const char* kCapabilityExport = "export.format";
        inline constexpr const char* kCapabilityCommand = "command";
    }

    /** @brief 一个扩展模块的自我描述。 */
    struct ExtensionDescriptor
    {
        std::string id;              /**< 全局唯一标识（字母/数字/._-，≤64 字符）。 */
        std::string name;            /**< 展示名称。 */
        std::string version;         /**< 语义化版本号（如 1.0.0）。 */
        std::string description;     /**< 能力说明。 */
        std::vector<std::string> capabilities;   /**< 提供的能力标识列表。 */
        bool enabled = true;
    };

    /** @brief 可被命令面板/快捷键/菜单发现的命令描述（handler 由宿主按 id 绑定）。 */
    struct CommandDescriptor
    {
        std::string id;              /**< 全局唯一命令标识，建议以扩展 id 或 builtin. 开头。 */
        std::string title;           /**< 展示标题。 */
        std::string category;        /**< 分组（如 文件 / 编辑 / Markdown / 视图）。 */
        std::string shortcut;        /**< 展示用快捷键文本，可为空。 */
        bool enabled = true;
    };

    /**
     * @brief 轻量扩展注册中心（第四阶段长期扩展基础）。
     * @details 仅依赖标准库，负责校验标识、去重、排序与能力查询；
     *          后续插件加载器、命令面板、导出格式注册均可复用此中心。
     */
    class ExtensionRegistry
    {
    public:
        static ExtensionRegistry& Instance();

        /** @brief 校验并注册扩展；重复 id、非法 id 或缺少版本时返回 false。 */
        bool RegisterExtension(ExtensionDescriptor descriptor, std::string* error = nullptr);
        bool UnregisterExtension(const std::string& id);
        const ExtensionDescriptor* FindExtension(const std::string& id) const;
        /** @brief 返回按 id 升序排列的扩展快照。 */
        std::vector<ExtensionDescriptor> Extensions() const;
        /** @brief 返回声明了指定能力的扩展（按 id 升序）。 */
        std::vector<ExtensionDescriptor> ExtensionsWithCapability(const std::string& capability) const;

        /** @brief 注册命令描述；重复或非法 id 返回 false。 */
        bool RegisterCommand(CommandDescriptor descriptor, std::string* error = nullptr);
        bool UnregisterCommand(const std::string& id);
        const CommandDescriptor* FindCommand(const std::string& id) const;
        /** @brief 返回按 id 升序排列的命令快照。 */
        std::vector<CommandDescriptor> Commands() const;

        /** @brief 生成稳定排序的 JSON 诊断快照（用于开发诊断与版本兼容检查）。 */
        std::string ToJson() const;
        void Clear();

    private:
        ExtensionRegistry() = default;
        ExtensionRegistry(const ExtensionRegistry&) = delete;
        ExtensionRegistry& operator=(const ExtensionRegistry&) = delete;
        struct Impl;
        static Impl& Data();
    };

    /** @brief 标识合法性校验：非空、≤64 字符、仅允许字母/数字/下划线/点/短横线。 */
    bool IsValidExtensionId(const std::string& id);
    /** @brief 语义化版本基础校验：`主.次.修订` 且各段为非负整数。 */
    bool IsValidExtensionVersion(const std::string& version);
}
