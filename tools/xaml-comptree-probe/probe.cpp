// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster's probe (README.md) behind doc/agentmaster/TRANSCRIPT_PERF.md: why the transcript overlay's Diff tab of a big
// session takes minutes to load, and which change removes the cost. A WPR trace of production 0.8.0.21 (worker2, the
// 73-turn TraderLab session) put 82 % of the UI thread's 129 s in XAML's frame - 45 % in
// HWCompTreeNodeWinRT::UpdateTreeChildren (CoreMessaging's SparseItemTable walk, DComp's VisualIterator / get_IsVisible), a
// cost that GREW with every line built - and only ~5 % in the overlay's own code. This probe rebuilds that page alone in a
// real XAML island (system XAML, Windows.UI.Xaml), with the overlay's own pump (a Low-priority slice of at least 16 blocks or
// 12 ms), and measures, per variant:
//
//   * the build: wall time, the UI thread's CPU, our slices' own time, and the GAP between slices (the frame's layout,
//     render and composition work) over the first and the last tenth of the build - a gap that grows with the elements
//     already built is the per-frame O(N);
//   * the frame cost at rest: one small change (a text in the first card) every 50 ms for 3 s once everything is built, the
//     UI thread's CPU divided by the changes - what any later change costs while the view is open (the status line, a hover,
//     the outline's highlight);
//   * the teardown: Children().Clear() of the whole page, then the time until the thread runs its Low-priority work again.
//
// Variants (flags): --comp-card (ElementCompositionPreview::GetElementVisual on each card's frame: a composition node per
// card), --comp-chunk (the same on each chunk panel), --no-selection (code cells without IsTextSelectionEnabled),
// --collapsed (card bodies built but Collapsed: closed cards), --one-text (one code text block per card instead of a grid
// row and two text blocks per line).
//
// Build: build.cmd. Run: probe.exe --label NAME [--cards N] [--rows N] [--paras N] [variant flags] [--report FILE]. It opens a
// window and needs no input; run it on a disposable desktop (the claude-desktops fleet) like every probe here.

#include <windows.h>
#include <psapi.h>
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Documents.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#pragma comment(lib, "psapi.lib")

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Media;
using namespace winrt::Windows::UI::Xaml::Hosting;
using winrt::Windows::System::DispatcherQueue;
using winrt::Windows::System::DispatcherQueuePriority;

namespace
{
    /// <summary>The report file (beside stdout); null until main opens it.</summary>
    FILE* g_report = nullptr;

    /// <summary>Print one line to stdout and the report, flushed at once (a run that dies keeps what it printed).</summary>
    /// <param name="format">A printf format.</param>
    void Say(const char* format, ...) noexcept
    {
        va_list args;
        va_start(args, format);
        vfprintf(stdout, format, args);
        va_end(args);
        fflush(stdout);
        if (g_report)
        {
            va_start(args, format);
            vfprintf(g_report, format, args);
            va_end(args);
            fflush(g_report);
        }
    }

    /// <summary>What to build and which variant (see the file comment); every default is the app's shape.</summary>
    struct Options
    {
        int cards = 600; // diff cards
        int rows = 60; // lines per card (the app opens cards of up to 300 lines)
        int paras = 4; // plain text blocks before each card (a heading, a message, a Bash row, a reply)
        int chunk = 200; // elements per chunk panel (the app's kChunkSize)
        bool selection = true; // code cells selectable (the app's _MakeTextBlock)
        bool compCard = false; // a composition node per card
        bool compChunk = false; // a composition node per chunk panel
        bool collapsed = false; // card bodies Collapsed
        bool oneText = false; // one code text block per card
        std::wstring label = L"run";
        std::wstring report = L"comptree-probe.txt";
    };

    /// <summary>Parses the command line into Options; an unknown flag is reported and ignored.</summary>
    /// <param name="argc">The argument count.</param>
    /// <param name="argv">The arguments.</param>
    /// <returns>The options.</returns>
    Options ParseOptions(int argc, wchar_t** argv)
    {
        Options o;
        for (int i = 1; i < argc; ++i)
        {
            const std::wstring a = argv[i];
            const auto next = [&]() -> std::wstring { return i + 1 < argc ? std::wstring{ argv[++i] } : std::wstring{}; };
            if (a == L"--cards") o.cards = _wtoi(next().c_str());
            else if (a == L"--rows") o.rows = _wtoi(next().c_str());
            else if (a == L"--paras") o.paras = _wtoi(next().c_str());
            else if (a == L"--chunk") o.chunk = (std::max)(1, _wtoi(next().c_str()));
            else if (a == L"--no-selection") o.selection = false;
            else if (a == L"--comp-card") o.compCard = true;
            else if (a == L"--comp-chunk") o.compChunk = true;
            else if (a == L"--collapsed") o.collapsed = true;
            else if (a == L"--one-text") o.oneText = true;
            else if (a == L"--label") o.label = next();
            else if (a == L"--report") o.report = next();
            else fwprintf(stderr, L"unknown flag %ls (ignored)\n", a.c_str());
        }
        return o;
    }

    LARGE_INTEGER g_qpcFrequency{};

    /// <summary>Now, in milliseconds of the performance counter.</summary>
    double NowMs() noexcept
    {
        LARGE_INTEGER t{};
        QueryPerformanceCounter(&t);
        return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(g_qpcFrequency.QuadPart);
    }

    /// <summary>The calling thread's kernel + user CPU time in milliseconds.</summary>
    double ThreadCpuMs() noexcept
    {
        FILETIME c{}, e{}, k{}, u{};
        GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u);
        const auto ms = [](const FILETIME& f) {
            return static_cast<double>((static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 10000.0;
        };
        return ms(k) + ms(u);
    }

    /// <summary>The process's private bytes in MB.</summary>
    double PrivateMb() noexcept
    {
        PROCESS_MEMORY_COUNTERS_EX pmc{};
        pmc.cb = sizeof(pmc);
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
        return static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
    }

    /// <summary>One build slice: when it ran (ms) and how many elements were built after it.</summary>
    struct Slice
    {
        double start;
        double end;
        int builtAfter;
    };

    /// <summary>The probe's window procedure: a plain top-level window that ends the loop when it is destroyed.</summary>
    LRESULT CALLBACK ProbeWndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) noexcept
    {
        if (message == WM_DESTROY)
        {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    /// <summary>
    /// A code line of a plausible length for row `row` of card `card`: ~70 characters, every 7th ~170 (it wraps at the
    /// card's width, as long lines do in the app).
    /// </summary>
    std::wstring CodeLine(int card, int row)
    {
        std::wstring text = L"    if (value.size() > limit && !options.keepLong) { return Process(value.substr(0, limit), options); } // " +
                            std::to_wstring(card) + L":" + std::to_wstring(row);
        if (row % 7 == 3)
        {
            text += L" and a long tail that keeps going past the card's right edge so the code cell wraps onto a second visual line";
        }
        return text;
    }

    /// <summary>The page being built and the pump's state.</summary>
    class DiffPage
    {
    public:
        /// <summary>Makes the brushes, the shared text menu and the page's scroll view (not yet built).</summary>
        explicit DiffPage(const Options& options) :
            _o(options)
        {
            _scroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
            _scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
            _scroll.Content(_content);
            _content.Padding(Thickness{ 16, 8, 16, 8 });
            _total = _o.cards * (_o.paras + 1);
        }

        /// <summary>The scroll view to put in the island.</summary>
        ScrollViewer Root() const { return _scroll; }

        /// <summary>Starts the build: one Low-priority slice after another until every element is built, then `done`.</summary>
        void Start(DispatcherQueue dq, std::function<void()> done)
        {
            _dq = dq;
            _done = std::move(done);
            _cpu0 = ThreadCpuMs();
            _start = NowMs();
            Schedule();
        }

        /// <summary>The slices recorded by the build.</summary>
        const std::vector<Slice>& Slices() const { return _slices; }
        /// <summary>When the build started and ended (ms) and the UI thread's CPU over it.</summary>
        double StartMs() const { return _start; }
        double EndMs() const { return _end; }
        double CpuMs() const { return _cpu1 - _cpu0; }
        /// <summary>Elements, text blocks and grid rows built.</summary>
        int Elements() const { return _built; }
        long TextBlocks() const { return _textBlocks; }
        long GridRows() const { return _gridRows; }

        /// <summary>The first card's first code cell, changed by the at-rest frame test.</summary>
        TextBlock Probe() const { return _probeText; }

        /// <summary>The page's content panel (cleared by the teardown test).</summary>
        StackPanel Content() const { return _content; }

    private:
        /// <summary>Queues the next slice at Low priority (input, layout and rendering go first, as in the overlay).</summary>
        void Schedule()
        {
            _dq.TryEnqueue(DispatcherQueuePriority::Low, [this]() { RunSlice(); });
        }

        /// <summary>One slice: at least 16 elements, then until 12 ms passed (the overlay's kMinBlocksPerSlice / kSliceBudget).</summary>
        void RunSlice()
        {
            const double t0 = NowMs();
            int made = 0;
            while (_built < _total)
            {
                BuildOne(_built++);
                ++made;
                if (made >= 16 && NowMs() - t0 >= 12.0)
                {
                    break;
                }
            }
            _slices.push_back(Slice{ t0, NowMs(), _built });
            if (_built < _total)
            {
                Schedule();
                return;
            }
            _end = NowMs();
            _cpu1 = ThreadCpuMs();
            if (_done)
            {
                _done();
            }
        }

        /// <summary>Appends one element to the current chunk panel (a new chunk every Options::chunk elements).</summary>
        void Append(const UIElement& element)
        {
            if (!_chunk || _chunkFill >= _o.chunk)
            {
                _chunk = StackPanel{};
                if (_o.compChunk)
                {
                    ElementCompositionPreview::GetElementVisual(_chunk); // a composition node for the chunk
                }
                _content.Children().Append(_chunk);
                _chunkFill = 0;
            }
            _chunk.Children().Append(element);
            ++_chunkFill;
        }

        /// <summary>A wrapping, selectable text block like the overlay's _MakeTextBlock.</summary>
        TextBlock MakeText(double size, bool selectable)
        {
            TextBlock t;
            t.FontSize(size);
            t.Foreground(_body);
            t.TextWrapping(TextWrapping::Wrap);
            if (selectable)
            {
                t.IsTextSelectionEnabled(true);
                t.ContextFlyout(_menu);
                t.SelectionFlyout(nullptr);
            }
            ++_textBlocks;
            return t;
        }

        /// <summary>Builds element `index`: every (paras + 1)-th a diff card, the rest paragraphs.</summary>
        void BuildOne(int index)
        {
            const int inTurn = index % (_o.paras + 1);
            if (inTurn != _o.paras)
            {
                auto p = MakeText(14, true);
                p.Text(L"A paragraph of the conversation: the user's message, Claude's reply, or a Bash reason row - about two "
                       L"hundred characters, so it wraps once or twice at the page's width, as a real reply does on the Diff tab.");
                p.Margin(Thickness{ 0, 6, 0, 0 });
                Append(p);
                return;
            }
            Append(BuildCard(index / (_o.paras + 1)));
        }

        /// <summary>One card in the overlay's _BuildDiffCard / _BuildDiffCardBody / _MakeDiffLines shape (one hunk).</summary>
        FrameworkElement BuildCard(int card)
        {
            Border frame;
            frame.Background(_cardBrush);
            frame.BorderBrush(_borderBrush);
            frame.BorderThickness(Thickness{ 1, 1, 1, 1 });
            frame.Margin(Thickness{ 0, 8, 0, 0 });
            StackPanel stack;
            frame.Child(stack);

            // The header: a toggle button (chevron, counts, five squares, path, what) and a Viewed check box.
            Grid head;
            head.Background(_headBrush);
            ColumnDefinition c0;
            c0.Width(GridLength{ 1, GridUnitType::Star });
            ColumnDefinition c1;
            c1.Width(GridLength{ 0, GridUnitType::Auto });
            head.ColumnDefinitions().Append(c0);
            head.ColumnDefinitions().Append(c1);
            Grid toggleContent;
            for (int i = 0; i < 5; ++i)
            {
                ColumnDefinition c;
                c.Width(i == 3 ? GridLength{ 1, GridUnitType::Star } : GridLength{ 0, GridUnitType::Auto });
                toggleContent.ColumnDefinitions().Append(c);
            }
            FontIcon chevron;
            chevron.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            chevron.Glyph(L"\xE70D");
            chevron.FontSize(9);
            toggleContent.Children().Append(chevron);
            TextBlock counts;
            Documents::Run added;
            added.Text(L"+" + std::to_wstring(_o.rows / 2));
            counts.Inlines().Append(added);
            Grid::SetColumn(counts, 1);
            toggleContent.Children().Append(counts);
            StackPanel bars;
            bars.Orientation(Orientation::Horizontal);
            bars.Spacing(1);
            for (int i = 0; i < 5; ++i)
            {
                Border cell;
                cell.Width(7);
                cell.Height(7);
                cell.CornerRadius(CornerRadius{ 1, 1, 1, 1 });
                cell.Background(i < 3 ? _plusBrush : _borderBrush);
                bars.Children().Append(cell);
            }
            Grid::SetColumn(bars, 2);
            toggleContent.Children().Append(bars);
            TextBlock path;
            path.Text(L"src/module/file_" + std::to_wstring(card) + L".py");
            path.TextTrimming(TextTrimming::CharacterEllipsis);
            Grid::SetColumn(path, 3);
            toggleContent.Children().Append(path);
            TextBlock what;
            what.Text(L"2 edits");
            Grid::SetColumn(what, 4);
            toggleContent.Children().Append(what);
            _textBlocks += 3;
            Button toggle;
            toggle.Background(_transparent);
            toggle.CornerRadius(CornerRadius{ 0, 0, 0, 0 });
            toggle.HorizontalAlignment(HorizontalAlignment::Stretch);
            toggle.HorizontalContentAlignment(HorizontalAlignment::Stretch);
            toggle.Content(toggleContent);
            head.Children().Append(toggle);
            CheckBox viewed;
            viewed.Content(box_value(hstring{ L"Viewed" }));
            Grid::SetColumn(viewed, 1);
            head.Children().Append(viewed);
            stack.Children().Append(head);

            StackPanel body;
            body.Visibility(_o.collapsed ? Visibility::Collapsed : Visibility::Visible);
            Border rule;
            rule.Height(1);
            rule.Background(_borderBrush);
            body.Children().Append(rule);
            Grid hunkHeader;
            hunkHeader.Background(_hunkBrush);
            auto words = MakeText(12, false);
            words.Text(L"@@ -10,30 +10,40 @@ def process(value, options):");
            hunkHeader.Children().Append(words);
            body.Children().Append(hunkHeader);
            body.Children().Append(_o.oneText ? OneTextLines(card) : GridLines(card));
            stack.Children().Append(body);

            if (_o.compCard)
            {
                ElementCompositionPreview::GetElementVisual(frame); // a composition node for the card
            }
            if (card == 0)
            {
                _probeTextOwner = frame;
            }
            return frame;
        }

        /// <summary>The overlay's _MakeDiffLines: [numbers | code], an Auto row per line, bands spanning each +/- run.</summary>
        FrameworkElement GridLines(int card)
        {
            Grid grid;
            ColumnDefinition numbers;
            numbers.Width(GridLength{ 90, GridUnitType::Pixel });
            ColumnDefinition code;
            code.Width(GridLength{ 1, GridUnitType::Star });
            grid.ColumnDefinitions().Append(numbers);
            grid.ColumnDefinitions().Append(code);
            for (int r = 0; r < _o.rows; ++r)
            {
                RowDefinition d;
                d.Height(GridLength{ 0, GridUnitType::Auto });
                grid.RowDefinitions().Append(d);
                ++_gridRows;
            }
            // Bands: runs of 3 context, 5 removed, 8 added lines, repeating.
            for (int first = 0; first < _o.rows;)
            {
                const int phase = first % 16;
                const int len = (std::min)(phase < 3 ? 3 - phase : phase < 8 ? 8 - phase : 16 - phase, _o.rows - first);
                if (phase >= 3)
                {
                    Border band;
                    band.Background(phase < 8 ? _minusBand : _plusBand);
                    band.IsHitTestVisible(false);
                    Grid::SetRow(band, first);
                    Grid::SetRowSpan(band, len);
                    Grid::SetColumnSpan(band, 2);
                    grid.Children().Append(band);
                    Border numbersBand;
                    numbersBand.Background(phase < 8 ? _minusNumbers : _plusNumbers);
                    numbersBand.IsHitTestVisible(false);
                    Grid::SetRow(numbersBand, first);
                    Grid::SetRowSpan(numbersBand, len);
                    grid.Children().Append(numbersBand);
                }
                first += len;
            }
            for (int r = 0; r < _o.rows; ++r)
            {
                TextBlock n;
                n.Text(std::to_wstring(10 + r) + L"   " + std::to_wstring(10 + r) + L" +");
                n.FontFamily(_mono);
                n.FontSize(12);
                n.LineHeight(19);
                n.LineStackingStrategy(LineStackingStrategy::BlockLineHeight);
                Grid::SetRow(n, r);
                grid.Children().Append(n);
                ++_textBlocks;
                auto c = MakeText(12, _o.selection);
                c.Text(CodeLine(card, r));
                c.FontFamily(_mono);
                c.LineHeight(19);
                c.LineStackingStrategy(LineStackingStrategy::BlockLineHeight);
                c.MinHeight(19);
                c.Padding(Thickness{ 4, 0, 12, 0 });
                Grid::SetRow(c, r);
                Grid::SetColumn(c, 1);
                grid.Children().Append(c);
                if (card == 0 && r == 0)
                {
                    _probeText = c;
                }
            }
            return grid;
        }

        /// <summary>The --one-text variant: the card's lines in ONE wrapping text block (no numbers column, no bands).</summary>
        FrameworkElement OneTextLines(int card)
        {
            std::wstring all;
            for (int r = 0; r < _o.rows; ++r)
            {
                all += CodeLine(card, r);
                all += L'\n';
            }
            auto c = MakeText(12, _o.selection);
            c.Text(all);
            c.FontFamily(_mono);
            c.LineHeight(19);
            c.LineStackingStrategy(LineStackingStrategy::BlockLineHeight);
            if (card == 0)
            {
                _probeText = c;
            }
            return c;
        }

        Options _o;
        ScrollViewer _scroll;
        StackPanel _content;
        StackPanel _chunk{ nullptr };
        int _chunkFill = 0;
        int _built = 0;
        int _total = 0;
        long _textBlocks = 0;
        long _gridRows = 0;
        DispatcherQueue _dq{ nullptr };
        std::function<void()> _done;
        std::vector<Slice> _slices;
        double _start = 0;
        double _end = 0;
        double _cpu0 = 0;
        double _cpu1 = 0;
        TextBlock _probeText{ nullptr };
        FrameworkElement _probeTextOwner{ nullptr };
        MenuFlyout _menu;
        FontFamily _mono{ L"Cascadia Mono, Consolas" };
        SolidColorBrush _body{ winrt::Windows::UI::ColorHelper::FromArgb(255, 230, 237, 243) };
        SolidColorBrush _cardBrush{ winrt::Windows::UI::ColorHelper::FromArgb(255, 13, 17, 23) };
        SolidColorBrush _borderBrush{ winrt::Windows::UI::ColorHelper::FromArgb(255, 48, 54, 61) };
        SolidColorBrush _headBrush{ winrt::Windows::UI::ColorHelper::FromArgb(255, 22, 27, 34) };
        SolidColorBrush _hunkBrush{ winrt::Windows::UI::ColorHelper::FromArgb(255, 18, 38, 64) };
        SolidColorBrush _plusBrush{ winrt::Windows::UI::ColorHelper::FromArgb(255, 63, 185, 80) };
        SolidColorBrush _plusBand{ winrt::Windows::UI::ColorHelper::FromArgb(64, 46, 160, 67) };
        SolidColorBrush _minusBand{ winrt::Windows::UI::ColorHelper::FromArgb(64, 248, 81, 73) };
        SolidColorBrush _plusNumbers{ winrt::Windows::UI::ColorHelper::FromArgb(110, 46, 160, 67) };
        SolidColorBrush _minusNumbers{ winrt::Windows::UI::ColorHelper::FromArgb(110, 248, 81, 73) };
        SolidColorBrush _transparent{ winrt::Windows::UI::Colors::Transparent() };
    };

    /// <summary>
    /// Runs Low-priority ticks until `stop` says so, recording when each ran: the time between two ticks is what the thread
    /// spent on other work (frames) in between.
    /// </summary>
    class TickProbe
    {
    public:
        /// <summary>Starts ticking; `onTick` runs in each tick and returns false to stop.</summary>
        void Start(DispatcherQueue dq, std::function<bool(double)> onTick)
        {
            _dq = dq;
            _onTick = std::move(onTick);
            Schedule();
        }

    private:
        void Schedule()
        {
            _dq.TryEnqueue(DispatcherQueuePriority::Low, [this]() {
                if (_onTick(NowMs()))
                {
                    Schedule();
                }
            });
        }

        DispatcherQueue _dq{ nullptr };
        std::function<bool(double)> _onTick;
    };

    /// <summary>The mean of v[from, to) (0 when empty).</summary>
    double Mean(const std::vector<double>& v, size_t from, size_t to)
    {
        if (to <= from)
        {
            return 0;
        }
        double sum = 0;
        for (size_t i = from; i < to; ++i)
        {
            sum += v[i];
        }
        return sum / static_cast<double>(to - from);
    }
}

int wmain(int argc, wchar_t** argv)
{
    const Options o = ParseOptions(argc, argv);
    _wfopen_s(&g_report, o.report.c_str(), L"a");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    QueryPerformanceFrequency(&g_qpcFrequency);
    init_apartment(apartment_type::single_threaded);
    try
    {
        const auto xamlManager = WindowsXamlManager::InitializeForCurrentThread();
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = ProbeWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"AgentmasterCompTreeProbe";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassExW(&wc);
        const HWND top = CreateWindowExW(0, wc.lpszClassName, L"Agentmaster comptree probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 20, 1600, 1000, nullptr, nullptr, wc.hInstance, nullptr);
        if (!top)
        {
            Say("CreateWindowExW failed: %lu\n", GetLastError());
            return 2;
        }
        DesktopWindowXamlSource source;
        const auto native = source.as<IDesktopWindowXamlSourceNative>();
        check_hresult(native->AttachToWindow(top));
        HWND island = nullptr;
        check_hresult(native->get_WindowHandle(&island));
        RECT client{};
        GetClientRect(top, &client);
        SetWindowPos(island, nullptr, 0, 0, client.right, client.bottom, SWP_SHOWWINDOW);

        DiffPage page{ o };
        Grid root;
        root.Background(SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(255, 32, 32, 32) });
        root.Children().Append(page.Root());
        source.Content(root);
        const auto dq = DispatcherQueue::GetForCurrentThread();

        // The phases run one after another from the dispatcher: settle (1 s), build, settle (2 s), 30 at-rest frames,
        // teardown, then the report and the end of the loop. Each phase has its OWN tick probe: a phase starts the next one
        // from inside its last tick, and replacing the running tick's own callback there would destroy it mid-call.
        winrt::Windows::System::DispatcherQueueTimer restTimer{ nullptr };
        int restChanges = 0;
        double restCpu0 = 0;
        double restCpuPerChange = 0;
        double teardownClearMs = 0;
        double teardownUntilIdleMs = 0;
        double memBuilt = 0;
        double memAfter = 0;
        TickProbe firstTicks;
        TickProbe settleTicks;

        TickProbe tearTicks;
        const auto finish = [&]() {
            const auto& slices = page.Slices();
            std::vector<double> gaps;
            double ours = 0;
            for (size_t i = 0; i < slices.size(); ++i)
            {
                ours += slices[i].end - slices[i].start;
                if (i + 1 < slices.size())
                {
                    gaps.push_back(slices[i + 1].start - slices[i].end);
                }
            }
            const size_t tenth = (std::max)(size_t{ 1 }, gaps.size() / 10);
            const double wall = page.EndMs() - page.StartMs();
            Say("%-28ls cards=%d rows=%d paras=%d | elements=%d textblocks=%ld gridrows=%ld | build %.1f s wall, %.1f s UI CPU, ours %.1f s, "
                "slices=%zu, gap first10%% %.1f ms, last10%% %.1f ms, max %.0f ms | at rest: %.1f ms of UI CPU per small change | "
                "teardown: Clear %.0f ms, until idle %.0f ms | private %.0f MB built, %.0f MB after\n",
                o.label.c_str(),
                o.cards,
                o.rows,
                o.paras,
                page.Elements(),
                page.TextBlocks(),
                page.GridRows(),
                wall / 1000.0,
                page.CpuMs() / 1000.0,
                ours / 1000.0,
                slices.size(),
                Mean(gaps, 0, tenth),
                Mean(gaps, gaps.size() - tenth, gaps.size()),
                gaps.empty() ? 0.0 : *std::max_element(gaps.begin(), gaps.end()),
                restCpuPerChange,
                teardownClearMs,
                teardownUntilIdleMs,
                memBuilt,
                memAfter);
            // The gap's growth over the build: its mean in each tenth of the slices (a per-frame O(N) rises steadily).
            std::string deciles;
            for (size_t d = 0; d < 10 && !gaps.empty(); ++d)
            {
                const size_t from = gaps.size() * d / 10;
                const size_t to = gaps.size() * (d + 1) / 10;
                char cell[32];
                sprintf_s(cell, " %.0f", Mean(gaps, from, to));
                deciles += cell;
            }
            Say("%-28ls   gap (ms) by tenth of the build:%s\n", o.label.c_str(), deciles.c_str());
            DestroyWindow(top);
        };
        const auto teardown = [&]() {
            memBuilt = PrivateMb();
            const double t0 = NowMs();
            page.Content().Children().Clear();
            teardownClearMs = NowMs() - t0;
            // Idle again = two Low-priority ticks in a row less than 20 ms apart (the teardown's deferred work done).
            auto last = std::make_shared<double>(NowMs());
            tearTicks.Start(dq, [&, t0, last](double now) {
                const bool quiet = now - *last < 20.0 && now - t0 > 100.0;
                *last = now;
                if (quiet || now - t0 > 300000.0)
                {
                    teardownUntilIdleMs = now - t0;
                    memAfter = PrivateMb();
                    finish();
                    return false;
                }
                return true;
            });
        };
        const auto atRest = [&]() {
            // One small change (a text in the first card) every 50 ms for 3 s, each given time for its frame: the UI thread's
            // CPU over the 3 s divided by the changes is what one small change costs while the whole page is built. (Low ticks
            // back to back would run before XAML's frame timer and measure nothing.)
            restCpu0 = ThreadCpuMs();
            restTimer = dq.CreateTimer();
            restTimer.Interval(std::chrono::milliseconds(50));
            restTimer.IsRepeating(true);
            restTimer.Tick([&](const auto&, const auto&) {
                if (++restChanges > 60)
                {
                    restTimer.Stop();
                    restCpuPerChange = (ThreadCpuMs() - restCpu0) / 60.0;
                    teardown();
                    return;
                }
                if (const auto t = page.Probe())
                {
                    t.Text(L"changed " + std::to_wstring(restChanges));
                }
            });
            restTimer.Start();
        };
        const auto afterBuild = [&]() {
            // Settle 2 s (the last slice's elements laid out and rendered), then the at-rest frames.
            auto until = std::make_shared<double>(NowMs() + 2000.0);
            settleTicks.Start(dq, [&, until](double now) {
                if (now < *until)
                {
                    return true;
                }
                atRest();
                return false;
            });
        };
        auto settleUntil = std::make_shared<double>(NowMs() + 1000.0);
        firstTicks.Start(dq, [&, settleUntil](double now) {
            if (now < *settleUntil)
            {
                return true;
            }
            page.Start(dq, afterBuild);
            return false;
        });

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        source.Close();
        xamlManager.Close();
    }
    catch (const hresult_error& e)
    {
        Say("FAILED hr=0x%08X %ls\n", static_cast<unsigned>(e.code()), e.message().c_str());
        return 1;
    }
    if (g_report)
    {
        fclose(g_report);
    }
    return 0;
}
