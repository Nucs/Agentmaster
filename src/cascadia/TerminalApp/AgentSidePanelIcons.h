// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the PICTURES on the side panel's header buttons (SIDE_PANEL.md §2w "The pictures"), as XAML shapes. Two hosts
// draw them: the header line itself (TerminalPage.AgentSidePanel.cpp, _InitAgentSidePanel) and the strip in the ⋯ menu that
// shows and hides the buttons (_SidePanelMakeButtonsStrip), so a button and its cell in the menu are one drawing.
//
// The user's picks of 2026-12-25, from live mockups at true size: Sum "should become a paper emoji" → the curled page, U+1F4C3;
// Closed → "Pile of closed cards", in full color, whose ✕ "fills up" as the button steps through its three views (grey, half
// red, red); the others → "White with some color", with "make the + smaller".
//
// THE GRID: every picture is 16 × 16 DIPs, one unit of the drawing to a pixel at 100%, so a 1.1 stroke is as crisp here as it
// was in the mockup. Each shape is a Path of the whole square, placed at its top-left: its geometry's coordinates ARE the
// picture's, and layout rounding, which would snap a shape's own offset to whole pixels, never touches them (the leather
// card's way, AgentLeatherCard.h). Nothing here takes input: a press anywhere on the picture is the button's.
//
// INK: the strokes that are white on a button at rest must be black on a lit one, whose fill is the light accent. A Path does
// not inherit its button's foreground as text does, so a picture with such strokes hands out their one brush
// (AgentHeaderPicture::ink) and whoever lights the button recolors it (AgentSetHeaderInk). The other colors never change.
//
// Include from TUs that include pch.h first (the XAML projections come from the pch). UI thread only: every function creates
// or edits XAML objects of the calling thread.

#pragma once

#include "AgentMaster/SidePanelHeader.h" // the buttons, the picture's size
#include "AgentMaster/SidePanelHistory.h" // SidePanelClosedView — what the pile's ✕ says

#include <initializer_list>

namespace winrt::TerminalApp::implementation
{
    /// <summary>One button's picture, with the brushes its state recolors.</summary>
    struct AgentHeaderPicture
    {
        // The picture: a Grid of 16 × 16 DIPs, centered, not hit-testable. A new element per call, so a button and its cell in
        // the ⋯ menu never fight over one (a XAML element has one parent).
        winrt::Windows::UI::Xaml::Controls::Grid root{ nullptr };
        // The brush of the strokes that follow the button: white at rest, black on a lit button. Null where a picture has none
        // (Sum's emoji, the pile, the green +).
        winrt::Windows::UI::Xaml::Media::SolidColorBrush ink{ nullptr };
        // The pile alone: the brushes of the ✕'s two left arms and two right arms (AgentPaintClosedPile). Null elsewhere.
        winrt::Windows::UI::Xaml::Media::SolidColorBrush leftArms{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush rightArms{ nullptr };
    };

    namespace AgentHeaderColors
    {
        // The picked palette, 0xAARRGGBB. The card colors are lilac greys, so the pile reads as paper on the dark header and
        // still stands out on the blue of a lit button.
        inline constexpr uint32_t kPaper = 0xFFF3EEF8; // the front card of the pile
        inline constexpr uint32_t kPaperMiddle = 0xFFB0A6BD; // the card behind it
        inline constexpr uint32_t kPaperBack = 0xFF7D7489; // the last card
        inline constexpr uint32_t kCrossRed = 0xFFF03A3A; // the ✕'s arms that are "on"
        inline constexpr uint32_t kCrossGrey = 0xFF9C94A6; // the ✕'s arms that are not
        inline constexpr uint32_t kGlass = 0xFF5DB9FF; // the magnifier's glass
        inline constexpr uint32_t kGold = 0xFFF2B33D; // the lower part of the funnel
        inline constexpr uint32_t kGreen = 0xFF58D873; // the +
        inline constexpr uint32_t kInk = 0xFFFFFFFF; // the strokes on a button at rest
        inline constexpr uint32_t kInkOnLit = 0xFF000000; // the same strokes on a lit button
        inline constexpr uint32_t kDot = 0xFF4CC2FF; // the Search button's dot, and an "on" cell's edge in the ⋯ menu
        inline constexpr uint32_t kDotRim = 0xFF2E2E2E; // the dot's rim: the panel's own color, so the dot stands off the button
    }

    /// <summary>A new brush of one of the pictures' colors.</summary>
    /// <param name="argb">The color, 0xAARRGGBB.</param>
    /// <returns>The brush. One per picture: recoloring it recolors every shape that shares it.</returns>
    /// <exception cref="winrt::hresult_error">When XAML refuses to build it.</exception>
    inline winrt::Windows::UI::Xaml::Media::SolidColorBrush AgentHeaderBrush(uint32_t argb)
    {
        return winrt::Windows::UI::Xaml::Media::SolidColorBrush{
            winrt::Windows::UI::Color{ static_cast<uint8_t>(argb >> 24), static_cast<uint8_t>(argb >> 16), static_cast<uint8_t>(argb >> 8), static_cast<uint8_t>(argb) }
        };
    }

    /// <summary>Recolor a brush in place, only when its color differs (an unchanged write would still redraw the picture).</summary>
    /// <param name="brush">The brush; null does nothing.</param>
    /// <param name="argb">The color, 0xAARRGGBB.</param>
    /// <exception cref="winrt::hresult_error">When XAML refuses the write.</exception>
    inline void AgentRecolorHeaderBrush(const winrt::Windows::UI::Xaml::Media::SolidColorBrush& brush, uint32_t argb)
    {
        if (!brush)
        {
            return;
        }
        const winrt::Windows::UI::Color to{ static_cast<uint8_t>(argb >> 24), static_cast<uint8_t>(argb >> 16), static_cast<uint8_t>(argb >> 8), static_cast<uint8_t>(argb) };
        if (brush.Color() != to)
        {
            brush.Color(to);
        }
    }

    /// <summary>Give a picture's strokes the color its button's state needs: black on a lit button, white otherwise.</summary>
    /// <param name="ink">AgentHeaderPicture::ink; null (a picture without such strokes) does nothing.</param>
    /// <param name="lit">Whether the button shows its accent (IsChecked).</param>
    /// <exception cref="winrt::hresult_error">When XAML refuses the write.</exception>
    inline void AgentSetHeaderInk(const winrt::Windows::UI::Xaml::Media::SolidColorBrush& ink, bool lit)
    {
        AgentRecolorHeaderBrush(ink, lit ? AgentHeaderColors::kInkOnLit : AgentHeaderColors::kInk);
    }

    /// <summary>
    /// Make the pile's ✕ say what the list holds: grey = open sessions, left half red = open and closed, all red = only closed.
    /// </summary>
    /// <param name="leftArms">AgentHeaderPicture::leftArms; null does nothing.</param>
    /// <param name="rightArms">AgentHeaderPicture::rightArms; null does nothing.</param>
    /// <param name="view">What the list holds.</param>
    /// <exception cref="winrt::hresult_error">When XAML refuses a write.</exception>
    inline void AgentPaintClosedPile(const winrt::Windows::UI::Xaml::Media::SolidColorBrush& leftArms,
                                     const winrt::Windows::UI::Xaml::Media::SolidColorBrush& rightArms,
                                     ::Agentmaster::SidePanelClosedView view)
    {
        using ::Agentmaster::SidePanelClosedView;
        AgentRecolorHeaderBrush(leftArms, view == SidePanelClosedView::OpenOnly ? AgentHeaderColors::kCrossGrey : AgentHeaderColors::kCrossRed);
        AgentRecolorHeaderBrush(rightArms, view == SidePanelClosedView::ClosedOnly ? AgentHeaderColors::kCrossRed : AgentHeaderColors::kCrossGrey);
    }

    /// <summary>A figure of straight lines in the picture's coordinates.</summary>
    /// <param name="points">Its corners in order; fewer than two make an empty geometry.</param>
    /// <param name="closed">Join the last corner to the first.</param>
    /// <returns>A new geometry. It belongs to ONE Path: build one per Path.</returns>
    /// <exception cref="winrt::hresult_error">When XAML refuses to build an element.</exception>
    inline winrt::Windows::UI::Xaml::Media::PathGeometry AgentHeaderLines(std::initializer_list<winrt::Windows::Foundation::Point> points, bool closed)
    {
        using namespace winrt::Windows::UI::Xaml::Media;
        PathGeometry geometry{};
        if (points.size() < 2)
        {
            return geometry;
        }
        PathFigure figure{};
        figure.StartPoint(*points.begin());
        figure.IsClosed(closed);
        figure.IsFilled(closed); // an open figure is a stroke alone: filling it would close it with an invisible edge
        for (auto it = points.begin() + 1; it != points.end(); ++it)
        {
            LineSegment line{};
            line.Point(*it);
            figure.Segments().Append(line);
        }
        geometry.Figures().Append(figure);
        return geometry;
    }

    /// <summary>A rounded rectangle in the picture's coordinates: one card of the pile.</summary>
    /// <param name="x">Its left edge.</param>
    /// <param name="y">Its top edge.</param>
    /// <param name="width">Its width.</param>
    /// <param name="height">Its height.</param>
    /// <param name="radius">Its corners' radius; at most half the shorter side.</param>
    /// <returns>A new geometry, for one Path.</returns>
    /// <exception cref="winrt::hresult_error">When XAML refuses to build an element.</exception>
    inline winrt::Windows::UI::Xaml::Media::PathGeometry AgentHeaderCardShape(float x, float y, float width, float height, float radius)
    {
        using namespace winrt::Windows::UI::Xaml::Media;
        PathFigure figure{};
        figure.StartPoint({ x + radius, y });
        figure.IsClosed(true);
        figure.IsFilled(true);
        // Clockwise from the top-left corner's end: a side, then the quarter turn into the next one.
        const auto side = [&figure](float toX, float toY) {
            LineSegment line{};
            line.Point({ toX, toY });
            figure.Segments().Append(line);
        };
        const auto corner = [&figure, radius](float toX, float toY) {
            ArcSegment arc{};
            arc.Point({ toX, toY });
            arc.Size({ radius, radius });
            arc.SweepDirection(SweepDirection::Clockwise);
            arc.IsLargeArc(false);
            figure.Segments().Append(arc);
        };
        const float right = x + width;
        const float bottom = y + height;
        side(right - radius, y);
        corner(right, y + radius);
        side(right, bottom - radius);
        corner(right - radius, bottom);
        side(x + radius, bottom);
        corner(x, bottom - radius);
        side(x, y + radius);
        corner(x + radius, y);
        PathGeometry geometry{};
        geometry.Figures().Append(figure);
        return geometry;
    }

    /// <summary>A disc in the picture's coordinates: a dot of the ⋯, the magnifier's glass.</summary>
    /// <param name="x">Its center's X.</param>
    /// <param name="y">Its center's Y.</param>
    /// <param name="radius">Its radius.</param>
    /// <returns>A new geometry, for one Path.</returns>
    /// <exception cref="winrt::hresult_error">When XAML refuses to build it.</exception>
    inline winrt::Windows::UI::Xaml::Media::EllipseGeometry AgentHeaderDisc(float x, float y, double radius)
    {
        winrt::Windows::UI::Xaml::Media::EllipseGeometry disc{};
        disc.Center({ x, y });
        disc.RadiusX(radius);
        disc.RadiusY(radius);
        return disc;
    }

    /// <summary>
    /// Add one shape to a picture: a Path as large as the picture, at its top-left, so its geometry's coordinates are the
    /// picture's. Later shapes are drawn over earlier ones.
    /// </summary>
    /// <param name="root">The picture (AgentHeaderPicture::root).</param>
    /// <param name="shape">What it draws; a geometry no other Path holds.</param>
    /// <param name="fill">Its fill, or null for none.</param>
    /// <param name="stroke">Its outline, or null for none. Round ends and round corners, as the drawings have them.</param>
    /// <param name="thickness">The outline's width (DIPs); read only with `stroke`.</param>
    /// <exception cref="winrt::hresult_error">When XAML refuses to build the shape.</exception>
    inline void AgentHeaderAddShape(const winrt::Windows::UI::Xaml::Controls::Grid& root,
                                    const winrt::Windows::UI::Xaml::Media::Geometry& shape,
                                    const winrt::Windows::UI::Xaml::Media::Brush& fill,
                                    const winrt::Windows::UI::Xaml::Media::Brush& stroke = nullptr,
                                    double thickness = 0.0)
    {
        using namespace winrt::Windows::UI::Xaml;
        Shapes::Path path{};
        path.Data(shape);
        if (fill)
        {
            path.Fill(fill);
        }
        if (stroke)
        {
            path.Stroke(stroke);
            path.StrokeThickness(thickness);
            path.StrokeStartLineCap(Media::PenLineCap::Round);
            path.StrokeEndLineCap(Media::PenLineCap::Round);
            path.StrokeLineJoin(Media::PenLineJoin::Round);
        }
        path.Width(::Agentmaster::kSidePanelHeaderFacePx);
        path.Height(::Agentmaster::kSidePanelHeaderFacePx);
        path.HorizontalAlignment(HorizontalAlignment::Left);
        path.VerticalAlignment(VerticalAlignment::Top);
        path.IsHitTestVisible(false);
        root.Children().Append(path);
    }

    /// <summary>
    /// Build a header button's picture at rest: white strokes, a grey ✕ on the pile. The caller recolors it from the button's
    /// state (AgentSetHeaderInk, AgentPaintClosedPile).
    /// </summary>
    /// <param name="button">Which button.</param>
    /// <returns>The picture and the brushes its state recolors.</returns>
    /// <exception cref="winrt::hresult_error">When XAML refuses to build an element.</exception>
    inline AgentHeaderPicture AgentMakeHeaderPicture(::Agentmaster::SidePanelHeaderButton button)
    {
        using namespace winrt::Windows::UI::Xaml;
        using ::Agentmaster::SidePanelHeaderButton;
        AgentHeaderPicture picture;
        picture.root = Controls::Grid{};
        picture.root.Width(::Agentmaster::kSidePanelHeaderFacePx);
        picture.root.Height(::Agentmaster::kSidePanelHeaderFacePx);
        picture.root.HorizontalAlignment(HorizontalAlignment::Center);
        picture.root.VerticalAlignment(VerticalAlignment::Center);
        picture.root.IsHitTestVisible(false); // the button's own background takes the pointer
        // Drawings and emoji alike read as nothing useful aloud: the button's name speaks for its picture.
        Automation::AutomationProperties::SetAccessibilityView(picture.root, Automation::Peers::AccessibilityView::Raw);

        switch (button)
        {
        case SidePanelHeaderButton::Summary:
        {
            // An emoji, drawn by the emoji font in its own colors. It keeps its size when Windows' text size grows: the
            // picture's square is fixed, like every other one on the line, and a larger page would be cut by it.
            Controls::TextBlock page{};
            page.Text(L"\xD83D\xDCC3"); // U+1F4C3 PAGE WITH CURL
            page.FontFamily(Media::FontFamily{ L"Segoe UI Emoji" });
            page.FontSize(12.0);
            page.IsTextScaleFactorEnabled(false);
            page.HorizontalAlignment(HorizontalAlignment::Center);
            page.VerticalAlignment(VerticalAlignment::Center);
            // The glyph's box is a hair wider and taller than the square (its ink is not): the negative margin gives it that
            // room, so XAML neither trims the page's edge nor moves it off center.
            page.Margin(ThicknessHelper::FromUniformLength(-3.0));
            page.IsHitTestVisible(false);
            Automation::AutomationProperties::SetAccessibilityView(page, Automation::Peers::AccessibilityView::Raw);
            picture.root.Children().Append(page);
            break;
        }
        case SidePanelHeaderButton::Closed:
        {
            // Three cards, the last one first, then the ✕ on the front card.
            AgentHeaderAddShape(picture.root, AgentHeaderCardShape(5.4f, 1.0f, 10.0f, 8.5f, 1.3f), AgentHeaderBrush(AgentHeaderColors::kPaperBack));
            AgentHeaderAddShape(picture.root, AgentHeaderCardShape(2.9f, 3.0f, 10.0f, 9.0f, 1.3f), AgentHeaderBrush(AgentHeaderColors::kPaperMiddle));
            AgentHeaderAddShape(picture.root, AgentHeaderCardShape(0.4f, 5.2f, 10.2f, 9.8f, 1.4f), AgentHeaderBrush(AgentHeaderColors::kPaper));
            // The ✕ as two halves that meet in its middle, the left one on top: half red reads as "filling up from the left",
            // and with both halves one color the two are exactly the ✕ of two crossing strokes.
            picture.leftArms = AgentHeaderBrush(AgentHeaderColors::kCrossGrey);
            picture.rightArms = AgentHeaderBrush(AgentHeaderColors::kCrossGrey);
            AgentHeaderAddShape(picture.root, AgentHeaderLines({ { 7.6f, 8.0f }, { 5.5f, 10.1f }, { 7.6f, 12.2f } }, false), nullptr, picture.rightArms, 1.7);
            AgentHeaderAddShape(picture.root, AgentHeaderLines({ { 3.4f, 8.0f }, { 5.5f, 10.1f }, { 3.4f, 12.2f } }, false), nullptr, picture.leftArms, 1.7);
            break;
        }
        case SidePanelHeaderButton::Search:
        {
            picture.ink = AgentHeaderBrush(AgentHeaderColors::kInk);
            AgentHeaderAddShape(picture.root, AgentHeaderDisc(6.6f, 6.6f, 4.3), AgentHeaderBrush(AgentHeaderColors::kGlass), picture.ink, 1.1);
            AgentHeaderAddShape(picture.root, AgentHeaderLines({ { 9.8f, 9.8f }, { 14.0f, 14.0f } }, false), nullptr, picture.ink, 1.3);
            break;
        }
        case SidePanelHeaderButton::Filter:
        {
            picture.ink = AgentHeaderBrush(AgentHeaderColors::kInk);
            // What the funnel holds, then the funnel's outline over it.
            AgentHeaderAddShape(picture.root,
                                AgentHeaderLines({ { 4.6f, 6.0f }, { 11.4f, 6.0f }, { 9.5f, 8.3f }, { 9.5f, 13.0f }, { 6.5f, 14.4f }, { 6.5f, 8.3f } }, true),
                                AgentHeaderBrush(AgentHeaderColors::kGold));
            AgentHeaderAddShape(picture.root,
                                AgentHeaderLines({ { 1.5f, 2.5f }, { 14.5f, 2.5f }, { 9.5f, 8.3f }, { 9.5f, 13.0f }, { 6.5f, 14.4f }, { 6.5f, 8.3f } }, true),
                                nullptr,
                                picture.ink,
                                1.1);
            break;
        }
        case SidePanelHeaderButton::New:
        {
            // 8 × 8 with its round ends (the drawing it was picked from was 12 × 12: "make the + smaller"), two whole pixels
            // thick on whole-pixel lines, so it is as sharp as it is small.
            const auto green = AgentHeaderBrush(AgentHeaderColors::kGreen);
            AgentHeaderAddShape(picture.root, AgentHeaderLines({ { 8.0f, 5.0f }, { 8.0f, 11.0f } }, false), nullptr, green, 2.0);
            AgentHeaderAddShape(picture.root, AgentHeaderLines({ { 5.0f, 8.0f }, { 11.0f, 8.0f } }, false), nullptr, green, 2.0);
            break;
        }
        case SidePanelHeaderButton::Back:
        {
            picture.ink = AgentHeaderBrush(AgentHeaderColors::kInk);
            AgentHeaderAddShape(picture.root, AgentHeaderLines({ { 9.6f, 3.4f }, { 5.0f, 8.0f }, { 9.6f, 12.6f } }, false), nullptr, picture.ink, 1.3);
            break;
        }
        case SidePanelHeaderButton::Forward:
        {
            picture.ink = AgentHeaderBrush(AgentHeaderColors::kInk);
            AgentHeaderAddShape(picture.root, AgentHeaderLines({ { 6.4f, 3.4f }, { 11.0f, 8.0f }, { 6.4f, 12.6f } }, false), nullptr, picture.ink, 1.3);
            break;
        }
        case SidePanelHeaderButton::More:
        default:
        {
            picture.ink = AgentHeaderBrush(AgentHeaderColors::kInk);
            for (const float x : { 3.1f, 8.0f, 12.9f })
            {
                AgentHeaderAddShape(picture.root, AgentHeaderDisc(x, 8.0f, 1.5), picture.ink);
            }
            break;
        }
        }
        return picture;
    }
}
