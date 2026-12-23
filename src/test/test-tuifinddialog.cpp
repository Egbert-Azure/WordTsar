//////////////////////////////////////////////////////////////////////////////
//
// WordTsar - Wordstar clone for modern systems http://wordtsar.ca
// Copyright (C) 2026 Egbert H. Schroeer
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

#include "doctest.h"

#include "src/core/utils/config.h"
#include "src/tui/dialogs/dialoghost.h"
#include "src/tui/dialogs/dialogs.h"
#include "src/tui/editor/editorctrl.h"
#include "src/tui/wordstartui/src/dialog.h"
#include "src/tui/wordstartui/src/dropdown.h"
#include "src/tui/wordstartui/src/listbox.h"
#include "src/tui/wordstartui/src/scrolltextview.h"
#include "src/tui/wordstartui/src/textfield.h"
#include "src/tui/wordstartui/src/glyphs.h"
#include "src/tui/wordstartui/src/screen.h"
#include "src/tui/wordstartui/src/terminaldriver.h"
#include "src/tui/wordstartui/src/theme.h"
#include "src/tui/wordstartui/src/tuidefs.h"
#include "src/tui/wordstartui/src/utf8helper.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <unistd.h>


namespace
{

const int SCREEN_ROWS = 40;
const int SCREEN_COLS = 120;

/////////////////////////////////////////////////////////////////////////////
///
/// @brief Terminal driver that stores presented cells in a grid.
///
/////////////////////////////////////////////////////////////////////////////
class cGridDriver : public wordstartui::cTerminalDriver
{
public:
    explicit cGridDriver(int rows = SCREEN_ROWS, int cols = SCREEN_COLS)
        : mRows(rows),
          mCols(cols),
          mCells(static_cast<size_t>(rows), std::vector<std::string>(static_cast<size_t>(cols), " ")),
          mWidths(static_cast<size_t>(rows), std::vector<int>(static_cast<size_t>(cols), 1)),
          mTails(static_cast<size_t>(rows), std::vector<bool>(static_cast<size_t>(cols), false))
    {
    }

    bool Open(void) override { return true; }
    void Close(void) override {}

    wordstartui::sTerminalSize GetSize(void) const override
    {
        wordstartui::sTerminalSize size;
        size.rows = mRows;
        size.cols = mCols;
        return size;
    }

    wordstartui::sTerminalCapabilities GetCapabilities(void) const override
    {
        wordstartui::sTerminalCapabilities caps{};
        return caps;
    }

    bool ReadEvent(wordstartui::sInputEvent& event, int timeoutMs) override
    {
        (void)event;
        (void)timeoutMs;
        return false;
    }

    void Present(const std::vector<wordstartui::sCellRun>& runs) override
    {
        for (const wordstartui::sCellRun& run : runs)
        {
            for (size_t index = 0; index < run.cells.size(); ++index)
            {
                int col = run.col + static_cast<int>(index);
                if ((run.row >= 0) && (run.row < mRows) && (col >= 0) && (col < mCols))
                {
                    mCells[static_cast<size_t>(run.row)][static_cast<size_t>(col)] = run.cells[index].textUtf8;
                    mWidths[static_cast<size_t>(run.row)][static_cast<size_t>(col)] = run.cells[index].width;
                    mTails[static_cast<size_t>(run.row)][static_cast<size_t>(col)] = run.cells[index].wideTail;
                }
                else
                {
                    ++mOutside;
                }
            }
        }
    }

    void SetCursor(int row, int col, bool visible) override
    {
        (void)row;
        (void)col;
        (void)visible;
    }

    void Flush(void) override {}

    int mRows;
    int mCols;
    std::vector<std::vector<std::string>> mCells;
    std::vector<std::vector<int>> mWidths;
    std::vector<std::vector<bool>> mTails;
    int mOutside = 0;                                   // cells presented outside the grid
};

/////////////////////////////////////////////////////////////////////////////
///
/// @brief Dialog host that renders the modal dialog once and cancels it.
///
/////////////////////////////////////////////////////////////////////////////
class cRenderHost : public iWSDialogHost
{
public:
    explicit cRenderHost(int rows = SCREEN_ROWS, int cols = SCREEN_COLS)
        : mDriver(rows, cols)
    {
    }

    void HostRunModal(wordstartui::cDialog& dialog) override
    {
        wordstartui::cScreen screen;
        screen.Resize(mDriver.mRows, mDriver.mCols);
        dialog.Draw(screen, mTheme);
        screen.Present(mDriver);
        dialog.SetResult(wordstartui::DIALOG_RESULT_CANCEL);
    }

    void HostRunModalRaw(
        const std::function<void(wordstartui::cScreen&, const wordstartui::cTheme&)>& draw,
        const std::function<bool(const wordstartui::sInputEvent&)>& handle) override
    {
        (void)handle;
        wordstartui::cScreen screen;
        screen.Resize(mDriver.mRows, mDriver.mCols);
        draw(screen, mTheme);
        screen.Present(mDriver);
    }

    const wordstartui::cTheme& HostTheme(void) override
    {
        return mTheme;
    }

    wordstartui::sTerminalSize HostScreenSize(void) override
    {
        return mDriver.GetSize();
    }

    wordstartui::sTerminalCapabilities HostCapabilities(void) override
    {
        return mDriver.GetCapabilities();
    }

    void HostShowLoadProgress(const std::string& message, int percent) override
    {
        (void)message;
        (void)percent;
    }

    void HostHideLoadProgress(void) override
    {
    }

    // The rendered screen, one string per row
    std::vector<std::string> Rows(void) const
    {
        std::vector<std::string> rows;
        for (const std::vector<std::string>& cells : mDriver.mCells)
        {
            std::string row;
            for (const std::string& cell : cells)
            {
                row += cell;
            }
            rows.push_back(row);
        }
        return rows;
    }

    // True when the text appears on any row with the tail cells of wide characters left out
    bool ShowsText(const std::string& text) const
    {
        for (size_t row = 0; row < mDriver.mCells.size(); ++row)
        {
            std::string line;
            for (size_t col = 0; col < mDriver.mCells[row].size(); ++col)
            {
                if (mDriver.mTails[row][col] == false)
                {
                    line += mDriver.mCells[row][col];
                }
            }
            if (line.find(text) != std::string::npos)
            {
                return true;
            }
        }
        return false;
    }

    // True when every presented cell is valid UTF-8 and none is "?"
    bool AllCellsValid(void) const;

    // True when the text appears on any row
    bool Shows(const std::string& text) const
    {
        for (const std::string& row : Rows())
        {
            if (row.find(text) != std::string::npos)
            {
                return true;
            }
        }
        return false;
    }

    // True when no presented cell holds a C0 control byte or DEL
    bool NoControlBytes(void) const
    {
        for (const std::vector<std::string>& cells : mDriver.mCells)
        {
            for (const std::string& cell : cells)
            {
                for (char byte : cell)
                {
                    unsigned char value = static_cast<unsigned char>(byte);
                    if ((value < 0x20U) || (value == 0x7FU))
                    {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    // True when every row between the top and bottom border keeps its right border
    bool RightBorderIntact(void) const
    {
        int top = -1;
        int bottom = -1;
        int right = -1;
        for (int row = 0; row < mDriver.mRows; ++row)
        {
            for (int col = 0; col < mDriver.mCols; ++col)
            {
                const std::string& cell = mDriver.mCells[static_cast<size_t>(row)][static_cast<size_t>(col)];
                if (cell == "┐")
                {
                    top = row;
                    right = col;
                }
                if (cell == "┘")
                {
                    bottom = row;
                }
            }
        }
        if ((top < 0) || (bottom <= top))
        {
            return false;
        }
        for (int row = top + 1; row < bottom; ++row)
        {
            if (mDriver.mCells[static_cast<size_t>(row)][static_cast<size_t>(right)] != "│")
            {
                return false;
            }
        }
        return true;
    }

    // The cell at a screen position
    const std::string& Cell(int row, int col) const
    {
        return mDriver.mCells[static_cast<size_t>(row)][static_cast<size_t>(col)];
    }

    // Number of cells presented outside the grid
    int OutsideWrites(void) const
    {
        return mDriver.mOutside;
    }

    // Screen positions of the box corner glyphs
    std::vector<std::pair<int, int>> Corners(void) const
    {
        std::vector<std::pair<int, int>> corners;
        for (int row = 0; row < mDriver.mRows; ++row)
        {
            for (int col = 0; col < mDriver.mCols; ++col)
            {
                const std::string& cell = Cell(row, col);
                if ((cell == "┌") || (cell == "┐") || (cell == "└") || (cell == "┘"))
                {
                    corners.emplace_back(row, col);
                }
            }
        }
        return corners;
    }

private:
    cGridDriver mDriver;
    wordstartui::cTheme mTheme;
};

}


TEST_CASE("TUI Find dialog - WordStar 7 wording")
{
    cRenderHost host;
    wsdialogs::sFindOptions initial;
    wsdialogs::FindDialog(&host, initial);

    CHECK(host.Shows(" Find "));
    CHECK(host.Shows("Find:"));
    CHECK(host.Shows(" OK "));
    CHECK(host.Shows(" Cancel "));
    CHECK(host.Shows("For Next Occurrence"));
    CHECK(host.Shows("Entire File/Global"));
    CHECK(host.Shows("Whole Words"));
    CHECK(host.Shows("Ignore Case (U)"));
    CHECK(host.Shows("Backward"));
    CHECK(host.Shows("Use ? Wildcard Character"));
    CHECK(host.RightBorderIntact());
}


TEST_CASE("TUI Find and Replace dialog - WordStar 7 wording")
{
    cRenderHost host;
    wsdialogs::sReplaceOptions initial;
    wsdialogs::ReplaceDialog(&host, initial);

    CHECK(host.Shows(" Find and Replace "));
    CHECK(host.Shows("Find:"));
    CHECK(host.Shows("Replace:"));
    CHECK(host.Shows(" OK "));
    CHECK(host.Shows(" Cancel "));
    CHECK(host.Shows("For Next Occurrence"));
    CHECK(host.Shows("Entire File/Global"));
    CHECK(host.Shows("Rest of File"));
    CHECK(host.Shows("Don't Ask"));
    CHECK(host.Shows("Whole Words"));
    CHECK(host.Shows("Ignore Case (U)"));
    CHECK(host.Shows("Maintain Case"));
    CHECK(host.Shows("Backward"));
    CHECK(host.Shows("Use ? Wildcard Character"));
    CHECK(host.RightBorderIntact());
}


namespace
{

/////////////////////////////////////////////////////////////////////////////
///
/// @brief Dialog host that renders the modal dialog, feeds it events and
/// renders it again.
///
/////////////////////////////////////////////////////////////////////////////
class cEventHost : public cRenderHost
{
public:
    std::vector<wordstartui::sInputEvent> mEvents;

    void HostRunModal(wordstartui::cDialog& dialog) override
    {
        for (const wordstartui::sInputEvent& event : mEvents)
        {
            dialog.HandleEvent(event);
        }
        cRenderHost::HostRunModal(dialog);
        if (mEvents.empty() == false)
        {
            dialog.SetResult(wordstartui::DIALOG_RESULT_OK);
        }
    }

    void Type(const std::string& text)
    {
        for (char ch : text)
        {
            wordstartui::sInputEvent event{};
            event.type = wordstartui::INPUT_TYPE_TEXT;
            event.textUtf8 = std::string(1, ch);
            event.codepoint = static_cast<char32_t>(ch);
            mEvents.push_back(event);
        }
    }

    void Tab(void)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_SPECIAL;
        event.special = wordstartui::SPECIAL_KEY_TAB;
        mEvents.push_back(event);
    }
};

}


TEST_CASE("TUI Write Block dialog - file name and Copy in ASCII Format box")
{
    const std::string unticked = std::string(wordstartui::GLYPH_CHECK_OFF) + " Copy in ASCII Format";
    const std::string ticked = std::string(wordstartui::GLYPH_CHECK_ON) + " Copy in ASCII Format";

    SUBCASE("the dialog shows the file field and the box unticked")
    {
        cRenderHost host;
        std::string filename;
        bool ascii = false;
        CHECK_FALSE(wsdialogs::WriteBlockDialog(&host, filename, ascii, false));

        CHECK(host.Shows(" Write Block "));
        CHECK(host.Shows("File:"));
        CHECK(host.Shows(unticked));
        CHECK(host.Shows(" OK "));
        CHECK(host.Shows(" Cancel "));
        CHECK(host.RightBorderIntact());
    }

    SUBCASE("a locked box shows ticked")
    {
        cRenderHost host;
        std::string filename;
        bool ascii = true;
        wsdialogs::WriteBlockDialog(&host, filename, ascii, true);
        CHECK(host.Shows(ticked));
    }

    SUBCASE("OK returns the file name and the box state")
    {
        cEventHost host;
        host.Type("out.txt");
        host.Tab();
        host.Type(" ");
        std::string filename;
        bool ascii = false;
        REQUIRE(wsdialogs::WriteBlockDialog(&host, filename, ascii, false));
        CHECK(filename == "out.txt");
        CHECK(ascii == true);
        CHECK(host.Shows(ticked));
    }

    SUBCASE("a locked box cannot be unticked")
    {
        cEventHost host;
        host.Type("out.txt");
        host.Tab();
        host.Type(" ");
        std::string filename;
        bool ascii = true;
        REQUIRE(wsdialogs::WriteBlockDialog(&host, filename, ascii, true));
        CHECK(filename == "out.txt");
        CHECK(ascii == true);
        CHECK(host.Shows(ticked));
    }

    SUBCASE("cancel returns false")
    {
        cRenderHost host;
        std::string filename = "x";
        bool ascii = false;
        CHECK_FALSE(wsdialogs::WriteBlockDialog(&host, filename, ascii, false));
    }
}


TEST_CASE("TUI Save File dialog - a control character in a file name reaches no screen cell")
{
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                ("wstest-savefile-" + std::to_string(getpid()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "alpha.ws").put('x');
    std::ofstream(dir / "Icon\r").put('x');
    std::ofstream(dir / "zulu.ws").put('x');

    cRenderHost host;
    std::string result;
    wsdialogs::FileBrowser(&host, "Save File", true, dir.string(), result);

    CHECK(host.Shows("alpha.ws"));
    CHECK(host.Shows("zulu.ws"));
    CHECK(host.Shows("Icon?"));
    CHECK(host.NoControlBytes());
    CHECK(host.RightBorderIntact());

    std::filesystem::remove_all(dir);
}


TEST_CASE("TUI Open and Save File dialogs - the box covers the whole screen")
{
    const int sizes[][2] = { { SCREEN_ROWS, SCREEN_COLS }, { 25, 80 } };
    for (const auto& size : sizes)
    {
        for (bool saveMode : { false, true })
        {
            CAPTURE(size[0]);
            CAPTURE(size[1]);
            CAPTURE(saveMode);
            cRenderHost host(size[0], size[1]);
            std::string result;
            wsdialogs::FileBrowser(&host, saveMode ? "Save File" : "Open File", saveMode,
                                   std::filesystem::temp_directory_path().string(), result);

            CHECK(host.Cell(0, 0) == "┌");
            CHECK(host.Cell(0, size[1] - 1) == "┐");
            CHECK(host.Cell(size[0] - 1, 0) == "└");
            CHECK(host.Cell(size[0] - 1, size[1] - 1) == "┘");
            CHECK(host.RightBorderIntact());
        }
    }
}


namespace
{

// True when a cell holds a C0 control, DEL or a C1 control (UTF-8 C2 80..C2 9F)
bool CellHasControl(const std::string& cell)
{
    for (size_t index = 0; index < cell.size(); ++index)
    {
        unsigned char value = static_cast<unsigned char>(cell[index]);
        if ((value < 0x20U) || (value == 0x7FU))
        {
            return true;
        }
        if ((value == 0xC2U) && ((index + 1) < cell.size()))
        {
            unsigned char next = static_cast<unsigned char>(cell[index + 1]);
            if ((next >= 0x80U) && (next <= 0x9FU))
            {
                return true;
            }
        }
    }
    return false;
}

// Render one text run at row 0, column 0 and return the presented row
std::vector<std::string> PresentText(const std::string& text)
{
    cGridDriver driver;
    wordstartui::cScreen screen;
    screen.Resize(SCREEN_ROWS, SCREEN_COLS);
    wordstartui::sStyle style{};
    screen.PutText(0, 0, text, style);
    screen.Present(driver);
    return driver.mCells[0];
}

}


TEST_CASE("TUI screen - a C1 control character reaches no screen cell")
{
    // "A" CSI "B": U+009B is CSI for UTF-8 terminals
    std::vector<std::string> cells = PresentText("A\xC2\x9B" "B");

    CHECK(cells[0] == "A");
    CHECK(cells[1] == "?");
    CHECK(cells[2] == "B");
    for (const std::string& cell : cells)
    {
        CHECK(CellHasControl(cell) == false);
    }
}


TEST_CASE("TUI screen - a control character after a ZWJ reaches no screen cell")
{
    // One grapheme "A" ZWJ CR: the control is not the first codepoint
    cGridDriver driver;
    wordstartui::cScreen screen;
    screen.Resize(SCREEN_ROWS, SCREEN_COLS);
    wordstartui::sStyle style{};
    screen.PutCell(0, 0, "A\xE2\x80\x8D\r", style);
    screen.PutCell(0, 1, "B", style);
    screen.Present(driver);
    const std::vector<std::string>& cells = driver.mCells[0];

    CHECK(cells[0] == "?");
    CHECK(cells[1] == "B");
    for (const std::string& cell : cells)
    {
        CHECK(CellHasControl(cell) == false);
    }
}


namespace
{

// True when the text is well-formed UTF-8 (no overlongs, surrogates or values above U+10FFFF)
bool IsValidUtf8(const std::string& text)
{
    size_t index = 0;
    while (index < text.size())
    {
        unsigned char lead = static_cast<unsigned char>(text[index]);
        size_t count = 0;
        char32_t value = 0;
        if (lead < 0x80U)
        {
            ++index;
            continue;
        }
        else if ((lead >= 0xC2U) && (lead <= 0xDFU))
        {
            count = 2;
            value = lead & 0x1FU;
        }
        else if ((lead & 0xF0U) == 0xE0U)
        {
            count = 3;
            value = lead & 0x0FU;
        }
        else if ((lead >= 0xF0U) && (lead <= 0xF4U))
        {
            count = 4;
            value = lead & 0x07U;
        }
        else
        {
            return false;
        }
        if ((index + count) > text.size())
        {
            return false;
        }
        for (size_t i = 1; i < count; ++i)
        {
            unsigned char next = static_cast<unsigned char>(text[index + i]);
            if ((next & 0xC0U) != 0x80U)
            {
                return false;
            }
            value = (value << 6U) | (next & 0x3FU);
        }
        if (((count == 3) && (value < 0x800U)) || ((count == 4) && (value < 0x10000U)) ||
            ((value >= 0xD800U) && (value <= 0xDFFFU)) || (value > 0x10FFFFU))
        {
            return false;
        }
        index += count;
    }
    return true;
}

}


TEST_CASE("TUI screen - invalid UTF-8 reaches no screen cell")
{
    // Lone 0x9B, a 3-byte sequence cut after two bytes, and a cut at the end
    std::vector<std::string> cells = PresentText("A\x9B" "B\xE6\xBC" "C\xE6\xBC");

    CHECK(cells[0] == "A");
    CHECK(cells[1] == "?");
    CHECK(cells[2] == "B");
    CHECK(cells[3] == "?");
    CHECK(cells[4] == "?");
    CHECK(cells[5] == "C");
    CHECK(cells[6] == "?");
    for (const std::string& cell : cells)
    {
        CHECK(IsValidUtf8(cell) == true);
    }

    // An encoded U+FFFD stays as it is
    std::vector<std::string> replacement = PresentText("\xEF\xBF\xBD");
    CHECK(replacement[0] == "\xEF\xBF\xBD");
}


TEST_CASE("TUI screen - a wide grapheme shown as \"?\" takes one column plus a blank")
{
    // U+6F22 followed by CR in one grapheme
    cGridDriver driver;
    wordstartui::cScreen screen;
    screen.Resize(SCREEN_ROWS, SCREEN_COLS);
    wordstartui::sStyle style{};
    screen.PutCell(0, 0, "\xE6\xBC\xA2\r", style);
    screen.PutCell(0, 2, "B", style);
    screen.Present(driver);

    CHECK(driver.mCells[0][0] == "?");
    CHECK(driver.mWidths[0][0] == 1);
    CHECK(driver.mTails[0][0] == false);
    CHECK(driver.mCells[0][1] == " ");
    CHECK(driver.mWidths[0][1] == 1);
    CHECK(driver.mTails[0][1] == false);
    CHECK(driver.mCells[0][2] == "B");
}


TEST_CASE("TUI screen - GetCell reads back the character and style of a drawn cell")
{
    wordstartui::cScreen screen;
    screen.Resize(SCREEN_ROWS, SCREEN_COLS);
    wordstartui::sStyle plain{};
    wordstartui::sStyle bold{};
    bold.fg = wordstartui::MakeRgb(255, 255, 0);
    bold.bg = wordstartui::MakeRgb(0, 0, 170);
    bold.attrs = wordstartui::CELL_ATTR_BOLD;
    screen.Clear(plain);
    screen.PutText(2, 5, "Hi", bold);

    const wordstartui::sCell* first = screen.GetCell(2, 5);
    REQUIRE(first != nullptr);
    CHECK(first->textUtf8 == "H");
    CHECK(first->style.fg == wordstartui::MakeRgb(255, 255, 0));
    CHECK(first->style.bg == wordstartui::MakeRgb(0, 0, 170));
    CHECK(first->style.attrs == wordstartui::CELL_ATTR_BOLD);

    const wordstartui::sCell* second = screen.GetCell(2, 6);
    REQUIRE(second != nullptr);
    CHECK(second->textUtf8 == "i");

    const wordstartui::sCell* blank = screen.GetCell(2, 7);
    REQUIRE(blank != nullptr);
    CHECK(blank->textUtf8 == " ");
    CHECK(blank->style.attrs == wordstartui::CELL_ATTR_NONE);

    CHECK(screen.GetCell(-1, 0) == nullptr);
    CHECK(screen.GetCell(0, -1) == nullptr);
    CHECK(screen.GetCell(SCREEN_ROWS, 0) == nullptr);
    CHECK(screen.GetCell(0, SCREEN_COLS) == nullptr);
}


TEST_CASE("TUI screen - characters U+00A0..U+00FF reach the screen unchanged")
{
    for (char32_t codepoint = 0xA0U; codepoint <= 0xFFU; ++codepoint)
    {
        std::string text = wordstartui::cUtf8Helper::Encode(codepoint);
        std::vector<std::string> cells = PresentText(text);
        CHECK(cells[0] == text);
    }
}


TEST_CASE("TUI utf8 - a codepoint after a ZWJ joins the grapheme")
{
    // "A" ZWJ "B"
    std::vector<std::string> joined = wordstartui::cUtf8Helper::SplitGraphemes("A\xE2\x80\x8D" "B");
    REQUIRE(joined.size() == 1);
    CHECK(joined[0] == "A\xE2\x80\x8D" "B");

    // U+1F468 ZWJ U+1F469 ZWJ U+1F467, then "C"
    const std::string family = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";
    std::vector<std::string> emoji = wordstartui::cUtf8Helper::SplitGraphemes(family + "C");
    REQUIRE(emoji.size() == 2);
    CHECK(emoji[0] == family);
    CHECK(emoji[1] == "C");
}


TEST_CASE("TUI screen - a control character after a ZWJ in text reaches no screen cell")
{
    // "A" ZWJ CR is one grapheme, then "B"
    std::vector<std::string> cells = PresentText("A\xE2\x80\x8D\r" "B");

    CHECK(cells[0] == "?");
    CHECK(cells[1] == "B");
    for (const std::string& cell : cells)
    {
        CHECK(CellHasControl(cell) == false);
    }
}


bool cRenderHost::AllCellsValid(void) const
{
    for (const std::vector<std::string>& cells : mDriver.mCells)
    {
        for (const std::string& cell : cells)
        {
            if ((IsValidUtf8(cell) == false) || (cell == "?"))
            {
                return false;
            }
        }
    }
    return true;
}


TEST_CASE("TUI utf8 - text width and fitting by whole graphemes")
{
    using wordstartui::cUtf8Helper;

    const std::string wide = "\xE6\xBC\xA2";            // U+6F22, 2 columns
    const std::string umlaut = "\xC3\xA4";              // U+00E4, 1 column
    const std::string accented = "e\xCC\x81";           // "e" U+0301, 1 column

    CHECK(cUtf8Helper::TextWidth("") == 0);
    CHECK(cUtf8Helper::TextWidth("abc") == 3);
    CHECK(cUtf8Helper::TextWidth(wide + wide) == 4);
    CHECK(cUtf8Helper::TextWidth(umlaut + umlaut) == 2);
    CHECK(cUtf8Helper::TextWidth(accented + "x") == 2);

    // A wide grapheme at the limit is left out, not split
    CHECK(cUtf8Helper::FitWidth("a" + wide + "b", 2) == "a");
    CHECK(cUtf8Helper::FitWidth("a" + wide + "b", 3) == "a" + wide);
    CHECK(cUtf8Helper::FitWidth("a" + wide + "b", 4) == "a" + wide + "b");
    CHECK(cUtf8Helper::FitWidth("a" + wide + "b", 9) == "a" + wide + "b");
    CHECK(cUtf8Helper::FitWidth(accented + "x", 1) == accented);
    CHECK(cUtf8Helper::FitWidth("abc", 0) == "");
    CHECK(cUtf8Helper::FitWidth("abc", -1) == "");

    CHECK(cUtf8Helper::FitWidthTail("a" + wide + "b", 2) == "b");
    CHECK(cUtf8Helper::FitWidthTail("a" + wide + "b", 3) == wide + "b");
    CHECK(cUtf8Helper::FitWidthTail("a" + wide + "b", 9) == "a" + wide + "b");
    CHECK(cUtf8Helper::FitWidthTail("x" + accented, 1) == accented);
    CHECK(cUtf8Helper::FitWidthTail("abc", 0) == "");
}


TEST_CASE("TUI Open File dialog - long UTF-8 file names are cut by columns, not bytes")
{
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                ("wstest-utf8names-" + std::to_string(getpid()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    std::string wideName;                               // 40 x U+6F22: 120 bytes, 80 columns
    for (int i = 0; i < 40; ++i)
    {
        wideName += "\xE6\xBC\xA2";
    }
    std::string umlautName;                             // 60 x U+00E4: 120 bytes, 60 columns
    for (int i = 0; i < 60; ++i)
    {
        umlautName += "\xC3\xA4";
    }
    std::ofstream(dir / wideName).put('x');
    std::ofstream(dir / umlautName).put('x');

    cRenderHost host;
    std::string result;
    wsdialogs::FileBrowser(&host, "Open File", false, dir.string(), result);

    CHECK(host.ShowsText(wideName));
    CHECK(host.ShowsText(umlautName));
    CHECK(host.AllCellsValid());
    CHECK(host.RightBorderIntact());

    std::filesystem::remove_all(dir);
}


TEST_CASE("TUI Open File dialog - a long UTF-8 folder line is cut by columns, not bytes")
{
    std::string umlautName;                             // 60 x U+00E4: 120 bytes, 60 columns
    for (int i = 0; i < 60; ++i)
    {
        umlautName += "\xC3\xA4";
    }
    std::filesystem::path base = std::filesystem::temp_directory_path() /
                                 ("wstest-utf8folder-" + std::to_string(getpid()) +
                                  "-xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
    std::filesystem::path dir = base / umlautName;
    std::filesystem::remove_all(base);
    std::filesystem::create_directories(dir);

    cRenderHost host;
    std::string result;
    wsdialogs::FileBrowser(&host, "Open File", false, dir.string(), result);

    // The folder line is wider than the dialog; its last 116 columns hold "/" and the full name
    REQUIRE(wordstartui::cUtf8Helper::TextWidth(dir.string()) > 116);
    CHECK(host.ShowsText("x/" + umlautName));
    CHECK(host.AllCellsValid());
    CHECK(host.RightBorderIntact());

    std::filesystem::remove_all(base);
}


TEST_CASE("TUI Open and Save File dialogs - a tiny terminal keeps the box inside the screen")
{
    // 30x8 is the smallest box; smaller screens clip it
    const int sizes[][2] = { { 8, 30 }, { 5, 20 }, { 1, 1 } };
    for (const auto& size : sizes)
    {
        for (bool saveMode : { false, true })
        {
            CAPTURE(size[0]);
            CAPTURE(size[1]);
            CAPTURE(saveMode);
            cRenderHost host(size[0], size[1]);
            std::string result;
            wsdialogs::FileBrowser(&host, saveMode ? "Save File" : "Open File", saveMode,
                                   std::filesystem::temp_directory_path().string(), result);

            CHECK(host.OutsideWrites() == 0);
            CHECK(host.Cell(0, 0) == "┌");
            if ((size[0] >= 8) && (size[1] >= 30))
            {
                CHECK(host.Cell(0, size[1] - 1) == "┐");
                CHECK(host.Cell(size[0] - 1, 0) == "└");
                CHECK(host.Cell(size[0] - 1, size[1] - 1) == "┘");
                CHECK(host.Corners().size() == 4);
                CHECK(host.RightBorderIntact());
            }
            else
            {
                CHECK(host.Corners().size() == 1);
            }
            for (int row = 1; row < size[0]; ++row)
            {
                CHECK(host.Cell(row, 0) == ((row == 7) ? "└" : "│"));
            }
        }
    }
}


TEST_CASE("TUI Open File dialog - a file name wider than the screen is cut by columns")
{
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                ("wstest-widename-" + std::to_string(getpid()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    std::string wideName;                               // 60 x U+6F22: 120 columns
    for (int i = 0; i < 60; ++i)
    {
        wideName += "\xE6\xBC\xA2";
    }
    std::ofstream(dir / wideName).put('x');

    cRenderHost host(25, 80);
    std::string result;
    wsdialogs::FileBrowser(&host, "Open File", false, dir.string(), result);

    // The grid is 76 columns, a name gets 75: 37 wide characters fit
    std::string shown;
    for (int i = 0; i < 37; ++i)
    {
        shown += "\xE6\xBC\xA2";
    }
    CHECK(host.ShowsText(shown));
    CHECK_FALSE(host.ShowsText(shown + "\xE6\xBC\xA2"));
    CHECK(host.OutsideWrites() == 0);
    CHECK(host.AllCellsValid());
    CHECK(host.RightBorderIntact());

    std::filesystem::remove_all(dir);
}


TEST_CASE("TUI Open File dialog - a wide folder line cut at an odd width splits no character")
{
    std::string wideName;                               // 40 x U+6F22 then "x": 81 columns
    for (int i = 0; i < 40; ++i)
    {
        wideName += "\xE6\xBC\xA2";
    }
    wideName += "x";
    std::filesystem::path base = std::filesystem::temp_directory_path() /
                                 ("wstest-widefolder-" + std::to_string(getpid()));
    std::filesystem::path dir = base / wideName;
    std::filesystem::remove_all(base);
    std::filesystem::create_directories(dir);

    cRenderHost host(25, 80);
    std::string result;
    wsdialogs::FileBrowser(&host, "Open File", false, dir.string(), result);

    // The folder line gets 76 columns: 37 wide characters and "x" take 75
    std::string shown;
    for (int i = 0; i < 37; ++i)
    {
        shown += "\xE6\xBC\xA2";
    }
    CHECK(host.ShowsText(shown + "x"));
    CHECK_FALSE(host.ShowsText("\xE6\xBC\xA2" + shown + "x"));
    CHECK(host.Cell(1, 2) == "\xE6\xBC\xA2");
    CHECK(host.OutsideWrites() == 0);
    CHECK(host.AllCellsValid());
    CHECK(host.RightBorderIntact());

    std::filesystem::remove_all(base);
}


TEST_CASE("TUI Find and Replace dialog - Maintain Case is returned")
{
    cEventHost host;
    host.Type("cat");
    for (int tabs = 0; tabs < 7; ++tabs)
    {
        host.Tab();
    }
    host.Type(" ");
    wsdialogs::sReplaceOptions result = wsdialogs::ReplaceDialog(&host, wsdialogs::sReplaceOptions());
    CHECK(result.find == "cat");
    CHECK(result.maintainCase == true);
    CHECK(result.dontAsk == false);
}


namespace
{

/////////////////////////////////////////////////////////////////////////////
///
/// @brief Dialog host that runs dialogs on a list of events, as the
/// application does; a dialog left open when the list ends is cancelled.
///
/////////////////////////////////////////////////////////////////////////////
class cKeyHost : public cEventHost
{
public:
    size_t mNext = 0;               // next event to deliver
    bool mLeftOpen = false;         // the events ended with a dialog open

    void HostRunModal(wordstartui::cDialog& dialog) override
    {
        dialog.FocusForRun();
        while ((dialog.GetResult() == wordstartui::DIALOG_RESULT_NONE) && (mNext < mEvents.size()))
        {
            dialog.HandleEvent(mEvents[mNext++]);
        }
        if (dialog.GetResult() == wordstartui::DIALOG_RESULT_NONE)
        {
            mLeftOpen = true;
            cRenderHost::HostRunModal(dialog);
        }
    }

    void HostRunModalRaw(
        const std::function<void(wordstartui::cScreen&, const wordstartui::cTheme&)>& draw,
        const std::function<bool(const wordstartui::sInputEvent&)>& handle) override
    {
        while (mNext < mEvents.size())
        {
            if (handle(mEvents[mNext++]) == false)
            {
                return;
            }
        }
        mLeftOpen = true;
        cRenderHost::HostRunModalRaw(draw, handle);
    }

    void Special(wordstartui::eSpecialKey key)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_SPECIAL;
        event.special = key;
        mEvents.push_back(event);
    }

    void F10(void)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_FUNCTION;
        event.functionKey = 10;
        mEvents.push_back(event);
    }

    void CtrlK(void)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_CONTROL;
        event.controlCode = 11;
        mEvents.push_back(event);
    }
};

}


TEST_CASE("TUI dialogs - F10 and ^K press OK")
{
    for (bool f10 : { true, false })
    {
        CAPTURE(f10);
        auto press = [f10](cKeyHost& host) { f10 ? host.F10() : host.CtrlK(); };

        cKeyHost find;
        find.Type("cat");
        press(find);
        wsdialogs::sFindOptions found = wsdialogs::FindDialog(&find, wsdialogs::sFindOptions());
        CHECK(found.ok == true);
        CHECK(found.text == "cat");

        cKeyHost preferences;
        press(preferences);
        cConfig config;
        CHECK(wsdialogs::SystemPreferences(&preferences, config) == true);

        cKeyHost save;
        save.Type("new.ws");
        press(save);
        std::string result;
        CHECK(wsdialogs::FileBrowser(&save, "Save File", true,
                                     std::filesystem::temp_directory_path().string(), result) == true);
        CHECK(std::filesystem::path(result).filename() == "new.ws");

        // a question without an OK button stays open
        cKeyHost question;
        press(question);
        CHECK(wsdialogs::YesNo(&question, "Question", "Sure?", false) == false);
        CHECK(question.mLeftOpen == true);
    }
}


TEST_CASE("TUI dialogs - text stays inside its box and the field cursor counts columns")
{
    const std::string wide = "\xE6\xBC\xA2";         // U+6F22, two columns
    wordstartui::cTheme theme;
    wordstartui::sStyle plain{};
    wordstartui::sRect box;
    box.row = 1;
    box.col = 2;
    box.rows = 1;
    box.cols = 5;

    auto outside = [&](wordstartui::cWidget& widget)
    {
        wordstartui::cScreen screen;
        screen.Resize(4, 20);
        screen.Clear(plain);
        widget.Draw(screen, theme);
        cGridDriver driver;
        screen.Present(driver);
        std::string text;
        for (int col = 7; col < 20; ++col)
        {
            text += driver.mCells[1][static_cast<size_t>(col)];
        }
        return text;
    };
    const std::string blank(13, ' ');

    wordstartui::cListBox list(box);
    list.SetItems({ "a long list item" });
    CHECK(outside(list) == blank);

    wordstartui::cScrollTextView view(box);
    view.SetLines({ "a long line of text" });
    CHECK(outside(view) == blank);

    wordstartui::cTextField field(box, wide + wide + wide);
    CHECK(outside(field) == blank);

    // two wide characters before the cursor: column 4
    wordstartui::cTextField two(box, "");
    two.SetFocus(true);
    wordstartui::sInputEvent event{};
    event.type = wordstartui::INPUT_TYPE_TEXT;
    event.textUtf8 = wide;
    two.HandleEvent(event);
    two.HandleEvent(event);
    CHECK(two.GetCursorColumn() == 4);
}


TEST_CASE("TUI Save File dialog - a folder name typed opens the folder")
{
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                ("wstest-typedfolder-" + std::to_string(getpid()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "sub");
    std::ofstream(dir / "sub" / "inside.ws").put('x');

    cKeyHost host;
    host.Type("sub");
    host.Special(wordstartui::SPECIAL_KEY_ENTER);
    std::string result;
    CHECK(wsdialogs::FileBrowser(&host, "Save File", true, dir.string(), result) == false);
    CHECK(host.mLeftOpen == true);
    CHECK(host.Shows("inside.ws"));

    // the emptied name field takes the file name
    cKeyHost save;
    save.Type("sub");
    save.Special(wordstartui::SPECIAL_KEY_ENTER);
    save.Type("new.ws");
    save.Special(wordstartui::SPECIAL_KEY_ENTER);
    CHECK(wsdialogs::FileBrowser(&save, "Save File", true, dir.string(), result) == true);
    CHECK(std::filesystem::path(result).parent_path().filename() == "sub");
    CHECK(std::filesystem::path(result).filename() == "new.ws");

    std::filesystem::remove_all(dir);
}


TEST_CASE("TUI message box - the end of a message longer than the screen can be read")
{
    std::string message;
    for (int line = 0; line < 200; ++line)
    {
        message += "line " + std::to_string(line) + "\n";
    }
    cKeyHost host;
    host.Special(wordstartui::SPECIAL_KEY_END);
    wsdialogs::MessageBox(&host, "Long", message);
    CHECK(host.Shows("line 199"));
    CHECK(host.Shows(" OK "));
    CHECK(host.RightBorderIntact());
}


TEST_CASE("TUI dialogs - Escape with an open drop-down closes the list only")
{
    // System Preferences: Keyboard Mode, the second field of the Editor tab
    cKeyHost preferences;
    preferences.Special(wordstartui::SPECIAL_KEY_ARROW_RIGHT);
    preferences.Special(wordstartui::SPECIAL_KEY_ARROW_DOWN);
    preferences.Type(" ");
    preferences.Special(wordstartui::SPECIAL_KEY_ESCAPE);
    preferences.Type(" ");
    preferences.Special(wordstartui::SPECIAL_KEY_ARROW_DOWN);
    preferences.Special(wordstartui::SPECIAL_KEY_ENTER);
    preferences.F10();
    cConfig config;
    REQUIRE(config.mInputMode == INPUT_WORDSTAR);
    CHECK(wsdialogs::SystemPreferences(&preferences, config) == true);
    CHECK(config.mInputMode == INPUT_MODERN);

    wordstartui::sRect rect;
    rect.rows = 10;
    rect.cols = 30;
    wordstartui::cDialog dialog(rect, "Test");
    wordstartui::sRect dropRect;
    dropRect.row = 2;
    dropRect.col = 2;
    dropRect.rows = 1;
    dropRect.cols = 12;
    auto drop = std::make_unique<wordstartui::cDropdown>(dropRect);
    drop->SetItems({ "one", "two" });
    dialog.AddWidget(std::move(drop));
    dialog.FocusFirst();

    cKeyHost keys;
    keys.Type(" ");
    keys.Special(wordstartui::SPECIAL_KEY_ESCAPE);
    dialog.HandleEvent(keys.mEvents[0]);
    REQUIRE(dialog.GetFocusedWidget()->HasOpenOverlay() == true);
    dialog.HandleEvent(keys.mEvents[1]);
    CHECK(dialog.GetResult() == wordstartui::DIALOG_RESULT_NONE);
    CHECK(dialog.GetFocusedWidget()->HasOpenOverlay() == false);
    dialog.HandleEvent(keys.mEvents[1]);
    CHECK(dialog.GetResult() == wordstartui::DIALOG_RESULT_CANCEL);
}


TEST_CASE("TUI System Preferences - a page field that is empty or no number keeps the old value")
{
    cConfig config;
    const COORD_T width = config.mPaperWidth;
    const COORD_T height = config.mPaperHeight;
    REQUIRE(width > 0);

    cKeyHost host;
    host.Special(wordstartui::SPECIAL_KEY_ARROW_RIGHT);
    host.Special(wordstartui::SPECIAL_KEY_ARROW_RIGHT);
    auto clear = [&host]()
    {
        host.Special(wordstartui::SPECIAL_KEY_END);
        for (int i = 0; i < 10; ++i)
        {
            host.Special(wordstartui::SPECIAL_KEY_BACKSPACE);
        }
    };
    clear();
    host.Tab();
    clear();
    host.Type("abc");
    host.F10();
    CHECK(wsdialogs::SystemPreferences(&host, config) == true);
    CHECK(config.mPaperWidth == width);
    CHECK(config.mPaperHeight == height);
}


TEST_CASE("TUI System Preferences - Code Page takes the number of a code page and refuses any other value")
{
    // counts the message boxes that name the code pages
    class cMessageHost : public cKeyHost
    {
    public:
        int mMessages = 0;

        void HostRunModal(wordstartui::cDialog& dialog) override
        {
            cRenderHost view;
            view.HostRunModal(dialog);
            mMessages += view.Shows("437, 737, 850 or 1252") ? 1 : 0;
            dialog.SetResult(wordstartui::DIALOG_RESULT_NONE);
            cKeyHost::HostRunModal(dialog);
        }
    };

    // types value into Code Page, the eighth field of the General tab
    auto enter = [](cKeyHost& host, const std::string& value)
    {
        host.Special(wordstartui::SPECIAL_KEY_END);
        for (int i = 0; i < 10; ++i)
        {
            host.Special(wordstartui::SPECIAL_KEY_BACKSPACE);
        }
        host.Type(value);
        host.F10();
    };
    auto start = [](cKeyHost& host)
    {
        for (int i = 0; i < 7; ++i)
        {
            host.Tab();
        }
    };

    const std::vector<std::pair<std::string, int>> pages = {
        { "437", CP437 }, { "737", CP737 }, { "850", CP850 }, { "1252", CP1252 } };
    for (const auto& [number, page] : pages)
    {
        CAPTURE(number);
        cKeyHost host;
        start(host);
        enter(host, number);
        cConfig config;
        config.mCodePage = (page == CP437) ? CP850 : CP437;
        CHECK(wsdialogs::SystemPreferences(&host, config) == true);
        CHECK(config.mCodePage == page);

        // an unchanged field keeps the stored code page
        cKeyHost unchanged;
        unchanged.F10();
        CHECK(wsdialogs::SystemPreferences(&unchanged, config) == true);
        CHECK(config.mCodePage == page);
    }

    for (const std::string& wrong : { "999", "2", "" })
    {
        CAPTURE(wrong);
        cMessageHost refused;
        start(refused);
        enter(refused, wrong);
        cConfig config;
        config.mCodePage = CP850;
        CHECK(wsdialogs::SystemPreferences(&refused, config) == false);
        CHECK(refused.mMessages == 1);
        CHECK(config.mCodePage == CP850);

        // after the message the dialog is still open for a new value
        cMessageHost again;
        start(again);
        enter(again, wrong);
        again.Special(wordstartui::SPECIAL_KEY_ENTER);
        enter(again, "1252");
        CHECK(wsdialogs::SystemPreferences(&again, config) == true);
        CHECK(again.mMessages == 1);
        CHECK(config.mCodePage == CP1252);
    }
}


TEST_CASE("ws Print - a PDF name starting with ~ goes to the home folder")
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("wstuitest-pdfhome-" + std::to_string(getpid()));
    fs::create_directories(dir / "home");
    fs::create_directories(dir / "docs");
    fs::create_directories(dir / "bin");
    const std::string home = std::getenv("HOME");
    const std::string path = std::getenv("PATH");
    setenv("HOME", (dir / "home").c_str(), 1);
    setenv("PATH", (dir / "bin").c_str(), 1);        // no lp

    const std::vector<std::pair<std::string, fs::path>> names = {
        { "~/x.pdf", dir / "home" / "x.pdf" },
        { "~", dir / "home" / "letter.pdf" },
        { "~x.pdf", dir / "docs" / "~x.pdf" } };
    for (const auto& [typed, file] : names)
    {
        CAPTURE(typed);
        cWSEditorCtrl editor;
        cKeyHost host;
        editor.SetDialogHost(&host);
        editor.mFileName = "letter.ws";
        editor.mFileDir = (dir / "docs").string();
        editor.GetDocument()->Insert("Text\r");

        // the PDF file field
        for (int i = 0; i < 4; ++i)
        {
            host.Tab();
        }
        host.Special(wordstartui::SPECIAL_KEY_END);
        for (int i = 0; i < 20; ++i)
        {
            host.Special(wordstartui::SPECIAL_KEY_BACKSPACE);
        }
        host.Type(typed);
        host.F10();
        editor.Print();
        CHECK(host.mLeftOpen == false);
        CHECK(fs::exists(file));
    }

    setenv("HOME", home.c_str(), 1);
    setenv("PATH", path.c_str(), 1);
    fs::remove_all(dir);
}


TEST_CASE("TUI System Preferences - Save Theme trims the name and refuses a built-in one")
{
    auto save = [](const std::string& name)
    {
        cKeyHost host;
        for (int tab = 0; tab < 3; ++tab)
        {
            host.Special(wordstartui::SPECIAL_KEY_ARROW_RIGHT);
        }
        host.Tab();
        host.Tab();
        host.Special(wordstartui::SPECIAL_KEY_ENTER);
        host.Type(name);
        host.Special(wordstartui::SPECIAL_KEY_ENTER);
        cConfig config;
        wsdialogs::SystemPreferences(&host, config);
        std::vector<std::string> names;
        for (const sTUIPalette& palette : cConfig::LoadCustomTUIPalettes())
        {
            names.push_back(palette.name);
        }
        return names;
    };

    REQUIRE(cConfig::LoadCustomTUIPalettes().empty());
    CHECK(save("   ").empty());
    CHECK(save(" " + cConfig::GetTUIPalettes()[0].name + " ").empty());
    CHECK(save("  My Theme ") == std::vector<std::string>{ "My Theme" });
    std::filesystem::remove(cConfig::GetTUIPaletteFilePath());
}


TEST_CASE("cWSEditorCtrl - a text color is stored as picked, not as the nearest terminal color")
{
    cKeyHost host;                                      // 16 colors
    host.Tab();
    host.Tab();
    host.Special(wordstartui::SPECIAL_KEY_END);
    host.Special(wordstartui::SPECIAL_KEY_BACKSPACE);
    host.Type("123");
    host.F10();

    cWSEditorCtrl editor;
    editor.SetDialogHost(&host);
    editor.SelectColor();
    editor.GetDocument()->Insert("x");
    sSeqRGBColor color{};
    REQUIRE(editor.GetDocument()->GetColor(0, color));
    CHECK(color.red == 123);
    CHECK(color.green == 0);
    CHECK(color.blue == 0);
}
