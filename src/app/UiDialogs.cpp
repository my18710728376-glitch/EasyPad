#include "UiDialogs.h"

#include "AppFonts.h"
#include "MathTypesetter.h"
#include "MermaidDiagramRenderer.h"
#include "UiTheme.h"
#include "core/MathFormula.h"
#include "core/MermaidFlowchart.h"
#include "core/MermaidSequence.h"
#include "core/MermaidValidation.h"
#include "core/ThemeConfig.h"
#include "core/TextUtils.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <utility>
#include <vector>
#include <windows.h>
#include <wrl/client.h>

#undef min
#undef max

namespace easypad
{
    namespace
    {
        thread_local std::vector<HWND> g_modalDialogStack;
        HHOOK g_modalMouseHook = nullptr;

        LRESULT CALLBACK ModalMouseProc(int code, WPARAM wParam, LPARAM lParam)
        {
            if (code >= 0 && wParam == WM_LBUTTONDOWN && !g_modalDialogStack.empty())
            {
                const auto* mouse = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
                const HWND top = g_modalDialogStack.back();
                if (mouse != nullptr && IsWindow(top))
                {
                    // 模态弹窗打开的原生子窗口（如系统取色器）属于同一 owner 链，
                    // 点击它们不等于“点击弹窗外部”，否则取色器一操作弹窗就会被关闭。
                    const HWND clicked = WindowFromPoint(mouse->pt);
                    if (clicked != nullptr && GetAncestor(clicked, GA_ROOTOWNER) == top)
                    {
                        return CallNextHookEx(g_modalMouseHook, code, wParam, lParam);
                    }
                    RECT rect{};
                    if (GetWindowRect(top, &rect) && !PtInRect(&rect, mouse->pt))
                    {
                        PostMessageW(top, WM_CLOSE, 0, 0);
                    }
                }
            }
            return CallNextHookEx(g_modalMouseHook, code, wParam, lParam);
        }

        class ModalOutsideClickGuard
        {
        public:
            explicit ModalOutsideClickGuard(HWND hwnd) : hwnd_(hwnd)
            {
                g_modalDialogStack.push_back(hwnd_);
                if (g_modalMouseHook == nullptr)
                {
                    g_modalMouseHook = SetWindowsHookExW(WH_MOUSE_LL, ModalMouseProc,
                        GetModuleHandleW(nullptr), 0);
                }
            }

            ~ModalOutsideClickGuard()
            {
                auto it = std::find(g_modalDialogStack.begin(), g_modalDialogStack.end(), hwnd_);
                if (it != g_modalDialogStack.end())
                {
                    g_modalDialogStack.erase(it);
                }
                if (g_modalDialogStack.empty() && g_modalMouseHook != nullptr)
                {
                    UnhookWindowsHookEx(g_modalMouseHook);
                    g_modalMouseHook = nullptr;
                }
            }

            ModalOutsideClickGuard(const ModalOutsideClickGuard&) = delete;
            ModalOutsideClickGuard& operator=(const ModalOutsideClickGuard&) = delete;

        private:
            HWND hwnd_ = nullptr;
        };

        // 查找替换窗口是常驻的非阻塞窗口：窗口显示期间再次按 Ctrl+F / Ctrl+H 时
        // 复用已有窗口并切换到对应选项卡，不再创建第二个弹窗。
        struct FindDialogReuseState
        {
            HWND hwnd = nullptr;
            std::function<void(bool)> activate;   // 参数：true = 查找页，false = 替换页
        };
        thread_local FindDialogReuseState g_findDialogReuse;

        // 编辑器内容由独立顶层浮窗承载（ZufyUIHwndOverlay）。点击编辑器会把浮窗抬到
        // 查找窗口之上，因此在前台切换到该浮窗时把查找窗口重新置前（不抢焦点）。
        thread_local HWND g_findDialogKeepAboveHwnd = nullptr;
        HWINEVENTHOOK g_findForegroundHook = nullptr;

        void CALLBACK FindDialogForegroundProc(HWINEVENTHOOK, DWORD event, HWND hwnd,
            LONG, LONG, DWORD, DWORD)
        {
            if (event != EVENT_SYSTEM_FOREGROUND || g_findDialogKeepAboveHwnd == nullptr)
            {
                return;
            }
            if (!IsWindow(g_findDialogKeepAboveHwnd) ||
                !IsWindowEnabled(g_findDialogKeepAboveHwnd))
            {
                return;
            }
            HWND root = GetAncestor(hwnd, GA_ROOT);
            if (root == nullptr)
            {
                return;
            }
            wchar_t className[64]{};
            if (GetClassNameW(root, className, 64) == 0 ||
                wcscmp(className, L"ZufyUIHwndOverlay") != 0)
            {
                return;
            }
            SetWindowPos(g_findDialogKeepAboveHwnd, HWND_TOP, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }

        ZufyUI::Color Hex(int rrggbb, float alpha = 1.0f)
        {
            return ZufyUI::Color::FromArgb(
                static_cast<uint8_t>(alpha * 255.0f + 0.5f),
                static_cast<uint8_t>((rrggbb >> 16) & 0xFF),
                static_cast<uint8_t>((rrggbb >> 8) & 0xFF),
                static_cast<uint8_t>(rrggbb & 0xFF));
        }

        ZufyUI::FontSpec Font(float size, bool bold = false, bool italic = false,
            fonts::Role role = fonts::Role::UI)
        {
            return fonts::make(size, bold, italic, role);
        }

        COLORREF ToColorRef(const ZufyUI::Color& color)
        {
            return RGB(
                static_cast<int>(color.r * 255.0f + 0.5f),
                static_cast<int>(color.g * 255.0f + 0.5f),
                static_cast<int>(color.b * 255.0f + 0.5f));
        }

        /** @brief ZufyUI 颜色转 0xRRGGBB（忽略透明度）。 */
        uint32_t RgbValue(const ZufyUI::Color& color)
        {
            const auto channel = [](float value)
            {
                return static_cast<uint32_t>(std::lround(
                    std::clamp(value, 0.0f, 1.0f) * 255.0f));
            };
            return (channel(color.r) << 16) | (channel(color.g) << 8) | channel(color.b);
        }

        std::shared_ptr<ZufyUI::Label> MakeLabel(const std::wstring& text, float size,
            ZufyUI::Color color, bool bold = false, fonts::Role role = fonts::Role::UI)
        {
            auto label = std::make_shared<ZufyUI::Label>(text);
            label->SetFont(Font(size, bold, false, role));
            label->SetTextColor(color);
            return label;
        }

        std::shared_ptr<ZufyUI::Button> MakePrimaryButton(const std::wstring& text, float width)
        {
            auto button = std::make_shared<ZufyUI::Button>(text);
            StyleDisabledButton(*button);
            button->SetWidth(width);
            button->SetHeight(36.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(7.0f);
            button->SetFont(Font(12.5f, true));
            button->SetAutoSizeToText(false);
            button->SetColors(GetUiPalette().accent, GetUiPalette().accentHover, GetUiPalette().accentPressed);
            button->SetTextColor(GetUiPalette().onAccent);
            button->SetIconColor(GetUiPalette().onAccent);
            return button;
        }

        /** @brief 按柔色强调色重绘次要按钮；关闭时回退到强调色淡染。 */
        void ApplySoftButtonColors(const std::shared_ptr<ZufyUI::Button>& button,
            const UiSoftAccent& soft, const UiPalette& palette = GetUiPalette())
        {
            if (button == nullptr)
            {
                return;
            }
            if (soft.enabled)
            {
                button->SetColors(soft.fill,
                    UiColor(MixThemeColor(soft.fillValue, soft.textValue, 0.08f)),
                    UiColor(MixThemeColor(soft.fillValue, soft.textValue, 0.16f)));
                button->SetTextColor(soft.text);
                return;
            }
            button->SetColors(
                UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.10f)),
                UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.18f)),
                UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.26f)));
            button->SetTextColor(palette.accentText);
        }

        std::shared_ptr<ZufyUI::Button> MakeSoftButton(const std::wstring& text, float width,
            SoftAccentSlot slot = SoftAccentSlot::SAGE)
        {
            auto button = std::make_shared<ZufyUI::Button>(text);
            StyleDisabledButton(*button);
            button->SetWidth(width);
            button->SetHeight(36.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(7.0f);
            button->SetFont(Font(12.5f, true));
            button->SetAutoSizeToText(false);
            ApplySoftButtonColors(button, GetUiPalette().soft[static_cast<int>(slot)]);
            return button;
        }

        std::shared_ptr<ZufyUI::Button> MakeGhostButton(const std::wstring& text, float width)
        {
            auto button = std::make_shared<ZufyUI::Button>(text);
            StyleDisabledButton(*button);
            button->SetWidth(width);
            button->SetHeight(36.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(7.0f);
            button->SetFont(Font(12.5f, true));
            button->SetAutoSizeToText(false);
            button->SetColors(GetUiPalette().surface, GetUiPalette().surfaceAlt,
                UiColor(MixThemeColor(GetUiPalette().surfaceValue, GetUiPalette().accentValue, 0.12f)));
            button->SetTextColor(GetUiPalette().text);
            return button;
        }

        std::shared_ptr<ZufyUI::Label> MakeKeycap(const std::wstring& text)
        {
            auto label = MakeLabel(text, 10.5f, GetUiPalette().textSecondary, false,
                fonts::Role::LATIN);
            label->SetBackgroundColor(GetUiPalette().surfaceAlt);
            label->SetBackgroundCornerRadius(6.0f);
            label->SetPadding(ZufyUI::Thickness(8, 3, 8, 3));
            return label;
        }

        std::shared_ptr<ZufyUI::RowBox> MakeKeycapRow(const std::vector<std::wstring>& keys)
        {
            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetSpacing(4.0f);
            row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            for (std::size_t i = 0; i < keys.size(); ++i)
            {
                if (i > 0)
                {
                    row->AddChild(MakeLabel(L"+", 10.5f, GetUiPalette().textSecondary));
                }
                row->AddChild(MakeKeycap(keys[i]));
            }
            return row;
        }

        std::shared_ptr<ZufyUI::Window> CreateModalWindow(ZufyUI::Window& owner, int width, int height,
            const std::wstring& title)
        {
            auto dialog = std::make_shared<ZufyUI::Window>();
            dialog->SetOwner(&owner);
            if (!dialog->Create(width, height, title))
            {
                return nullptr;
            }
            dialog->SetResizable(false);
            dialog->SetBackdrop(ZufyUI::Backdrop::None, 0xFF000000u | GetUiPalette().backgroundValue);
            const bool motion = UiMotionEnabled();
            dialog->SetTransitionDurations(motion ? 150 : 0, motion ? 95 : 0);

            auto titleBar = std::make_shared<ZufyUI::DefaultTitleBar>();
            titleBar->SetMinimizeVisible(false);
            titleBar->SetMaximizeVisible(false);
            titleBar->SetBackgroundColor(GetUiPalette().surface);
            titleBar->SetTitleColor(GetUiPalette().text);
            // The owner can change theme during a preview. Keep the glyph on the dialog palette.
            titleBar->GetCloseButton()->SetGlyphColor(GetUiPalette().text);
            dialog->SetCustomTitleBar(titleBar);

            dialog->SetBorderColor(ToColorRef(GetUiPalette().border));
            if (HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101)))
            {
                dialog->SetIcon(icon, icon);
            }
            // 由框架按 owner 所在显示器居中并夹取到工作区，避免手写物理像素/DIP 换算。
            dialog->SetPlacement(ZufyUI::Window::Placement::CenterOwner);
            return dialog;
        }

        void RunDialog(const std::shared_ptr<ZufyUI::Window>& dialog, ZufyUI::Window& owner,
            const std::shared_ptr<ZufyUI::UIElement>& focusTarget = nullptr,
            const ZufyUI::Thickness& margin = ZufyUI::Thickness(26, 18, 26, 18),
            float spacing = 14.0f, bool dismissOnOutside = true, bool blockOwner = true)
        {
            if (!dialog)
            {
                return;
            }
            if (auto root = dialog->GetRootColumnBox())
            {
                root->SetMargin(margin);
                root->SetSpacing(spacing);
            }
            dialog->SetCloseOnEscape(dismissOnOutside);
            dialog->Show();
            if (focusTarget)
            {
                dialog->FocusElement(focusTarget.get());
            }
            // 查找替换等常驻对话框只有点击关闭按钮才退出，忽略外部点击与 Esc。
            std::unique_ptr<ModalOutsideClickGuard> outsideClickGuard;
            if (dismissOnOutside)
            {
                outsideClickGuard = std::make_unique<ModalOutsideClickGuard>(dialog->GetHwnd());
            }
            // blockOwner=false：保持主界面可用（标签栏可切换文件），嵌套消息循环继续为弹窗服务。
            dialog->RunModal(&owner, blockOwner);
        }

        struct ShortcutEntry
        {
            const wchar_t* action;
            std::vector<std::wstring> keys;
        };

        std::shared_ptr<ZufyUI::Card> MakeShortcutCard(const std::wstring& title,
            ZufyUI::Icon icon, const std::vector<ShortcutEntry>& entries)
        {
            auto card = std::make_shared<ZufyUI::Card>();
            card->SetCornerRadius(9.0f);
            card->SetPadding(12.0f);
            card->SetShadow(false);
            card->SetBackgroundColor(GetUiPalette().surface);
            card->SetBorderColor(GetUiPalette().border);

            auto column = std::make_shared<ZufyUI::ColumnBox>();
            column->SetSpacing(8.0f);

            auto header = std::make_shared<ZufyUI::RowBox>();
            header->SetHeight(22.0f);
            header->SetSpacing(8.0f);
            header->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            auto iconLabel = MakeLabel(L"", 13.0f, GetUiPalette().accent);
            iconLabel->SetIcon(icon, 14.0f);
            header->AddChild(iconLabel);
            header->AddChild(MakeLabel(title, 12.5f, GetUiPalette().text, true));
            column->AddChild(header);

            for (const ShortcutEntry& entry : entries)
            {
                auto row = std::make_shared<ZufyUI::RowBox>();
                row->SetHeight(26.0f);
                row->SetSpacing(8.0f);
                row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
                auto action = MakeLabel(entry.action, 11.5f, GetUiPalette().textSecondary);
                action->SetWidth(104.0f);
                row->AddChild(action);
                auto stretch = std::make_shared<ZufyUI::Label>(L"");
                stretch->SetHeight(1.0f);
                stretch->SetHorizontalStretchWeight(1.0f);
                row->AddChild(stretch);
                row->AddChild(MakeKeycapRow(entry.keys));
                column->AddChild(row);
            }

            card->SetContent(column);
            return card;
        }

        std::shared_ptr<ZufyUI::RowBox> MakeInfoRow(ZufyUI::Icon icon, const std::wstring& key,
            const std::wstring& value)
        {
            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetHeight(28.0f);
            row->SetSpacing(10.0f);
            row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

            auto iconLabel = MakeLabel(L"", 14.0f, GetUiPalette().accent);
            iconLabel->SetIcon(icon, 15.0f);
            iconLabel->SetWidth(20.0f);
            row->AddChild(iconLabel);

            auto keyLabel = MakeLabel(key, 11.5f, GetUiPalette().textSecondary);
            keyLabel->SetWidth(74.0f);
            row->AddChild(keyLabel);

            row->AddChild(MakeLabel(value, 12.0f, GetUiPalette().text, false,
                fonts::Role::LATIN));
            return row;
        }

        ZufyUI::Color TransparentColor()
        {
            return ZufyUI::Color::FromArgb(0, 255, 255, 255);
        }

        /** @brief 圆角输入框：卡片负责描边与底色，内部 TextBox 透明并附带清空按钮。 */
        struct SearchField
        {
            std::shared_ptr<ZufyUI::Card> card;
            std::shared_ptr<ZufyUI::TextBox> box;
            std::shared_ptr<ZufyUI::Button> clear;
        };

        SearchField MakeSearchField(const std::wstring& placeholder,
            const std::wstring& initial)
        {
            SearchField field;
            field.card = std::make_shared<ZufyUI::Card>();
            field.card->SetHeight(32.0f);
            field.card->SetCornerRadius(8.0f);
            field.card->SetPadding(0.0f);
            field.card->SetShadow(false);
            field.card->SetBackgroundColor(GetUiPalette().background);
            field.card->SetBorderColor(GetUiPalette().border);

            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetSpacing(0.0f);
            row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            auto leading = std::make_shared<ZufyUI::Label>(L"");
            leading->SetWidth(10.0f);
            leading->SetHeight(1.0f);
            row->AddChild(leading);

            field.box = std::make_shared<ZufyUI::TextBox>();
            field.box->SetHeight(26.0f);
            field.box->SetPlaceholder(placeholder);
            field.box->SetFont(Font(12.5f));
            field.box->SetBackgroundColor(TransparentColor());
            field.box->SetBorderColor(TransparentColor());
            field.box->SetHoverBackgroundColor(TransparentColor());
            field.box->SetHoverBorderColor(TransparentColor());
            field.box->SetIndicatorColor(GetUiPalette().accent);
            field.box->SetTextColor(GetUiPalette().text);
            field.box->SetPlaceholderColor(GetUiPalette().textSecondary);
            field.box->SetSelectionColor(UiColor(GetUiPalette().accentValue, 0.28f));
            field.box->SetHorizontalStretchWeight(1.0f);
            if (!initial.empty())
            {
                field.box->SetText(initial);
                field.box->SelectAll();
            }
            row->AddChild(field.box);

            field.clear = std::make_shared<ZufyUI::Button>();
            field.clear->SetIcon(ZufyUI::Icon::Cancel, 14.0f);
            field.clear->SetIconColor(GetUiPalette().textSecondary);
            field.clear->SetWidth(24.0f);
            field.clear->SetHeight(24.0f);
            field.clear->SetPadding(0.0f);
            field.clear->SetCornerRadius(12.0f);
            field.clear->SetToolTip(L"清空");
            field.clear->SetColors(TransparentColor(), GetUiPalette().surfaceAlt, GetUiPalette().selected);
            row->AddChild(field.clear);
            auto trailing = std::make_shared<ZufyUI::Label>(L"");
            trailing->SetWidth(4.0f);
            trailing->SetHeight(1.0f);
            row->AddChild(trailing);

            field.card->SetContent(row);
            return field;
        }

        std::shared_ptr<ZufyUI::RowBox> MakeSearchFieldRow(const std::wstring& caption,
            const SearchField& field)
        {
            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetHeight(32.0f);
            row->SetSpacing(10.0f);
            row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            auto label = MakeLabel(caption, 12.0f, GetUiPalette().text);
            label->SetWidth(64.0f);
            row->AddChild(label);
            field.card->SetHorizontalStretchWeight(1.0f);
            row->AddChild(field.card);
            return row;
        }

        /** @brief 复选框与其标签分开布局：避免固定尺寸的 CheckBox 自身裁掉标签。 */
        struct SearchCheck
        {
            std::shared_ptr<ZufyUI::RowBox> row;
            std::shared_ptr<ZufyUI::CheckBox> check;
        };

        SearchCheck MakeSearchCheckBox(const std::wstring& text, bool checked)
        {
            SearchCheck item;
            item.check = std::make_shared<ZufyUI::CheckBox>(checked);
            item.check->SetSize(16.0f);
            item.check->SetCornerRadius(5.0f);
            item.check->SetBoxColor(GetUiPalette().accent);
            item.check->SetHoverBoxColor(GetUiPalette().accentHover);
            item.check->SetBorderColor(GetUiPalette().border);
            item.check->SetCheckColor(GetUiPalette().onAccent);

            item.row = std::make_shared<ZufyUI::RowBox>();
            item.row->SetHeight(20.0f);
            item.row->SetSpacing(6.0f);
            item.row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            item.row->AddChild(item.check);
            item.row->AddChild(MakeLabel(text, 12.0f, GetUiPalette().text));
            return item;
        }

        std::shared_ptr<ZufyUI::RowBox> MakeSearchOptionsRow(
            const SearchCheck& matchCase,
            const SearchCheck& wholeWord,
            const SearchCheck& regexMode,
            const SearchCheck& newlineMode)
        {
            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetHeight(20.0f);
            row->SetSpacing(16.0f);
            row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            row->AddChild(matchCase.row);
            row->AddChild(wholeWord.row);
            row->AddChild(regexMode.row);
            row->AddChild(newlineMode.row);
            return row;
        }

        std::shared_ptr<ZufyUI::ComboBox> MakeSearchScopeCombo(bool global)
        {
            auto combo = std::make_shared<ZufyUI::ComboBox>();
            combo->AddItem(L"当前文件");
            combo->AddItem(L"全部已打开文件");
            combo->SetSelectedIndex(global ? 1 : 0);
            combo->SetHeight(32.0f);
            combo->SetFont(Font(12.5f));
            combo->SetNormalBgColor(GetUiPalette().surface.ToD2D());
            combo->SetHoverBgColor(GetUiPalette().surfaceAlt.ToD2D());
            combo->SetHoverItemColor(GetUiPalette().surfaceAlt.ToD2D());
            combo->SetBorderColor(GetUiPalette().border.ToD2D());
            combo->SetIndicatorColor(GetUiPalette().textSecondary.ToD2D());
            combo->SetHorizontalStretchWeight(1.0f);
            return combo;
        }

        std::shared_ptr<ZufyUI::RowBox> MakeSearchScopeRow(
            const std::shared_ptr<ZufyUI::ComboBox>& combo)
        {
            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetHeight(32.0f);
            row->SetSpacing(10.0f);
            row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            auto label = MakeLabel(L"查找范围", 12.0f, GetUiPalette().text);
            label->SetWidth(64.0f);
            row->AddChild(label);
            row->AddChild(combo);
            return row;
        }

        /** @brief 白底描边次级按钮（设计稿「全部查找 / 全部替换」）。 */
        struct OutlineButtonRef
        {
            std::shared_ptr<ZufyUI::Card> card;
            std::shared_ptr<ZufyUI::Button> button;
        };

        OutlineButtonRef MakeOutlineButton(const std::wstring& text, float width)
        {
            OutlineButtonRef ref;
            ref.card = std::make_shared<ZufyUI::Card>();
            ref.card->SetWidth(width);
            ref.card->SetHeight(34.0f);
            ref.card->SetCornerRadius(10.0f);
            ref.card->SetPadding(1.0f);
            ref.card->SetShadow(false);
            ref.card->SetBackgroundColor(GetUiPalette().surface);
            ref.card->SetBorderColor(GetUiPalette().border);

            ref.button = std::make_shared<ZufyUI::Button>(text);
            ref.button->SetWidth(width - 2.0f);
            ref.button->SetHeight(32.0f);
            ref.button->SetPadding(0.0f);
            ref.button->SetCornerRadius(9.0f);
            ref.button->SetFont(Font(12.5f, true));
            ref.button->SetAutoSizeToText(false);
            ref.button->SetColors(GetUiPalette().surface, GetUiPalette().surfaceAlt, GetUiPalette().selected);
            ref.button->SetTextColor(GetUiPalette().text);
            ref.card->SetContent(ref.button);
            return ref;
        }

        std::shared_ptr<ZufyUI::Button> MakeDialogPrimaryButton(const std::wstring& text,
            float width)
        {
            auto button = std::make_shared<ZufyUI::Button>(text);
            StyleDisabledButton(*button);
            button->SetWidth(width);
            button->SetHeight(34.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(7.0f);
            button->SetFont(Font(12.5f, true));
            button->SetAutoSizeToText(false);
            button->SetColors(GetUiPalette().accent, GetUiPalette().accentHover, GetUiPalette().accentPressed);
            button->SetTextColor(GetUiPalette().onAccent);
            return button;
        }

        std::shared_ptr<ZufyUI::Label> MakeDialogDivider()
        {
            auto divider = MakeLabel(L"", 1.0f, GetUiPalette().divider);
            divider->SetHeight(1.0f);
            divider->SetBackgroundColor(GetUiPalette().divider);
            return divider;
        }

        std::shared_ptr<ZufyUI::Label> MakeVerticalSeparator()
        {
            auto separator = MakeLabel(L"", 1.0f, GetUiPalette().divider);
            separator->SetWidth(1.0f);
            separator->SetHeight(18.0f);
            separator->SetBackgroundColor(GetUiPalette().divider);
            return separator;
        }

        /** @brief 高级选项折叠区：常态仅显示一行入口，展开后展示使用说明。 */
        std::shared_ptr<ZufyUI::Button> MakeAdvancedToggle(
            const std::shared_ptr<ZufyUI::Card>& panel)
        {
            auto button = std::make_shared<ZufyUI::Button>(L"高级选项");
            button->SetIcon(ZufyUI::Icon::ChevronDown, 12.0f);
            button->SetIconColor(GetUiPalette().textSecondary);
            button->SetTextColor(GetUiPalette().textSecondary);
            button->SetFont(Font(12.0f));
            button->SetAutoSizeToText(true);
            button->SetHeight(24.0f);
            button->SetPadding(5.0f);
            button->SetCornerRadius(7.0f);
            button->SetColors(TransparentColor(), GetUiPalette().surfaceAlt, GetUiPalette().selected);
            button->SetToolTip(L"展开更多查找说明");
            button->Connect(button->Clicked, [button, panel]()
            {
                const bool show = !panel->IsVisible();
                panel->SetVisible(show);
                button->SetIcon(show ? ZufyUI::Icon::ChevronUp
                    : ZufyUI::Icon::ChevronDown, 13.0f);
                button->SetToolTip(show ? L"收起更多查找说明" : L"展开更多查找说明");
            });
            return button;
        }

        std::shared_ptr<ZufyUI::Card> MakeAdvancedPanel()
        {
            auto panel = std::make_shared<ZufyUI::Card>();
            panel->SetCornerRadius(8.0f);
            panel->SetPadding(8.0f);
            panel->SetShadow(false);
            panel->SetBackgroundColor(GetUiPalette().surfaceAlt);
            panel->SetBorderColor(GetUiPalette().divider);
            panel->SetContent(MakeLabel(
                L"换行匹配：用 \\n 表示换行；全部已打开文件：跨标签统计与替换。",
                11.0f, GetUiPalette().textSecondary));
            return panel;
        }

        /** @brief 公式 / Mermaid 对话框内的实时渲染预览面。 */
        class MarkdownObjectPreview final : public ZufyUI::UIElement
        {
        public:
            MarkdownObjectPreview()
            {
                SetFillWidth(true);
            }

            void SetKind(MarkdownObjectKind kind)
            {
                kind_ = kind;
                layoutReady_ = false;
                RequestRepaint();
            }

            void SetSource(const std::string& source, bool valid)
            {
                source_ = source;
                valid_ = valid;
                layoutReady_ = false;
                math_ = MathTypeset{};
                if (valid_ && kind_ != MarkdownObjectKind::MERMAID)
                {
                    math_ = typesetLatexMath(text::utf8ToWide(source_),
                        kind_ == MarkdownObjectKind::MATH_DISPLAY ? 22.0f : 18.0f);
                }
                RequestRepaint();
            }

            ZufyUI::Size MeasureOverride(const ZufyUI::Size& availableSize) override
            {
                const float width = GetWidth() > 0.0f ? GetWidth()
                    : std::max(120.0f, availableSize.width);
                const float height = GetHeight() > 0.0f ? GetHeight() : 220.0f;
                return ZufyUI::Size(width, height);
            }

            void Draw(ID2D1RenderTarget* rt) override
            {
                if (rt == nullptr || !IsVisible())
                {
                    return;
                }
                const ZufyUI::Rect rect = GetArrangedRect();
                if (rect.width <= 2.0f || rect.height <= 2.0f)
                {
                    return;
                }
                const UiPalette& palette = GetUiPalette();
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
                if (FAILED(rt->CreateSolidColorBrush(palette.surfaceAlt.ToD2D(), brush.GetAddressOf()))
                    || !brush)
                {
                    return;
                }
                const D2D1_ROUNDED_RECT panel = D2D1::RoundedRect(
                    D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height),
                    10.0f, 10.0f);
                rt->FillRoundedRectangle(panel, brush.Get());
                brush->SetColor(palette.border.ToD2D());
                rt->DrawRoundedRectangle(panel, brush.Get(), 1.0f);
                if (!valid_)
                {
                    return;
                }

                const ZufyUI::Rect inner(rect.x + 10.0f, rect.y + 10.0f,
                    std::max(1.0f, rect.width - 20.0f), std::max(1.0f, rect.height - 20.0f));
                if (kind_ == MarkdownObjectKind::MERMAID)
                {
                    EnsureMermaidLayout(inner.width);
                    const float layoutWidth = !flowLayout_.nodes.empty()
                        ? flowLayout_.width : sequenceLayout_.width;
                    const float layoutHeight = !flowLayout_.nodes.empty()
                        ? flowLayout_.height : sequenceLayout_.height;
                    if (layoutWidth <= 0.0f || layoutHeight <= 0.0f)
                    {
                        return;
                    }
                    const float scale = std::min(1.0f, std::min(inner.width / layoutWidth,
                        inner.height / layoutHeight));
                    const float originX = inner.x + (inner.width - layoutWidth * scale) * 0.5f;
                    const float originY = inner.y + (inner.height - layoutHeight * scale) * 0.5f;
                    D2D1_MATRIX_3X2_F oldTransform{};
                    rt->GetTransform(&oldTransform);
                    const D2D1_MATRIX_3X2_F transform = D2D1::Matrix3x2F::Scale(scale, scale)
                        * D2D1::Matrix3x2F::Translation(originX, originY);
                    rt->SetTransform(transform);
                    const MermaidDiagramPalette mermaidPalette = AppThemeMermaidPalette();
                    if (!flowLayout_.nodes.empty())
                    {
                        DrawMermaidFlowchartDiagram(rt, flowchart_, flowLayout_, 0.0f, 0.0f,
                            mermaidPalette);
                    }
                    else
                    {
                        DrawMermaidSequenceDiagram(rt, sequence_, sequenceLayout_, 0.0f, 0.0f,
                            mermaidPalette);
                    }
                    rt->SetTransform(oldTransform);
                    return;
                }
                if (!math_.valid())
                {
                    return;
                }
                const float formulaHeight = std::max(1.0f, math_.ascent + math_.descent);
                const float scale = std::min(1.0f, std::min(inner.width / math_.width,
                    inner.height / formulaHeight));
                const float originX = inner.x + (inner.width - math_.width * scale) * 0.5f;
                const float originY = inner.y + (inner.height - formulaHeight * scale) * 0.5f;
                D2D1_MATRIX_3X2_F oldTransform{};
                rt->GetTransform(&oldTransform);
                if (scale >= 0.999f)
                {
                    DrawMathTypeset(rt, math_, originX, originY + math_.ascent, palette.text);
                }
                else
                {
                    const D2D1_MATRIX_3X2_F transform = D2D1::Matrix3x2F::Scale(scale, scale)
                        * D2D1::Matrix3x2F::Translation(originX, originY);
                    rt->SetTransform(transform);
                    DrawMathTypeset(rt, math_, 0.0f, math_.ascent, palette.text);
                    rt->SetTransform(oldTransform);
                }
            }

        private:
            void EnsureMermaidLayout(float maxWidth)
            {
                if (layoutReady_ && std::fabs(maxWidth - layoutWidth_) < 0.5f)
                {
                    return;
                }
                layoutReady_ = true;
                layoutWidth_ = maxWidth;
                flowchart_ = MermaidFlowchart{};
                flowLayout_ = MermaidLayout{};
                sequence_ = MermaidSequence{};
                sequenceLayout_ = MermaidSequenceLayout{};
                if (parseMermaidFlowchart(source_, flowchart_))
                {
                    flowLayout_ = layoutMermaidFlowchart(flowchart_, maxWidth);
                }
                else if (parseMermaidSequence(source_, sequence_))
                {
                    sequenceLayout_ = layoutMermaidSequence(sequence_, maxWidth);
                }
            }

            MarkdownObjectKind kind_ = MarkdownObjectKind::MATH_DISPLAY;
            std::string source_;
            bool valid_ = false;
            bool layoutReady_ = false;
            float layoutWidth_ = -1.0f;
            MathTypeset math_;
            MermaidFlowchart flowchart_;
            MermaidLayout flowLayout_;
            MermaidSequence sequence_;
            MermaidSequenceLayout sequenceLayout_;
        };
    }

    void ShowAboutDialog(ZufyUI::Window& owner,
        const std::vector<ThemeLicenseEntry>& licenses)
    {
        auto dialog = CreateModalWindow(owner, 430, 528, L"关于 EasyPad");
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();
        root->SetMargin(ZufyUI::Thickness(26, 16, 26, 18));
        root->SetSpacing(14.0f);

        auto brand = std::make_shared<ZufyUI::RowBox>();
        brand->SetHeight(76.0f);
        brand->SetSpacing(16.0f);
        brand->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto tile = MakeLabel(L"", 36.0f, GetUiPalette().onAccent);
        tile->SetWidth(74.0f);
        tile->SetHeight(74.0f);
        tile->SetIcon(ZufyUI::Icon::Edit, 34.0f);
        tile->SetAlignment(ZufyUI::Label::HAlign::Center, ZufyUI::Label::VAlign::Center);
        tile->SetBackgroundColor(GetUiPalette().accent);
        tile->SetBackgroundCornerRadius(20.0f);
        brand->AddChild(tile);

        auto brandColumn = std::make_shared<ZufyUI::ColumnBox>();
        brandColumn->SetSpacing(4.0f);

        auto nameRow = std::make_shared<ZufyUI::RowBox>();
        nameRow->SetSpacing(10.0f);
        nameRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        nameRow->AddChild(MakeLabel(L"EasyPad", 26.0f, GetUiPalette().text, true,
            fonts::Role::LATIN));
        auto version = MakeLabel(L"v2.7.0", 10.5f, GetUiPalette().accentText, true,
            fonts::Role::LATIN);
        version->SetBackgroundColor(GetUiPalette().surfaceAlt);
        version->SetBackgroundCornerRadius(8.0f);
        version->SetPadding(ZufyUI::Thickness(8, 3, 8, 3));
        nameRow->AddChild(version);
        brandColumn->AddChild(nameRow);
        brandColumn->AddChild(MakeLabel(L"轻盈 · 简洁 · 高效的 Markdown 编辑器", 11.5f,
            GetUiPalette().textSecondary));
        brand->AddChild(brandColumn);
        root->AddChild(brand);

        auto divider = MakeLabel(L"", 1.0f, GetUiPalette().divider);
        divider->SetHeight(1.0f);
        divider->SetBackgroundColor(GetUiPalette().divider);
        root->AddChild(divider);

        root->AddChild(MakeInfoRow(ZufyUI::Icon::Info, L"开发信息", L"EasyPad Team"));
        root->AddChild(MakeInfoRow(ZufyUI::Icon::Mail, L"联系邮箱", L"support@easypad.dev"));
        root->AddChild(MakeInfoRow(ZufyUI::Icon::Link, L"项目主页",
            L"github.com/my18710728376-glitch/EasyPad"));

        auto featureCard = std::make_shared<ZufyUI::Card>();
        featureCard->SetCornerRadius(12.0f);
        featureCard->SetPadding(14.0f);
        featureCard->SetShadow(false);
        featureCard->SetBackgroundColor(GetUiPalette().surfaceAlt);
        featureCard->SetBorderColor(GetUiPalette().border);
        auto featureColumn = std::make_shared<ZufyUI::ColumnBox>();
        featureColumn->SetSpacing(6.0f);
        featureColumn->AddChild(MakeLabel(L"功能特性", 12.0f, GetUiPalette().text, true));
        featureColumn->AddChild(MakeLabel(L"· Markdown 实时预览与列表自动续写", 11.0f,
            GetUiPalette().textSecondary));
        featureColumn->AddChild(MakeLabel(L"· 表格与代码块插入、编辑、合并及语法着色", 11.0f,
            GetUiPalette().textSecondary));
        featureColumn->AddChild(MakeLabel(L"· JSON / YAML 格式化、校验与错误定位", 11.0f,
            GetUiPalette().textSecondary));
        featureColumn->AddChild(MakeLabel(L"· 六套编辑器主题、编码与换行自动识别", 11.0f,
            GetUiPalette().textSecondary));
        featureColumn->AddChild(MakeLabel(L"支持格式：TXT / Markdown / JSON / YAML / 常用代码文本",
            11.0f, GetUiPalette().textSecondary));
        featureCard->SetContent(featureColumn);
        root->AddChild(featureCard);

        auto stretch = std::make_shared<ZufyUI::Label>(L"");
        stretch->SetHeight(1.0f);
        stretch->SetVerticalStretchWeight(1.0f);
        root->AddChild(stretch);

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(38.0f);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto copyright = MakeLabel(L"© 2026 EasyPad. 保留所有权利。", 10.5f, GetUiPalette().textSecondary);
        copyright->SetHorizontalStretchWeight(1.0f);
        footer->AddChild(copyright);
        auto licenseButton = MakeGhostButton(L"开源许可", 96.0f);
        licenseButton->SetHeight(34.0f);
        ZufyUI::Window* aboutDialog = dialog.get();
        licenseButton->Connect(licenseButton->Clicked, [aboutDialog, licenses]()
        {
            if (aboutDialog != nullptr)
            {
                ShowThemeLicensesDialog(*aboutDialog, licenses);
            }
        });
        footer->AddChild(licenseButton);
        auto ok = MakePrimaryButton(L"确定", 92.0f);
        ok->Connect(ok->Clicked, [dialog]() { dialog->Close(); });
        footer->AddChild(ok);
        root->AddChild(footer);

        RunDialog(dialog, owner);
    }

    void ShowShortcutsDialog(ZufyUI::Window& owner)
    {
        auto dialog = CreateModalWindow(owner, 760, 560, L"快捷键");
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();
        root->SetMargin(ZufyUI::Thickness(24, 12, 24, 16));
        root->SetSpacing(12.0f);

        auto tabRow = std::make_shared<ZufyUI::RowBox>();
        tabRow->SetHeight(34.0f);
        tabRow->SetSpacing(8.0f);
        tabRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto editTab = std::make_shared<ZufyUI::Button>(L"编辑快捷键");
        auto viewTab = std::make_shared<ZufyUI::Button>(L"视图快捷键");
        for (const std::shared_ptr<ZufyUI::Button>& tab : { editTab, viewTab })
        {
            tab->SetWidth(104.0f);
            tab->SetHeight(32.0f);
            tab->SetPadding(0.0f);
            tab->SetCornerRadius(8.0f);
            tab->SetFont(Font(12.0f, true));
            tab->SetAutoSizeToText(false);
        }
        tabRow->AddChild(editTab);
        tabRow->AddChild(viewTab);
        root->AddChild(tabRow);

        const std::vector<ShortcutEntry> editing = {
            { L"新建文件", { L"Ctrl", L"N" } },
            { L"新建 Markdown", { L"Ctrl", L"Shift", L"N" } },
            { L"打开文件", { L"Ctrl", L"O" } },
            { L"保存文件", { L"Ctrl", L"S" } },
            { L"另存为", { L"Ctrl", L"Shift", L"S" } },
            { L"撤销", { L"Ctrl", L"Z" } },
            { L"重做", { L"Ctrl", L"Y" } }
        };
        const std::vector<ShortcutEntry> formatting = {
            { L"加粗", { L"Ctrl", L"B" } },
            { L"斜体", { L"Ctrl", L"I" } },
            { L"代码", { L"Ctrl", L"`" } },
            { L"链接", { L"Ctrl", L"K" } },
            { L"插入表格", { L"Ctrl", L"T" } },
            { L"插入代码块", { L"Ctrl", L"Shift", L"C" } }
        };
        const std::vector<ShortcutEntry> viewing = {
            { L"显示/隐藏最近文件侧边栏", { L"Ctrl", L"Shift", L"L" } },
            { L"显示/隐藏侧边栏", { L"Ctrl", L"Shift", L"B" } },
            { L"切换预览", { L"Ctrl", L"Shift", L"V" } },
            { L"所见即所得模式", { L"Ctrl", L"Shift", L"W" } },
            { L"自动换行", { L"Alt", L"Z" } },
            { L"全部折叠", { L"Alt", L"0" } },
            { L"全部展开", { L"Alt", L"Shift", L"0" } },
            { L"折叠当前层级", { L"Ctrl", L"Alt", L"F" } },
            { L"展开当前层级", { L"Ctrl", L"Alt", L"Shift", L"F" } },
            { L"下一个标签", { L"Ctrl", L"Tab" } },
            { L"上一个标签", { L"Ctrl", L"Shift", L"Tab" } },
            { L"关闭标签", { L"Ctrl", L"W" } },
            { L"文档对比", { L"Ctrl", L"Shift", L"D" } }
        };
        const std::vector<ShortcutEntry> other = {
            { L"查找", { L"Ctrl", L"F" } },
            { L"替换", { L"Ctrl", L"H" } },
            { L"格式化数据", { L"Ctrl", L"Shift", L"F" } },
            { L"校验数据", { L"Ctrl", L"Shift", L"K" } },
            { L"显示快捷键", { L"Ctrl", L"/" } },
            { L"从磁盘重新加载", { L"F5" } },
            { L"退出程序", { L"Alt", L"F4" } }
        };

        auto makeCardColumn = [](const std::shared_ptr<ZufyUI::Card>& card)
        {
            auto column = std::make_shared<ZufyUI::ColumnBox>();
            column->SetSpacing(12.0f);
            column->SetHorizontalStretchWeight(1.0f);
            column->SetVerticalStretchWeight(1.0f);
            column->AddChild(card);
            auto stretch = std::make_shared<ZufyUI::Label>(L"");
            stretch->SetHeight(1.0f);
            stretch->SetVerticalStretchWeight(1.0f);
            column->AddChild(stretch);
            return column;
        };

        auto editPane = std::make_shared<ZufyUI::RowBox>();
        editPane->SetSpacing(16.0f);
        editPane->SetVerticalStretchWeight(1.0f);
        editPane->AddChild(makeCardColumn(
            MakeShortcutCard(L"编辑操作", ZufyUI::Icon::Edit, editing)));
        editPane->AddChild(makeCardColumn(
            MakeShortcutCard(L"文本格式", ZufyUI::Icon::Edit, formatting)));

        auto viewPane = std::make_shared<ZufyUI::RowBox>();
        viewPane->SetSpacing(16.0f);
        viewPane->SetVerticalStretchWeight(1.0f);
        viewPane->AddChild(makeCardColumn(
            MakeShortcutCard(L"视图操作", ZufyUI::Icon::View, viewing)));
        viewPane->AddChild(makeCardColumn(
            MakeShortcutCard(L"其他功能", ZufyUI::Icon::Settings, other)));

        auto contentHost = std::make_shared<ZufyUI::ColumnBox>();
        contentHost->SetVerticalStretchWeight(1.0f);
        contentHost->AddChild(editPane);
        contentHost->AddChild(viewPane);
        viewPane->SetVisible(false);
        root->AddChild(contentHost);

        auto applyTabStyle = [editTab, viewTab](bool editActive)
        {
            editTab->SetColors(editActive ? GetUiPalette().surfaceAlt : GetUiPalette().surface,
                UiColor(MixThemeColor(GetUiPalette().surfaceValue, GetUiPalette().accentValue, 0.14f)),
                UiColor(MixThemeColor(GetUiPalette().surfaceValue, GetUiPalette().accentValue, 0.22f)));
            editTab->SetTextColor(editActive ? GetUiPalette().accentText : GetUiPalette().textSecondary);
            viewTab->SetColors(!editActive ? GetUiPalette().surfaceAlt : GetUiPalette().surface,
                UiColor(MixThemeColor(GetUiPalette().surfaceValue, GetUiPalette().accentValue, 0.14f)),
                UiColor(MixThemeColor(GetUiPalette().surfaceValue, GetUiPalette().accentValue, 0.22f)));
            viewTab->SetTextColor(!editActive ? GetUiPalette().accentText : GetUiPalette().textSecondary);
        };
        applyTabStyle(true);

        editTab->Connect(editTab->Clicked, [editPane, viewPane, applyTabStyle]()
        {
            editPane->SetVisible(true);
            viewPane->SetVisible(false);
            applyTabStyle(true);
        });
        viewTab->Connect(viewTab->Clicked, [editPane, viewPane, applyTabStyle]()
        {
            editPane->SetVisible(false);
            viewPane->SetVisible(true);
            applyTabStyle(false);
        });

        auto hint = std::make_shared<ZufyUI::Card>();
        hint->SetHeight(48.0f);
        hint->SetCornerRadius(10.0f);
        hint->SetPadding(8.0f);
        hint->SetShadow(false);
        hint->SetBackgroundColor(GetUiPalette().surfaceAlt);
        hint->SetBorderColor(GetUiPalette().border);
        auto hintRow = std::make_shared<ZufyUI::RowBox>();
        hintRow->SetSpacing(8.0f);
        hintRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto hintIcon = MakeLabel(L"", 12.0f, GetUiPalette().accent);
        hintIcon->SetIcon(ZufyUI::Icon::Info, 14.0f);
        hintRow->AddChild(hintIcon);
        auto hintText = MakeLabel(L"提示：快捷键分全局与编辑器内两类，完整说明请参考官方文档", 11.0f, GetUiPalette().textSecondary);
        hintText->SetHorizontalStretchWeight(1.0f);
        hintRow->AddChild(hintText);
        auto ok = MakePrimaryButton(L"确定", 88.0f);
        ok->SetHeight(32.0f);
        ok->Connect(ok->Clicked, [dialog]() { dialog->Close(); });
        hintRow->AddChild(ok);
        hint->SetContent(hintRow);
        root->AddChild(hint);

        RunDialog(dialog, owner);
    }

    void ShowFindReplaceDialog(ZufyUI::Window& owner, FindReplaceHost host, bool startOnReplace)
    {
        // 窗口已存在则直接复用：切到对应选项卡并置前，避免重复弹窗。
        if (g_findDialogReuse.hwnd != nullptr && IsWindow(g_findDialogReuse.hwnd))
        {
            if (g_findDialogReuse.activate)
            {
                g_findDialogReuse.activate(!startOnReplace);
            }
            return;
        }

        auto dialog = CreateModalWindow(owner, 564, 368, L"查找与替换");
        if (!dialog)
        {
            return;
        }

        // 内部页眉同时提供拖动区和关闭按钮。
        dialog->SetTitleBarVisible(false);
        // 拖动时把窗口限制在主窗口客户区内，保证不会被拖出主界面可视区域。
        dialog->SetMoveBounds(ZufyUI::Window::MoveBounds::OwnerClient);

        // 每个选项卡拥有独立的控件与状态，只共享后端搜索/替换能力。
        struct Pane
        {
            std::shared_ptr<ZufyUI::ColumnBox> root;
            std::shared_ptr<ZufyUI::TextBox> query;
            std::shared_ptr<ZufyUI::TextBox> replacement;
            std::function<void()> refresh;
        };

        auto makePaneRoot = []()
        {
            auto pane = std::make_shared<ZufyUI::ColumnBox>();
            pane->SetSpacing(6.0f);
            pane->SetVerticalStretchWeight(1.0f);
            return pane;
        };

        auto makeStatusLabel = []()
        {
            auto label = MakeLabel(L"", 11.0f, GetUiPalette().textSecondary);
            label->SetHeight(18.0f);
            label->SetHorizontalStretchWeight(1.0f);
            return label;
        };

        auto makeSpacer = []()
        {
            auto spacer = std::make_shared<ZufyUI::Label>(L"");
            spacer->SetHeight(1.0f);
            spacer->SetVerticalStretchWeight(1.0f);
            return spacer;
        };

        auto bindClearButton = [dialog](const std::shared_ptr<ZufyUI::Button>& clear,
            const std::shared_ptr<ZufyUI::TextBox>& box)
        {
            clear->Connect(clear->Clicked, [dialog, box]()
            {
                box->SetText(L"");
                dialog->FocusElement(box.get());
            });
        };

        auto buildFindPane = [host, dialog, makePaneRoot, makeStatusLabel, makeSpacer,
            bindClearButton]() -> Pane
        {
            Pane pane;
            pane.root = makePaneRoot();

            auto queryField = MakeSearchField(L"请输入要查找的内容", host.initialQuery);
            pane.query = queryField.box;
            pane.root->AddChild(MakeSearchFieldRow(L"查找内容", queryField));

            auto scopeCombo = MakeSearchScopeCombo(host.initialOptions.global);
            pane.root->AddChild(MakeSearchScopeRow(scopeCombo));

            auto matchCase = MakeSearchCheckBox(L"区分大小写", host.initialOptions.matchCase);
            auto wholeWord = MakeSearchCheckBox(L"全字匹配", host.initialOptions.wholeWord);
            auto regexMode = MakeSearchCheckBox(L"正则表达式", host.initialOptions.useRegex);
            auto newlineMode = MakeSearchCheckBox(L"换行匹配（\\n）",
                host.initialOptions.newlineMode);
            pane.root->AddChild(MakeSearchOptionsRow(matchCase, wholeWord, regexMode, newlineMode));

            auto advancedPanel = MakeAdvancedPanel();
            auto advancedButton = MakeAdvancedToggle(advancedPanel);
            advancedPanel->SetVisible(false);
            auto advancedRow = std::make_shared<ZufyUI::RowBox>();
            advancedRow->SetHeight(22.0f);
            advancedRow->SetSpacing(0.0f);
            advancedRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            advancedRow->AddChild(advancedButton);
            auto advancedStretch = std::make_shared<ZufyUI::Label>(L"");
            advancedStretch->SetHeight(1.0f);
            advancedStretch->SetHorizontalStretchWeight(1.0f);
            advancedRow->AddChild(advancedStretch);
            pane.root->AddChild(advancedRow);
            pane.root->AddChild(advancedPanel);

            pane.root->AddChild(makeSpacer());
            pane.root->AddChild(MakeDialogDivider());

            auto status = makeStatusLabel();
            auto footer = std::make_shared<ZufyUI::RowBox>();
            footer->SetHeight(34.0f);
            footer->SetSpacing(8.0f);
            footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            footer->AddChild(status);

            auto allButton = MakeOutlineButton(L"全部查找", 122.0f);
            footer->AddChild(allButton.card);
            footer->AddChild(MakeVerticalSeparator());
            auto nextButton = MakeDialogPrimaryButton(L"查找下一个", 138.0f);
            footer->AddChild(nextButton);
            pane.root->AddChild(footer);

            auto readOptions = [matchCase, wholeWord, regexMode, newlineMode, scopeCombo]()
            {
                SearchOptions options;
                options.matchCase = matchCase.check->IsChecked();
                options.wholeWord = wholeWord.check->IsChecked();
                options.useRegex = regexMode.check->IsChecked();
                options.newlineMode = newlineMode.check->IsChecked();
                options.global = scopeCombo->GetSelectedIndex() == 1;
                return options;
            };

            auto queryBox = pane.query;
            auto refresh = [host, queryBox, status, readOptions]()
            {
                const std::wstring query = queryBox->GetText();
                if (query.empty())
                {
                    status->SetText(L"");
                    return;
                }
                const SearchOptions options = readOptions();
                if (options.useRegex)
                {
                    std::string regexError;
                    if (!text::isValidRegex(text::wideToUtf8(query), &regexError))
                    {
                        status->SetText(L"正则表达式无效：" + text::utf8ToWide(regexError));
                        return;
                    }
                }
                const int count = host.countAll ? host.countAll(query, options) : 0;
                status->SetText((options.global
                    ? std::wstring(L"全部已打开文件 · ")
                    : std::wstring(L"当前文件 · "))
                    + L"匹配 " + std::to_wstring(count) + L" 处");
                if (options.global && host.refreshGlobalResults)
                {
                    host.refreshGlobalResults(query, options);
                }
            };
            pane.refresh = refresh;

            allButton.button->Connect(allButton.button->Clicked,
                [host, queryBox, status, readOptions, dialog]()
            {
                const std::wstring query = queryBox->GetText();
                if (query.empty())
                {
                    status->SetText(L"请输入查找内容");
                    return;
                }
                const SearchOptions options = readOptions();
                if (options.global && host.showGlobalResults)
                {
                    const int count = host.showGlobalResults(query, options);
                    status->SetText(L"已在底部列出 " + std::to_wstring(count) + L" 处匹配");
                    dialog->FocusElement(queryBox.get());
                    return;
                }
                const int count = host.findAll ? host.findAll(query, options) : 0;
                status->SetText(options.global
                    ? std::wstring(L"全部已打开文件 · 匹配 ")
                        + std::to_wstring(count) + L" 处"
                    : std::wstring(L"已高亮 ") + std::to_wstring(count) + L" 处匹配");
                dialog->FocusElement(queryBox.get());
            });

            nextButton->Connect(nextButton->Clicked,
                [host, queryBox, status, readOptions, dialog]()
            {
                const std::wstring query = queryBox->GetText();
                if (query.empty())
                {
                    status->SetText(L"请输入查找内容");
                    return;
                }
                const SearchHit hit = host.findNext
                    ? host.findNext(query, readOptions())
                    : SearchHit{};
                if (!hit.found)
                {
                    status->SetText(L"未找到匹配");
                }
                else if (!hit.location.empty())
                {
                    status->SetText(L"已定位：" + hit.location);
                }
                else
                {
                    status->SetText(L"已定位匹配");
                }
                dialog->FocusElement(queryBox.get());
            });

            bindClearButton(queryField.clear, queryBox);
            queryBox->Connect(queryBox->TextChanged,
                [refresh](const std::wstring&) { refresh(); });
            queryBox->Connect(queryBox->ReturnPressed,
                [nextButton]() { nextButton->Clicked.Fire(); });
            matchCase.check->Connect(matchCase.check->Toggled, [refresh](bool) { refresh(); });
            wholeWord.check->Connect(wholeWord.check->Toggled, [refresh](bool) { refresh(); });
            regexMode.check->Connect(regexMode.check->Toggled, [refresh](bool) { refresh(); });
            newlineMode.check->Connect(newlineMode.check->Toggled, [refresh](bool) { refresh(); });
            scopeCombo->Connect(scopeCombo->SelectionChanged, [refresh](int) { refresh(); });
            return pane;
        };

        auto buildReplacePane = [host, dialog, makePaneRoot, makeStatusLabel, makeSpacer,
            bindClearButton]() -> Pane
        {
            Pane pane;
            pane.root = makePaneRoot();

            auto queryField = MakeSearchField(L"请输入要查找的内容", host.initialQuery);
            pane.query = queryField.box;
            pane.root->AddChild(MakeSearchFieldRow(L"查找内容", queryField));

            auto replacementField = MakeSearchField(L"请输入替换文本", host.initialReplacement);
            pane.replacement = replacementField.box;
            pane.root->AddChild(MakeSearchFieldRow(L"替换为", replacementField));

            auto scopeCombo = MakeSearchScopeCombo(host.initialOptions.global);
            pane.root->AddChild(MakeSearchScopeRow(scopeCombo));

            auto matchCase = MakeSearchCheckBox(L"区分大小写", host.initialOptions.matchCase);
            auto wholeWord = MakeSearchCheckBox(L"全字匹配", host.initialOptions.wholeWord);
            auto regexMode = MakeSearchCheckBox(L"正则表达式", host.initialOptions.useRegex);
            auto newlineMode = MakeSearchCheckBox(L"换行匹配（\\n）",
                host.initialOptions.newlineMode);
            pane.root->AddChild(MakeSearchOptionsRow(matchCase, wholeWord, regexMode, newlineMode));

            auto advancedPanel = MakeAdvancedPanel();
            auto advancedButton = MakeAdvancedToggle(advancedPanel);
            advancedPanel->SetVisible(false);
            auto advancedRow = std::make_shared<ZufyUI::RowBox>();
            advancedRow->SetHeight(22.0f);
            advancedRow->SetSpacing(0.0f);
            advancedRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            advancedRow->AddChild(advancedButton);
            auto advancedStretch = std::make_shared<ZufyUI::Label>(L"");
            advancedStretch->SetHeight(1.0f);
            advancedStretch->SetHorizontalStretchWeight(1.0f);
            advancedRow->AddChild(advancedStretch);
            pane.root->AddChild(advancedRow);
            pane.root->AddChild(advancedPanel);

            pane.root->AddChild(makeSpacer());
            pane.root->AddChild(MakeDialogDivider());

            auto status = makeStatusLabel();
            auto footer = std::make_shared<ZufyUI::RowBox>();
            footer->SetHeight(34.0f);
            footer->SetSpacing(8.0f);
            footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            footer->AddChild(status);

            auto allButton = MakeOutlineButton(L"全部替换", 122.0f);
            footer->AddChild(allButton.card);
            footer->AddChild(MakeVerticalSeparator());
            auto nextButton = MakeDialogPrimaryButton(L"替换下一个", 138.0f);
            footer->AddChild(nextButton);
            pane.root->AddChild(footer);

            auto readOptions = [matchCase, wholeWord, regexMode, newlineMode, scopeCombo]()
            {
                SearchOptions options;
                options.matchCase = matchCase.check->IsChecked();
                options.wholeWord = wholeWord.check->IsChecked();
                options.useRegex = regexMode.check->IsChecked();
                options.newlineMode = newlineMode.check->IsChecked();
                options.global = scopeCombo->GetSelectedIndex() == 1;
                return options;
            };

            auto queryBox = pane.query;
            auto replacementBox = pane.replacement;
            auto refresh = [host, queryBox, status, readOptions]()
            {
                const std::wstring query = queryBox->GetText();
                if (query.empty())
                {
                    status->SetText(L"");
                    return;
                }
                const SearchOptions options = readOptions();
                if (options.useRegex)
                {
                    std::string regexError;
                    if (!text::isValidRegex(text::wideToUtf8(query), &regexError))
                    {
                        status->SetText(L"正则表达式无效：" + text::utf8ToWide(regexError));
                        return;
                    }
                }
                const int count = host.countAll ? host.countAll(query, options) : 0;
                status->SetText((options.global
                    ? std::wstring(L"全部已打开文件 · ")
                    : std::wstring(L"当前文件 · "))
                    + L"匹配 " + std::to_wstring(count) + L" 处");
                if (options.global && host.refreshGlobalResults)
                {
                    host.refreshGlobalResults(query, options);
                }
            };
            pane.refresh = refresh;

            nextButton->Connect(nextButton->Clicked,
                [host, queryBox, replacementBox, status, readOptions, refresh, dialog]()
            {
                const std::wstring query = queryBox->GetText();
                if (query.empty())
                {
                    status->SetText(L"请输入查找内容");
                    return;
                }
                const SearchOptions options = readOptions();
                const int replaced = host.replaceCurrent
                    ? host.replaceCurrent(query, replacementBox->GetText(), options)
                    : 0;
                if (host.findNext)
                {
                    host.findNext(query, options);
                }
                refresh();
                status->SetText(replaced > 0 ? L"已替换 1 处" : L"未找到匹配");
                dialog->FocusElement(queryBox.get());
            });

            allButton.button->Connect(allButton.button->Clicked,
                [host, queryBox, replacementBox, status, readOptions, refresh, dialog]()
            {
                const std::wstring query = queryBox->GetText();
                if (query.empty())
                {
                    status->SetText(L"请输入查找内容");
                    return;
                }
                const SearchOptions options = readOptions();
                const int replaced = host.replaceAll
                    ? host.replaceAll(query, replacementBox->GetText(), options)
                    : 0;
                refresh();
                const std::wstring suffix = options.global ? L"（全部已打开文件）" : L"";
                status->SetText(L"已替换 " + std::to_wstring(replaced) + L" 处" + suffix);
                dialog->FocusElement(queryBox.get());
            });

            bindClearButton(queryField.clear, queryBox);
            bindClearButton(replacementField.clear, replacementBox);
            queryBox->Connect(queryBox->TextChanged,
                [refresh](const std::wstring&) { refresh(); });
            queryBox->Connect(queryBox->ReturnPressed,
                [nextButton]() { nextButton->Clicked.Fire(); });
            replacementBox->Connect(replacementBox->ReturnPressed,
                [nextButton]() { nextButton->Clicked.Fire(); });
            matchCase.check->Connect(matchCase.check->Toggled, [refresh](bool) { refresh(); });
            wholeWord.check->Connect(wholeWord.check->Toggled, [refresh](bool) { refresh(); });
            regexMode.check->Connect(regexMode.check->Toggled, [refresh](bool) { refresh(); });
            newlineMode.check->Connect(newlineMode.check->Toggled, [refresh](bool) { refresh(); });
            scopeCombo->Connect(scopeCombo->SelectionChanged, [refresh](int) { refresh(); });
            return pane;
        };

        const Pane findPane = buildFindPane();
        const Pane replacePane = buildReplacePane();

        // 页眉：放大镜 + 标题 + 关闭。页眉整行作为拖动区，关闭按钮保持可点击。
        auto header = std::make_shared<ZufyUI::RowBox>();
        header->SetHeight(24.0f);
        header->SetSpacing(8.0f);
        header->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        header->SetDraggable(true);
        auto headerIcon = MakeLabel(L"", 15.0f, GetUiPalette().accent);
        headerIcon->SetIcon(ZufyUI::Icon::Search, 18.0f);
        headerIcon->SetWidth(20.0f);
        headerIcon->SetDraggable(true);
        header->AddChild(headerIcon);
        auto headerTitle = MakeLabel(L"查找与替换", 15.0f, GetUiPalette().text, true);
        headerTitle->SetDraggable(true);
        header->AddChild(headerTitle);
        auto headerStretch = std::make_shared<ZufyUI::Label>(L"");
        headerStretch->SetHeight(24.0f);
        headerStretch->SetHorizontalStretchWeight(1.0f);
        headerStretch->SetDraggable(true);
        header->AddChild(headerStretch);
        auto closeButton = std::make_shared<ZufyUI::Button>();
        closeButton->SetIcon(ZufyUI::Icon::Close, 12.0f);
        closeButton->SetIconColor(GetUiPalette().textSecondary);
        closeButton->SetWidth(24.0f);
        closeButton->SetHeight(24.0f);
        closeButton->SetPadding(0.0f);
        closeButton->SetCornerRadius(12.0f);
        closeButton->SetToolTip(L"关闭");
        closeButton->SetColors(TransparentColor(), GetUiPalette().surfaceAlt, GetUiPalette().selected);
        closeButton->Connect(closeButton->Clicked, [dialog]() { dialog->Close(); });
        header->AddChild(closeButton);

        // 药丸式选项卡：浅紫轨道 + 白色激活块 + 底部紫色指示条。
        struct TabPill
        {
            std::shared_ptr<ZufyUI::ColumnBox> column;
            std::shared_ptr<ZufyUI::Button> button;
            std::shared_ptr<ZufyUI::Label> underline;
        };
        auto makePill = [](ZufyUI::Icon icon, const std::wstring& text) -> TabPill
        {
            TabPill pill;
            pill.column = std::make_shared<ZufyUI::ColumnBox>();
            pill.column->SetWidth(148.0f);
            pill.column->SetHeight(34.0f);
            pill.column->SetSpacing(1.0f);

            pill.button = std::make_shared<ZufyUI::Button>(text);
            pill.button->SetIcon(icon, 13.0f);
            pill.button->SetWidth(148.0f);
            pill.button->SetHeight(30.0f);
            pill.button->SetPadding(0.0f);
            pill.button->SetCornerRadius(6.0f);
            pill.button->SetFont(Font(12.5f, true));
            pill.button->SetAutoSizeToText(false);
            pill.column->AddChild(pill.button);

            auto underlineRow = std::make_shared<ZufyUI::RowBox>();
            underlineRow->SetWidth(148.0f);
            underlineRow->SetHeight(3.0f);
            underlineRow->SetJustify(ZufyUI::Justify::Center);
            pill.underline = MakeLabel(L"", 1.0f, GetUiPalette().accent);
            pill.underline->SetWidth(34.0f);
            pill.underline->SetHeight(2.0f);
            pill.underline->SetBackgroundColor(GetUiPalette().accent);
            pill.underline->SetBackgroundCornerRadius(1.0f);
            underlineRow->AddChild(pill.underline);
            pill.column->AddChild(underlineRow);
            return pill;
        };

        const TabPill findTab = makePill(ZufyUI::Icon::Search, L"查找");
        const TabPill replaceTab = makePill(static_cast<ZufyUI::Icon>(0xE8AB), L"替换");

        auto track = std::make_shared<ZufyUI::Card>();
        track->SetWidth(304.0f);
        track->SetHeight(40.0f);
        track->SetCornerRadius(8.0f);
        track->SetPadding(3.0f);
        track->SetShadow(false);
        track->SetBackgroundColor(GetUiPalette().surfaceAlt);
        track->SetBorderColor(TransparentColor());
        auto trackRow = std::make_shared<ZufyUI::RowBox>();
        trackRow->SetHeight(34.0f);
        trackRow->SetSpacing(0.0f);
        trackRow->AddChild(findTab.column);
        trackRow->AddChild(replaceTab.column);
        track->SetContent(trackRow);

        auto tabRow = std::make_shared<ZufyUI::RowBox>();
        tabRow->SetHeight(40.0f);
        tabRow->SetSpacing(0.0f);
        tabRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        tabRow->AddChild(track);
        auto tabStretch = std::make_shared<ZufyUI::Label>(L"");
        tabStretch->SetHeight(1.0f);
        tabStretch->SetHorizontalStretchWeight(1.0f);
        tabRow->AddChild(tabStretch);

        auto applyTabStyle = [findTab, replaceTab](bool findActive)
        {
            const auto style = [](const TabPill& pill, bool active)
            {
                if (active)
                {
                    pill.button->SetColors(GetUiPalette().surface, GetUiPalette().surfaceAlt, GetUiPalette().selected);
                    pill.button->SetTextColor(GetUiPalette().accentText);
                    pill.button->SetIconColor(GetUiPalette().accentText);
                }
                else
                {
                    pill.button->SetColors(GetUiPalette().surfaceAlt, GetUiPalette().surfaceAlt, GetUiPalette().selected);
                    pill.button->SetTextColor(GetUiPalette().textSecondary);
                    pill.button->SetIconColor(GetUiPalette().textSecondary);
                }
                pill.underline->SetVisible(active);
            };
            style(findTab, findActive);
            style(replaceTab, !findActive);
        };

        // 两个选项卡内容重叠放置，通过可见性切换。
        auto paneHost = std::make_shared<ZufyUI::ColumnBox>();
        paneHost->SetSpacing(0.0f);
        paneHost->SetHorizontalStretchWeight(1.0f);
        paneHost->SetVerticalStretchWeight(1.0f);
        paneHost->AddChild(findPane.root);
        paneHost->AddChild(replacePane.root);
        findPane.root->SetVisible(!startOnReplace);
        replacePane.root->SetVisible(startOnReplace);

        auto switchTab = [findPane, replacePane, applyTabStyle, dialog](bool findActive)
        {
            findPane.root->SetVisible(findActive);
            replacePane.root->SetVisible(!findActive);
            applyTabStyle(findActive);
            const Pane& active = findActive ? findPane : replacePane;
            if (active.refresh)
            {
                active.refresh();
            }
            if (active.query)
            {
                dialog->FocusElement(active.query.get());
            }
        };
        findTab.button->Connect(findTab.button->Clicked, [switchTab]() { switchTab(true); });
        replaceTab.button->Connect(replaceTab.button->Clicked,
            [switchTab]() { switchTab(false); });

        g_findDialogReuse.hwnd = dialog->GetHwnd();
        g_findDialogReuse.activate = [dialog, switchTab](bool findActive)
        {
            switchTab(findActive);
            dialog->Show();
            dialog->Raise();
            SetForegroundWindow(dialog->GetHwnd());
        };
        g_findDialogKeepAboveHwnd = dialog->GetHwnd();
        if (g_findForegroundHook == nullptr)
        {
            g_findForegroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND,
                EVENT_SYSTEM_FOREGROUND, nullptr, FindDialogForegroundProc,
                GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
        }

        auto content = std::make_shared<ZufyUI::ColumnBox>();
        content->SetSpacing(8.0f);
        content->SetMargin(ZufyUI::Thickness(28, 10, 28, 10));
        content->AddChild(header);
        content->AddChild(tabRow);
        content->AddChild(paneHost);

        auto card = std::make_shared<ZufyUI::Card>();
        card->SetCornerRadius(10.0f);
        card->SetPadding(0.0f);
        card->SetShadow(false);
        card->SetBackgroundColor(GetUiPalette().surface);
        card->SetBorderColor(GetUiPalette().border);
        card->SetHorizontalStretchWeight(1.0f);
        card->SetVerticalStretchWeight(1.0f);
        card->SetContent(content);

        dialog->GetRootColumnBox()->AddChild(card);

        applyTabStyle(!startOnReplace);
        if (startOnReplace)
        {
            replacePane.refresh();
        }
        else
        {
            findPane.refresh();
        }

        // 非阻塞显示：主界面（标签栏、菜单等）保持可用；窗口关闭后返回并恢复编辑器焦点。
        RunDialog(dialog, owner, startOnReplace ? replacePane.query : findPane.query,
            ZufyUI::Thickness(6, 6, 6, 6), 0.0f, false, false);
        if (g_findForegroundHook != nullptr)
        {
            UnhookWinEvent(g_findForegroundHook);
            g_findForegroundHook = nullptr;
        }
        g_findDialogKeepAboveHwnd = nullptr;
        g_findDialogReuse = FindDialogReuseState{};
    }

    std::wstring ShowRenameTabDialog(ZufyUI::Window& owner, const std::wstring& currentName)
    {
        std::wstring result;
        auto dialog = CreateModalWindow(owner, 420, 208, L"重命名标签");
        if (!dialog)
        {
            return result;
        }
        auto root = dialog->GetRootColumnBox();
        root->SetSpacing(10.0f);
        root->AddChild(MakeLabel(L"标签名称", 11.5f, GetUiPalette().textSecondary));

        auto edit = std::make_shared<ZufyUI::TextBox>();
        edit->SetText(currentName);
        edit->SetHeight(34.0f);
        edit->SetBackgroundColor(GetUiPalette().surface);
        edit->SetBorderColor(GetUiPalette().border);
        edit->SetTextColor(GetUiPalette().text);
        root->AddChild(edit);

        auto spacer = std::make_shared<ZufyUI::Label>(L"");
        spacer->SetHeight(1.0f);
        spacer->SetVerticalStretchWeight(1.0f);
        root->AddChild(spacer);

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(38.0f);
        footer->SetSpacing(10.0f);
        footer->SetJustify(ZufyUI::Justify::End);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto cancel = MakeGhostButton(L"取消", 88.0f);
        cancel->Connect(cancel->Clicked, [dialog]() { dialog->Close(); });
        footer->AddChild(cancel);

        auto confirm = MakePrimaryButton(L"确定", 88.0f);
        confirm->Connect(confirm->Clicked, [dialog, edit, &result]()
        {
            std::wstring name = edit->GetText();
            const std::size_t first = name.find_first_not_of(L" \t");
            const std::size_t last = name.find_last_not_of(L" \t");
            if (first == std::wstring::npos)
            {
                return;
            }
            name = name.substr(first, last - first + 1);
            result = name;
            dialog->Close();
        });
        footer->AddChild(confirm);
        root->AddChild(footer);

        edit->Connect(edit->ReturnPressed, [confirm]() { confirm->Clicked.Fire(); });

        RunDialog(dialog, owner);
        return result;
    }

    uint32_t ShowTabColorDialog(ZufyUI::Window& owner, uint32_t currentColor)
    {
        ZufyUI::ColorDialog::Options options;
        options.fullOpen = true;
        options.allowCustom = true;
        // 预设色：与内置柔色呼应的一组常见色，便于快速选择。
        for (const uint32_t preset : {
            0xE5574Fu, 0xE8A33Du, 0x8DA101u, 0x18BDB3u,
            0x3AA0FFu, 0x7C6BD6u, 0xD66FA8u, 0x607D8Bu })
        {
            options.custom.push_back(Hex(preset));
        }
        const uint32_t initial = (currentColor >> 24) == 0xFF
            ? (currentColor & 0xFFFFFFu) : GetUiPalette().accentValue;
        const auto picked = ZufyUI::ColorDialog::Pick(owner.GetHwnd(), Hex(initial), options);
        if (!picked)
        {
            return 0;
        }
        return 0xFF000000u | RgbValue(*picked);
    }

    void ShowThemeCenterDialog(ZufyUI::Window& owner, ThemeCenterHost host)
    {
        auto dialog = CreateModalWindow(owner, 796, 600, L"主题预览中心");
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();
        root->SetMargin(ZufyUI::Thickness(22, 12, 22, 16));
        root->SetSpacing(10.0f);
        if (host.items.empty())
        {
            return;
        }
        if (host.selected < 0 || host.selected >= static_cast<int>(host.items.size()))
        {
            host.selected = 0;
        }

        // ---- 顶部：跟随系统 + 强调色 ----
        auto header = std::make_shared<ZufyUI::RowBox>();
        header->SetHeight(30.0f);
        header->SetSpacing(12.0f);
        header->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        header->AddChild(MakeLabel(L"外观主题", 14.0f, GetUiPalette().text, true));

        auto follow = std::make_shared<ZufyUI::CheckBox>(host.followSystem);
        follow->SetLabel(L"跟随系统明暗模式");
        follow->SetLabelColor(GetUiPalette().textSecondary);
        follow->SetBoxColor(GetUiPalette().accent);
        follow->SetBorderColor(GetUiPalette().border);
        follow->SetCheckColor(GetUiPalette().onAccent);
        header->AddChild(follow);

        auto headerStretch = std::make_shared<ZufyUI::Label>(L"");
        headerStretch->SetHeight(1.0f);
        headerStretch->SetHorizontalStretchWeight(1.0f);
        header->AddChild(headerStretch);
        header->AddChild(MakeLabel(L"强调色", 11.0f, GetUiPalette().textSecondary));

        const uint32_t swatches[] = { 0x18BDB3, 0x3B82F6, 0x8B5CF6, 0x22C55E, 0xF59E0B, 0xEC4899 };
        std::vector<std::shared_ptr<ZufyUI::Button>> accentButtons;
        const wchar_t* accentNames[] = { L"青绿", L"蓝色", L"紫色", L"绿色", L"橙色", L"粉色" };
        auto selectAccent = [&](uint32_t color)
        {
            host.accent = color;
            for (size_t i = 0; i < accentButtons.size(); ++i)
            {
                accentButtons[i]->SetText(swatches[i] == color ? L"✓" : L"");
            }
        };
        for (uint32_t value : swatches)
        {
            auto swatch = std::make_shared<ZufyUI::Button>(L"");
            swatch->SetWidth(22.0f);
            swatch->SetHeight(22.0f);
            swatch->SetPadding(0.0f);
            swatch->SetCornerRadius(11.0f);
            swatch->SetAutoSizeToText(false);
            swatch->SetColors(UiColor(value), UiColor(MixThemeColor(value, 0xFFFFFF, 0.2f)),
                UiColor(MixThemeColor(value, 0x000000, 0.2f)));
            const std::wstring name = std::wstring(L"强调色 · ") + accentNames[accentButtons.size()];
            swatch->SetAccessibleName(name);
            swatch->SetToolTip(name);
            swatch->SetTextColor(UiColor(DeriveSoftAccentFillText(value, 0xFFFFFFu)));
            swatch->SetFont(Font(13.0f, true));
            accentButtons.push_back(swatch);
            swatch->Connect(swatch->Clicked, [value, &host, &selectAccent]()
            {
                selectAccent(value);
                if (host.onAccent)
                {
                    host.onAccent(value);
                }
            });
            header->AddChild(swatch);
        }
        selectAccent(host.accent);
        auto resetAccent = MakeGhostButton(L"默认", 54.0f);
        resetAccent->SetHeight(24.0f);
        resetAccent->SetCornerRadius(12.0f);
        resetAccent->Connect(resetAccent->Clicked, [&host, &selectAccent]()
        {
            selectAccent(0);
            if (host.onAccent)
            {
                host.onAccent(0);
            }
        });
        header->AddChild(resetAccent);
        root->AddChild(header);

        // ---- 柔色强调色：每项独立开关 + 取色器，顺序按视觉舒适度排列 ----
        struct SoftRowUi
        {
            std::shared_ptr<ZufyUI::ToggleSwitch> toggle;
            std::shared_ptr<ZufyUI::Button> swatch;
            std::shared_ptr<ZufyUI::Label> name;
            std::shared_ptr<ZufyUI::Label> dots;
        };
        std::vector<SoftRowUi> softRows(host.softAccents.size());
        std::function<void()> refreshSoft;
        std::shared_ptr<ZufyUI::Button> softPreviewButton;
        std::shared_ptr<ZufyUI::Label> softBluePreview;
        std::shared_ptr<ZufyUI::Label> softRosePreview;
        std::vector<std::shared_ptr<ZufyUI::Label>> softSandBars;

        if (!host.softAccents.empty())
        {
            auto softCard = std::make_shared<ZufyUI::Card>();
            softCard->SetPadding(10.0f);
            softCard->SetCornerRadius(10.0f);
            softCard->SetShadow(false);
            softCard->SetBackgroundColor(GetUiPalette().surface);
            softCard->SetBorderColor(GetUiPalette().border);

            auto softColumn = std::make_shared<ZufyUI::ColumnBox>();
            softColumn->SetSpacing(7.0f);

            auto optionsRow = std::make_shared<ZufyUI::RowBox>();
            optionsRow->SetHeight(22.0f);
            optionsRow->SetSpacing(12.0f);
            optionsRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            optionsRow->AddChild(MakeLabel(L"柔色强调色", 12.0f, GetUiPalette().text, true));
            optionsRow->AddChild(MakeLabel(L"舒适度排序", 9.5f,
                GetUiPalette().textSecondary));

            for (int i = 0; i < static_cast<int>(host.softAccents.size()); ++i)
            {
                const ThemeCenterSoftAccent& option = host.softAccents[i];
                auto group = std::make_shared<ZufyUI::RowBox>();
                group->SetSpacing(6.0f);
                group->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

                auto toggle = std::make_shared<ZufyUI::ToggleSwitch>(option.enabled);
                toggle->SetSize(28.0f, 14.0f);
                toggle->SetToolTip(option.name + L"：" + option.scenario);
                toggle->SetAccessibleName(option.name + L"柔色开关");
                group->AddChild(toggle);

                auto swatch = std::make_shared<ZufyUI::Button>(L"");
                swatch->SetWidth(20.0f);
                swatch->SetHeight(20.0f);
                swatch->SetPadding(0.0f);
                swatch->SetCornerRadius(10.0f);
                swatch->SetAutoSizeToText(false);
                swatch->SetToolTip(L"自定义" + option.name + L"填充色");
                swatch->SetAccessibleName(option.name + L"颜色选择器");
                group->AddChild(swatch);

                auto name = MakeLabel(option.name, 10.5f, GetUiPalette().text);
                group->AddChild(name);

                std::wstring dotText;
                for (int dot = 0; dot < static_cast<int>(host.softAccents.size()) - i; ++dot)
                {
                    dotText += L"\u25CF";
                }
                auto dots = MakeLabel(dotText, 6.5f, GetUiPalette().textSecondary);
                dots->SetToolTip(L"视觉舒适度 " + std::to_wstring(host.softAccents.size() - i)
                    + L"/" + std::to_wstring(host.softAccents.size()));
                group->AddChild(dots);

                softRows[i] = SoftRowUi{ toggle, swatch, name, dots };
                optionsRow->AddChild(group);
            }
            auto optionsStretch = std::make_shared<ZufyUI::Label>(L"");
            optionsStretch->SetHeight(1.0f);
            optionsStretch->SetHorizontalStretchWeight(1.0f);
            optionsRow->AddChild(optionsStretch);
            softColumn->AddChild(optionsRow);

            auto previewRow = std::make_shared<ZufyUI::RowBox>();
            previewRow->SetHeight(24.0f);
            previewRow->SetSpacing(10.0f);
            previewRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            previewRow->AddChild(MakeLabel(L"即时预览", 9.5f, GetUiPalette().textSecondary));

            softPreviewButton = std::make_shared<ZufyUI::Button>(L"次要按钮");
            softPreviewButton->SetWidth(76.0f);
            softPreviewButton->SetHeight(24.0f);
            softPreviewButton->SetPadding(0.0f);
            softPreviewButton->SetCornerRadius(6.0f);
            softPreviewButton->SetFont(Font(10.0f, true));
            softPreviewButton->SetAutoSizeToText(false);
            previewRow->AddChild(softPreviewButton);

            softBluePreview = MakeLabel(L"状态提示", 10.0f, GetUiPalette().textSecondary);
            softBluePreview->SetPadding(ZufyUI::Thickness(8, 3, 8, 3));
            softBluePreview->SetBackgroundCornerRadius(6.0f);
            previewRow->AddChild(softBluePreview);

            softRosePreview = MakeLabel(L"提醒标签", 10.0f, GetUiPalette().textSecondary);
            softRosePreview->SetPadding(ZufyUI::Thickness(8, 3, 8, 3));
            softRosePreview->SetBackgroundCornerRadius(6.0f);
            previewRow->AddChild(softRosePreview);

            auto sandRow = std::make_shared<ZufyUI::RowBox>();
            sandRow->SetSpacing(3.0f);
            sandRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            for (int i = 0; i < 3; ++i)
            {
                auto bar = std::make_shared<ZufyUI::Label>(L"");
                bar->SetWidth(10.0f);
                bar->SetHeight(10.0f);
                bar->SetBackgroundCornerRadius(3.0f);
                softSandBars.push_back(bar);
                sandRow->AddChild(bar);
            }
            previewRow->AddChild(sandRow);
            auto previewStretch = std::make_shared<ZufyUI::Label>(L"");
            previewStretch->SetHeight(1.0f);
            previewStretch->SetHorizontalStretchWeight(1.0f);
            previewRow->AddChild(previewStretch);
            softColumn->AddChild(previewRow);
            softCard->SetContent(softColumn);
            root->AddChild(softCard);
        }

        // ---- 状态 / 提醒标签 ----
        auto softStatusTag = MakeLabel(L"", 10.5f, GetUiPalette().textSecondary);
        softStatusTag->SetPadding(ZufyUI::Thickness(8, 3, 8, 3));
        softStatusTag->SetBackgroundCornerRadius(6.0f);
        auto softReminderTag = MakeLabel(L"取消会恢复原主题与柔色设置", 10.0f,
            GetUiPalette().textSecondary);
        softReminderTag->SetPadding(ZufyUI::Thickness(8, 3, 8, 3));
        softReminderTag->SetBackgroundCornerRadius(6.0f);

        auto statusRow = std::make_shared<ZufyUI::RowBox>();
        statusRow->SetHeight(24.0f);
        statusRow->SetSpacing(8.0f);
        statusRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        statusRow->AddChild(softStatusTag);
        auto statusStretch = std::make_shared<ZufyUI::Label>(L"");
        statusStretch->SetHeight(1.0f);
        statusStretch->SetHorizontalStretchWeight(1.0f);
        statusRow->AddChild(statusStretch);
        statusRow->AddChild(softReminderTag);

        // 导入 / 导出按钮提前创建，柔色切换时一并刷新次要按钮配色。
        auto importButton = MakeSoftButton(L"导入主题", 96.0f);
        importButton->SetHeight(30.0f);
        auto exportButton = MakeGhostButton(L"导出当前主题", 112.0f);
        exportButton->SetHeight(30.0f);

        // 主题中心自身的明暗取自打开时的活动主题：切换预览主题时对话框外观保持不变。
        const UiPalette dialogPalette = GetUiPalette();
        const bool dialogDark = dialogPalette.dark;
        const auto softAt = [&host, dialogDark](SoftAccentSlot slot) -> UiSoftAccent
        {
            UiSoftAccent result;
            for (const ThemeCenterSoftAccent& option : host.softAccents)
            {
                if (option.slot != slot)
                {
                    continue;
                }
                result.fillValue = option.fill;
                result.fill = UiColor(option.fill);
                result.textValue = DeriveSoftAccentFillText(option.fill, option.textOnLight);
                result.text = UiColor(result.textValue);
                result.pageTextValue = dialogDark ? option.textOnDark : option.textOnLight;
                result.pageText = UiColor(result.pageTextValue);
                result.enabled = option.enabled;
                break;
            }
            return result;
        };
        const auto styleSoftTag = [dialogPalette](const std::shared_ptr<ZufyUI::Label>& tag,
            const UiSoftAccent& soft)
        {
            if (tag == nullptr)
            {
                return;
            }
            if (soft.enabled)
            {
                tag->SetBackgroundColor(soft.fill);
                tag->SetTextColor(soft.text);
            }
            else
            {
                tag->SetBackgroundColor(ZufyUI::Color::FromArgb(0, 0, 0, 0));
                tag->SetTextColor(dialogPalette.textSecondary);
            }
        };

        refreshSoft = [&host, softRows, softAt, styleSoftTag, softPreviewButton,
            softBluePreview, softRosePreview, softSandBars, softStatusTag, softReminderTag,
            importButton, dialogPalette]()
        {
            for (int i = 0; i < static_cast<int>(softRows.size()); ++i)
            {
                const SoftRowUi& ui = softRows[i];
                if (i >= static_cast<int>(host.softAccents.size()))
                {
                    continue;
                }
                const ThemeCenterSoftAccent& option = host.softAccents[i];
                const UiSoftAccent soft = softAt(option.slot);
                ui.toggle->SetColors(soft.enabled ? soft.pageText : dialogPalette.border,
                    dialogPalette.surfaceAlt, dialogPalette.surface);
                ui.swatch->SetColors(soft.fill,
                    UiColor(MixThemeColor(soft.fillValue, 0xFFFFFF, 0.2f)),
                    UiColor(MixThemeColor(soft.fillValue, 0x000000, 0.2f)));
                ui.name->SetTextColor(soft.enabled ? dialogPalette.text
                    : dialogPalette.textSecondary);
            }

            const UiSoftAccent sage = softAt(SoftAccentSlot::SAGE);
            const UiSoftAccent blue = softAt(SoftAccentSlot::BLUE);
            const UiSoftAccent sand = softAt(SoftAccentSlot::SAND);
            const UiSoftAccent rose = softAt(SoftAccentSlot::ROSE);
            ApplySoftButtonColors(softPreviewButton, sage, dialogPalette);
            ApplySoftButtonColors(importButton, sage, dialogPalette);
            styleSoftTag(softBluePreview, blue);
            styleSoftTag(softRosePreview, rose);
            styleSoftTag(softStatusTag, blue);
            styleSoftTag(softReminderTag, rose);
            const ZufyUI::Color sandColor = sand.enabled ? sand.fill : dialogPalette.border;
            for (const std::shared_ptr<ZufyUI::Label>& bar : softSandBars)
            {
                bar->SetBackgroundColor(sandColor);
            }
            const ZufyUI::Color dotColor = sand.enabled ? sand.pageText
                : dialogPalette.textDisabled;
            for (const SoftRowUi& ui : softRows)
            {
                ui.dots->SetTextColor(dotColor);
            }
        };

        // 开关与取色器的信号在控件创建后统一接线，确保刷新逻辑已就绪。
        for (int i = 0; i < static_cast<int>(host.softAccents.size()); ++i)
        {
            const SoftRowUi ui = softRows[i];
            ui.toggle->Connect(ui.toggle->Toggled, [&host, &refreshSoft, i](bool on)
            {
                host.softAccents[i].enabled = on;
                if (host.onSoftAccentToggle)
                {
                    host.onSoftAccentToggle(i, on);
                }
                if (refreshSoft)
                {
                    refreshSoft();
                }
            });
            ui.swatch->Connect(ui.swatch->Clicked, [dialog, &host, &refreshSoft, i]()
            {
                ZufyUI::ColorDialog::Options options;
                options.fullOpen = true;
                options.allowCustom = true;
                for (const ThemeCenterSoftAccent& item : host.softAccents)
                {
                    options.custom.push_back(UiColor(item.fill));
                }
                const auto picked = ZufyUI::ColorDialog::Pick(dialog->GetHwnd(),
                    UiColor(host.softAccents[i].fill), options);
                if (!picked)
                {
                    return;
                }
                const uint32_t fill = RgbValue(*picked);
                host.softAccents[i].fill = fill;
                host.softAccents[i].textOnLight = DeriveSoftAccentText(fill, false);
                host.softAccents[i].textOnDark = DeriveSoftAccentText(fill, true);
                if (host.onSoftAccentColor)
                {
                    host.onSoftAccentColor(i, fill);
                }
                if (refreshSoft)
                {
                    refreshSoft();
                }
            });
        }

        // ---- 主题卡片网格 ----
        // 主题数量随内置 / 用户主题增长，固定高度对话框会被 3 行以上卡片撑破并挤掉底部按钮，
        // 因此网格放入纵向滚动容器，行数超出可视区时可滚动查看。
        auto grid = std::make_shared<ZufyUI::ColumnBox>();
        grid->SetSpacing(10.0f);
        std::vector<std::shared_ptr<ZufyUI::Label>> selectionLabels;
        std::vector<std::shared_ptr<ZufyUI::Card>> cards;
        cards.reserve(host.items.size());

        auto previewCard = [&](int index) -> std::shared_ptr<ZufyUI::Button>
        {
            const ThemeCenterItem& item = host.items[index];
            auto button = std::make_shared<ZufyUI::Button>(L"");
            button->SetWidth(238.0f);
            button->SetHeight(142.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(12.0f);
            button->SetAutoSizeToText(false);
            button->SetColors(item.palette.surface,
                UiColor(MixThemeColor(item.palette.surfaceValue,
                    item.palette.backgroundValue, 0.35f)), item.palette.surfaceAlt);
            button->SetThemeManaged(false);   // 缩略图保留各主题自身配色，不随应用主题重绘

            auto card = std::make_shared<ZufyUI::Card>();
            card->SetPadding(8.0f);
            card->SetCornerRadius(10.0f);
            card->SetShadow(false);
            card->SetBackgroundColor(UiColor(item.palette.surfaceValue));
            card->SetBorderColor(index == host.selected ? item.palette.accent : item.palette.border);
            card->SetThemeManaged(false);
            cards.push_back(card);

            auto column = std::make_shared<ZufyUI::ColumnBox>();
            column->SetSpacing(5.0f);

            auto titleRow = std::make_shared<ZufyUI::RowBox>();
            titleRow->SetHeight(18.0f);
            titleRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            auto nameLabel = MakeLabel(item.name, 11.5f, item.palette.text, true);
            nameLabel->SetHorizontalStretchWeight(1.0f);
            titleRow->AddChild(nameLabel);
            titleRow->AddChild(MakeLabel(item.dark ? L"深色" : L"浅色", 9.0f, item.palette.textSecondary));
            column->AddChild(titleRow);

            auto mini = std::make_shared<ZufyUI::Card>();
            mini->SetHeight(78.0f);
            mini->SetPadding(7.0f);
            mini->SetCornerRadius(6.0f);
            mini->SetShadow(false);
            mini->SetBackgroundColor(UiColor(item.palette.backgroundValue));
            mini->SetBorderColor(item.palette.border);
            mini->SetThemeManaged(false);
            auto miniColumn = std::make_shared<ZufyUI::ColumnBox>();
            miniColumn->SetSpacing(5.0f);

            auto bars = std::make_shared<ZufyUI::RowBox>();
            bars->SetHeight(6.0f);
            bars->SetSpacing(4.0f);
            const uint32_t barColors[] = { item.palette.accentValue, item.palette.warningValue,
                item.palette.backgroundValue == item.palette.surfaceValue
                    ? item.palette.accentValue : item.palette.surfaceValue };
            for (uint32_t value : barColors)
            {
                auto bar = MakeLabel(L"", 1.0f, UiColor(value));
                bar->SetWidth(22.0f);
                bar->SetHeight(5.0f);
                bar->SetBackgroundColor(UiColor(value));
                bar->SetBackgroundCornerRadius(2.0f);
                bars->AddChild(bar);
            }
            auto lineStretch = std::make_shared<ZufyUI::Label>(L"");
            lineStretch->SetHeight(1.0f);
            lineStretch->SetHorizontalStretchWeight(1.0f);
            bars->AddChild(lineStretch);
            auto accentDot = MakeLabel(L"\u25CF", 8.0f, item.palette.accent);
            bars->AddChild(accentDot);
            miniColumn->AddChild(bars);

            auto aa = MakeLabel(L"#  写作与阅读", 13.0f, item.palette.text);
            miniColumn->AddChild(aa);
            auto comment = MakeLabel(L"const page = 1", 11.0f, item.palette.textSecondary);
            miniColumn->AddChild(comment);
            mini->SetContent(miniColumn);
            column->AddChild(mini);

            auto footer = std::make_shared<ZufyUI::RowBox>();
            footer->SetHeight(14.0f);
            footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            auto state = MakeLabel(index == host.selected ? L"✓  当前使用" : L"点击预览",
                10.5f, index == host.selected ? item.palette.accentText : item.palette.textSecondary);
            state->SetThemeManaged(false);
            selectionLabels.push_back(state);
            footer->AddChild(state);
            column->AddChild(footer);
            card->SetContent(column);
            button->SetContent(card);
            button->SetAccessibleName(item.name);
            button->Connect(button->Clicked, [&host, &cards, &selectionLabels, &refreshSoft, index, softStatusTag]()
            {
                host.selected = index;
                for (int i = 0; i < static_cast<int>(cards.size()); ++i)
                {
                    selectionLabels[i]->SetText(i == index ? L"✓  当前使用" : L"点击预览");
                    selectionLabels[i]->SetTextColor(i == index
                        ? host.items[i].palette.accentText : host.items[i].palette.textSecondary);
                    cards[i]->SetBorderColor(i == index
                        ? host.items[i].palette.accent : host.items[i].palette.border);
                }
                if (host.onPreview)
                {
                    host.onPreview(index);
                }
                if (refreshSoft)
                {
                    refreshSoft();
                }
                softStatusTag->SetText(L"当前主题：" + host.items[index].name);
            });
            return button;
        };

        for (int row = 0; row < static_cast<int>(host.items.size()); row += 3)
        {
            auto rowBox = std::make_shared<ZufyUI::RowBox>();
            rowBox->SetSpacing(10.0f);
            for (int column = 0; column < 3 && row + column < static_cast<int>(host.items.size());
                ++column)
            {
                rowBox->AddChild(previewCard(row + column));
            }
            grid->AddChild(rowBox);
        }

        auto gridScroll = std::make_shared<ZufyUI::ScrollViewer>();
        gridScroll->SetVerticalStretchWeight(1.0f);
        gridScroll->SetVerticalScrollEnabled(true);
        gridScroll->SetHorizontalScrollEnabled(false);
        gridScroll->SetContent(grid);
        root->AddChild(gridScroll);

        // ---- 导入导出 ----
        auto actions = std::make_shared<ZufyUI::RowBox>();
        actions->SetHeight(38.0f);
        actions->SetSpacing(10.0f);
        actions->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        importButton->Connect(importButton->Clicked, [&host]()
        {
            if (host.onImport)
            {
                host.onImport();
            }
        });
        actions->AddChild(importButton);

        exportButton->Connect(exportButton->Clicked, [&host]()
        {
            if (host.onExport)
            {
                host.onExport();
            }
        });
        actions->AddChild(exportButton);

        follow->Connect(follow->Toggled, [&host](bool on)
        {
            if (host.onFollowSystem)
            {
                host.onFollowSystem(on);
            }
        });
        softStatusTag->SetText(L"当前主题：" + host.items[host.selected].name);
        refreshSoft();
        root->AddChild(statusRow);
        auto stretch = std::make_shared<ZufyUI::Label>(L"");
        stretch->SetHorizontalStretchWeight(1.0f);
        actions->AddChild(stretch);
        bool accepted = false;
        auto cancel = MakeGhostButton(L"取消", 88.0f);
        cancel->Connect(cancel->Clicked, [window = dialog.get()]() { window->Close(); });
        actions->AddChild(cancel);
        auto confirm = MakePrimaryButton(L"应用主题", 100.0f);
        confirm->Connect(confirm->Clicked, [window = dialog.get(), &accepted]()
        {
            accepted = true;
            window->Close();
        });
        actions->AddChild(confirm);
        root->AddChild(actions);

        RunDialog(dialog, owner, nullptr, ZufyUI::Thickness(22, 12, 22, 16), 10.0f);
        // 关闭按钮、Esc 和点击窗口外均撤销临时预览。
        const auto& finish = accepted ? host.onCommit : host.onCancel;
        if (finish) finish();
    }

    void ShowThemeLicensesDialog(ZufyUI::Window& owner,
        const std::vector<ThemeLicenseEntry>& entries)
    {
        auto dialog = CreateModalWindow(owner, 660, 480, L"开源许可");
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();
        root->SetSpacing(10.0f);
        root->AddChild(MakeLabel(L"EasyPad 集成的第三方主题配色均遵循各自开源许可证，仅参考官方配色规范实现，未复制主题代码。",
            10.5f, GetUiPalette().textSecondary));

        auto scroll = std::make_shared<ZufyUI::ScrollViewer>();
        scroll->SetVerticalStretchWeight(1.0f);
        scroll->SetVerticalScrollEnabled(true);
        scroll->SetHorizontalScrollEnabled(false);
        auto list = std::make_shared<ZufyUI::ColumnBox>();
        list->SetSpacing(8.0f);
        for (const ThemeLicenseEntry& entry : entries)
        {
            auto card = std::make_shared<ZufyUI::Card>();
            card->SetPadding(12.0f);
            card->SetCornerRadius(10.0f);
            card->SetShadow(false);
            card->SetBackgroundColor(GetUiPalette().surface);
            card->SetBorderColor(GetUiPalette().border);
            auto column = std::make_shared<ZufyUI::ColumnBox>();
            column->SetSpacing(3.0f);
            column->AddChild(MakeLabel(entry.name, 12.0f, GetUiPalette().text, true));
            column->AddChild(MakeLabel(L"作者：" + entry.author + L"    许可证：" + entry.license,
                10.0f, GetUiPalette().textSecondary));
            if (!entry.url.empty())
            {
                column->AddChild(MakeLabel(entry.url, 10.5f, GetUiPalette().accentText));
            }
            card->SetContent(column);
            list->AddChild(card);
        }
        scroll->SetContent(list);
        root->AddChild(scroll);

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(38.0f);
        footer->SetJustify(ZufyUI::Justify::End);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto close = MakePrimaryButton(L"关闭", 96.0f);
        ZufyUI::Window* licenseDialog = dialog.get();
        close->Connect(close->Clicked, [licenseDialog]()
            { if (licenseDialog != nullptr) licenseDialog->Close(); });
        footer->AddChild(close);
        root->AddChild(footer);

        RunDialog(dialog, owner);
    }

    void ShowFormatErrorDialog(ZufyUI::Window& owner, int line, int column,
        const std::wstring& message, const std::wstring& languageName)
    {
        auto dialog = CreateModalWindow(owner, 560, 300, L"格式化失败");
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();
        root->SetMargin(ZufyUI::Thickness(26, 18, 26, 18));
        root->SetSpacing(16.0f);

        auto body = std::make_shared<ZufyUI::RowBox>();
        body->SetSpacing(20.0f);
        body->SetVerticalStretchWeight(1.0f);

        auto tile = MakeLabel(L"", 40.0f, GetUiPalette().warning);
        tile->SetWidth(84.0f);
        tile->SetHeight(84.0f);
        tile->SetIcon(ZufyUI::Icon::Warning, 40.0f);
        tile->SetAlignment(ZufyUI::Label::HAlign::Center, ZufyUI::Label::VAlign::Center);
        tile->SetBackgroundColor(UiColor(MixThemeColor(GetUiPalette().surfaceValue,
            GetUiPalette().warningValue, 0.14f)));
        tile->SetBackgroundCornerRadius(22.0f);
        body->AddChild(tile);

        auto messageColumn = std::make_shared<ZufyUI::ColumnBox>();
        messageColumn->SetSpacing(10.0f);
        messageColumn->SetHorizontalStretchWeight(1.0f);
        messageColumn->AddChild(MakeLabel(L"第 " + std::to_wstring(line) + L" 行, 第 "
            + std::to_wstring(column) + L" 列", 18.0f, GetUiPalette().text, true));

        auto messageCard = std::make_shared<ZufyUI::Card>();
        messageCard->SetCornerRadius(10.0f);
        messageCard->SetPadding(12.0f);
        messageCard->SetShadow(false);
        messageCard->SetBackgroundColor(GetUiPalette().surfaceAlt);
        messageCard->SetBorderColor(GetUiPalette().border);
        auto messageLabel = std::make_shared<ZufyUI::Label>(
            languageName + L" 语法错误：" + message);
        messageLabel->SetFont(Font(12.5f));
        messageLabel->SetTextColor(GetUiPalette().text);
        messageLabel->SetTextOverflow(ZufyUI::Label::TextOverflow::Wrap);
        messageLabel->SetMaxLines(0);
        messageLabel->SetFillWidth(true);
        messageCard->SetContent(messageLabel);
        messageColumn->AddChild(messageCard);
        body->AddChild(messageColumn);
        root->AddChild(body);

        auto stretch = std::make_shared<ZufyUI::Label>(L"");
        stretch->SetHeight(1.0f);
        stretch->SetVerticalStretchWeight(1.0f);
        root->AddChild(stretch);

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(38.0f);
        footer->SetJustify(ZufyUI::Justify::End);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto ok = MakePrimaryButton(L"确定", 96.0f);
        ok->Connect(ok->Clicked, [dialog]() { dialog->Close(); });
        footer->AddChild(ok);
        root->AddChild(footer);

        RunDialog(dialog, owner);
    }

    static ExitChoice ShowUnsavedFilesDialog(ZufyUI::Window& owner,
        const std::vector<UnsavedFileEntry>& unsavedFiles,
        const std::wstring& title, const std::wstring& prompt, const std::wstring& confirmText)
    {
        ExitChoice choice = ExitChoice::CANCEL;

        const int height = std::clamp(300 + static_cast<int>(unsavedFiles.size()) * 52, 300, 520);
        auto dialog = CreateModalWindow(owner, 760, height, title);
        if (!dialog)
        {
            return choice;
        }
        auto root = dialog->GetRootColumnBox();
        root->SetMargin(ZufyUI::Thickness(26, 18, 26, 18));
        root->SetSpacing(16.0f);

        auto body = std::make_shared<ZufyUI::RowBox>();
        body->SetSpacing(20.0f);

        auto tile = MakeLabel(L"", 34.0f, GetUiPalette().accent);
        tile->SetWidth(84.0f);
        tile->SetHeight(84.0f);
        tile->SetIcon(ZufyUI::Icon::Forward, 34.0f);
        tile->SetAlignment(ZufyUI::Label::HAlign::Center, ZufyUI::Label::VAlign::Center);
        tile->SetBackgroundColor(GetUiPalette().surfaceAlt);
        tile->SetBackgroundCornerRadius(42.0f);
        body->AddChild(tile);

        auto textColumn = std::make_shared<ZufyUI::ColumnBox>();
        textColumn->SetSpacing(8.0f);
        textColumn->SetHorizontalStretchWeight(1.0f);
        textColumn->AddChild(MakeLabel(prompt, 17.0f, GetUiPalette().text, true));
        textColumn->AddChild(MakeLabel(L"如果不保存，您所做的修改将会丢失。",
            12.0f, GetUiPalette().textSecondary));
        body->AddChild(textColumn);
        root->AddChild(body);

        root->AddChild(MakeLabel(L"未保存的文件：", 11.5f, GetUiPalette().textSecondary));
        auto scroll = std::make_shared<ZufyUI::ScrollViewer>();
        scroll->SetVerticalStretchWeight(1.0f);
        scroll->SetVerticalScrollEnabled(true);
        scroll->SetHorizontalScrollEnabled(false);
        auto list = std::make_shared<ZufyUI::ColumnBox>();
        list->SetSpacing(6.0f);
        list->SetHorizontalStretchWeight(1.0f);
        for (const UnsavedFileEntry& file : unsavedFiles)
        {
            auto row = std::make_shared<ZufyUI::Card>();
            row->SetPadding(10.0f);
            row->SetCornerRadius(8.0f);
            row->SetShadow(false);
            row->SetBackgroundColor(GetUiPalette().surface);
            row->SetBorderColor(GetUiPalette().border);
            row->SetVerticalStretchWeight(0.0f);

            auto info = std::make_shared<ZufyUI::ColumnBox>();
            info->SetSpacing(2.0f);
            info->SetHorizontalStretchWeight(1.0f);
            info->AddChild(MakeLabel(L"• " + file.name, 11.5f, GetUiPalette().text, true));
            auto pathLabel = MakeLabel(file.path.empty() ? L"（尚未保存到磁盘）" : file.path,
                10.5f, GetUiPalette().textSecondary);
            pathLabel->SetTextOverflow(ZufyUI::Label::TextOverflow::Wrap);
            pathLabel->SetHorizontalStretchWeight(1.0f);
            pathLabel->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Top);
            info->AddChild(pathLabel);
            row->SetContent(info);
            list->AddChild(row);
        }
        scroll->SetContent(list);
        root->AddChild(scroll);

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(38.0f);
        footer->SetSpacing(10.0f);
        footer->SetJustify(ZufyUI::Justify::End);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto cancel = MakeGhostButton(L"取消", 96.0f);
        cancel->Connect(cancel->Clicked, [dialog, &choice]()
        {
            choice = ExitChoice::CANCEL;
            dialog->Close();
        });
        footer->AddChild(cancel);

        auto discard = MakeSoftButton(L"不保存", 96.0f, SoftAccentSlot::ROSE);
        discard->Connect(discard->Clicked, [dialog, &choice]()
        {
            choice = ExitChoice::DISCARD;
            dialog->Close();
        });
        footer->AddChild(discard);

        auto save = MakePrimaryButton(confirmText, 132.0f);
        save->SetIcon(ZufyUI::Icon::Check, 14.0f);
        save->SetIconColor(GetUiPalette().onAccent);
        save->Connect(save->Clicked, [dialog, &choice]()
        {
            choice = ExitChoice::SAVE;
            dialog->Close();
        });
        footer->AddChild(save);
        root->AddChild(footer);

        RunDialog(dialog, owner);
        return choice;
    }

    ExitChoice ShowExitDialog(ZufyUI::Window& owner, const std::vector<UnsavedFileEntry>& unsavedFiles)
    {
        return ShowUnsavedFilesDialog(owner, unsavedFiles,
            L"退出 EasyPad", L"有文档尚未保存，是否在退出前保存所有修改？", L"保存并退出");
    }

    ExitChoice ShowCloseTabsDialog(ZufyUI::Window& owner, const std::vector<UnsavedFileEntry>& unsavedFiles)
    {
        return ShowUnsavedFilesDialog(owner, unsavedFiles,
            L"关闭标签", L"有标签尚未保存，是否在关闭前保存所有修改？", L"保存并关闭");
    }

    namespace
    {
        void StyleComboBox(const std::shared_ptr<ZufyUI::ComboBox>& combo)
        {
            combo->SetHeight(34.0f);
            combo->SetFont(Font(12.5f));
            combo->SetNormalBgColor(GetUiPalette().surface.ToD2D());
            combo->SetHoverBgColor(GetUiPalette().surfaceAlt.ToD2D());
            combo->SetHoverItemColor(GetUiPalette().surfaceAlt.ToD2D());
            combo->SetBorderColor(GetUiPalette().border.ToD2D());
            combo->SetIndicatorColor(GetUiPalette().accent.ToD2D());
        }

        void StyleNumberBox(const std::shared_ptr<ZufyUI::NumberBox>& box)
        {
            box->SetHeight(34.0f);
            box->SetColors(GetUiPalette().surfaceAlt, GetUiPalette().textSecondary,
                GetUiPalette().accent);
            if (std::shared_ptr<ZufyUI::TextBox> edit = box->GetTextBox())
            {
                edit->SetBackgroundColor(GetUiPalette().surface);
                edit->SetBorderColor(GetUiPalette().border);
                edit->SetTextColor(GetUiPalette().text);
                edit->SetIndicatorColor(GetUiPalette().accent);
                edit->SetHoverBorderColor(GetUiPalette().accent);
                edit->SetHoverBackgroundColor(GetUiPalette().surfaceAlt);
                edit->SetFont(Font(12.5f, false, false, fonts::Role::LATIN));
            }
        }

        std::shared_ptr<ZufyUI::RowBox> MakeFormRow(const std::wstring& caption,
            const std::shared_ptr<ZufyUI::UIElement>& field, float captionWidth)
        {
            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetHeight(34.0f);
            row->SetSpacing(10.0f);
            row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            auto label = MakeLabel(caption, 12.0f, GetUiPalette().text);
            label->SetWidth(captionWidth);
            row->AddChild(label);
            row->AddChild(field);
            return row;
        }

        std::wstring LimitPreviewLines(const std::string& table, std::size_t maxLines)
        {
            std::vector<std::string> lines;
            std::size_t begin = 0;
            while (begin <= table.size())
            {
                const std::size_t newline = table.find('\n', begin);
                if (newline == std::string::npos)
                {
                    lines.push_back(table.substr(begin));
                    break;
                }
                lines.push_back(table.substr(begin, newline - begin));
                begin = newline + 1;
            }

            std::string limited;
            for (std::size_t index = 0; index < lines.size() && index < maxLines; ++index)
            {
                if (index > 0)
                {
                    limited += '\n';
                }
                limited += lines[index];
            }
            if (lines.size() > maxLines)
            {
                limited += "\n...";
            }
            return text::utf8ToWide(limited);
        }
    }

    void ShowInsertTableDialog(ZufyUI::Window& owner, TableInsertHost host)
    {
        auto dialog = CreateModalWindow(owner, 580, 390, L"插入表格");
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();

        auto rowsBox = std::make_shared<ZufyUI::NumberBox>(host.rows);
        rowsBox->SetRange(2, 20);
        rowsBox->SetStep(1);
        rowsBox->SetDecimals(0);
        rowsBox->SetWidth(92.0f);
        StyleNumberBox(rowsBox);

        auto columnsBox = std::make_shared<ZufyUI::NumberBox>(host.columns);
        columnsBox->SetRange(1, 12);
        columnsBox->SetStep(1);
        columnsBox->SetDecimals(0);
        columnsBox->SetWidth(92.0f);
        StyleNumberBox(columnsBox);

        auto sizeRow = std::make_shared<ZufyUI::RowBox>();
        sizeRow->SetHeight(34.0f);
        sizeRow->SetSpacing(10.0f);
        sizeRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto rowsLabel = MakeLabel(L"行数（含表头）", 12.0f, GetUiPalette().text);
        rowsLabel->SetWidth(100.0f);
        sizeRow->AddChild(rowsLabel);
        sizeRow->AddChild(rowsBox);
        auto gap = MakeLabel(L"", 12.0f, GetUiPalette().text);
        gap->SetWidth(18.0f);
        sizeRow->AddChild(gap);
        auto columnsLabel = MakeLabel(L"列数", 12.0f, GetUiPalette().text);
        columnsLabel->SetWidth(40.0f);
        sizeRow->AddChild(columnsLabel);
        sizeRow->AddChild(columnsBox);
        auto stretch = MakeLabel(L"", 12.0f, GetUiPalette().text);
        stretch->SetHeight(1.0f);
        stretch->SetHorizontalStretchWeight(1.0f);
        sizeRow->AddChild(stretch);
        root->AddChild(sizeRow);

        auto presetCombo = std::make_shared<ZufyUI::ComboBox>();
        presetCombo->AddItem(L"默认（左对齐）");
        presetCombo->AddItem(L"居中");
        presetCombo->AddItem(L"右对齐");
        presetCombo->SetSelectedIndex(0);
        presetCombo->SetHorizontalStretchWeight(1.0f);
        StyleComboBox(presetCombo);
        root->AddChild(MakeFormRow(L"预设样式", presetCombo, 100.0f));

        auto preview = std::make_shared<ZufyUI::ColumnBox>();
        preview->SetVerticalStretchWeight(1.0f);
        preview->SetSpacing(6.0f);
        auto summary = MakeLabel(L"", 12.0f, GetUiPalette().textSecondary);
        summary->SetHeight(20.0f);
        preview->AddChild(summary);
        auto grid = std::make_shared<ZufyUI::ColumnBox>();
        grid->SetSpacing(2.0f);
        preview->AddChild(grid);
        auto source = MakeLabel(L"", 11.5f, GetUiPalette().textSecondary, false, fonts::Role::CODE);
        source->SetTextOverflow(ZufyUI::Label::TextOverflow::Ellipsis);
        source->SetPadding(ZufyUI::Thickness(8, 4, 8, 4));
        source->SetHeight(46.0f);
        preview->AddChild(source);
        root->AddChild(preview);

        auto refreshPreview = [rowsBox, columnsBox, presetCombo, summary, grid, source]()
        {
            TableSpec spec;
            spec.rows = static_cast<int>(std::lround(rowsBox->GetValue()));
            spec.columns = static_cast<int>(std::lround(columnsBox->GetValue()));
            switch (presetCombo->GetSelectedIndex())
            {
            case 1:
                spec.alignment = TableAlignment::CENTER;
                break;
            case 2:
                spec.alignment = TableAlignment::RIGHT;
                break;
            default:
                spec.alignment = TableAlignment::DEFAULT;
                break;
            }
            using Label = ZufyUI::Label;
            const auto& p = GetUiPalette();
            const auto align = spec.alignment == TableAlignment::CENTER ? Label::HAlign::Center
                : spec.alignment == TableAlignment::RIGHT ? Label::HAlign::Right : Label::HAlign::Left;
            const int visibleRows = (std::min)(3, static_cast<int>(spec.rows));
            summary->SetText(L"表格预览    " + std::to_wstring(spec.rows) + L" 行 × "
                + std::to_wstring(spec.columns) + L" 列" + (spec.rows > 3 ? L"    仅显示前 3 行" : L""));
            grid->ClearChildren();
            for (int r = 0; r < visibleRows; ++r)
            {
                auto row = std::make_shared<ZufyUI::RowBox>();
                row->SetHeight(26.0f);
                row->SetSpacing(2.0f);
                for (int c = 0; c < static_cast<int>(spec.columns); ++c)
                {
                    auto cell = MakeLabel(r == 0 ? L"列 " + std::to_wstring(c + 1) : L"",
                        11.5f, r == 0 ? p.accentText : p.text, r == 0);
                    cell->SetHeight(26.0f);
                    cell->SetHorizontalStretchWeight(1.0f);
                    cell->SetAlignment(align, Label::VAlign::Center);
                    cell->SetBackgroundColor(r == 0 ? p.selected : (r == 1 ? p.surface : p.surfaceAlt));
                    cell->SetBackgroundCornerRadius(3);
                    cell->SetPadding(ZufyUI::Thickness(5, 0, 5, 0));
                    row->AddChild(cell);
                }
                grid->AddChild(row);
            }
            const auto table = buildMarkdownTable(spec);
            source->SetText(text::utf8ToWide(table.substr(0, table.find('\n', table.find('\n') + 1))));
            source->SetToolTip(LimitPreviewLines(table, 6));
        };

        rowsBox->Connect(rowsBox->ValueChanged, [refreshPreview](double) { refreshPreview(); });
        columnsBox->Connect(columnsBox->ValueChanged,
            [refreshPreview](double) { refreshPreview(); });
        presetCombo->Connect(presetCombo->SelectionChanged,
            [refreshPreview](int) { refreshPreview(); });
        refreshPreview();

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(36.0f);
        footer->SetSpacing(10.0f);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto footerStretch = MakeLabel(L"", 12.0f, GetUiPalette().text);
        footerStretch->SetHeight(1.0f);
        footerStretch->SetHorizontalStretchWeight(1.0f);
        footer->AddChild(footerStretch);

        auto cancel = MakeGhostButton(L"取消", 88.0f);
        cancel->Connect(cancel->Clicked, [dialog]() { dialog->Close(); });
        footer->AddChild(cancel);

        auto insert = MakePrimaryButton(L"插入", 96.0f);
        insert->Connect(insert->Clicked,
            [dialog, host, rowsBox, columnsBox, presetCombo]()
            {
                const int rows = static_cast<int>(std::lround(rowsBox->GetValue()));
                const int columns = static_cast<int>(std::lround(columnsBox->GetValue()));
                const int preset = presetCombo->GetSelectedIndex();
                dialog->Close();
                if (host.onInsert)
                {
                    host.onInsert(rows, columns, preset);
                }
            });
        footer->AddChild(insert);
        root->AddChild(footer);

        RunDialog(dialog, owner);
    }

    void ShowInsertCodeBlockDialog(ZufyUI::Window& owner, CodeBlockInsertHost host)
    {
        auto dialog = CreateModalWindow(owner, 540, 300, L"插入代码块");
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();

        const std::vector<CodeLanguageOption>& options = codeLanguageOptions();
        auto languageCombo = std::make_shared<ZufyUI::ComboBox>();
        for (const CodeLanguageOption& option : options)
        {
            languageCombo->AddItem(option.label);
        }
        languageCombo->SetSelectedIndex(static_cast<int>(options.size()) > 2 ? 2 : 0);
        languageCombo->SetHorizontalStretchWeight(1.0f);
        StyleComboBox(languageCombo);
        root->AddChild(MakeFormRow(L"代码语言", languageCombo, 100.0f));

        auto indentCombo = std::make_shared<ZufyUI::ComboBox>();
        indentCombo->AddItem(L"保持原样");
        indentCombo->AddItem(L"2 空格");
        indentCombo->AddItem(L"4 空格");
        indentCombo->AddItem(L"Tab");
        indentCombo->SetSelectedIndex(0);
        indentCombo->SetHorizontalStretchWeight(1.0f);
        StyleComboBox(indentCombo);
        root->AddChild(MakeFormRow(L"缩进风格", indentCombo, 100.0f));

        auto hint = MakeLabel(
            L"有选区时包裹选中代码并按所选风格整理缩进；无选区时插入空代码块，"
            L"光标停在代码行。", 11.0f, GetUiPalette().textSecondary);
        hint->SetTextOverflow(ZufyUI::Label::TextOverflow::Wrap);
        hint->SetHorizontalStretchWeight(1.0f);
        root->AddChild(hint);

        auto shortcutHint = MakeLabel(L"快捷键：Ctrl+Shift+C", 10.5f,
            GetUiPalette().textSecondary, false, fonts::Role::LATIN);
        root->AddChild(shortcutHint);

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(36.0f);
        footer->SetSpacing(10.0f);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto footerStretch = MakeLabel(L"", 12.0f, GetUiPalette().text);
        footerStretch->SetHeight(1.0f);
        footerStretch->SetHorizontalStretchWeight(1.0f);
        footer->AddChild(footerStretch);

        auto cancel = MakeGhostButton(L"取消", 88.0f);
        cancel->Connect(cancel->Clicked, [dialog]() { dialog->Close(); });
        footer->AddChild(cancel);

        auto insert = MakePrimaryButton(L"插入", 96.0f);
        insert->Connect(insert->Clicked,
            [dialog, host, options, languageCombo, indentCombo]()
            {
                const int languageIndex = std::clamp(languageCombo->GetSelectedIndex(), 0,
                    static_cast<int>(options.size()) - 1);
                const std::string fence = options[static_cast<std::size_t>(languageIndex)].fence;
                CodeIndentStyle style = CodeIndentStyle::KEEP;
                switch (indentCombo->GetSelectedIndex())
                {
                case 1:
                    style = CodeIndentStyle::SPACES_2;
                    break;
                case 2:
                    style = CodeIndentStyle::SPACES_4;
                    break;
                case 3:
                    style = CodeIndentStyle::TAB;
                    break;
                default:
                    style = CodeIndentStyle::KEEP;
                    break;
                }
                dialog->Close();
                if (host.onInsert)
                {
                    host.onInsert(fence, style);
                }
            });
        footer->AddChild(insert);
        root->AddChild(footer);

        RunDialog(dialog, owner);
    }

    void ShowMarkdownObjectEditorDialog(ZufyUI::Window& owner, MarkdownObjectEditorHost host)
    {
        const bool isMermaid = host.kind == MarkdownObjectKind::MERMAID;
        auto dialog = CreateModalWindow(owner, isMermaid ? 760 : 640, isMermaid ? 650 : 480,
            host.title);
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();
        const UiPalette& palette = GetUiPalette();

        auto hint = MakeLabel(isMermaid
            ? L"直接编辑 Mermaid 源码，右侧/下方预览会随输入实时更新；语法错误会阻止应用并标出原因。"
            : L"直接编辑 LaTeX 公式，预览会随输入实时更新；花括号、上下标与命令会即时校验。",
            11.0f, palette.textSecondary);
        hint->SetTextOverflow(ZufyUI::Label::TextOverflow::Wrap);
        hint->SetHorizontalStretchWeight(1.0f);
        root->AddChild(hint);

        auto sourceLabel = MakeLabel(L"源码", 12.0f, palette.text, true);
        root->AddChild(sourceLabel);

        auto editor = std::make_shared<ZufyUI::TextEdit>();
        editor->SetBaseFont(fonts::make(13.5f, false, false, fonts::Role::CODE));
        editor->SetShowLineNumbers(false);
        editor->SetWrapMode(ZufyUI::TextEdit::WrapMode::WidgetWidth);
        editor->SetLineSpacingScale(1.3f);
        editor->SetBackgroundColor(palette.surfaceAlt);
        editor->SetBorderColor(palette.border);
        editor->SetTextColor(palette.text);
        editor->SetHeight(isMermaid ? 160.0f : 86.0f);
        editor->SetFillWidth(true);
        editor->SetPlaceholder(isMermaid ? L"flowchart TD\n    A[开始] --> B[结束]"
            : L"例如：\\frac{a}{b} 或 E = mc^2");
        editor->SetPlainText(text::utf8ToWide(host.source));
        editor->SetCursorPosition(static_cast<int>(editor->GetText().size()));
        root->AddChild(editor);

        auto previewLabel = MakeLabel(L"实时预览", 12.0f, palette.text, true);
        root->AddChild(previewLabel);

        auto preview = std::make_shared<MarkdownObjectPreview>();
        preview->SetKind(host.kind);
        preview->SetHeight(isMermaid ? 250.0f : 165.0f);
        preview->SetFillWidth(true);
        root->AddChild(preview);

        auto status = MakeLabel(L"", 11.0f, palette.textSecondary);
        status->SetTextOverflow(ZufyUI::Label::TextOverflow::Wrap);
        status->SetHorizontalStretchWeight(1.0f);
        root->AddChild(status);

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(38.0f);
        footer->SetSpacing(10.0f);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto footerStretch = MakeLabel(L"", 12.0f, palette.text);
        footerStretch->SetHeight(1.0f);
        footerStretch->SetHorizontalStretchWeight(1.0f);
        footer->AddChild(footerStretch);

        auto cancel = MakeGhostButton(L"取消", 92.0f);
        cancel->Connect(cancel->Clicked, [dialog]() { dialog->Close(); });
        footer->AddChild(cancel);

        auto apply = MakePrimaryButton(host.inserting ? L"插入" : L"应用", 100.0f);
        footer->AddChild(apply);
        root->AddChild(footer);

        auto refresh = [=]()
        {
            const std::string utf8 = text::wideToUtf8(editor->GetText());
            bool valid = false;
            std::wstring message;
            if (isMermaid)
            {
                const MermaidValidationResult result = validateMermaidSource(utf8);
                valid = result.valid;
                message = result.message;
            }
            else
            {
                const LatexMathValidation result = validateLatexMath(utf8);
                valid = result.valid;
                message = result.message;
            }
            if (valid && message.empty())
            {
                status->SetText(L"语法正确，可应用修改。");
                status->SetTextColor(palette.success);
            }
            else if (valid)
            {
                status->SetText(message);
                status->SetTextColor(palette.warning);
            }
            else
            {
                status->SetText(message.empty() ? L"语法错误，请检查源码。" : message);
                status->SetTextColor(palette.danger);
            }
            preview->SetSource(utf8, valid);
            apply->SetEnabled(valid);
        };
        editor->Connect(editor->TextChanged, [refresh](const std::wstring&) { refresh(); });
        apply->Connect(apply->Clicked, [dialog, editor, host]()
        {
            const std::string utf8 = text::wideToUtf8(editor->GetText());
            dialog->Close();
            if (host.onApply)
            {
                host.onApply(utf8);
            }
        });
        refresh();

        RunDialog(dialog, owner, editor, ZufyUI::Thickness(22, 16, 22, 16), 10.0f, true);
    }

    bool ShowCodeHighlightSettingsDialog(ZufyUI::Window& owner, CodeHighlightDialogState& state)
    {
        bool accepted = false;
        auto dialog = CreateModalWindow(owner, 660, 680, L"代码展示设置");
        if (!dialog)
        {
            return false;
        }
        auto root = dialog->GetRootColumnBox();
        root->SetSpacing(8.0f);

        syntax::SyntaxHighlightSettings settings = state.settings;
        const std::vector<TextLanguage> languages = syntax::CodeLanguages();

        auto styleInput = [](const std::shared_ptr<ZufyUI::TextBox>& box,
            const std::wstring& placeholder)
        {
            box->SetHeight(34.0f);
            box->SetBackgroundColor(GetUiPalette().surface);
            box->SetBorderColor(GetUiPalette().border);
            box->SetTextColor(GetUiPalette().text);
            box->SetPlaceholderColor(GetUiPalette().textSecondary);
            box->SetFont(Font(12.5f));
            box->SetPlaceholder(placeholder);
            box->SetHorizontalStretchWeight(1.0f);
        };

        int initialLanguage = 0;
        auto languageCombo = std::make_shared<ZufyUI::ComboBox>();
        for (int i = 0; i < static_cast<int>(languages.size()); ++i)
        {
            languageCombo->AddItem(text::utf8ToWide(text::languageDisplayName(languages[i])));
            if (syntax::LanguageId(languages[i]) == state.selectedLanguage)
            {
                initialLanguage = i;
            }
        }
        languageCombo->SetSelectedIndex(initialLanguage);
        languageCombo->SetHorizontalStretchWeight(1.0f);
        StyleComboBox(languageCombo);
        root->AddChild(MakeFormRow(L"语言", languageCombo, 100.0f));

        auto keywordBox = std::make_shared<ZufyUI::TextBox>();
        styleInput(keywordBox, L"空格或逗号分隔，例如 my_keyword");
        auto typeBox = std::make_shared<ZufyUI::TextBox>();
        styleInput(typeBox, L"例如 MyType, uint64_t");
        auto controlBox = std::make_shared<ZufyUI::TextBox>();
        styleInput(controlBox, L"例如 guard, defer");
        root->AddChild(MakeFormRow(L"自定义关键字", keywordBox, 100.0f));
        root->AddChild(MakeFormRow(L"自定义类型", typeBox, 100.0f));
        root->AddChild(MakeFormRow(L"自定义控制流", controlBox, 100.0f));

        const auto languageIndex = [&languageCombo, &languages]()
        {
            return std::clamp(languageCombo->GetSelectedIndex(), 0,
                static_cast<int>(languages.size()) - 1);
        };
        const auto commitLanguage = [&](int index)
        {
            const int safe = std::clamp(index, 0, static_cast<int>(languages.size()) - 1);
            const std::string id = syntax::LanguageId(languages[static_cast<std::size_t>(safe)]);
            syntax::SyntaxRuleOverrides overrides;
            overrides.keywords = syntax::SplitKeywordInput(text::wideToUtf8(keywordBox->GetText()));
            overrides.types = syntax::SplitKeywordInput(text::wideToUtf8(typeBox->GetText()));
            overrides.controlFlow =
                syntax::SplitKeywordInput(text::wideToUtf8(controlBox->GetText()));
            if (overrides.keywords.empty() && overrides.types.empty()
                && overrides.controlFlow.empty())
            {
                settings.rules.erase(id);
            }
            else
            {
                settings.rules[id] = overrides;
            }
        };
        const auto loadLanguage = [&](int index)
        {
            const int safe = std::clamp(index, 0, static_cast<int>(languages.size()) - 1);
            const std::string id = syntax::LanguageId(languages[static_cast<std::size_t>(safe)]);
            const auto found = settings.rules.find(id);
            if (found == settings.rules.end())
            {
                keywordBox->SetText(L"");
                typeBox->SetText(L"");
                controlBox->SetText(L"");
                return;
            }
            keywordBox->SetText(text::utf8ToWide(
                syntax::JoinKeywordList(found->second.keywords)));
            typeBox->SetText(text::utf8ToWide(syntax::JoinKeywordList(found->second.types)));
            controlBox->SetText(text::utf8ToWide(
                syntax::JoinKeywordList(found->second.controlFlow)));
        };

        int lastLanguageIndex = initialLanguage;
        loadLanguage(lastLanguageIndex);
        languageCombo->Connect(languageCombo->SelectionChanged, [&](int)
        {
            const int next = languageIndex();
            if (next == lastLanguageIndex)
            {
                return;
            }
            commitLanguage(lastLanguageIndex);
            lastLanguageIndex = next;
            loadLanguage(next);
        });

        root->AddChild(MakeLabel(
            L"自定义词表会追加到内置词表；多个词用空格或逗号分隔。",
            11.0f, GetUiPalette().textSecondary));

        root->AddChild(MakeLabel(L"语法配色（未自定义时跟随当前主题）", 11.5f,
            GetUiPalette().textSecondary));

        const auto solidButton = [](const std::wstring& text, float width)
        {
            auto button = std::make_shared<ZufyUI::Button>(text);
            StyleDisabledButton(*button);
            button->SetWidth(width);
            button->SetHeight(32.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(9.0f);
            button->SetFont(Font(11.5f, true));
            button->SetAutoSizeToText(false);
            return button;
        };

        struct ColorEntry
        {
            const wchar_t* label;
            uint32_t themeColor;
            uint32_t* overrideColor;
        };
        std::vector<ColorEntry> colorEntries = {
            { L"关键字", state.themeColors.keyword, &settings.colors.keyword },
            { L"数据类型", state.themeColors.type, &settings.colors.type },
            { L"控制流", state.themeColors.control, &settings.colors.control },
            { L"注释", state.themeColors.comment, &settings.colors.comment },
            { L"字符串", state.themeColors.string, &settings.colors.string },
            { L"数字", state.themeColors.number, &settings.colors.number },
        };
        std::vector<std::shared_ptr<ZufyUI::Button>> colorButtons;
        const auto refreshColorButton = [&](std::size_t index)
        {
            const ColorEntry& entry = colorEntries[index];
            const uint32_t color = *entry.overrideColor != 0
                ? *entry.overrideColor : entry.themeColor;
            const std::shared_ptr<ZufyUI::Button>& button = colorButtons[index];
            button->SetText(std::wstring(entry.label) + L"  "
                + text::utf8ToWide(FormatThemeColor(color))
                + (*entry.overrideColor != 0 ? L"" : L" · 主题"));
            const ZufyUI::Color fill = UiColor(color);
            button->SetColors(fill,
                UiColor(MixThemeColor(color, 0xFFFFFF, 0.10f)),
                UiColor(MixThemeColor(color, 0x000000, 0.14f)));
            button->SetTextColor(UiColor(DeriveSoftAccentFillText(
                color, RgbValue(GetUiPalette().text))));
        };

        for (int row = 0; row < 2; ++row)
        {
            auto colorRow = std::make_shared<ZufyUI::RowBox>();
            colorRow->SetHeight(34.0f);
            colorRow->SetSpacing(8.0f);
            colorRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            for (int column = 0; column < 3; ++column)
            {
                const std::size_t index = static_cast<std::size_t>(row * 3 + column);
                auto button = solidButton(L"", 178.0f);
                colorButtons.push_back(button);
                refreshColorButton(index);
                button->Connect(button->Clicked,
                    [dialog, &colorEntries, &refreshColorButton, index]()
                    {
                        ZufyUI::ColorDialog::Options options;
                        options.fullOpen = true;
                        options.allowCustom = true;
                        ColorEntry& entry = colorEntries[index];
                        const uint32_t initial = *entry.overrideColor != 0
                            ? *entry.overrideColor : entry.themeColor;
                        const auto picked = ZufyUI::ColorDialog::Pick(
                            dialog->GetHwnd(), Hex(static_cast<int>(initial)), options);
                        if (picked)
                        {
                            *entry.overrideColor = RgbValue(*picked);
                            refreshColorButton(index);
                        }
                    });
                colorRow->AddChild(button);
            }
            root->AddChild(colorRow);
        }

        auto resetColor = MakeGhostButton(L"恢复主题配色", 140.0f);
        resetColor->Connect(resetColor->Clicked,
            [&settings, &colorButtons, &refreshColorButton]()
            {
                settings.colors = syntax::SyntaxColorOverrides{};
                for (std::size_t i = 0; i < colorButtons.size(); ++i)
                {
                    refreshColorButton(i);
                }
            });
        root->AddChild(resetColor);

        root->AddChild(MakeLabel(L"代码字体", 11.5f, GetUiPalette().textSecondary));
        auto fontCombo = std::make_shared<ZufyUI::ComboBox>();
        std::vector<std::pair<std::wstring, std::string>> fontOptions = {
            { L"自动（推荐：JetBrains Mono / Cascadia Mono / Consolas）", "" },
            { L"JetBrains Mono", "JetBrains Mono" },
            { L"Cascadia Mono", "Cascadia Mono" },
            { L"Consolas", "Consolas" },
            { L"Courier New", "Courier New" },
        };
        int selectedFont = 0;
        bool fontFound = false;
        for (int i = 0; i < static_cast<int>(fontOptions.size()); ++i)
        {
            fontCombo->AddItem(fontOptions[static_cast<std::size_t>(i)].first);
            if (fontOptions[static_cast<std::size_t>(i)].second == settings.codeFont)
            {
                selectedFont = i;
                fontFound = true;
            }
        }
        if (!fontFound && !settings.codeFont.empty())
        {
            fontOptions.emplace_back(text::utf8ToWide(settings.codeFont), settings.codeFont);
            fontCombo->AddItem(fontOptions.back().first);
            selectedFont = static_cast<int>(fontOptions.size()) - 1;
        }
        fontCombo->SetSelectedIndex(selectedFont);
        fontCombo->SetHorizontalStretchWeight(1.0f);
        StyleComboBox(fontCombo);

        auto codeSizeBox = std::make_shared<ZufyUI::NumberBox>(
            syntax::ClampCodeFontSize(settings.codeFontSize));
        codeSizeBox->SetRange(9, 32);
        codeSizeBox->SetStep(1);
        codeSizeBox->SetDecimals(0);
        codeSizeBox->SetWidth(92.0f);
        StyleNumberBox(codeSizeBox);

        auto fontRow = std::make_shared<ZufyUI::RowBox>();
        fontRow->SetHeight(34.0f);
        fontRow->SetSpacing(10.0f);
        fontRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto fontLabel = MakeLabel(L"字体", 12.0f, GetUiPalette().text);
        fontLabel->SetWidth(48.0f);
        fontRow->AddChild(fontLabel);
        fontRow->AddChild(fontCombo);
        auto sizeLabel = MakeLabel(L"字号", 12.0f, GetUiPalette().text);
        sizeLabel->SetWidth(40.0f);
        fontRow->AddChild(sizeLabel);
        fontRow->AddChild(codeSizeBox);
        root->AddChild(fontRow);

        // ---- 代码排版（Editor Configuration）：只影响展示，与颜色主题互不影响 ----
        root->AddChild(MakeLabel(L"代码排版（与主题颜色分开保存，切换主题不会重置）", 11.5f,
            GetUiPalette().textSecondary));

        struct CheckItem
        {
            std::shared_ptr<ZufyUI::RowBox> row;
            std::shared_ptr<ZufyUI::CheckBox> box;
        };
        const auto makeCheck = [](const std::wstring& text, bool checked) -> CheckItem
        {
            CheckItem item;
            item.box = std::make_shared<ZufyUI::CheckBox>(checked);
            item.box->SetSize(16.0f);
            item.box->SetCornerRadius(5.0f);
            item.box->SetBoxColor(GetUiPalette().accent);
            item.box->SetHoverBoxColor(GetUiPalette().accentHover);
            item.box->SetBorderColor(GetUiPalette().border);
            item.box->SetCheckColor(GetUiPalette().onAccent);
            item.row = std::make_shared<ZufyUI::RowBox>();
            item.row->SetHeight(24.0f);
            item.row->SetSpacing(6.0f);
            item.row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            item.row->AddChild(item.box);
            item.row->AddChild(MakeLabel(text, 12.0f, GetUiPalette().text));
            return item;
        };

        auto lineNumberSizeBox = std::make_shared<ZufyUI::NumberBox>(
            static_cast<double>(std::clamp(settings.lineNumberFontSize, 9, 32)));
        lineNumberSizeBox->SetRange(9, 32);
        lineNumberSizeBox->SetStep(1);
        lineNumberSizeBox->SetDecimals(0);
        lineNumberSizeBox->SetWidth(92.0f);
        StyleNumberBox(lineNumberSizeBox);

        auto lineHeightBox = std::make_shared<ZufyUI::NumberBox>(
            static_cast<double>(std::clamp(settings.lineHeightRatio, 1.0f, 2.5f)));
        lineHeightBox->SetRange(1.0, 2.5);
        lineHeightBox->SetStep(0.05);
        lineHeightBox->SetDecimals(2);
        lineHeightBox->SetWidth(92.0f);
        StyleNumberBox(lineHeightBox);

        auto wrapCombo = std::make_shared<ZufyUI::ComboBox>();
        wrapCombo->AddItem(L"不换行");
        wrapCombo->AddItem(L"视口换行");
        wrapCombo->AddItem(L"参考列宽换行");
        wrapCombo->SetSelectedIndex(std::clamp(settings.wrapMode, 0, 2));
        wrapCombo->SetHorizontalStretchWeight(1.0f);
        StyleComboBox(wrapCombo);

        auto typographyRow = std::make_shared<ZufyUI::RowBox>();
        typographyRow->SetHeight(34.0f);
        typographyRow->SetSpacing(10.0f);
        typographyRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto lineNumberSizeLabel = MakeLabel(L"行号字号", 12.0f, GetUiPalette().text);
        lineNumberSizeLabel->SetWidth(64.0f);
        typographyRow->AddChild(lineNumberSizeLabel);
        typographyRow->AddChild(lineNumberSizeBox);
        auto lineHeightLabel = MakeLabel(L"行高比例", 12.0f, GetUiPalette().text);
        lineHeightLabel->SetWidth(64.0f);
        typographyRow->AddChild(lineHeightLabel);
        typographyRow->AddChild(lineHeightBox);
        auto wrapLabel = MakeLabel(L"换行模式", 12.0f, GetUiPalette().text);
        wrapLabel->SetWidth(64.0f);
        typographyRow->AddChild(wrapLabel);
        typographyRow->AddChild(wrapCombo);
        root->AddChild(typographyRow);

        auto tabCombo = std::make_shared<ZufyUI::ComboBox>();
        tabCombo->AddItem(L"跟随语言（Go 用 Tab，JS/TS/HTML/CSS 等 2 空格，其余 4 空格）");
        tabCombo->AddItem(L"2 空格");
        tabCombo->AddItem(L"4 空格");
        tabCombo->AddItem(L"8 空格");
        const int tabOptions[] = { 0, 2, 4, 8 };
        int tabIndex = 0;
        for (int i = 0; i < 4; ++i)
        {
            if (tabOptions[i] == settings.tabSize)
            {
                tabIndex = i;
            }
        }
        tabCombo->SetSelectedIndex(tabIndex);
        tabCombo->SetWidth(230.0f);
        StyleComboBox(tabCombo);

        auto rulerColumnBox = std::make_shared<ZufyUI::NumberBox>(
            static_cast<double>(std::clamp(settings.rulerColumn, 20, 300)));
        rulerColumnBox->SetRange(20, 300);
        rulerColumnBox->SetStep(1);
        rulerColumnBox->SetDecimals(0);
        rulerColumnBox->SetWidth(92.0f);
        StyleNumberBox(rulerColumnBox);
        const CheckItem rulerCheck = makeCheck(L"参考列线", settings.showRuler);

        auto optionsRow = std::make_shared<ZufyUI::RowBox>();
        optionsRow->SetHeight(34.0f);
        optionsRow->SetSpacing(10.0f);
        optionsRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto tabLabel = MakeLabel(L"Tab 宽度", 12.0f, GetUiPalette().text);
        tabLabel->SetWidth(64.0f);
        optionsRow->AddChild(tabLabel);
        optionsRow->AddChild(tabCombo);
        optionsRow->AddChild(rulerCheck.row);
        auto rulerColumnLabel = MakeLabel(L"列宽", 12.0f, GetUiPalette().text);
        rulerColumnLabel->SetWidth(40.0f);
        optionsRow->AddChild(rulerColumnLabel);
        optionsRow->AddChild(rulerColumnBox);
        root->AddChild(optionsRow);

        const CheckItem lineNumbersCheck = makeCheck(L"显示行号", settings.showLineNumbers);
        const CheckItem indentGuidesCheck = makeCheck(L"缩进辅助线", settings.indentGuides);
        const CheckItem currentLineCheck = makeCheck(L"当前行高亮", settings.highlightCurrentLine);
        auto checksRow = std::make_shared<ZufyUI::RowBox>();
        checksRow->SetHeight(24.0f);
        checksRow->SetSpacing(18.0f);
        checksRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        checksRow->AddChild(lineNumbersCheck.row);
        checksRow->AddChild(indentGuidesCheck.row);
        checksRow->AddChild(currentLineCheck.row);
        root->AddChild(checksRow);

        auto spacer = std::make_shared<ZufyUI::Label>(L"");
        spacer->SetHeight(1.0f);
        spacer->SetVerticalStretchWeight(1.0f);
        root->AddChild(spacer);

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(36.0f);
        footer->SetSpacing(10.0f);
        footer->SetJustify(ZufyUI::Justify::End);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto cancel = MakeGhostButton(L"取消", 88.0f);
        cancel->Connect(cancel->Clicked, [dialog]() { dialog->Close(); });
        footer->AddChild(cancel);

        auto confirm = MakePrimaryButton(L"保存", 96.0f);
        confirm->Connect(confirm->Clicked,
            [&, dialog]()
            {
                commitLanguage(lastLanguageIndex);
                settings.codeFont = fontOptions[static_cast<std::size_t>(
                    std::clamp(fontCombo->GetSelectedIndex(), 0,
                        static_cast<int>(fontOptions.size()) - 1))].second;
                settings.codeFontSize = syntax::ClampCodeFontSize(
                    static_cast<int>(std::lround(codeSizeBox->GetValue())));
                settings.lineNumberFontSize = std::clamp(
                    static_cast<int>(std::lround(lineNumberSizeBox->GetValue())), 9, 32);
                settings.lineHeightRatio = std::clamp(
                    static_cast<float>(lineHeightBox->GetValue()), 1.0f, 2.5f);
                settings.wrapMode = std::clamp(wrapCombo->GetSelectedIndex(), 0, 2);
                settings.tabSize = tabOptions[std::clamp(tabCombo->GetSelectedIndex(), 0, 3)];
                settings.showRuler = rulerCheck.box->IsChecked();
                settings.rulerColumn = std::clamp(
                    static_cast<int>(std::lround(rulerColumnBox->GetValue())), 20, 300);
                settings.showLineNumbers = lineNumbersCheck.box->IsChecked();
                settings.indentGuides = indentGuidesCheck.box->IsChecked();
                settings.highlightCurrentLine = currentLineCheck.box->IsChecked();
                state.settings = settings;
                state.selectedLanguage =
                    syntax::LanguageId(languages[static_cast<std::size_t>(languageIndex())]);
                accepted = true;
                dialog->Close();
            });
        footer->AddChild(confirm);
        root->AddChild(footer);

        // 选项较多：收紧外边距与行间距，保证 680 高度内完整展示不裁切。
        RunDialog(dialog, owner, nullptr, ZufyUI::Thickness(26, 14, 26, 14), 8.0f);
        return accepted;
    }

    void ShowPrintSettingsDialog(ZufyUI::Window& owner, PrintSettingsHost& host)
    {
        auto dialog = CreateModalWindow(owner, 580, 520, L"打印设置");
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();

        const auto makeCheckRow = [](const std::wstring& text, bool checked,
            std::shared_ptr<ZufyUI::CheckBox>& outCheck) -> std::shared_ptr<ZufyUI::RowBox>
        {
            outCheck = std::make_shared<ZufyUI::CheckBox>(checked);
            outCheck->SetSize(16.0f);
            outCheck->SetCornerRadius(5.0f);
            outCheck->SetBoxColor(GetUiPalette().accent);
            outCheck->SetHoverBoxColor(GetUiPalette().accentHover);
            outCheck->SetBorderColor(GetUiPalette().border);
            outCheck->SetCheckColor(GetUiPalette().onAccent);
            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetHeight(24.0f);
            row->SetSpacing(6.0f);
            row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
            row->AddChild(outCheck);
            row->AddChild(MakeLabel(text, 12.0f, GetUiPalette().text));
            return row;
        };
        const auto makeTextBox = [](const std::wstring& text, const std::wstring& placeholder)
            -> std::shared_ptr<ZufyUI::TextBox>
        {
            auto box = std::make_shared<ZufyUI::TextBox>();
            box->SetHeight(32.0f);
            box->SetFont(Font(12.5f));
            box->SetText(text);
            box->SetPlaceholder(placeholder);
            box->SetBackgroundColor(GetUiPalette().surface);
            box->SetBorderColor(GetUiPalette().border);
            box->SetTextColor(GetUiPalette().text);
            box->SetPlaceholderColor(GetUiPalette().textSecondary);
            box->SetHorizontalStretchWeight(1.0f);
            return box;
        };

        // 打印范围
        std::shared_ptr<ZufyUI::CheckBox> selectionCheck;
        auto selectionRow = makeCheckRow(L"仅打印选区（使用编辑器当前选中内容）", host.selectionOnly && host.hasSelection,
            selectionCheck);
        if (!host.hasSelection)
        {
            selectionCheck->SetEnabled(false);
        }
        root->AddChild(selectionRow);

        // 纸张
        auto paperCombo = std::make_shared<ZufyUI::ComboBox>();
        for (const PrintPaperSize size : { PrintPaperSize::A4, PrintPaperSize::A5,
            PrintPaperSize::B5, PrintPaperSize::LETTER })
        {
            paperCombo->AddItem(PrintPaperDisplayName(size));
        }
        paperCombo->SetSelectedIndex(static_cast<int>(host.settings.paper));
        paperCombo->SetHorizontalStretchWeight(1.0f);
        StyleComboBox(paperCombo);
        root->AddChild(MakeFormRow(L"纸张大小", paperCombo, 100.0f));

        // 边距
        const auto makeMarginBox = [](double value) -> std::shared_ptr<ZufyUI::NumberBox>
        {
            auto box = std::make_shared<ZufyUI::NumberBox>(value);
            box->SetRange(5.0, 60.0);
            box->SetStep(1.0);
            box->SetDecimals(0);
            box->SetWidth(84.0f);
            StyleNumberBox(box);
            return box;
        };
        auto marginTopBox = makeMarginBox(host.settings.marginTopMm);
        auto marginBottomBox = makeMarginBox(host.settings.marginBottomMm);
        auto marginLeftBox = makeMarginBox(host.settings.marginLeftMm);
        auto marginRightBox = makeMarginBox(host.settings.marginRightMm);
        auto marginRow1 = std::make_shared<ZufyUI::RowBox>();
        marginRow1->SetHeight(34.0f);
        marginRow1->SetSpacing(10.0f);
        marginRow1->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto marginLabel1 = MakeLabel(L"边距（mm）", 12.0f, GetUiPalette().text);
        marginLabel1->SetWidth(100.0f);
        marginRow1->AddChild(marginLabel1);
        for (const auto& pair : { std::pair<const wchar_t*, std::shared_ptr<ZufyUI::NumberBox>>{ L"上", marginTopBox },
            { L"下", marginBottomBox }, { L"左", marginLeftBox }, { L"右", marginRightBox } })
        {
            marginRow1->AddChild(MakeLabel(pair.first, 12.0f, GetUiPalette().textSecondary));
            marginRow1->AddChild(pair.second);
            auto gap = MakeLabel(L"", 12.0f, GetUiPalette().text);
            gap->SetWidth(4.0f);
            marginRow1->AddChild(gap);
        }
        root->AddChild(marginRow1);

        // 页眉
        std::shared_ptr<ZufyUI::CheckBox> headerCheck;
        auto headerCheckRow = makeCheckRow(L"显示页眉", host.settings.headerEnabled, headerCheck);
        auto headerBox = makeTextBox(host.settings.headerText,
            host.documentTitle.empty() ? L"留空则使用文档名" : host.documentTitle);
        auto headerRow = std::make_shared<ZufyUI::RowBox>();
        headerRow->SetHeight(36.0f);
        headerRow->SetSpacing(12.0f);
        headerRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        headerRow->AddChild(headerCheckRow);
        headerRow->AddChild(headerBox);
        root->AddChild(headerRow);

        // 页脚与页码
        std::shared_ptr<ZufyUI::CheckBox> pageNumberCheck;
        auto pageNumberRow = makeCheckRow(L"显示页码", host.settings.pageNumbersEnabled, pageNumberCheck);
        root->AddChild(pageNumberRow);
        auto footerBox = makeTextBox(host.settings.footerText, L"页脚附加文字（可选）");
        root->AddChild(MakeFormRow(L"页脚文字", footerBox, 100.0f));

        auto hint = MakeLabel(L"导出 PDF 将使用系统「Microsoft Print to PDF」驱动；Markdown 文档按预览版式分页。",
            11.0f, GetUiPalette().textSecondary);
        hint->SetTextOverflow(ZufyUI::Label::TextOverflow::Wrap);
        root->AddChild(hint);

        auto footer = std::make_shared<ZufyUI::RowBox>();
        footer->SetHeight(36.0f);
        footer->SetSpacing(10.0f);
        footer->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto footerStretch = MakeLabel(L"", 12.0f, GetUiPalette().text);
        footerStretch->SetHeight(1.0f);
        footerStretch->SetHorizontalStretchWeight(1.0f);
        footer->AddChild(footerStretch);

        auto cancel = MakeGhostButton(L"取消", 88.0f);
        cancel->Connect(cancel->Clicked, [dialog]() { dialog->Close(); });
        footer->AddChild(cancel);

        auto confirm = MakePrimaryButton(L"确定", 96.0f);
        confirm->Connect(confirm->Clicked,
            [dialog, &host, selectionCheck, paperCombo, marginTopBox, marginBottomBox, marginLeftBox,
                marginRightBox, headerCheck, headerBox, pageNumberCheck, footerBox]()
            {
                host.settings.paper = static_cast<PrintPaperSize>(std::clamp(paperCombo->GetSelectedIndex(), 0, 3));
                host.settings.marginTopMm = marginTopBox->GetValue();
                host.settings.marginBottomMm = marginBottomBox->GetValue();
                host.settings.marginLeftMm = marginLeftBox->GetValue();
                host.settings.marginRightMm = marginRightBox->GetValue();
                host.settings.headerEnabled = headerCheck->IsChecked();
                host.settings.headerText = headerBox->GetText();
                host.settings.pageNumbersEnabled = pageNumberCheck->IsChecked();
                host.settings.footerText = footerBox->GetText();
                host.selectionOnly = selectionCheck->IsChecked() && host.hasSelection;
                host.accepted = true;
                dialog->Close();
            });
        footer->AddChild(confirm);
        root->AddChild(footer);

        RunDialog(dialog, owner);
    }

    void ShowCommandPaletteDialog(ZufyUI::Window& owner,
        const std::vector<CommandPaletteEntry>& entries,
        const std::function<void(const std::string&)>& onExecute)
    {
        auto dialog = CreateModalWindow(owner, 580, 470, L"命令面板");
        if (!dialog)
        {
            return;
        }
        auto root = dialog->GetRootColumnBox();
        root->SetSpacing(10.0f);

        auto field = MakeSearchField(L"搜索命令、分类或命令 ID", L"");
        root->AddChild(field.card);

        auto scroll = std::make_shared<ZufyUI::ScrollViewer>();
        scroll->SetVerticalStretchWeight(1.0f);
        scroll->SetVerticalScrollEnabled(true);
        scroll->SetHorizontalScrollEnabled(false);
        auto list = std::make_shared<ZufyUI::ColumnBox>();
        list->SetSpacing(2.0f);
        scroll->SetContent(list);
        root->AddChild(scroll);

        auto hint = MakeLabel(L"↑ ↓ 选择      Enter 执行      Esc 关闭",
            11.5f, GetUiPalette().textSecondary);
        root->AddChild(hint);

        struct Result
        {
            std::string id;
            std::shared_ptr<ZufyUI::Button> button;
            std::shared_ptr<ZufyUI::Label> title;
        };
        std::vector<Result> matches;
        int selected = -1;
        std::string chosen;
        const auto select = [&](int next)
        {
            if (next < 0 || next >= static_cast<int>(matches.size())) return;
            const auto& p = GetUiPalette();
            if (selected >= 0)
            {
                matches[selected].button->SetColors(TransparentColor(), p.surface, p.selected);
                matches[selected].title->SetTextColor(p.text);
            }
            selected = next;
            matches[next].button->SetColors(p.selected, p.selected, p.surfaceAlt);
            matches[next].title->SetTextColor(p.accentText);
        };
        auto refresh = [&]()
        {
            list->ClearChildren();
            matches.clear();
            selected = -1;
            scroll->ScrollTo(0, 0, false);
            std::wstring query = field.box->GetText();
            std::transform(query.begin(), query.end(), query.begin(),
                [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
            int shown = 0;
            for (const CommandPaletteEntry& entry : entries)
            {
                const std::wstring titleLower = [&entry]()
                {
                    std::wstring value = entry.title;
                    std::transform(value.begin(), value.end(), value.begin(),
                        [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
                    return value;
                }();
                const std::wstring categoryLower = [&entry]()
                {
                    std::wstring value = entry.category;
                    std::transform(value.begin(), value.end(), value.begin(),
                        [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
                    return value;
                }();
                std::wstring idWide = text::utf8ToWide(entry.id);
                std::transform(idWide.begin(), idWide.end(), idWide.begin(),
                    [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
                if (!query.empty() && titleLower.find(query) == std::wstring::npos
                    && categoryLower.find(query) == std::wstring::npos
                    && idWide.find(query) == std::wstring::npos)
                {
                    continue;
                }
                if (++shown > 60)
                {
                    break;
                }
                const auto& p = GetUiPalette();
                auto button = MakeGhostButton(L"", 512.0f);
                button->SetHeight(36);
                button->SetPadding(12);
                button->SetColors(TransparentColor(), p.surface, p.selected);
                button->SetAccessibleName(entry.title + L" " + entry.shortcut);
                auto row = std::make_shared<ZufyUI::RowBox>();
                row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
                row->SetSpacing(12);
                auto category = MakeLabel(entry.category, 11.5f, p.textSecondary);
                category->SetWidth(48);
                row->AddChild(category);
                auto title = MakeLabel(entry.title, 13.0f, p.text, true);
                title->SetHorizontalStretchWeight(1);
                title->SetTextOverflow(ZufyUI::Label::TextOverflow::Ellipsis);
                row->AddChild(title);
                if (!entry.shortcut.empty())
                {
                    auto keys = MakeLabel(entry.shortcut, 11.5f, p.textSecondary);
                    keys->SetPadding(ZufyUI::Thickness(7, 2, 7, 2));
                    keys->SetBackgroundCornerRadius(4);
                    keys->SetBackgroundColor(p.surfaceAlt);
                    row->AddChild(keys);
                }
                button->SetContent(row);
                button->Connect(button->Clicked, [&chosen, window = dialog.get(), id = entry.id]()
                {
                    chosen = id;
                    window->Close();
                });
                list->AddChild(button);
                matches.push_back({entry.id, button, title});
            }
            if (matches.empty())
            {
                list->AddChild(MakeLabel(L"没有匹配的命令，试试其他关键词", 13.0f,
                    GetUiPalette().textSecondary));
            }
            // An empty query must not run the first registry command on an accidental Enter.
            else if (!query.empty()) select(0);
        };
        field.box->Connect(field.box->TextChanged, [refresh](const std::wstring&) { refresh(); });
        field.box->Connect(field.box->ReturnPressed, [&]()
        {
            if (selected >= 0)
            {
                chosen = matches[selected].id;
                dialog->Close();
            }
        });
        field.clear->Connect(field.clear->Clicked, [&]()
        {
            field.box->SetText(L"");
            dialog->FocusElement(field.box.get());
        });
        const int keyHandler = dialog->AddKeyHandler([&](int key)
        {
            if ((key != VK_DOWN && key != VK_UP) || matches.empty()) return false;
            if (dialog->GetFocusedElement() != field.box.get())
                dialog->FocusElement(field.box.get());
            const int last = static_cast<int>(matches.size()) - 1;
            select(selected < 0 ? (key == VK_DOWN ? 0 : last)
                : std::clamp(selected + (key == VK_DOWN ? 1 : -1), 0, last));
            const auto view = scroll->GetArrangedRect();
            const auto item = matches[selected].button->GetArrangedRect();
            const float offset = scroll->GetScrollOffsetY();
            if (item.y < view.y)
                scroll->ScrollTo(0, offset + item.y - view.y, false);
            else if (item.y + item.height > view.y + view.height)
                scroll->ScrollTo(0, offset + item.y + item.height - view.y - view.height, false);
            return true;
        });
        refresh();
        RunDialog(dialog, owner, field.box, ZufyUI::Thickness(20, 16, 20, 14), 10.0f);
        dialog->RemoveKeyHandler(keyHandler);
        if (!chosen.empty() && onExecute)
        {
            onExecute(chosen);
        }
    }
}
