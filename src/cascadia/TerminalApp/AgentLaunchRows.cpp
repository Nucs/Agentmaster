// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the rows the two launch dialogs share (AgentLaunchRows.h has the design and the rules). What the title box and its
// pills show, and what a launch does with the title, is decided by AgentMaster/TitleSuggest.h; the titles come from
// AgentMaster/SessionTitler.cpp. This file is the XAML between them, and the timing of the requests.

#include "pch.h"
#include "AgentLaunchRows.h"

#include "AgentAmbientAnimation.h" // AgentSetTitlePulse: the titles pulse while new ones are written, as a renamed tab's does
#include "AgentAutomation.h" // the rows' AutomationIds, the title box's name and state (E2E_TESTING.md §6.3)
#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentTipHelpers.h" // AgentSetTip: the islands-safe hover tooltips
#include "AgentMaster/ClaudeSpawn.h" // AppendStateLog
#include "AgentMaster/LaunchPresetsOs.h" // LaunchMenuEntries / ShouldOfferAddPresets: the models and presets behind the pills

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Input;
using namespace winrt::Windows::UI::Xaml::Media;
using winrt::Windows::System::VirtualKey;
using winrt::Windows::UI::Color;

namespace winrt::TerminalApp::implementation
{
    using namespace ::Agentmaster::AiTitle; // the pure half's names: TitleChoices, TitleLook, TitlePill, LaunchTitleLater, ...

    namespace
    {
        // The icon font, named rather than left to the theme's default, as the side panel's icons are: the glyphs below exist in
        // both families (Windows 10 has only the second).
        constexpr const wchar_t* kRowIconFont = L"Segoe Fluent Icons, Segoe MDL2 Assets";
        constexpr const wchar_t* kSparkleGlyph = L"\xE794"; // marks a title the AI suggested
        constexpr const wchar_t* kRefreshGlyph = L"\xE72C"; // Refresh: the glyph "Restart session" wears too

        // The boxes: the size of the launch box beside them, a message box of two lines that grows to about seven and then scrolls,
        // a title box of one line that grows with its title.
        constexpr double kBoxFontPx = 14.0;
        constexpr double kMessageMinHeightPx = 52.0;
        constexpr double kMessageMaxHeightPx = 148.0;
        constexpr double kTitleMinHeightPx = 32.0;
        constexpr double kTitleMaxHeightPx = 112.0;
        // The title box's insets (its Padding, without the 1 DIP border the template adds around it). The dim title is drawn over the
        // empty box with the same insets, so it stands exactly where typed text will. While a suggested title is shown there is room
        // for the sparkle on the left and for "Tab" on the right; ⟳ keeps its room always.
        constexpr double kTitlePadLeft = 10.0;
        constexpr double kTitlePadLeftSparkle = 33.0;
        constexpr double kTitlePadTop = 5.0;
        constexpr double kTitlePadRight = 36.0;
        constexpr double kTitlePadRightTabChip = 76.0;
        constexpr double kTitlePadBottom = 6.0;
        constexpr double kBoxBorderPx = 1.0;

        // The gaps between two pills, across and down.
        constexpr float kPillGapX = 6.0f;
        constexpr float kPillGapY = 6.0f;

        // The dim title's two strengths: a suggested one reads as an offer, the automatic name as a mere default.
        constexpr uint8_t kSuggestedAlpha = 0x99; // 60 %
        constexpr uint8_t kAutomaticAlpha = 0x6B; // 42 %

        // A solid brush.
        //   a, r, g, b - the color.
        //   throws     - what the element creation throws (every builder's callers contain it).
        SolidColorBrush Paint(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
        {
            return SolidColorBrush{ Color{ a, r, g, b } };
        }

        // The wrap panel (AgentMakeWrapPanel). A code-only Panel, never named in markup: winrt::make returns it as a Panel. It is
        // this unit's own, as the side panel's chips row and the transcript overlay's box row have theirs: the gaps differ.
        struct AgentPillWrapPanel : PanelT<AgentPillWrapPanel>
        {
            // Measures every child against the line's width and stacks the lines.
            //   available - the room; its width bounds a line, its height is unbounded in practice.
            //   returns   - the widest line and the lines' total height.
            winrt::Windows::Foundation::Size MeasureOverride(const winrt::Windows::Foundation::Size& available)
            {
                const float lineWidth = available.Width;
                const winrt::Windows::Foundation::Size childRoom{ lineWidth, std::numeric_limits<float>::infinity() };
                float x = 0.0f;
                float y = 0.0f;
                float lineHeight = 0.0f;
                float widest = 0.0f;
                for (const auto& child : Children())
                {
                    if (child.Visibility() == Visibility::Collapsed)
                    {
                        continue; // no place, and no gap either
                    }
                    child.Measure(childRoom);
                    const auto wanted = child.DesiredSize();
                    const float w = std::min(wanted.Width, lineWidth);
                    if (x > 0.0f && x + w > lineWidth)
                    {
                        // Never before a line's first child: one wider than the line still gets placed.
                        y += lineHeight + kPillGapY;
                        x = 0.0f;
                        lineHeight = 0.0f;
                    }
                    x += w;
                    widest = std::max(widest, x);
                    x += kPillGapX;
                    lineHeight = std::max(lineHeight, wanted.Height);
                }
                return winrt::Windows::Foundation::Size{ widest, y + lineHeight };
            }

            // Places every child where MeasureOverride's walk put it, at the top of its line: a two-line title and a one-line one
            // beside it start level.
            //   finalSize - the room the panel got.
            //   returns   - the same.
            winrt::Windows::Foundation::Size ArrangeOverride(const winrt::Windows::Foundation::Size& finalSize)
            {
                const float lineWidth = finalSize.Width;
                float x = 0.0f;
                float y = 0.0f;
                float lineHeight = 0.0f;
                for (const auto& child : Children())
                {
                    if (child.Visibility() == Visibility::Collapsed)
                    {
                        continue;
                    }
                    const auto wanted = child.DesiredSize();
                    const float w = std::min(wanted.Width, lineWidth);
                    if (x > 0.0f && x + w > lineWidth)
                    {
                        y += lineHeight + kPillGapY;
                        x = 0.0f;
                        lineHeight = 0.0f;
                    }
                    child.Arrange(winrt::Windows::Foundation::Rect{ x, y, w, wanted.Height });
                    x += w + kPillGapX;
                    lineHeight = std::max(lineHeight, wanted.Height);
                }
                return finalSize;
            }
        };

        // A pill: a Button that never takes the keyboard (the caret stays in its box, so Enter still launches) and wears its colors
        // through its own resources as well as its properties, set before it enters the tree: the template's hover and press
        // states then keep the pill's colors.
        //   lit     - the pill of the choice in effect.
        //   returns - the pill, without content.
        //   throws  - what the element creation throws.
        Button MakePill(bool lit)
        {
            Button pill{};
            pill.FontSize(12);
            pill.MinWidth(0);
            pill.MinHeight(0);
            pill.BorderThickness(ThicknessHelper::FromUniformLength(1));
            pill.IsTabStop(false);
            pill.AllowFocusOnInteraction(false);
            const auto rest = lit ? Paint(0xFF, 0x2A, 0x4D, 0x66) : Paint(0xFF, 0x2F, 0x2F, 0x2F);
            const auto over = lit ? Paint(0xFF, 0x33, 0x60, 0x7F) : Paint(0xFF, 0x3A, 0x3A, 0x3A);
            const auto down = lit ? Paint(0xFF, 0x22, 0x40, 0x5A) : Paint(0xFF, 0x45, 0x45, 0x45);
            const auto edge = lit ? Paint(0xFF, 0x60, 0xCD, 0xFF) : Paint(0xFF, 0x4A, 0x4A, 0x4A);
            const auto ink = lit ? Paint(0xFF, 0xFF, 0xFF, 0xFF) : Paint(0xFF, 0xE6, 0xE6, 0xE6);
            const auto white = Paint(0xFF, 0xFF, 0xFF, 0xFF);
            pill.Background(rest);
            pill.BorderBrush(edge);
            pill.Foreground(ink);
            const auto res = pill.Resources();
            res.Insert(winrt::box_value(L"ButtonBackground"), rest);
            res.Insert(winrt::box_value(L"ButtonBackgroundPointerOver"), over);
            res.Insert(winrt::box_value(L"ButtonBackgroundPressed"), down);
            res.Insert(winrt::box_value(L"ButtonBorderBrush"), edge);
            res.Insert(winrt::box_value(L"ButtonBorderBrushPointerOver"), edge);
            res.Insert(winrt::box_value(L"ButtonBorderBrushPressed"), edge);
            res.Insert(winrt::box_value(L"ButtonForeground"), ink);
            res.Insert(winrt::box_value(L"ButtonForegroundPointerOver"), white);
            res.Insert(winrt::box_value(L"ButtonForegroundPressed"), white);
            AgentSetItemStatus(pill, lit ? kAgentStatusSelected : std::wstring_view{});
            return pill;
        }

        // An icon of the row font.
        //   glyph - its code point; size - its font size in DIPs.
        FontIcon MakeRowIcon(const wchar_t* glyph, double size)
        {
            FontIcon icon{};
            icon.FontFamily(FontFamily{ kRowIconFont });
            icon.Glyph(glyph);
            icon.FontSize(size);
            icon.IsHitTestVisible(false);
            Automation::AutomationProperties::SetAccessibilityView(icon, Automation::Peers::AccessibilityView::Raw); // the element it belongs to has the name
            return icon;
        }

        // Is a modifier key down? Read as the other key handlers of these dialogs read it.
        //   vk - VK_SHIFT, VK_CONTROL or VK_MENU.
        bool KeyIsDown(int vk) noexcept
        {
            return (::GetKeyState(vk) & 0x8000) != 0;
        }
    }

    Panel AgentMakeWrapPanel()
    {
        return winrt::make<AgentPillWrapPanel>();
    }

    Grid AgentMakeLaunchRow(const wchar_t* caption, double captionTop, const FrameworkElement& content, std::wstring_view automationId)
    {
        Grid row{};
        ColumnDefinition labelColumn{};
        labelColumn.Width(GridLengthHelper::FromPixels(kAgentLaunchLabelColumnPx));
        ColumnDefinition contentColumn{};
        contentColumn.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        row.ColumnDefinitions().Append(labelColumn);
        row.ColumnDefinitions().Append(contentColumn);
        TextBlock label{};
        label.Text(caption);
        label.FontSize(10.5);
        label.CharacterSpacing(60);
        label.Opacity(0.6);
        label.VerticalAlignment(VerticalAlignment::Top);
        label.Margin(ThicknessHelper::FromLengths(2, captionTop, 0, 0));
        row.Children().Append(label);
        Grid::SetColumn(content, 1);
        row.Children().Append(content);
        AgentSetAutomationId(row, automationId);
        return row;
    }

    std::wstring AgentTargetPillsSignature(const AgentTargetPillsSpec& spec)
    {
        std::wstring signature = std::wstring{ ::Agentmaster::ShouldOfferAddPresets() ? L"A" : L"-" } + L"\x1f" + spec.customModel + L"\x1f" + spec.target;
        for (const auto& [name, id] : ::Agentmaster::LaunchMenuEntries(spec.launchModels))
        {
            signature += L"\x1e" + name + L"\x1f" + id;
        }
        return signature;
    }

    void AgentFillTargetPills(const Panel& models, const Panel& presets, const AgentTargetPillsSpec& spec)
    {
        models.Children().Clear();
        presets.Children().Clear();
        const auto entries = ::Agentmaster::LaunchMenuEntries(spec.launchModels);
        // The pills' shape: one line of text, fully rounded.
        const auto makePill = [&](const std::wstring& label, bool lit, const std::wstring& tip, const std::wstring& key) {
            auto pill = MakePill(lit);
            pill.Content(winrt::box_value(winrt::hstring{ label }));
            pill.Padding(ThicknessHelper::FromLengths(10, 2, 10, 3));
            pill.CornerRadius(CornerRadiusHelper::FromUniformRadius(12));
            AgentSetTip(pill, winrt::hstring{ tip });
            AgentSetAutomationId(pill, spec.idStem + L"." + key);
            return pill;
        };
        // A pill that picks a TARGET: its click makes it what the launch starts on. It keeps the spec's callback, never itself.
        const auto addTarget = [&](const Panel& panel, const std::wstring& label, const std::wstring& target, const std::wstring& tip, const std::wstring& key) {
            auto pill = makePill(label, target == spec.target, tip, key);
            pill.Click([pick = spec.pick, target](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                if (pick)
                {
                    pick(target); // the dialog's: it contains its own failures
                }
            });
            panel.Children().Append(pill);
        };
        const auto addCommand = [&](const Panel& panel, const std::wstring& label, const std::wstring& tip, const std::wstring& key, const std::function<void()>& run) {
            auto pill = makePill(label, false, tip, key);
            pill.Click([run](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                if (run)
                {
                    run();
                }
            });
            panel.Children().Append(pill);
        };

        // MODEL: Default · each launch model · the model typed into Specify… · Specify…
        addTarget(models, L"Default", std::wstring{}, spec.defaultTip, L"model.default");
        bool anyPreset = false;
        for (const auto& [name, id] : entries)
        {
            if (::Agentmaster::IsPresetToken(id))
            {
                anyPreset = true;
                addTarget(presets, name, id,
                          L"Start the session with the \x201C" + name + L"\x201D preset \x2014 its provider, models, limits and arguments. Resume, restart, fork and /handover keep it. Edit presets in the Manager's Settings (\x2699) \x2192 Presets.",
                          L"preset." + id.substr(1));
            }
            else
            {
                addTarget(models, name, id,
                          L"Start the session on --model " + id + L". Resume, restart, fork and /handover keep that model. Edit this list in the Manager's Settings (\x2699) \x2192 Sessions \x2192 Launch models.",
                          L"model." + id);
            }
        }
        if (!spec.customModel.empty())
        {
            addTarget(models, L"\x270E " + spec.customModel, spec.customModel, L"The model you typed into Specify\x2026, for this launch only.", L"model.custom");
        }
        addCommand(models, L"Specify\x2026", L"Type any model id for this ONE session \x2014 e.g. a model newer than your list, or a pinned version. The prompt remembers what you type.", L"model.specify", spec.specify);
        // PRESET: the visible presets above, or — while the user has none at all — one "Add presets…" that says where they are made.
        if (!anyPreset && ::Agentmaster::ShouldOfferAddPresets())
        {
            addCommand(presets, std::wstring{ ::Agentmaster::kAddPresetsMenuText }, std::wstring{ ::Agentmaster::kAddPresetsMenuTip }, L"preset.add", spec.addPresets);
        }
    }

    // ===== AgentOpeningFields =========================================================================================

    std::shared_ptr<AgentOpeningFields> AgentOpeningFields::Create(AgentOpeningFieldsHost host)
    {
        std::shared_ptr<AgentOpeningFields> self{ new AgentOpeningFields{ std::move(host) } };
        self->_Build(); // after the shared_ptr exists: every handler captures it weakly
        return self;
    }

    AgentOpeningFields::AgentOpeningFields(AgentOpeningFieldsHost host) :
        _host{ std::move(host) }
    {
    }

    AgentOpeningFields::~AgentOpeningFields()
    {
        Shutdown();
    }

    void AgentOpeningFields::_Build()
    {
        _BuildMessageRow();
        _BuildTitleRow();
        _Paint();
    }

    void AgentOpeningFields::_BuildMessageRow()
    {
        _messageBox = TextBox{};
        _messageBox.AcceptsReturn(true); // Shift+Enter; the dialog claims the plain Enter before the box sees it
        _messageBox.TextWrapping(TextWrapping::Wrap);
        _messageBox.FontSize(kBoxFontPx);
        _messageBox.MinHeight(kMessageMinHeightPx);
        _messageBox.MaxHeight(kMessageMaxHeightPx);
        _messageBox.IsSpellCheckEnabled(false); // names, paths and code words would all be underlined
        // Dim while the box is empty (the user's note: "make message 2nd row and 'optional' in placeholder gray when empty"); it is
        // also the box's accessible name.
        _messageBox.PlaceholderText(_host.fork ? L"First message to the fork (optional)" : L"First message (optional)");
        ScrollViewer::SetVerticalScrollBarVisibility(_messageBox, ScrollBarVisibility::Auto);
        AgentSetTip(_messageBox, _host.fork ?
                                     L"What the fork should do first. It is sent as the fork starts, and the titles below are written from it. Enter forks and sends, Shift+Enter starts a new line. Left empty, the fork waits for you." :
                                     L"What the session should do first. It is sent as the session starts, and the titles below are written from it. Enter launches and sends, Shift+Enter starts a new line. Left empty, the session waits for you.");
        AgentSetAutomationId(_messageBox, _host.idStem + L".message");
        _messageBox.TextChanged([weak = weak_from_this()](const winrt::Windows::Foundation::IInspectable&, const TextChangedEventArgs&) {
            if (const auto self = weak.lock())
            {
                self->_OnMessageChanged(); // never throws
            }
        });
        _messageRow = AgentMakeLaunchRow(L"MESSAGE", 8, _messageBox, _host.idStem + L".messageRow");
    }

    void AgentOpeningFields::_BuildTitleRow()
    {
        const auto weak = weak_from_this();

        _titleBox = TextBox{};
        _titleBox.AcceptsReturn(true); // a title can have a second line: its break is the box's own lone CR (SessionTitleEdit.h)
        _titleBox.TextWrapping(TextWrapping::Wrap);
        _titleBox.FontSize(kBoxFontPx);
        _titleBox.MinHeight(kTitleMinHeightPx);
        _titleBox.MaxHeight(kTitleMaxHeightPx);
        _titleBox.IsSpellCheckEnabled(false);
        ScrollViewer::SetVerticalScrollBarVisibility(_titleBox, ScrollBarVisibility::Auto);
        AgentSetAutomationId(_titleBox, _host.idStem + L".title");
        AgentSetAccessibleName(_titleBox, L"Title"); // it has neither a header nor a placeholder to be named by
        _titleBox.TextChanged([weak](const winrt::Windows::Foundation::IInspectable&, const TextChangedEventArgs&) {
            if (const auto self = weak.lock())
            {
                self->_OnTitleTyped(); // never throws
            }
        });
        // Tab takes the dim title as text. In the tunneling PreviewKeyDown, so the key never moves the focus on; with text in the
        // box, or nothing suggested, Tab is the usual Tab.
        _titleBox.PreviewKeyDown([weak](const winrt::Windows::Foundation::IInspectable&, const KeyRoutedEventArgs& e) {
            const auto self = weak.lock();
            if (!self || e.Key() != VirtualKey::Tab || KeyIsDown(VK_SHIFT) || KeyIsDown(VK_CONTROL) || KeyIsDown(VK_MENU))
            {
                return;
            }
            try
            {
                if (self->_DimTitleCanBeTaken())
                {
                    e.Handled(true);
                    self->_TakeDimTitle();
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"launch rows: Tab in the title box"); // Rule #18. Recovery: the title stays dim, and Enter uses it all the same
            }
        });

        // The dim title, drawn over the empty box where its text will stand. An overlay rather than the box's own placeholder: it
        // pulses while new titles are written, and its color says whether it is a suggestion or only the automatic name.
        _dimTitle = TextBlock{};
        _dimTitle.FontSize(kBoxFontPx);
        _dimTitle.TextWrapping(TextWrapping::Wrap);
        _dimTitle.VerticalAlignment(VerticalAlignment::Top);
        _dimTitle.IsHitTestVisible(false); // a click lands in the box
        Automation::AutomationProperties::SetAccessibilityView(_dimTitle, Automation::Peers::AccessibilityView::Raw); // the box's item status says it

        _sparkle = MakeRowIcon(kSparkleGlyph, 14);
        _sparkle.Foreground(Paint(0xFF, 0x9F, 0xD8, 0xFF));
        _sparkle.HorizontalAlignment(HorizontalAlignment::Left);
        _sparkle.VerticalAlignment(VerticalAlignment::Top);
        _sparkle.Margin(ThicknessHelper::FromLengths(11, 9, 0, 0));

        _tabChip = Border{};
        _tabChip.BorderBrush(Paint(0xFF, 0x55, 0x55, 0x55));
        _tabChip.BorderThickness(ThicknessHelper::FromUniformLength(1));
        _tabChip.CornerRadius(CornerRadiusHelper::FromUniformRadius(4)); // one per dialog: its composition node costs nothing
        _tabChip.Padding(ThicknessHelper::FromLengths(6, 0, 6, 1));
        _tabChip.HorizontalAlignment(HorizontalAlignment::Right);
        _tabChip.VerticalAlignment(VerticalAlignment::Top);
        _tabChip.Margin(ThicknessHelper::FromLengths(0, 8, 36, 0));
        _tabChip.IsHitTestVisible(false);
        {
            TextBlock key{};
            key.Text(L"Tab");
            key.FontSize(10.5);
            key.Foreground(Paint(0xFF, 0xB9, 0xB9, 0xB9));
            Automation::AutomationProperties::SetAccessibilityView(key, Automation::Peers::AccessibilityView::Raw);
            _tabChip.Child(key);
        }

        // ⟳: three new titles. Transparent until hovered (its own brushes: a null background would take clicks only on the glyph),
        // and it never takes the keyboard, so the caret stays where the user types.
        _refresh = Button{};
        _refresh.Width(30);
        _refresh.Height(28);
        _refresh.MinWidth(0);
        _refresh.MinHeight(0);
        _refresh.Padding(ThicknessHelper::FromUniformLength(0));
        _refresh.BorderThickness(ThicknessHelper::FromUniformLength(0));
        _refresh.CornerRadius(CornerRadiusHelper::FromUniformRadius(4));
        _refresh.HorizontalAlignment(HorizontalAlignment::Right);
        _refresh.VerticalAlignment(VerticalAlignment::Top);
        _refresh.Margin(ThicknessHelper::FromLengths(0, 2, 2, 0));
        _refresh.IsTabStop(false);
        _refresh.AllowFocusOnInteraction(false);
        {
            const auto rest = Paint(0x00, 0xFF, 0xFF, 0xFF);
            const auto ink = Paint(0xFF, 0xD7, 0xD7, 0xD7);
            const auto white = Paint(0xFF, 0xFF, 0xFF, 0xFF);
            _refresh.Background(rest);
            _refresh.Foreground(ink);
            const auto res = _refresh.Resources();
            res.Insert(winrt::box_value(L"ButtonBackground"), rest);
            res.Insert(winrt::box_value(L"ButtonBackgroundPointerOver"), Paint(0x1F, 0xFF, 0xFF, 0xFF));
            res.Insert(winrt::box_value(L"ButtonBackgroundPressed"), Paint(0x33, 0xFF, 0xFF, 0xFF));
            res.Insert(winrt::box_value(L"ButtonForeground"), ink);
            res.Insert(winrt::box_value(L"ButtonForegroundPointerOver"), white);
            res.Insert(winrt::box_value(L"ButtonForegroundPressed"), white);
        }
        {
            Grid face{};
            _refreshGlyph = MakeRowIcon(kRefreshGlyph, 13);
            face.Children().Append(_refreshGlyph);
            // WinUI's ring spins as a Composition animation, so it keeps no XAML frame loop running; it is active only while shown.
            _refreshRing = winrt::Microsoft::UI::Xaml::Controls::ProgressRing{};
            _refreshRing.Width(14);
            _refreshRing.Height(14);
            _refreshRing.MinWidth(0); // the style's 16 DIP floor would win over the size
            _refreshRing.MinHeight(0);
            _refreshRing.IsActive(false);
            _refreshRing.Visibility(Visibility::Collapsed);
            face.Children().Append(_refreshRing);
            _refresh.Content(face);
        }
        AgentSetAccessibleName(_refresh, L"New titles");
        AgentSetAutomationId(_refresh, _host.idStem + L".title.refresh");
        _refresh.Click([weak](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weak.lock())
            {
                self->_RefreshTitles(); // never throws
            }
        });

        _titleCell = Grid{};
        _titleCell.Children().Append(_titleBox); // stretches over the cell, which a dim title of two lines makes taller
        _titleCell.Children().Append(_dimTitle);
        _titleCell.Children().Append(_sparkle);
        _titleCell.Children().Append(_tabChip);
        _titleCell.Children().Append(_refresh);

        _pills = AgentMakeWrapPanel();
        _pills.HorizontalAlignment(HorizontalAlignment::Left);
        AgentSetAutomationId(_pills, _host.idStem + L".title.picks");

        _titleColumn = StackPanel{};
        _titleColumn.Spacing(kPillGapY);
        _titleColumn.Children().Append(_titleCell);
        _titleColumn.Children().Append(_pills);
        _titleRow = AgentMakeLaunchRow(L"TITLE", 9, _titleColumn, _host.idStem + L".titleRow");
    }

    bool AgentOpeningFields::Open(const std::wstring& automaticTitle, const std::wstring& about)
    {
        _DropRequest();
        _DropAnswered();
        _StopPause();
        _choices = TitleChoices{};
        _choices.SetAutomatic(automaticTitle);
        _askedMessage.clear();
        _messageRequests = 0;
        _why.clear();
        _message.clear();
        const bool putBack = _keptTick != 0 && ::GetTickCount64() - _keptTick < kKeepTypedMs && _keptAbout == about;
        const std::wstring message = putBack ? _keptMessage : std::wstring{};
        const std::wstring title = putBack ? _keptTitle : std::wstring{};
        _keptTick = 0;
        _keptMessage.clear();
        _keptTitle.clear();
        _about = about;
        _open = true;
        _messageBox.Text(winrt::hstring{ message });
        _titleBox.Text(winrt::hstring{ title });
        _choices.Type(title);
        // Said here and not left to TextChanged: that event is raised later, and not at all while the dialog is out of the tree.
        _OnMessageChanged();
        if (_host.fork && _ticket == 0 && AiTitlePromptIsNoTask(_message) && _AutoTitles())
        {
            _Ask(/*refresh*/ false); // a fork has a conversation to guess from; a new session has nothing (the file header)
        }
        if (_host.messageChanged)
        {
            _host.messageChanged(); // the words the last showing left ("Launch & send") are judged again
        }
        _Paint();
        return putBack;
    }

    void AgentOpeningFields::SetAutomaticTitle(const std::wstring& automaticTitle)
    {
        if (_choices.Automatic() == automaticTitle)
        {
            return;
        }
        _choices.SetAutomatic(automaticTitle);
        if (_choices.Look() == TitleLook::Automatic)
        {
            _Paint(); // it is what the box shows
        }
    }

    void AgentOpeningFields::Close(bool keepTyped) noexcept
    {
        if (!_open)
        {
            return;
        }
        _open = false;
        try
        {
            _StopPause();
            _DropRequest();
            _DropAnswered();
            // Read from the boxes: the last keystrokes' TextChanged may still be on its way.
            const std::wstring message{ _messageBox.Text() };
            const std::wstring title{ _titleBox.Text() };
            const bool typed = !::Agentmaster::TrimEditedSessionTitle(message).empty() || !::Agentmaster::TrimEditedSessionTitle(title).empty();
            if (keepTyped && typed)
            {
                _keptMessage = message;
                _keptTitle = title;
                _keptAbout = _about;
                _keptTick = ::GetTickCount64();
            }
            _Paint(); // nothing is being written any more: the pulses and ⟳'s ring stop
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: close"); // Rule #18. Recovery: at worst the typed text is not kept
        }
    }

    void AgentOpeningFields::SetContentWidth(double width)
    {
        if (width <= 0.0 || std::abs(width - _contentWidth) < 0.5)
        {
            return; // unchanged: no layout for nothing
        }
        _contentWidth = width;
        _messageBox.Width(width);
        _titleCell.Width(width);
        _pills.Width(width);
    }

    bool AgentOpeningFields::IsInput(const winrt::Windows::Foundation::IInspectable& source) const noexcept
    {
        try
        {
            const auto same = [&source](const TextBox& box) {
                const auto a = source.try_as<winrt::Windows::Foundation::IUnknown>();
                const auto b = box.try_as<winrt::Windows::Foundation::IUnknown>();
                return a && b && winrt::get_abi(a) == winrt::get_abi(b);
            };
            return source && (same(_messageBox) || same(_titleBox));
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: which box"); // Rule #18. Recovery: the key does what the box does with it
            return false;
        }
    }

    ::Agentmaster::SessionOpening AgentOpeningFields::Take()
    {
        // The boxes as they are NOW: TextChanged is raised later, so an Enter right after the last letter would launch without it.
        _OnMessageChanged();
        _takenTitle = std::wstring{ _titleBox.Text() };
        _choices.Type(_takenTitle);

        ::Agentmaster::SessionOpening opening;
        opening.message = _message;
        const bool autoTitles = _AutoTitles();
        const auto decision = _choices.Decide(_message, autoTitles, _ticket != 0, _ticketMessage);
        opening.title = decision.title;
        opening.mark = decision.settled ? ::Agentmaster::LaunchTitleMark::Settled : ::Agentmaster::LaunchTitleMark::Open;
        switch (decision.later)
        {
        case LaunchTitleLater::LandRunning:
            opening.titleTicket = _ticket;
            opening.titleTicketIsGuess = _ticketMessage.empty();
            _ticket = 0; // the session's from here on: Close must not end it
            break;
        case LaunchTitleLater::AskFromMessage:
            _DropRequest(); // a guess, or an older wording of the message
            opening.titleTicket = ::Agentmaster::RequestTitleSuggestions(_MakeRequest(/*refresh*/ false), {});
            if (opening.titleTicket == 0)
            {
                opening.mark = ::Agentmaster::LaunchTitleMark::Open; // it could not start (logged): the first prompt names the session instead
            }
            break;
        case LaunchTitleLater::Nothing:
        default:
            _DropRequest();
            break;
        }
        ::Agentmaster::AppendStateLog(L"hooks.log", std::wstring{ L"[launch-rows] " } + (_host.fork ? L"fork" : L"new session") + L": title " +
                                                        (opening.title.empty() ? std::wstring{ L"automatic" } : L"\x201C" + TitleWithSlashBreaks(opening.title) + L"\x201D") + L" (" +
                                                        ::Agentmaster::LaunchTitleMarkName(opening.mark) + (opening.titleTicket ? L", titles #" + std::to_wstring(opening.titleTicket) + L" land later" : std::wstring{}) +
                                                        L"), message " + std::to_wstring(opening.message.size()) + L" characters\n");
        return opening;
    }

    void AgentOpeningFields::PutBack(const ::Agentmaster::SessionOpening& opening, const std::wstring& about)
    {
        if (_open || (opening.message.empty() && _takenTitle.empty()))
        {
            return; // the user is typing in it again, or there was nothing of theirs
        }
        _keptMessage = ::Agentmaster::SessionTitleBoxText(opening.message); // a TextBox takes its line breaks as a lone CR
        _keptTitle = _takenTitle;
        _keptAbout = about;
        _keptTick = ::GetTickCount64();
    }

    void AgentOpeningFields::Shutdown() noexcept
    {
        if (_shutDown)
        {
            return;
        }
        _shutDown = true;
        _open = false;
        _DropRequest(); // any thread, both
        _DropAnswered();
        try
        {
            // UI-affine from here on: on a pool-thread teardown XAML refuses the calls, and the elements go with the page anyway.
            _StopPause();
            _PaintPulses();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: shutdown");
        }
    }

    void AgentOpeningFields::_OnMessageChanged()
    {
        try
        {
            if (!_open)
            {
                return; // a late event of a dialog that closed
            }
            std::wstring now = ::Agentmaster::NormalizeOpeningMessage(_messageBox.Text());
            if (now == _message)
            {
                return; // blanks only, or a write that was read already
            }
            const bool had = !_message.empty();
            _message = std::move(now);
            if (had != !_message.empty() && _host.messageChanged)
            {
                _host.messageChanged();
            }
            if (AiTitlePromptIsNoTask(_message))
            {
                // Emptied, or turned into a command: it names nothing any more. What was written from it gives way to the last guess.
                _StopPause();
                _askedMessage.clear();
                if (_ticket != 0 && !_ticketMessage.empty())
                {
                    _DropRequest();
                }
                _choices.MessageEmptied();
                _Paint();
                if (_host.fork && _ticket == 0 && !_choices.HasSet() && !_choices.HasOwnText() && _AutoTitles())
                {
                    _Ask(/*refresh*/ false); // the guess the message had stood in for
                }
                return;
            }
            // Titles for it once it stands still. Not while the user's own title stands in the box: it wins anyway.
            if (_AutoTitles() && !_choices.HasOwnText() && TitleSuggestMessageIsWorthAsking(_message, _askedMessage))
            {
                _StartPause();
            }
            else
            {
                _StopPause();
            }
        }
        catch (...)
        {
            // Rule #18 (a XAML event handler must let nothing out). Recovery: the titles stay as they are; Take reads the box again.
            ::Agentmaster::AgentLogCaughtException(L"launch rows: the message changed");
        }
    }

    void AgentOpeningFields::_OnTitleTyped()
    {
        try
        {
            if (!_open)
            {
                return;
            }
            _choices.Type(std::wstring{ _titleBox.Text() });
            _Paint();
            // The user took their own title out again: titles for the message they typed meanwhile are wanted now.
            if (!_choices.HasOwnText() && _AutoTitles() && TitleSuggestMessageIsWorthAsking(_message, _askedMessage))
            {
                _StartPause();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: the title changed"); // Rule #18. Recovery: Take reads the box again
        }
    }

    bool AgentOpeningFields::_DimTitleCanBeTaken() const
    {
        return _titleBox.Text().empty() && _choices.Look() == TitleLook::Suggested;
    }

    void AgentOpeningFields::_TakeDimTitle()
    {
        const winrt::hstring text{ ::Agentmaster::SessionTitleBoxText(_choices.Shown()) };
        _titleBox.Text(text);
        _titleBox.Select(static_cast<int32_t>(text.size()), 0); // the caret behind it: the user goes on from there
        _choices.Type(text);
        _Paint();
    }

    void AgentOpeningFields::_PickPill(const std::wstring& title)
    {
        try
        {
            if (!_choices.Pick(title))
            {
                return; // a new set replaced it while the click was on its way
            }
            _titleBox.Text(winrt::hstring{}); // the picked title stands dim in the box, as the first one did
            // One tick later: the repaint replaces every pill, and the clicked one should finish its click in the tree.
            if (_host.dispatcher)
            {
                _host.dispatcher.TryEnqueue([weak = weak_from_this()]() {
                    if (const auto self = weak.lock())
                    {
                        try
                        {
                            self->_Paint();
                        }
                        catch (...)
                        {
                            ::Agentmaster::AgentLogCaughtException(L"launch rows: show the picked title");
                        }
                    }
                });
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: pick a title"); // Rule #18. Recovery: the box keeps what it shows
        }
    }

    void AgentOpeningFields::_RefreshTitles()
    {
        try
        {
            if (!_open)
            {
                return;
            }
            _choices.Refresh();
            _titleBox.Text(winrt::hstring{});
            const std::wstring message = AiTitlePromptIsNoTask(_message) ? std::wstring{} : _message; // as _MakeRequest asks
            if (_ticket != 0 && _ticketMessage == message && ::GetTickCount64() - _ticketTick < kWritingIsLateMs)
            {
                _Paint(); // new titles for exactly this are being written: the click waits for them
                return;
            }
            _Ask(/*refresh*/ true); // whatever the switch says: the user asked
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: new titles"); // Rule #18. Recovery: the old titles stay
        }
    }

    ::Agentmaster::TitleSuggestRequest AgentOpeningFields::_MakeRequest(bool refresh) const
    {
        auto request = _host.facts ? _host.facts() : ::Agentmaster::TitleSuggestRequest{};
        request.fork = _host.fork;
        request.message = AiTitlePromptIsNoTask(_message) ? std::wstring{} : _message;
        if (refresh)
        {
            // Only then: after an edit of the message, a title offered for its first half may be right again.
            request.seen = _choices.Seen();
        }
        return request;
    }

    bool AgentOpeningFields::_AutoTitles() const noexcept
    {
        try
        {
            return _host.autoTitles && _host.autoTitles();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: the switch for titles"); // Rule #18. Recovery: nothing is asked by itself
            return false;
        }
    }

    void AgentOpeningFields::_Ask(bool refresh)
    {
        _StopPause();
        _DropRequest();
        _why.clear();
        auto request = _MakeRequest(refresh);
        if (refresh)
        {
            // The titler goes on with that claude, or ends it when it is asked about something else by now. The ticket is spent
            // either way.
            request.continues = _answered;
            _answered = 0;
        }
        else
        {
            _DropAnswered();
        }
        _ticketMessage = request.message;
        _ticketTick = ::GetTickCount64();
        if (!_ticketMessage.empty())
        {
            _askedMessage = _ticketMessage;
            _messageRequests += refresh ? 0 : 1;
        }
        // The answer comes on the titler's thread. This object is held weakly: the dialog's page may be gone by then.
        _ticket = ::Agentmaster::RequestTitleSuggestions(std::move(request), [weak = weak_from_this(), dispatcher = _host.dispatcher](uint64_t ticket, const ::Agentmaster::TitleSuggestAnswer& answer) {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, ticket, answer]() {
                    if (const auto self = weak.lock())
                    {
                        self->_OnAnswer(ticket, answer); // never throws
                    }
                });
            }
        });
        if (_ticket == 0)
        {
            _why = L"the request could not start";
        }
        _Paint();
    }

    void AgentOpeningFields::_DropRequest() noexcept
    {
        if (_ticket != 0)
        {
            ::Agentmaster::CancelTitleSuggestions(_ticket); // noexcept; its claude ends within a tenth of a second
            _ticket = 0;
        }
    }

    void AgentOpeningFields::_DropAnswered() noexcept
    {
        if (_answered != 0)
        {
            ::Agentmaster::CancelTitleSuggestions(_answered); // noexcept
            _answered = 0;
        }
    }

    void AgentOpeningFields::_OnAnswer(uint64_t ticket, const ::Agentmaster::TitleSuggestAnswer& answer)
    {
        try
        {
            if (ticket != _ticket)
            {
                return; // dropped, replaced by a newer one, or handed to a session
            }
            // Taken: the titler forgets the answer, and its claude waits for ⟳. Also after an answer that brought nothing new: ⟳ then
            // asks the same claude for others.
            ::Agentmaster::TakeTitleSuggestions(ticket);
            _answered = ticket;
            _ticket = 0;
            _why = _choices.TakeSet(answer.titles, _ticketMessage) ? std::wstring{} : answer.why;
            _Paint();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: the titles came"); // Rule #18. Recovery: the box keeps what it shows
        }
    }

    void AgentOpeningFields::_StartPause()
    {
        if (!_pause)
        {
            _pause = DispatcherTimer{};
            _pause.Tick([weak = weak_from_this()](const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable&) {
                if (const auto self = weak.lock())
                {
                    self->_OnPauseOver(); // never throws
                }
                else if (const auto timer = sender.try_as<DispatcherTimer>())
                {
                    timer.Stop(); // the dialog is gone, and a timer with a handler ticks for ever
                }
            });
        }
        _pause.Stop(); // each keystroke starts the wait over
        _pause.Interval(std::chrono::milliseconds{ TitleSuggestPauseFor(_messageRequests) });
        _pause.Start();
    }

    void AgentOpeningFields::_StopPause() noexcept
    {
        try
        {
            if (_pause)
            {
                _pause.Stop();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: stop the pause"); // a pool-thread teardown: the timer goes with its thread
        }
    }

    void AgentOpeningFields::_OnPauseOver()
    {
        try
        {
            _StopPause(); // once per pause
            if (_open && _AutoTitles() && !_choices.HasOwnText() && TitleSuggestMessageIsWorthAsking(_message, _askedMessage))
            {
                _Ask(/*refresh*/ false);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"launch rows: ask for titles"); // Rule #18. Recovery: the next change asks again
        }
    }

    void AgentOpeningFields::_Paint()
    {
        const bool empty = _titleBox.Text().empty();
        const auto look = _choices.Look();
        const bool suggested = empty && look == TitleLook::Suggested;
        const bool writing = _ticket != 0;

        // The dim title, and the box's insets around it.
        if (empty)
        {
            _dimTitle.Text(winrt::hstring{ ::Agentmaster::SessionTitleBoxText(_choices.Shown()) });
            _dimTitle.Foreground(Paint(suggested ? kSuggestedAlpha : kAutomaticAlpha, 0xFF, 0xFF, 0xFF));
        }
        _dimTitle.Visibility(empty ? Visibility::Visible : Visibility::Collapsed);
        _sparkle.Visibility(suggested ? Visibility::Visible : Visibility::Collapsed);
        _tabChip.Visibility(suggested ? Visibility::Visible : Visibility::Collapsed);
        const double left = suggested ? kTitlePadLeftSparkle : kTitlePadLeft;
        const double right = suggested ? kTitlePadRightTabChip : kTitlePadRight;
        if (_titleBox.Padding().Left != left || _titleBox.Padding().Right != right)
        {
            _titleBox.Padding(ThicknessHelper::FromLengths(left, kTitlePadTop, right, kTitlePadBottom));
            _dimTitle.Margin(ThicknessHelper::FromLengths(left + kBoxBorderPx, kTitlePadTop + kBoxBorderPx, right + kBoxBorderPx, kTitlePadBottom + kBoxBorderPx));
        }
        // What a screen reader and the tests read, since the dim text is a drawing to them.
        AgentSetItemStatus(_titleBox, !empty ? std::wstring{ L"your own" } : (suggested ? L"suggested: " : L"automatic: ") + TitleWithSlashBreaks(_choices.Shown()));

        // ⟳
        _refreshGlyph.Visibility(writing ? Visibility::Collapsed : Visibility::Visible);
        _refreshRing.Visibility(writing ? Visibility::Visible : Visibility::Collapsed);
        _refreshRing.IsActive(writing);
        AgentSetItemStatus(_refresh, writing ? L"writing" : std::wstring_view{});
        std::wstring tip = writing ? L"Three new titles are being written." :
                                     (!_message.empty() ? L"Write three new titles from your message." :
                                      _host.fork        ? L"Write three new titles from the conversation." :
                                                          L"Guess three titles from the folder and the tab you came from. They fit better once you typed a message.");
        if (!_why.empty())
        {
            tip += L"\n\nThe last try brought none: " + _why + L".";
        }
        AgentSetTip(_refresh, winrt::hstring{ tip });

        _PaintPills();
        _PaintPulses();
        _NoteResized();
    }

    void AgentOpeningFields::_PaintPills()
    {
        const auto pills = _choices.Pills();
        std::wstring signature;
        for (const auto& pill : pills)
        {
            signature += (pill.lit ? L"1" : L"0") + pill.title + L"\x1e";
        }
        if (signature == _pillsSignature && _pills.Children().Size() == static_cast<uint32_t>(pills.size()))
        {
            return;
        }
        _pillsSignature = signature;
        for (auto& pulse : _pillPulses)
        {
            AgentSetTitlePulse(pulse, _titleRow, nullptr, false); // before its pill leaves the tree
        }
        _pillPulses.assign(pills.size(), nullptr);
        _pills.Children().Clear();
        int32_t number = 0;
        for (const auto& pill : pills)
        {
            ++number;
            auto button = MakePill(pill.lit);
            button.Padding(ThicknessHelper::FromLengths(11, 3, 11, 4));
            button.CornerRadius(CornerRadiusHelper::FromUniformRadius(9)); // less round than a one-line pill: a title can have two lines
            button.HorizontalContentAlignment(HorizontalAlignment::Left);
            Grid face{};
            ColumnDefinition iconColumn{};
            iconColumn.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
            ColumnDefinition textColumn{};
            textColumn.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            face.ColumnDefinitions().Append(iconColumn);
            face.ColumnDefinitions().Append(textColumn);
            auto spark = MakeRowIcon(kSparkleGlyph, 10);
            spark.Foreground(Paint(0xFF, 0x9F, 0xD8, 0xFF));
            spark.VerticalAlignment(VerticalAlignment::Top);
            spark.Margin(ThicknessHelper::FromLengths(0, 3, 7, 0));
            face.Children().Append(spark);
            TextBlock text{};
            text.Text(winrt::hstring{ ::Agentmaster::SessionTitleBoxText(pill.title) });
            text.LineHeight(15);
            text.LineStackingStrategy(LineStackingStrategy::BlockLineHeight);
            text.TextWrapping(TextWrapping::NoWrap); // its own line break only; a long line ends in an ellipsis at the row's end
            text.TextTrimming(TextTrimming::CharacterEllipsis);
            Grid::SetColumn(text, 1);
            face.Children().Append(text);
            button.Content(face);
            AgentSetAccessibleName(button, TitleWithSlashBreaks(pill.title)); // its content is a panel: it has no name of its own
            AgentSetAutomationId(button, _host.idStem + L".title.pick." + std::to_wstring(number));
            button.Click([weak = weak_from_this(), title = pill.title](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                if (const auto self = weak.lock())
                {
                    self->_PickPill(title); // never throws
                }
            });
            _pills.Children().Append(button);
        }
        _pills.Visibility(pills.empty() ? Visibility::Collapsed : Visibility::Visible); // no gap under the box for nothing
    }

    void AgentOpeningFields::_PaintPulses()
    {
        const bool writing = _open && _ticket != 0;
        AgentSetTitlePulse(_dimPulse, _titleRow, _dimTitle, writing);
        for (size_t i = 0; i < _pillPulses.size() && i < _pills.Children().Size(); ++i)
        {
            AgentSetTitlePulse(_pillPulses[i], _titleRow, _pills.Children().GetAt(static_cast<uint32_t>(i)).try_as<FrameworkElement>(), writing);
        }
    }

    void AgentOpeningFields::_NoteResized() noexcept
    {
        if (_resizeQueued || !_host.resized || !_host.dispatcher)
        {
            return;
        }
        try
        {
            _resizeQueued = true;
            const bool queued = _host.dispatcher.TryEnqueue([weak = weak_from_this()]() {
                const auto self = weak.lock();
                if (!self)
                {
                    return;
                }
                self->_resizeQueued = false; // before the call: a change it causes queues another tick
                try
                {
                    if (self->_open)
                    {
                        self->_host.resized();
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"launch rows: the dialog's resize"); // Rule #18. Recovery: it keeps its place
                }
            });
            _resizeQueued = queued;
        }
        catch (...)
        {
            _resizeQueued = false; // never latched shut
            ::Agentmaster::AgentLogCaughtException(L"launch rows: queue the resize");
        }
    }
}
