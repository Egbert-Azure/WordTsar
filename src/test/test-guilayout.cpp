//////////////////////////////////////////////////////////////////////////////
//
// WordTsar - Wordstar clone for modern systems http://wordtsar.ca
// Copyright (C) 2018 Gerald Brandt
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as
// published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.
//
// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.
//
//////////////////////////////////////////////////////////////////////////////

#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include "doctest.h"

#include "src/gui/layout/layout.h"
#include "src/gui/utils/fontutils.h"
#include "src/core/document/document.h"
#include "src/core/include/config.h"
#include <QApplication>
#include <iostream>

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Test fixture to ensure QApplication exists (required for Qt font metrics)
///
/////////////////////////////////////////////////////////////////////////////
namespace {
static int argc = 0;
static char* argv[] = {nullptr};
static QApplication* app = nullptr;

void ensureQApplication()
{
    if (!QApplication::instance())
    {
        app = new QApplication(argc, argv);
    }
}
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Tests for cLayout GUI layout class
/// Tests for FindCoordInLine() and FindPositionInLine() black box API methods
///
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("FindCoordInLine - Position at start of line")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Single line with text")
    {
        doc.Insert("Hello World\r");

        layout.LayoutDocument(&doc);

        // Get first line
        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Position 0 (start of line) should return first coordinate
        POSITION_T pos = line->documentPosition;
        COORD_T x = layout.FindCoordInLine(pos, lineNum);

        // Should return the line's starting X coordinate (absolute)
        CHECK(x >= 0);

        // If we have segments, check first segment's first position (convert to absolute)
        if (!line->segments.empty() && !line->segments[0].position.empty())
        {
            COORD_T absoluteX = line->pagex + line->segments[0].position[0];
            CHECK(x == absoluteX);
        }
    }

    SUBCASE("Empty document")
    {
        doc.Insert("\r");
        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        COORD_T x = layout.FindCoordInLine(0, lineNum);

        // Empty line should return line's X position
        CHECK(x >= 0);
    }
}


TEST_CASE("FindCoordInLine - Position in middle of line")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Multi-character line")
    {
        doc.Insert("Hello World\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Test position 5 (middle of "Hello World")
        POSITION_T pos = line->documentPosition + 5;
        COORD_T x = layout.FindCoordInLine(pos, lineNum);

        // Should return a coordinate greater than start
        CHECK(x > 0);

        // Should be less than or equal to end of line (convert to absolute)
        if (!line->segments.empty())
        {
            const auto& lastSeg = line->segments.back();
            if (!lastSeg.position.empty())
            {
                COORD_T absoluteEndX = line->pagex + lastSeg.position.back();
                CHECK(x <= absoluteEndX);
            }
        }
    }
}


TEST_CASE("FindCoordInLine - Position at end of line")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Normal text line")
    {
        doc.Insert("Test\r");
        layout.SetShowControl(SHOW_NONE) ;

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Find the last position on the line
        // Line has "Test" = 4 characters
        POSITION_T pos = line->documentPosition + 4;  // Last char
        COORD_T x = layout.FindCoordInLine(pos, lineNum);

        // Should return last coordinate
        CHECK(x > 0);

        // Check it's the last segment's last position (convert to absolute)
        if (!line->segments.empty())
        {
            const auto& lastSeg = line->segments.back();
            if (!lastSeg.position.empty())
            {
                COORD_T absoluteLastX = line->pagex + lastSeg.position.back();
                CHECK(x == absoluteLastX);
            }
        }
    }
}


TEST_CASE("FindCoordInLine - Position beyond line end")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Position way beyond line")
    {
        doc.Insert("Short\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Request position 1000 (way beyond end)
        POSITION_T pos = line->documentPosition + 1000;
        COORD_T x = layout.FindCoordInLine(pos, lineNum);

        // Should return the line end (clamped): just after the last grapheme
        CHECK(x >= 0);
        CHECK(x == line->pagex + line->LayoutEndX() + line->DecorationWidth());
    }
}


TEST_CASE("FindCoordInLine - Empty line")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Blank paragraph")
    {
        doc.Insert("\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Debug: print positions for first segment
        if (!line->segments.empty() && !line->segments[0].position.empty())
        {
            std::cout << "First segment positions: ";
            for (size_t i = 0; i < line->segments[0].position.size(); ++i)
            {
            std::cout << line->segments[0].position[i];
            if (i < line->segments[0].position.size() - 1)
                std::cout << ", ";
            }
            std::cout << "\n";
        }
        else
        {
            std::cout << "No segments or positions available\n";
        }

        COORD_T x = layout.FindCoordInLine(0, lineNum);

        // Empty line should return line's pagex (absolute coordinate)
        CHECK(x >= 0);
        CHECK(x == line->pagex);
    }
}


TEST_CASE("FindCoordInLine - Multiple segments")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Line with multiple words")
    {
        // This should create multiple segments due to spaces/formatting
        doc.Insert("One Two Three\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Test various positions across the line
        for (POSITION_T offset = 0; offset < 10; ++offset)
        {
            POSITION_T pos = line->documentPosition + offset;
            COORD_T x = layout.FindCoordInLine(pos, lineNum);

            // Each position should have a valid coordinate
            CHECK(x >= 0);

            // Coordinates should generally increase (or stay same for control codes)
            if (offset > 0)
            {
                POSITION_T prevPos = line->documentPosition + offset - 1;
                COORD_T prevX = layout.FindCoordInLine(prevPos, lineNum);
                CHECK(x >= prevX);
            }
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
// FindPositionInLine() Tests
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("FindPositionInLine - X at start of line")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Click at line start")
    {
        doc.Insert("Hello\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Click at X = 0 (or line's pagex)
        COORD_T targetX = line->pagex;
        POSITION_T foundPos = layout.FindPositionInLine(targetX, lineNum);

        // Should return start of line (document position)
        CHECK(foundPos == line->documentPosition);
    }
}


TEST_CASE("FindPositionInLine - X in middle of line")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Click in middle of text")
    {
        doc.Insert("Testing\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Get a middle X coordinate from the line (convert to absolute)
        if (!line->segments.empty() && line->segments[0].position.size() >= 3)
        {
            COORD_T targetX = line->pagex + line->segments[0].position[2];
            POSITION_T foundPos = layout.FindPositionInLine(targetX, lineNum);

            // Should find a position in the middle
            CHECK(foundPos >= line->documentPosition);
            CHECK(foundPos <= line->documentPosition + 10);

            // Verify it's close to expected position
            POSITION_T expectedPos = line->documentPosition + 2;
            CHECK(std::abs(static_cast<int>(foundPos - expectedPos)) <= 1);
        }
    }
}


TEST_CASE("FindPositionInLine - X at end of line")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Click at line end")
    {
        doc.Insert("End\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Get last X coordinate (convert to absolute)
        if (!line->segments.empty())
        {
            const auto& lastSeg = line->segments.back();
            if (!lastSeg.position.empty())
            {
                COORD_T targetX = line->pagex + lastSeg.position.back();
                POSITION_T foundPos = layout.FindPositionInLine(targetX, lineNum);

                // Should return a position at or near the end
                CHECK(foundPos >= line->documentPosition);
            }
        }
    }
}


TEST_CASE("FindPositionInLine - X beyond line end")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Click far right of line")
    {
        doc.Insert("Short\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Click way beyond line end
        COORD_T targetX = 50000;  // Very large X
        POSITION_T foundPos = layout.FindPositionInLine(targetX, lineNum);

        // Should return last position on line
        CHECK(foundPos >= line->documentPosition);

        // Should be clamped to line end
        if (!line->segments.empty())
        {
            POSITION_T maxPos = line->documentPosition + 10;  // "Short" + some margin
            CHECK(foundPos <= maxPos);
        }
    }
}


TEST_CASE("FindPositionInLine - Closest position algorithm")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("X between two characters")
    {
        doc.Insert("AB\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Get positions of 'A' and 'B' (convert to absolute)
        if (!line->segments.empty() && line->segments[0].position.size() >= 2)
        {
            COORD_T xA = line->pagex + line->segments[0].position[0];
            COORD_T xB = line->pagex + line->segments[0].position[1];

            // Click exactly halfway between
            COORD_T targetX = (xA + xB) / 2;
            POSITION_T foundPos = layout.FindPositionInLine(targetX, lineNum);

            // Should return either position A or B (whichever is closer)
            CHECK((foundPos == line->documentPosition ||
                   foundPos == line->documentPosition + 1));
        }
    }
}


TEST_CASE("FindPositionInLine - Empty line")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Click on empty line")
    {
        doc.Insert("\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        COORD_T targetX = line->pagex;
        POSITION_T foundPos = layout.FindPositionInLine(targetX, lineNum);

        // Should return line start
        CHECK(foundPos == line->documentPosition);
    }
}


/////////////////////////////////////////////////////////////////////////////
// Round-trip tests: Position -> X -> Position
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("FindCoordInLine and FindPositionInLine - Round trip consistency")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Position to X to Position")
    {
        doc.Insert("Round trip test\r");

        layout.LayoutDocument(&doc);

        LINE_T lineNum = 0;
        const sLineLayout* line = layout.GetLineByRawLineNumber(lineNum);
        REQUIRE(line != nullptr);

        // Test round trip for various positions
        for (POSITION_T offset = 0; offset < 10; ++offset)
        {
            POSITION_T originalPos = line->documentPosition + offset;

            // Convert position to X
            COORD_T x = layout.FindCoordInLine(originalPos, lineNum);

            // Convert X back to position
            POSITION_T foundPos = layout.FindPositionInLine(x, lineNum);

            // Should get back same or very close position
            CHECK(std::abs(static_cast<int>(foundPos - originalPos)) <= 1);
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
// Invalid input tests
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("FindCoordInLine - Invalid line number")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Non-existent line")
    {
        doc.Insert("Test\r");
        layout.LayoutDocument(&doc);

        // Request invalid line 9999
        COORD_T x = layout.FindCoordInLine(0, 9999);

        // Should return 0 gracefully
        CHECK(x == 0);
    }
}


TEST_CASE("FindPositionInLine - Invalid line number")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Non-existent line")
    {
        doc.Insert("Test\r");
        layout.LayoutDocument(&doc);

        // Request invalid line 9999
        POSITION_T pos = layout.FindPositionInLine(1000, 9999);

        // Should return 0 gracefully
        CHECK(pos == 0);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Test suite for Step 2: UpdateCurrentFont() functionality
///
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("Step 2: UpdateCurrentFont() updates font based on formatting flags")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Font changes when bold control code is inserted")
    {
        // Insert text with bold control code
        doc.Insert("Normal");
        doc.Insert(std::string(1, static_cast<char>(STYLE_BOLD)));  // ^B toggles bold
        doc.Insert("Bold");
        doc.Insert(std::string(1, static_cast<char>(STYLE_BOLD)));  // ^B toggles bold off
        doc.Insert("Normal\r");

        layout.LayoutDocument(&doc);

        const sLineLayout* line = layout.GetLineByRawLineNumber(0);
        REQUIRE(line != nullptr);
        REQUIRE(line->segments.size() >= 2);

        // Get font descriptors
        std::string normalFont = line->segments[0].font;
        std::string boldFont = line->segments[1].font;

        // Fonts should be different (bold vs normal)
        CHECK(normalFont != boldFont);

        // Convert to QFont to verify bold state
        QFont qNormalFont = FontUtils::FontFromDescriptor(normalFont);
        QFont qBoldFont = FontUtils::FontFromDescriptor(boldFont);

        CHECK(qNormalFont.bold() == false);
        CHECK(qBoldFont.bold() == true);
    }

    SUBCASE("Font changes when italic control code is inserted")
    {
        // Insert text with italic control code
        doc.Insert("Normal");
        doc.Insert(std::string(1, static_cast<char>(STYLE_ITALICS)));  // ^Y toggles italic
        doc.Insert("Italic");
        doc.Insert(std::string(1, static_cast<char>(STYLE_ITALICS)));  // ^Y toggles italic off
        doc.Insert("Normal\r");

        layout.LayoutDocument(&doc);

        const sLineLayout* line = layout.GetLineByRawLineNumber(0);
        REQUIRE(line != nullptr);
        REQUIRE(line->segments.size() >= 2);

        // Get font descriptors
        std::string normalFont = line->segments[0].font;
        std::string italicFont = line->segments[1].font;

        // Fonts should be different (italic vs normal)
        CHECK(normalFont != italicFont);

        // Convert to QFont to verify italic state
        QFont qNormalFont = FontUtils::FontFromDescriptor(normalFont);
        QFont qItalicFont = FontUtils::FontFromDescriptor(italicFont);

        CHECK(qNormalFont.italic() == false);
        CHECK(qItalicFont.italic() == true);
    }

    SUBCASE("Font handles combined bold and italic")
    {
        // Insert text with both bold and italic
        doc.Insert("Normal");
        doc.Insert(std::string(1, static_cast<char>(STYLE_BOLD)));
        doc.Insert("Bold");
        doc.Insert(std::string(1, static_cast<char>(STYLE_ITALICS)));
        doc.Insert("BoldItalic\r");

        layout.LayoutDocument(&doc);

        const sLineLayout* line = layout.GetLineByRawLineNumber(0);
        REQUIRE(line != nullptr);
        REQUIRE(line->segments.size() >= 3);

        // Get font descriptors
        std::string normalFont = line->segments[0].font;
        std::string boldFont = line->segments[1].font;
        std::string boldItalicFont = line->segments[2].font;

        // Convert to QFont to verify state
        QFont qNormal = FontUtils::FontFromDescriptor(normalFont);
        QFont qBold = FontUtils::FontFromDescriptor(boldFont);
        QFont qBoldItalic = FontUtils::FontFromDescriptor(boldItalicFont);

        CHECK(qNormal.bold() == false);
        CHECK(qNormal.italic() == false);

        CHECK(qBold.bold() == true);
        CHECK(qBold.italic() == false);

        CHECK(qBoldItalic.bold() == true);
        CHECK(qBoldItalic.italic() == true);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Test suite for Step 3: BuildParagraphSegments() - Structure Only
/// Tests verify segment count, startPosition, length, and formatting flags
/// WITHOUT measurement (Step 3 implementation)
///
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("Step 3: BuildParagraphSegments() - Single segment")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("Empty paragraph returns empty vector")
    {
        // Insert and remove to create empty paragraph state
        // Skip this test - empty paragraphs not possible
    }

    SUBCASE("Single word creates single segment")
    {
        doc.Insert("Hello\r");

        // Set formatting state
        layout.SetDocument(&doc);

        // Build segments
        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 1 segment (Hello + HARD_RETURN)
        REQUIRE(segments.size() == 1);

        // Check first segment
        CHECK(segments[0].paragraph == 0);
        CHECK(segments[0].startPosition == 0);
        CHECK(segments[0].length == 6);  // "Hello\r" = 6 graphemes
        CHECK(segments[0].font.length() > 0);  // Has a font set
    }

    SUBCASE("Multiple words in single segment (no formatting)")
    {
        doc.Insert("Hello World\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 1 segment
        REQUIRE(segments.size() == 1);

        CHECK(segments[0].startPosition == 0);
        CHECK(segments[0].length == 12);  // "Hello World\r" = 12 graphemes
    }
}

TEST_CASE("Step 3: BuildParagraphSegments() - Multiple segments with control codes")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);  // Hide control codes

    SUBCASE("Bold creates segment boundary")
    {
        // Insert: "Hello" + ^B + "World" + ^B + "End\r"
        doc.Insert("Hello");
        doc.BeginBold();
        doc.Insert("World");
        doc.BeginBold();
        doc.Insert("End\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 3 segments (Hello, World, End\r)
        REQUIRE(segments.size() == 3);

        // Segment 1: "Hello" (5 graphemes)
        CHECK(segments[0].startPosition == 0);
        CHECK(segments[0].length == 5);

        // Segment 2: "World" (5 graphemes) - starts after ^B
        CHECK(segments[1].startPosition == 6);  // After "Hello" + ^B
        CHECK(segments[1].length == 5);

        // Segment 3: "End\r" (4 graphemes) - starts after second ^B
        CHECK(segments[2].startPosition == 12);  // After "HelloWorld" + 2x^B
        CHECK(segments[2].length == 4);
    }

    SUBCASE("Multiple control codes create multiple segments")
    {
        // Insert: "A" + ^B + "B" + ^Y + "C\r"
        doc.Insert("A");
        doc.BeginBold();
        doc.Insert("B");
        doc.BeginItalics();
        doc.Insert("C\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 3 segments
        REQUIRE(segments.size() == 3);

        CHECK(segments[0].startPosition == 0);
        CHECK(segments[0].length == 1);  // "A"

        CHECK(segments[1].startPosition == 2);  // After "A" + ^B
        CHECK(segments[1].length == 1);  // "B"

        CHECK(segments[2].startPosition == 4);  // After "AB" + ^B + ^Y
        CHECK(segments[2].length == 2);  // "C\r"
    }

    SUBCASE("Consecutive control codes (empty segments not saved)")
    {
        // Insert: "A" + ^B + ^Y + "B\r"
        doc.Insert("A");
        doc.BeginBold();
        doc.BeginItalics();
        doc.Insert("B\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 2 segments (A, B\r)
        // Empty segment between ^B and ^Y should NOT be saved
        REQUIRE(segments.size() == 2);

        CHECK(segments[0].startPosition == 0);
        CHECK(segments[0].length == 1);  // "A"

        CHECK(segments[1].startPosition == 3);  // After "A" + ^B + ^Y
        CHECK(segments[1].length == 2);  // "B\r"
    }
}

TEST_CASE("Step 3: BuildParagraphSegments() - Formatting flags")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);

    SUBCASE("Superscript and subscript flags")
    {
        // Insert: "A" + ^V (superscript) + "B\r"
        doc.Insert("A");
        doc.BeginSuperscript();
        doc.Insert("B\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        REQUIRE(segments.size() == 2);

        // First segment: not superscript
        CHECK(segments[0].isSuperscript == false);
        CHECK(segments[0].isSubscript == false);

        // Second segment: superscript active
        CHECK(segments[1].isSuperscript == true);
        CHECK(segments[1].isSubscript == false);
    }

    SUBCASE("Subscript cancels superscript")
    {
        // Insert: "A" + ^V (super) + "B" + ^T (sub) + "C\r"
        doc.Insert("A");
        doc.BeginSuperscript();
        doc.Insert("B");
        doc.BeginSubscript();
        doc.Insert("C\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        REQUIRE(segments.size() == 3);

        // Segment 1: normal
        CHECK(segments[0].isSuperscript == false);
        CHECK(segments[0].isSubscript == false);

        // Segment 2: superscript
        CHECK(segments[1].isSuperscript == true);
        CHECK(segments[1].isSubscript == false);

        // Segment 3: subscript (superscript cancelled)
        CHECK(segments[2].isSuperscript == false);
        CHECK(segments[2].isSubscript == true);
    }
}

TEST_CASE("GUI layout - ^PX text is a strikethrough segment")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);

    // "A" ^X "B" ^X "C\r"
    doc.Insert("A");
    doc.BeginStrikeThrough();
    doc.Insert("B");
    doc.EndStrikeThrough();
    doc.Insert("C\r");

    std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

    REQUIRE(segments.size() == 3);
    CHECK(segments[0].isStrikethrough == false);
    CHECK(segments[1].isStrikethrough == true);
    CHECK(segments[2].isStrikethrough == false);
}

TEST_CASE("Step 3: BuildParagraphSegments() - Control code visibility")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    SUBCASE("SHOW_ALL mode - control codes visible in segment")
    {
        layout.SetShowControl(SHOW_ALL);

        // Insert: "A" + ^B + "B\r"
        doc.Insert("A");
        doc.BeginBold();
        doc.Insert("B\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 2 segments (font change creates boundary even in SHOW_ALL)
        // Segment 1: "A" (normal)
        // Segment 2: "BB\r" (bold, with control char 'B' at start)
        REQUIRE(segments.size() == 2);

        // Segment 1: "A" (normal font, no control codes)
        CHECK(segments[0].length == 1);

        // Segment 2: ^B + "B\r" = 3 graphemes (control char displayed in bold)
        CHECK(segments[1].length == 3);
        CHECK(segments[1].hasControlCodes == true);
        CHECK(segments[1].controlCodeIndices.size() == 1);
        CHECK(segments[1].controlCodeIndices[0] == 0);  // ^B is at index 0 of segment 2
    }

    SUBCASE("SHOW_NONE mode - control codes create boundaries")
    {
        layout.SetShowControl(SHOW_NONE);

        // Insert: "A" + ^B + "B\r"
        doc.Insert("A");
        doc.BeginBold();
        doc.Insert("B\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 2 segments (control code creates boundary)
        REQUIRE(segments.size() == 2);

        CHECK(segments[0].length == 1);  // "A"
        CHECK(segments[1].length == 2);  // "B\r"
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Test suite for Step 4: BuildParagraphSegments() - Measurement
/// Tests verify position[] array, totalWidth, and font-aware measurement
///
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("Step 4: BuildParagraphSegments() - Basic measurement")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);

    SUBCASE("Single word has correct position[] array")
    {
        doc.Insert("Hi\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        REQUIRE(segments.size() == 1);

        // Check position array (base-0 coordinates, relative to segment start)
        REQUIRE(segments[0].position.size() == 3);  // H, i, \r

        // First grapheme should be at position 0 (segment start)
        CHECK(segments[0].position[0] == 0);

        // Second grapheme should be after first
        CHECK(segments[0].position[1] > 0);

        // Third grapheme should be after second
        CHECK(segments[0].position[2] > segments[0].position[1]);

        // Total width should be non-zero
        CHECK(segments[0].totalWidth > 0);
    }

    SUBCASE("totalWidth equals last position + last grapheme width")
    {
        doc.Insert("ABC\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        REQUIRE(segments.size() == 1);
        REQUIRE(segments[0].position.size() == 4);

        // totalWidth should equal currentX after all graphemes processed
        // Since we accumulate: position[i] stores X before grapheme i
        // totalWidth = X after last grapheme
        // Note: Hard return (\r) has zero width in Qt, so >= is correct
        CHECK(segments[0].totalWidth >= segments[0].position[3]);

        // Check that ABC (not \r) has measurable width
        CHECK(segments[0].position[3] > 0);
    }
}

TEST_CASE("Step 4: BuildParagraphSegments() - Font-aware measurement")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);

    SUBCASE("Bold text is wider than normal text")
    {
        // Insert: "Hi" + ^B + "Hi" + ^B + "\r"
        // First "Hi" normal, second "Hi" bold
        doc.Insert("Hi");
        doc.BeginBold();
        doc.Insert("Hi");
        doc.BeginBold();
        doc.Insert("\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        REQUIRE(segments.size() == 3);

        // Segment 0: "Hi" (normal)
        COORD_T normalWidth = segments[0].totalWidth;
        CHECK(normalWidth > 0);

        // Segment 1: "Hi" (bold)
        COORD_T boldWidth = segments[1].totalWidth;
        CHECK(boldWidth > 0);

        // Bold should typically be wider than normal (font-dependent)
        // Note: This may not always be true for all fonts, but for most it is
        CHECK(boldWidth >= normalWidth);  // At minimum, equal width
    }

    SUBCASE("Each segment has base-0 coordinates")
    {
        // Insert: "AB" + ^B + "CD" + ^B + "\r"
        doc.Insert("AB");
        doc.BeginBold();
        doc.Insert("CD");
        doc.BeginBold();
        doc.Insert("\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        REQUIRE(segments.size() == 3);

        // Each segment should start at position 0 (relative to segment start)
        CHECK(segments[0].position[0] == 0);
        CHECK(segments[1].position[0] == 0);
        CHECK(segments[2].position[0] == 0);

        // First two segments should have measured widths (text content)
        CHECK(segments[0].totalWidth > 0);
        CHECK(segments[1].totalWidth > 0);

        // Third segment is just \r which has zero width in Qt
        CHECK(segments[2].totalWidth >= 0);
    }
}

TEST_CASE("Step 4: BuildParagraphSegments() - Position array correctness" * doctest::may_fail())
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);

    SUBCASE("Positions are monotonically increasing")
    {
        doc.Insert("ABCDEF\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        REQUIRE(segments.size() == 1);

        // Check that positions increase
        for (size_t i = 1; i < segments[0].position.size(); ++i)
        {
            CHECK(segments[0].position[i] > segments[0].position[i-1]);
        }
    }

    SUBCASE("Characters have measurable widths")
    {
        // Note: Default font (Courier New) is monospace, so all chars equal width
        // This test verifies measurement is happening, not width differences
        doc.Insert("AB\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        REQUIRE(segments.size() == 1);
        REQUIRE(segments[0].position.size() == 3);

        // Width of 'A' (position[1] - position[0])
        COORD_T aWidth = segments[0].position[1] - segments[0].position[0];

        // Width of 'B' (position[2] - position[1])
        COORD_T bWidth = segments[0].position[2] - segments[0].position[1];

        // Both should have non-zero width
        CHECK(aWidth > 0);
        CHECK(bWidth > 0);

        // In monospace font (default), widths should be equal
        CHECK(aWidth == bWidth);
    }
}

TEST_CASE("BuildParagraphSegments - Font changes create new segments")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);

    SUBCASE("Font change in middle of text creates segment boundary")
    {
        // Insert text before font change
        doc.Insert("Before ");

        // Insert a font change
        sInternalFonts font;
        font.name = "Arial";
        font.fontname = "Arial";
        font.size = 14.0;
        doc.InsertFont(font);

        // Insert text after font change
        doc.Insert("After\r");

        // Build segments
        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 2 segments: one before font change, one after
        REQUIRE(segments.size() == 2);

        // First segment: "Before " (7 characters including space)
        CHECK(segments[0].startPosition == 0);
        CHECK(segments[0].length == 7);

        // Second segment: "After" + hard return (6 characters)
        // startPosition should be after "Before " and the MARKER_CHAR
        CHECK(segments[1].startPosition == 8);  // 7 chars + 1 MARKER_CHAR
        CHECK(segments[1].length == 6);

        // Fonts should be different
        CHECK(segments[0].font != segments[1].font);

        // Second segment should contain "Arial" in the font string
        CHECK(segments[1].font.find("Arial") != std::string::npos);
    }

    SUBCASE("Multiple font changes create multiple segments")
    {
        doc.Insert("Text1 ");

        sInternalFonts font1;
        font1.name = "Times New Roman";
        font1.fontname = "Times New Roman";
        font1.size = 12.0;
        doc.InsertFont(font1);

        doc.Insert("Text2 ");

        sInternalFonts font2;
        font2.name = "Courier New";
        font2.fontname = "Courier New";
        font2.size = 10.0;
        doc.InsertFont(font2);

        doc.Insert("Text3\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 3 segments
        REQUIRE(segments.size() == 3);

        // All three segments should have different fonts
        CHECK(segments[0].font != segments[1].font);
        CHECK(segments[1].font != segments[2].font);
        CHECK(segments[0].font != segments[2].font);

        // Verify font names appear in segment font strings
        CHECK(segments[1].font.find("Times New Roman") != std::string::npos);
        CHECK(segments[2].font.find("Courier") != std::string::npos);
    }

    SUBCASE("Font change at paragraph start")
    {
        // Font change at very beginning
        sInternalFonts font;
        font.name = "Arial";
        font.fontname = "Arial";
        font.size = 16.0;
        doc.InsertFont(font);

        doc.Insert("Text\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 1 segment (font change before any text)
        REQUIRE(segments.size() == 1);

        // Segment should use the new font
        CHECK(segments[0].font.find("Arial") != std::string::npos);
    }
}


//////////////////////////////////////////////////////////////////////////////
//
// Color propagation tests -- verify layout segments get correct sSeqRGBColor
//
//////////////////////////////////////////////////////////////////////////////


TEST_CASE("BuildParagraphSegments - Color creates segment boundary")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);

    SUBCASE("Color change splits into two segments")
    {
        // "Hello" + color(red) + "World\r"
        doc.Insert("Hello");
        sSeqRGBColor red;
        red.red = 255; red.green = 0; red.blue = 0; red.alpha = 255;
        doc.InsertColor(red);
        doc.Insert("World\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 2 segments: "Hello" (default color) + "World\r" (red)
        REQUIRE(segments.size() == 2);

        // First segment: default color
        CHECK(segments[0].length == 5);
        CHECK(segments[0].textcolor.IsDefault() == true);

        // Second segment: red
        CHECK(segments[1].length == 6);
        CHECK(segments[1].textcolor.red == 255);
        CHECK(segments[1].textcolor.green == 0);
        CHECK(segments[1].textcolor.blue == 0);
        CHECK(segments[1].textcolor.IsDefault() == false);
    }

    SUBCASE("Default sentinel in segment textcolor")
    {
        // "Hello" + color(red) + "Mid" + color(default) + "End\r"
        doc.Insert("Hello");
        sSeqRGBColor red;
        red.red = 255; red.green = 0; red.blue = 0; red.alpha = 255;
        doc.InsertColor(red);
        doc.Insert("Mid");
        sSeqRGBColor sentinel;
        sentinel.red = -1; sentinel.green = -1; sentinel.blue = -1; sentinel.alpha = -1;
        doc.InsertColor(sentinel);
        doc.Insert("End\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // Should have 3 segments: "Hello" (default), "Mid" (red), "End\r" (default again)
        REQUIRE(segments.size() == 3);

        CHECK(segments[0].textcolor.IsDefault() == true);

        CHECK(segments[1].textcolor.red == 255);
        CHECK(segments[1].textcolor.green == 0);
        CHECK(segments[1].textcolor.blue == 0);

        CHECK(segments[2].textcolor.IsDefault() == true);
    }

    SUBCASE("Full RGB fidelity in segments")
    {
        // Insert arbitrary RGB color -- verify it propagates exactly
        doc.Insert("A");
        sSeqRGBColor custom;
        custom.red = 123; custom.green = 45; custom.blue = 67; custom.alpha = 255;
        doc.InsertColor(custom);
        doc.Insert("B\r");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        REQUIRE(segments.size() == 2);

        CHECK(segments[1].textcolor.red == 123);
        CHECK(segments[1].textcolor.green == 45);
        CHECK(segments[1].textcolor.blue == 67);
        CHECK(segments[1].textcolor.alpha == 255);
    }
}


TEST_CASE("Layout color spans paragraph boundaries")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);

    // Build two paragraphs: first with red color, second inherits
    // "Hello" + color(red) + "World\r" + "Second\r"
    doc.Insert("Hello");
    sSeqRGBColor red;
    red.red = 255; red.green = 0; red.blue = 0; red.alpha = 255;
    doc.InsertColor(red);
    doc.Insert("World\r");
    doc.Insert("Second\r");

    // Layout the full document so paragraph end states are computed
    layout.LayoutDocument(&doc);

    // Build segments for paragraph 1 (second paragraph)
    std::vector<sSegmentLayout> seg1 = layout.BuildParagraphSegments(1);

    // The second paragraph should inherit the red color from paragraph 0's end state
    REQUIRE(seg1.size() >= 1);
    CHECK(seg1[0].textcolor.red == 255);
    CHECK(seg1[0].textcolor.green == 0);
    CHECK(seg1[0].textcolor.blue == 0);
    CHECK(seg1[0].textcolor.IsDefault() == false);
}


TEST_CASE("FontFromDescriptor resolves the generic Monospace family to a fixed-pitch font")
{
    ensureQApplication();
    // the offscreen platform has no system font database to resolve against
    if (QGuiApplication::platformName() == "offscreen")
    {
        MESSAGE("skipped on the offscreen platform");
        return;
    }

    QFont font = FontUtils::FontFromDescriptor("Monospace|12.0|0|0|0|0|0");
    CHECK(QFontInfo(font).fixedPitch());
#ifdef __APPLE__
    // macOS has no "Monospace" family: the system fixed-pitch family is used directly
    CHECK(font.family() == QFontDatabase::systemFont(QFontDatabase::FixedFont).family());
#else
    CHECK(font.family() == "Monospace");
#endif
    CHECK(font.pointSizeF() == doctest::Approx(12.0));
}

// Regression (macOS): installed families that macOS leaves out of its
// available-font list (Times and Courier on macOS 15) fell back to CoreText's
// character-fallback fonts (Times -> Times New Roman, Courier -> Menlo)
#ifdef __APPLE__
TEST_CASE("FontFromDescriptor uses installed families that macOS does not list")
{
    ensureQApplication();
    // the offscreen platform has no system font database to resolve against
    if (QGuiApplication::platformName() == "offscreen")
    {
        MESSAGE("skipped on the offscreen platform");
        return;
    }

    // Both ship with macOS (/System/Library/Fonts/Times.ttc, Courier.ttc)
    for (const char* family : { "Times", "Courier" })
    {
        std::string name = family;
        CAPTURE(name);
        QFontInfo regular(FontUtils::FontFromDescriptor(std::string(family) + "|12.0|0|0|0|0|0"));
        CHECK(regular.family() == family);

        QFontInfo bold(FontUtils::FontFromDescriptor(std::string(family) + "|12.0|1|0|0|0|0"));
        CHECK(bold.family() == family);
        CHECK(bold.bold());
    }

    // A family that is not installed still falls back
    QFontInfo missing(FontUtils::FontFromDescriptor("No Such Font Family|12.0|0|0|0|0|0"));
    CHECK(missing.family() != "No Such Font Family");
}
#endif


TEST_CASE("BuildParagraphSegments() - a raw byte shows in caret notation and is not a format code")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    // A0 ^B1 B2 \r3
    doc.Insert("A");
    doc.InsertRawByte(0x02);
    doc.Insert("B\r");

    for (eShowControl mode : { SHOW_ALL, SHOW_NONE })
    {
        CAPTURE(static_cast<int>(mode));
        layout.SetShowControl(mode);

        CHECK(layout.GetDisplayCharacter(1, "\x7F") == "^B");

        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);

        // one font for A and B, the byte is one visible grapheme with no badge
        REQUIRE(segments.size() == 1);
        CHECK(segments[0].length == 4);
        CHECK(segments[0].markers.empty());
        REQUIRE(segments[0].position.size() == 4);
        CHECK(segments[0].hasControlCodes == true);
        CHECK(std::find(segments[0].controlCodeIndices.begin(), segments[0].controlCodeIndices.end(), 1u)
              != segments[0].controlCodeIndices.end());
        CHECK(segments[0].position[2] - segments[0].position[1] ==
              doctest::Approx(layout.GetTextWidth("^B")).epsilon(0.001));
    }
}


TEST_CASE("BuildParagraphSegments() - a raw byte has no width in the print layout")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    // A0 ^B1 B2 \r3
    doc.Insert("A");
    doc.InsertRawByte(0x02);
    doc.Insert("B\r");

    auto byteWidth = [&](void)
    {
        std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);
        REQUIRE(segments.size() == 1);
        REQUIRE(segments[0].position.size() == 4);
        CHECK(segments[0].length == 4);
        return segments[0].position[2] - segments[0].position[1];
    };

    SUBCASE("screen: the width of the caret notation")
    {
        for (eShowControl mode : { SHOW_ALL, SHOW_NONE })
        {
            CAPTURE(static_cast<int>(mode));
            layout.SetShowControl(mode);
            layout.SetMarkersVisible(true);
            CHECK(byteWidth() == doctest::Approx(layout.GetTextWidth("^B")).epsilon(0.001));
        }
    }

    SUBCASE("print: no width")
    {
        layout.SetShowControl(SHOW_NONE);
        layout.SetMarkersVisible(false);
        CHECK(byteWidth() == doctest::Approx(0.0));
        layout.SetMarkersVisible(true);
    }
}


TEST_CASE("BuildHeaderFooterSegments() - a raw byte in a header is hidden on screen and in print")
{
    ensureQApplication();

    // .h1 a^Bb and the same header without the byte
    cDocument doc;
    doc.Insert(".h1 a");
    doc.InsertRawByte(0x02);
    doc.Insert("b\r");
    doc.Insert("text\r");

    cDocument plain;
    plain.Insert(".h1 ab\r");
    plain.Insert("text\r");

    auto headerWidth = [&](cDocument& source, bool markersVisible, std::vector<std::string>& graphemes)
    {
        cLayout layout;
        layout.SetDocument(&source);
        layout.SetShowControl(markersVisible ? SHOW_ALL : SHOW_NONE);
        layout.SetMarkersVisible(markersVisible);
        layout.LayoutDocument(&source);

        COORD_T width = 0;
        for (const auto& segment : layout.BuildHeaderFooterSegments(0, 4, 1, graphemes))
        {
            width += segment.totalWidth;
        }
        return width;
    };

    for (bool markersVisible : { true, false })
    {
        CAPTURE(markersVisible);
        std::vector<std::string> graphemes;
        std::vector<std::string> plainGraphemes;
        COORD_T width = headerWidth(doc, markersVisible, graphemes);
        COORD_T plainWidth = headerWidth(plain, markersVisible, plainGraphemes);

        CHECK(graphemes == plainGraphemes);
        CHECK(width == doctest::Approx(plainWidth).epsilon(0.001));
    }
}


namespace
{

sRawSequence KeptIndexItem(const std::string& body)
{
    sRawSequence sequence;
    sequence.type = 0x0E;
    sequence.body = body;
    return sequence;
}

// a paragraph number body: 3 level bytes, 8 level words, 31 format bytes
sRawSequence KeptParagraphNumber()
{
    sRawSequence sequence;
    sequence.type = 0x0D;
    sequence.body = std::string(3 + 16, '\0') + std::string("9.9.9.9.9.9.9.9") + std::string(16, '\0');
    sequence.body[2] = 1;
    return sequence;
}

// width of all segments, and whether any has a tag, marker or control code index
COORD_T SegmentsWidth(const std::vector<sSegmentLayout>& segments, bool& decorated)
{
    COORD_T width = 0;
    for (const auto& segment : segments)
    {
        width += segment.totalWidth;
        if (!segment.markers.empty() || !segment.controlCodeIndices.empty())
        {
            decorated = true;
        }
    }
    return width;
}

}   // anonymous namespace


TEST_CASE("GetDisplayCharacter() - a kept index item shows <Index> and a paragraph number <Para#> as bold shows B")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    // A0 <0Eh>1 B2 <0Dh>3 C4 ^B5 D6 \r7
    doc.Insert("A");
    doc.InsertRawSequence(KeptIndexItem("Alpha\\, Beta"));
    doc.Insert("B");
    doc.InsertRawSequence(KeptParagraphNumber());
    doc.Insert("C");
    doc.Insert(std::string(1, static_cast<char>(STYLE_BOLD)));
    doc.Insert("D\r");

    for (eShowControl mode : { SHOW_ALL, SHOW_DOT, SHOW_NONE })
    {
        CAPTURE(static_cast<int>(mode));
        layout.SetShowControl(mode);
        CHECK(layout.GetDisplayCharacter(5, "\x7F") == "B");
        CHECK(layout.GetDisplayCharacter(1, "\x7F") == "<Index>");
        CHECK(layout.GetDisplayCharacter(3, "\x7F") == "<Para#>");
    }
}


TEST_CASE("BuildHeaderFooterSegments() - a kept sequence in a header is hidden on screen and in print")
{
    ensureQApplication();

    cDocument doc;
    doc.Insert(".h1 a");
    doc.InsertRawSequence(KeptIndexItem("Alpha"));
    doc.Insert("b\r");
    doc.Insert("text\r");

    cDocument plain;
    plain.Insert(".h1 ab\r");
    plain.Insert("text\r");

    auto headerWidth = [&](cDocument& source, bool markersVisible, std::vector<std::string>& graphemes)
    {
        cLayout layout;
        layout.SetDocument(&source);
        layout.SetShowControl(markersVisible ? SHOW_ALL : SHOW_NONE);
        layout.SetMarkersVisible(markersVisible);
        layout.LayoutDocument(&source);

        COORD_T width = 0;
        for (const auto& segment : layout.BuildHeaderFooterSegments(0, 4, 1, graphemes))
        {
            width += segment.totalWidth;
        }
        return width;
    };

    for (bool markersVisible : { true, false })
    {
        CAPTURE(markersVisible);
        std::vector<std::string> graphemes;
        std::vector<std::string> plainGraphemes;
        COORD_T width = headerWidth(doc, markersVisible, graphemes);
        COORD_T plainWidth = headerWidth(plain, markersVisible, plainGraphemes);

        CHECK(graphemes == plainGraphemes);
        CHECK(width == doctest::Approx(plainWidth).epsilon(0.001));
    }
}


TEST_CASE("Layout - a kept sequence in a .tc line keeps the dot command and shows its tag as bold does")
{
    ensureQApplication();

    cDocument doc;
    doc.Insert(".tc Chapter ");
    doc.InsertRawSequence(KeptIndexItem("Alpha"));
    doc.Insert("One\rBody\r");

    cDocument bold;
    bold.Insert(".tc Chapter ");
    bold.Insert(std::string(1, static_cast<char>(STYLE_BOLD)));
    bold.Insert("One\rBody\r");

    cDocument plain;
    plain.Insert(".tc Chapter One\rBody\r");

    // width of the dot line, whether it is a command, and the text of its control codes
    auto dotLine = [](cDocument& source, eShowControl mode, bool& isCommand, std::string& codes)
    {
        cLayout layout;
        layout.SetDocument(&source);
        layout.SetShowControl(mode);
        layout.LayoutDocument(&source);
        isCommand = layout.ParagraphIsCommand(0);
        const sParagraphLayout* para = layout.GetParagraphLayout(0);
        REQUIRE(para != nullptr);
        REQUIRE(para->lines.size() == 1);
        std::vector<sSegmentLayout> segments(para->lines[0].segments.begin(), para->lines[0].segments.end());
        codes.clear();
        for (const auto& segment : segments)
        {
            for (size_t index : segment.controlCodeIndices)
            {
                POSITION_T pos = segment.startPosition + static_cast<POSITION_T>(index);
                codes += layout.GetDisplayCharacter(pos, source.GetCharNoAdvance(pos));
            }
        }
        bool decorated = false;
        return SegmentsWidth(segments, decorated);
    };

    for (eShowControl mode : { SHOW_ALL, SHOW_DOT })
    {
        CAPTURE(static_cast<int>(mode));
        bool isCommand = false;
        bool boldIsCommand = false;
        bool plainIsCommand = false;
        std::string codes;
        std::string boldCodes;
        std::string plainCodes;
        COORD_T width = dotLine(doc, mode, isCommand, codes);
        COORD_T boldWidth = dotLine(bold, mode, boldIsCommand, boldCodes);
        COORD_T plainWidth = dotLine(plain, mode, plainIsCommand, plainCodes);

        CHECK(isCommand);
        CHECK(boldIsCommand);
        CHECK(plainIsCommand);
        CHECK(plainCodes.empty());
        CHECK((width > plainWidth) == (boldWidth > plainWidth));
        CHECK(codes.empty() == boldCodes.empty());
        if (!boldCodes.empty())
        {
            CHECK(boldCodes == "B");
            CHECK(codes == "<Index>");
        }
    }
}


TEST_CASE("GetDisplayCharacter() - caret notation for every raw byte")
{
    ensureQApplication();

    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    const struct { unsigned char byte; const char* shown; } cases[] =
    {
        { 0x01, "^A" }, { 0x02, "^B" }, { 0x08, "^H" }, { 0x0B, "^K" }, { 0x0C, "^L" },
        { 0x13, "^S" }, { 0x1B, "^[" }, { 0x1C, "^\\" }, { 0x1F, "^_" }, { 0x7F, "^?" },
    };

    for (const auto& c : cases)
    {
        CAPTURE(static_cast<int>(c.byte));
        doc.Clear();
        doc.InsertRawByte(c.byte);
        CHECK(layout.GetDisplayCharacter(0, "\x7F") == c.shown);
    }
}


TEST_CASE("BuildParagraphSegments() - an index mark shows K with ^OD on, nothing with it off, no width in print")
{
    ensureQApplication();

    // A0 ^K1 w2 o3 r4 d5 ^K6 B7 \r8, and the same line without the marks
    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);
    doc.Insert("A");
    doc.BeginIndex();
    doc.Insert("word");
    doc.BeginIndex();
    doc.Insert("B\r");

    cDocument plain;
    cLayout plainLayout;
    plainLayout.SetDocument(&plain);
    plain.Insert("AwordB\r");

    auto tags = [](const std::vector<sSegmentLayout>& segments, size_t& controlCodes)
    {
        std::vector<std::string> texts;
        controlCodes = 0;
        for (const auto& segment : segments)
        {
            controlCodes += segment.controlCodeIndices.size();
            for (const auto& decoration : segment.markers)
            {
                if (decoration.kind == DECORATION_TAG)
                {
                    texts.push_back(decoration.text);
                }
            }
        }
        return texts;
    };

    for (eShowControl mode : { SHOW_ALL, SHOW_DOT, SHOW_NONE })
    {
        for (bool markersVisible : { true, false })
        {
            CAPTURE(static_cast<int>(mode));
            CAPTURE(markersVisible);
            layout.SetShowControl(mode);
            layout.SetMarkersVisible(markersVisible);
            plainLayout.SetShowControl(mode);
            plainLayout.SetMarkersVisible(markersVisible);

            CHECK(layout.GetDisplayCharacter(1, "\x7F") == "K");

            std::vector<sSegmentLayout> segments = layout.BuildParagraphSegments(0);
            size_t controlCodes = 0;
            std::vector<std::string> shown = tags(segments, controlCodes);
            if (mode == SHOW_ALL)
            {
                CHECK(shown == std::vector<std::string>{ "K", "K" });
                CHECK(controlCodes == 2);
            }
            else
            {
                CHECK(shown.empty());
                CHECK(controlCodes == 0);
            }

            bool decorated = false;
            bool plainDecorated = false;
            COORD_T width = SegmentsWidth(segments, decorated);
            COORD_T plainWidth = SegmentsWidth(plainLayout.BuildParagraphSegments(0), plainDecorated);
            CHECK(width == doctest::Approx(plainWidth).epsilon(0.001));
        }
    }
    layout.SetMarkersVisible(true);
}


TEST_CASE("Layout - two tabs in a row in a .tb table skip a stop and keep the row on one line")
{
    ensureQApplication();

    sWSTab tab;
    tab.type = TAB_TAB;
    tab.tabsize = 0;
    tab.abstabsize = 0;
    tab.size = 0;

    sInternalFonts font;
    font.fontname = "Courier New";
    font.size = 18.0;
    font.haveWSFont = false;
    font.name = "Courier New";

    cDocument doc;
    doc.Insert(".pr or=l\r.tb 1.35i 4.8i 6.15i\r");
    doc.InsertFont(font);
    doc.Insert("CURSOR");
    doc.InsertTab(tab);
    doc.InsertTab(tab);
    POSITION_T deletePos = doc.GetPosition();
    doc.Insert("DELETE\r");

    cLayout layout;
    layout.SetDocument(&doc);
    layout.SetShowControl(SHOW_NONE);
    layout.SetActiveParagraph(-1);
    layout.SetMarkersVisible(false);
    layout.SetPrintLayout(true);
    layout.LayoutDocument(&doc);

    PARAGRAPH_T paraNum = doc.GetParagraphFromPosition(deletePos);
    const sParagraphLayout* para = layout.GetParagraphLayout(paraNum);
    REQUIRE(para != nullptr);
    CHECK(para->lines.size() == 1);

    // DELETE starts at the 4.8i stop, 4.8 inches right of CURSOR
    COORD_T deleteX = layout.FindCoordInLine(deletePos, layout.GetLineFromPosition(deletePos));
    COORD_T lineStartX = layout.FindCoordInLine(deletePos - 8, layout.GetLineFromPosition(deletePos - 8));
    CHECK(deleteX - lineStartX == doctest::Approx(4.8 * TWIPSPERINCH).epsilon(0.001));

    layout.SetMarkersVisible(true);
    layout.SetPrintLayout(false);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// After an edit, the lines of paragraphs not laid out again still report
/// their current document positions.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("Layout: positions of lines below an edit are current")
{
    ensureQApplication();
    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    doc.Insert("A\rB\rC\rD\r");
    layout.LayoutDocument(&doc);
    doc.SetPosition(1);
    doc.Insert("xyz");
    layout.LayoutParagraph(0);

    const sLineLayout& line = layout.GetParagraphLayout(3)->lines.front();
    POSITION_T start = 0;
    POSITION_T end = 0;
    doc.GetParagraphStartandEnd(3, start, end);
    CHECK(layout.GetLineStartDocumentPosition(line.rawLineNumber) == start);
    CHECK(layout.FindPositionInLine(line.pagex, line.rawLineNumber) == start);
    CHECK(layout.FindCoordInLine(start + 1, line.rawLineNumber) > line.pagex);
    CHECK(layout.FindLayoutCoordInLine(start + 1, line.rawLineNumber) > line.pagex);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// A paragraph is not reported as unchanged while the layout still has an
/// entry per old paragraph.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("Layout: a paragraph inserted above identical blank ones is not unchanged")
{
    ensureQApplication();
    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    doc.Insert("A\r\r\rB\r");
    layout.LayoutDocument(&doc);
    doc.SetPosition(0);
    doc.Insert("\r");
    layout.LayoutParagraph(0);
    layout.LayoutParagraph(1);
    CHECK(layout.LayoutParagraph(2) == false);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// The page break of a .cp stays when the paragraph after it is laid out again.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("Layout: a .cp page break stays when the next paragraph is laid out again")
{
    ensureQApplication();
    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    doc.Insert("first\r.cp 100\rsecond\r");
    layout.LayoutDocument(&doc);
    REQUIRE(layout.GetParagraphLayout(2)->lines.front().pagenumber == 2);
    layout.LayoutParagraph(2);
    CHECK(layout.GetParagraphLayout(2)->lines.front().pagenumber == 2);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// A .pn edited into text, or deleted, takes its page number with it; laying
/// a .pn out again does not hide a later one.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("Layout: a .pn edited into text or deleted leaves no page number")
{
    ensureQApplication();
    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    doc.Insert(".pn 5\rText\r.pa\r.pn 20\rMore\r");
    layout.LayoutDocument(&doc);
    REQUIRE(layout.FormatPageNumber(1, PAGE_NUM_ARABIC) == "5");
    REQUIRE(layout.FormatPageNumber(2, PAGE_NUM_ARABIC) == "20");

    SUBCASE("laid out again")
    {
        layout.LayoutParagraph(0);
        CHECK(layout.FormatPageNumber(2, PAGE_NUM_ARABIC) == "20");
    }

    SUBCASE("edited into text")
    {
        doc.Delete(0, 1);
        layout.LayoutParagraph(0);
        CHECK(layout.FormatPageNumber(1, PAGE_NUM_ARABIC) == "1");
    }

    SUBCASE("the second of two on a page edited into text")
    {
        doc.SetPosition(6);
        doc.Insert(".pn 7\r");
        layout.LayoutDocument(&doc);
        REQUIRE(layout.FormatPageNumber(1, PAGE_NUM_ARABIC) == "7");
        doc.Delete(6, 1);
        layout.LayoutParagraph(1);
        CHECK(layout.FormatPageNumber(1, PAGE_NUM_ARABIC) == "5");
    }

    SUBCASE("deleted")
    {
        doc.Delete(0, 6);
        for (PARAGRAPH_T para = 0; para < doc.GetNumberofParagraphs(); ++para)
        {
            layout.LayoutParagraph(para);
        }
        CHECK(layout.FormatPageNumber(1, PAGE_NUM_ARABIC) == "1");
        CHECK(layout.FormatPageNumber(2, PAGE_NUM_ARABIC) == "20");
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// .pa marks its own paragraph, and the mark goes when it is edited into
/// another command.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("Layout: .pa marks its own paragraph")
{
    ensureQApplication();
    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    doc.Insert(".pa\rText\rMore\r");
    layout.LayoutDocument(&doc);
    layout.LayoutParagraph(0);
    CHECK(layout.GetParagraphLayout(0)->pageBreak == true);
    CHECK(layout.GetParagraphLayout(2)->pageBreak == false);

    doc.Delete(1, 2);
    doc.SetPosition(1);
    doc.Insert("pl 66");
    layout.LayoutParagraph(0);
    CHECK(layout.GetParagraphLayout(0)->pageBreak == false);

    doc.Delete(0, doc.GetTextSize());
    doc.Insert(".pa\rText\r");
    layout.LayoutDocument(&doc);
    doc.Delete(0, 1);
    layout.LayoutParagraph(0);
    CHECK(layout.GetParagraphLayout(0)->pageBreak == false);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// A first line whose .pm is right of .rm still wraps.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("Layout: a paragraph margin right of the right margin still wraps")
{
    ensureQApplication();
    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    doc.Insert(".rm 2i\r.pm 3i\rone two three four five six seven eight nine ten eleven twelve thirteen\r");
    layout.LayoutDocument(&doc);
    CHECK(layout.GetParagraphLayout(2)->lines.size() > 1);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// A line that is dropped (a tab past the last stop at the start of a
/// paragraph) leaves no gap in the line numbers.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("Layout: line numbers have no gap when an empty line is dropped")
{
    ensureQApplication();
    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    layout.SetShowControl(SHOW_NONE);
    doc.Insert(".rm 2i\r.pm 3i\r");
    sWSTab tab = {};
    tab.type = TAB_TAB;
    doc.InsertTab(tab);
    doc.Insert("word\rnext\r");
    layout.LayoutDocument(&doc);

    LINE_T expected = 0;
    for (PARAGRAPH_T para = 0; para < doc.GetNumberofParagraphs(); ++para)
    {
        for (const sLineLayout& line : layout.GetParagraphLayout(para)->lines)
        {
            CHECK(line.rawLineNumber == expected);
            expected++;
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Laying a paragraph out again does not list its lines in the box again.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("Layout: the line list of a box does not grow when a paragraph is laid out again")
{
    ensureQApplication();
    cDocument doc;
    cLayout layout;
    layout.SetDocument(&doc);

    doc.Insert("First\r..comment\rThird\r");
    layout.LayoutDocument(&doc);
    const sBoxes* box = layout.GetBoxByIndex(0);
    REQUIRE(box != nullptr);
    std::vector<LINE_T> before = box->containedLines;
    for (int loop = 0; loop < 5; loop++)
    {
        layout.LayoutParagraph(1);
        layout.LayoutParagraph(2);
    }
    CHECK(layout.GetBoxByIndex(0)->containedLines == before);
}
