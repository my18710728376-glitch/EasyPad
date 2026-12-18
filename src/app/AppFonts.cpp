#include "AppFonts.h"

#include <dwrite.h>

#include <vector>

#include "core/TextUtils.h"

namespace easypad
{
    namespace fonts
    {
        namespace
        {
            struct ResolvedFamilies
            {
                std::wstring ui;
                std::wstring latin;
                std::wstring code;
            };

            bool IsFamilyAvailable(IDWriteFontCollection* collection, const wchar_t* name)
            {
                if (collection == nullptr || name == nullptr)
                {
                    return false;
                }
                UINT32 index = 0;
                BOOL exists = FALSE;
                if (FAILED(collection->FindFamilyName(name, &index, &exists)))
                {
                    return false;
                }
                return exists != FALSE;
            }

            std::wstring ResolveFamily(IDWriteFontCollection* collection,
                const std::vector<const wchar_t*>& candidates)
            {
                if (collection != nullptr)
                {
                    for (const wchar_t* candidate : candidates)
                    {
                        if (IsFamilyAvailable(collection, candidate))
                        {
                            return candidate;
                        }
                    }
                }
                return candidates.empty() ? std::wstring(L"Segoe UI")
                                          : std::wstring(candidates.back());
            }

            /** @brief 一次性探测三类字体族；DirectWrite 不可用时直接使用平台安全回退。 */
            ResolvedFamilies DetectFamilies()
            {
                ResolvedFamilies families;
                IDWriteFactory* factory = nullptr;
                if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                    __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&factory)))
                    || factory == nullptr)
                {
                    families.ui = L"Microsoft YaHei UI";
                    families.latin = L"Segoe UI";
                    families.code = L"Consolas";
                    return families;
                }

                IDWriteFontCollection* collection = nullptr;
                factory->GetSystemFontCollection(&collection, FALSE);

                families.ui = ResolveFamily(collection,
                    { L"Noto Sans SC", L"Microsoft YaHei UI", L"Microsoft YaHei", L"Segoe UI" });
                families.latin = ResolveFamily(collection, { L"Inter", L"Segoe UI" });
                // 代码字体优先级：JetBrains Mono → Cascadia Code → Fira Code → IBM Plex Mono → Consolas。
                families.code = ResolveFamily(collection,
                    { L"JetBrains Mono", L"Cascadia Code", L"Cascadia Mono", L"Fira Code",
                      L"IBM Plex Mono", L"Consolas" });

                if (collection != nullptr)
                {
                    collection->Release();
                }
                factory->Release();
                return families;
            }

            const ResolvedFamilies& Families()
            {
                static const ResolvedFamilies families = DetectFamilies();
                return families;
            }

            std::string ToUtf8(const std::wstring& text)
            {
                if (text.empty())
                {
                    return {};
                }
                const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                    static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
                if (size <= 0)
                {
                    return {};
                }
                std::string result(static_cast<std::size_t>(size), '\0');
                WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                    result.data(), size, nullptr, nullptr);
                return result;
            }
        }

        ZufyUI::FontSpec make(float size, bool bold, bool italic, Role role,
            const std::wstring& familyOverride)
        {
            ZufyUI::FontSpec spec;
            spec.familyName = familyOverride.empty() ? family(role) : familyOverride;
            spec.size = size;
            spec.weight = bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
            spec.style = italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
            return spec;
        }

        const std::wstring& family(Role role)
        {
            const ResolvedFamilies& families = Families();
            switch (role)
            {
            case Role::LATIN:
                return families.latin;
            case Role::CODE:
                return families.code;
            case Role::UI:
            default:
                return families.ui;
            }
        }

        std::string familyUtf8(Role role)
        {
            return ToUtf8(family(role));
        }

        std::string resolveFamilyUtf8(const std::string& preferredUtf8, Role fallbackRole)
        {
            if (preferredUtf8.empty())
            {
                return familyUtf8(fallbackRole);
            }
            const std::wstring preferred = text::utf8ToWide(preferredUtf8);
            if (preferred.empty())
            {
                return familyUtf8(fallbackRole);
            }

            IDWriteFactory* factory = nullptr;
            if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&factory)))
                || factory == nullptr)
            {
                return familyUtf8(fallbackRole);
            }
            IDWriteFontCollection* collection = nullptr;
            bool available = false;
            if (SUCCEEDED(factory->GetSystemFontCollection(&collection, FALSE))
                && collection != nullptr)
            {
                available = IsFamilyAvailable(collection, preferred.c_str());
                collection->Release();
            }
            factory->Release();
            return available ? ToUtf8(preferred) : familyUtf8(fallbackRole);
        }
    }
}
