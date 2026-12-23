//////////////////////////////////////////////////////////////////////////////
//
// WordTsar - Wordstar clone for modern systems http://wordtsar.ca
// Copyright (C) 2018 Gerald Brandt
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

#include "src/tui/wordtsar.h"
#include "src/tui/editor/editorctrl.h"
#include "src/tui/wordstartui/src/menubar.h"
#include "src/tui/wordstartui/src/dialog.h"
#include "src/tui/dialogs/dialoghost.h"
#include "src/input/wordtsarinput.h"
#include "src/tui/dialogs/filebrowser.h"
#include "src/tui/dialogs/dialogs.h"
#include "src/core/utils/config.h"
#include "src/core/document/document.h"
#include "src/files/wordstar/wordstarfile.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>

#include <sys/stat.h>
#include <unistd.h>


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Menu-walking regression test, dispatch-resolution tier only: for every
/// enabled menu entry the real TUI menu tree builds, the entry either opens a
/// submenu or has a real callback -- it never reaches the screen wired to
/// nothing. This does not check that the callback does the right thing (that
/// would require a second maintained copy of the expected behaviour); it only
/// catches an entry added to the tree without being connected to a handler.
///
/////////////////////////////////////////////////////////////////////////////

namespace
{

void CheckEntries(const std::vector<wordstartui::sMenuEntry>& entries, const std::string& path)
{
    for (const wordstartui::sMenuEntry& entry : entries)
    {
        std::string entryPath = path + " > " + entry.title;
        if (entry.isSeparator == true)
        {
            continue;
        }
        if (entry.enabled == false)
        {
            continue;
        }
        if (entry.submenu.empty() == false)
        {
            CheckEntries(entry.submenu, entryPath);
            continue;
        }
        INFO("menu entry: ", entryPath);
        CHECK(static_cast<bool>(entry.callback) == true);
    }
}

}


TEST_CASE("TUI menu walk - every enabled entry resolves to a real target")
{
    cWSWordTsar app;
    app.TestBuildMenus();

    const wordstartui::cMenuBar& menu = app.TestGetMenu();
    const std::vector<wordstartui::sMenuItem>& items = menu.GetItems();
    CHECK(items.empty() == false);

    for (const wordstartui::sMenuItem& item : items)
    {
        std::string path = item.title;
        if (item.entries.empty() == true)
        {
            INFO("top-level menu item: ", path);
            CHECK(static_cast<bool>(item.callback) == true);
            continue;
        }
        CheckEntries(item.entries, path);
    }
}


namespace
{

wordstartui::sInputEvent OpeningText(const std::string& text)
{
    wordstartui::sInputEvent event{};
    event.type = wordstartui::INPUT_TYPE_TEXT;
    event.textUtf8 = text;
    return event;
}

wordstartui::sInputEvent OpeningSpecial(wordstartui::eSpecialKey key)
{
    wordstartui::sInputEvent event{};
    event.type = wordstartui::INPUT_TYPE_SPECIAL;
    event.special = key;
    return event;
}

}


TEST_CASE("TUI Opening screen - letter keys run their actions")
{
    cWSWordTsar app;
    app.TestEnterOpening();
    REQUIRE(app.TestInOpening() == true);
    REQUIRE(app.TestOpeningBrowserFocus() == false);

    SUBCASE("D opens the file list for a document")
    {
        CHECK(app.TestHandleEvent(OpeningText("d")) == true);
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantPrint() == false);
        CHECK(app.TestOpeningWantTOC() == false);
        CHECK(app.TestOpeningWantIndex() == false);
        CHECK(app.TestInOpening() == true);
    }

    SUBCASE("L opens the file list")
    {
        CHECK(app.TestHandleEvent(OpeningText("L")) == true);
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantPrint() == false);
    }

    SUBCASE("P opens the file list to print")
    {
        CHECK(app.TestHandleEvent(OpeningText("p")) == true);
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantPrint() == true);
        CHECK(app.TestOpeningWantTOC() == false);
        CHECK(app.TestOpeningWantIndex() == false);
    }

    SUBCASE("T opens the file list for a table of contents")
    {
        CHECK(app.TestHandleEvent(OpeningText("t")) == true);
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantTOC() == true);
        CHECK(app.TestOpeningWantPrint() == false);
    }

    SUBCASE("I opens the file list to index a document")
    {
        CHECK(app.TestHandleEvent(OpeningText("i")) == true);
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantIndex() == true);
        CHECK(app.TestOpeningWantPrint() == false);
    }

    SUBCASE("S starts a new untitled document")
    {
        CHECK(app.TestHandleEvent(OpeningText("s")) == true);
        CHECK(app.TestInEditor() == true);
        CHECK(app.TestFilename().empty() == true);
        CHECK(app.TestQuitRequested() == false);
    }

    SUBCASE("X exits")
    {
        CHECK(app.TestHandleEvent(OpeningText("x")) == true);
        CHECK(app.TestQuitRequested() == true);
    }

    SUBCASE("Escape does nothing")
    {
        CHECK(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ESCAPE)) == true);
        CHECK(app.TestQuitRequested() == false);
        CHECK(app.TestInOpening() == true);
        CHECK(app.TestOpeningBrowserFocus() == false);
        CHECK(app.TestGetOpeningMenu().IsOpen() == false);
        CHECK(app.TestHandleEvent(OpeningText("x")) == true);
        CHECK(app.TestQuitRequested() == true);
    }

    SUBCASE("letters of greyed-out items do nothing")
    {
        for (const char* letter : {"n", "\\", "k", "c", "e", "o", "y", "f", "m", "r"})
        {
            INFO("letter: ", letter);
            CHECK(app.TestHandleEvent(OpeningText(letter)) == true);
            CHECK(app.TestOpeningBrowserFocus() == false);
            CHECK(app.TestInOpening() == true);
            CHECK(app.TestQuitRequested() == false);
        }
    }
}


TEST_CASE("TUI Opening screen - Escape and D clear pending file-list requests")
{
    cWSWordTsar app;
    app.TestEnterOpening();

    app.TestHandleEvent(OpeningText("p"));
    REQUIRE(app.TestOpeningWantPrint() == true);
    app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ESCAPE));
    CHECK(app.TestOpeningBrowserFocus() == false);
    CHECK(app.TestOpeningWantPrint() == false);
    CHECK(app.TestQuitRequested() == false);

    app.TestHandleEvent(OpeningText("t"));
    REQUIRE(app.TestOpeningWantTOC() == true);
    app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_TAB));
    REQUIRE(app.TestOpeningBrowserFocus() == false);
    app.TestHandleEvent(OpeningText("d"));
    CHECK(app.TestOpeningBrowserFocus() == true);
    CHECK(app.TestOpeningWantPrint() == false);
    CHECK(app.TestOpeningWantTOC() == false);
    CHECK(app.TestOpeningWantIndex() == false);
}


TEST_CASE("TUI Opening screen - T on a document in a read-only folder leaves the document as it was")
{
    std::string pattern = (std::filesystem::temp_directory_path() / "wt-readonly-toc-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;
    std::string book = (dir / "book.ws").string();
    std::string expected;
    {
        cWSEditorCtrl writer;
        writer.GetDocument()->Insert(".tc Chapter One #\rFirst chapter text\r");
        cWordstarFile file(&writer);
        REQUIRE(file.SaveFile(book, writer.GetDocument()->GetTextSize()) == true);

        cWSEditorCtrl reader;
        REQUIRE(reader.LoadFile(book) == true);
        expected = reader.GetDocument()->GetPlainText(0, reader.GetDocument()->GetTextSize(), "\n");
    }
    REQUIRE(chmod(dir.c_str(), 0555) == 0);

    {
        cWSWordTsar app;
        app.TestCountModals();
        app.TestGetEditor()->mHelpLevel = 3;
        app.TestSetOpeningDirectory(dir.string());
        app.TestEnterOpening();
        wordstartui::cScreen screen;
        screen.Resize(25, 80);
        app.TestDrawOpening(screen);

        app.TestHandleEvent(OpeningText("t"));
        REQUIRE(app.TestOpeningWantTOC() == true);
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_RIGHT));
        REQUIRE(app.TestOpeningSelectedName() == "book.ws");
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER));

        cDocument* doc = app.TestGetEditor()->GetDocument();
        CHECK(doc->GetPlainText(0, doc->GetTextSize(), "\n") == expected);
        CHECK(doc->IsModified() == false);
    }

    chmod(dir.c_str(), 0755);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("TUI Opening screen - T numbers the pages with the Preferences page setup")
{
    std::string pattern = (std::filesystem::temp_directory_path() / "wt-pagesetup-toc-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;
    std::string book = (dir / "book.ws").string();
    {
        cWSEditorCtrl writer;
        for (int loop = 1; loop <= 150; loop++)
        {
            writer.GetDocument()->Insert("Line " + std::to_string(loop) + "\r");
        }
        writer.GetDocument()->Insert(".tc End #\r");
        cWordstarFile file(&writer);
        REQUIRE(file.SaveFile(book, writer.GetDocument()->GetTextSize()) == true);
    }

    sPageSetup setup;
    setup.topMargin = 4320;

    // the page the editor shows the entry on, with and without the page setup
    auto shownPage = [&book](const sPageSetup& pageSetup)
    {
        cWSEditorCtrl editor;
        editor.SetPageSetup(pageSetup);
        REQUIRE(editor.LoadFile(book) == true);
        editor.LayoutWholeDocument();
        cDocument* doc = editor.GetDocument();
        PAGE_T page = 0;
        for (PARAGRAPH_T para = 0; para < doc->GetNumberofParagraphs(); para++)
        {
            if (doc->GetParagraphText(para).find(".tc End") == 0)
            {
                page = editor.GetLayout()->GetParagraphLayout(para)->endPage;
            }
        }
        return page;
    };
    PAGE_T shown = shownPage(setup);
    REQUIRE(shown > 0);
    REQUIRE(shown != shownPage(sPageSetup()));

    {
        cWSWordTsar app;
        app.TestCountModals();
        app.TestGetEditor()->mHelpLevel = 3;
        app.TestGetEditor()->SetPageSetup(setup);
        app.TestSetOpeningDirectory(dir.string());
        app.TestEnterOpening();
        wordstartui::cScreen screen;
        screen.Resize(25, 80);
        app.TestDrawOpening(screen);

        app.TestHandleEvent(OpeningText("t"));
        REQUIRE(app.TestOpeningWantTOC() == true);
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_RIGHT));
        REQUIRE(app.TestOpeningSelectedName() == "book.ws");
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER));
    }

    cWSEditorCtrl reader;
    REQUIRE(reader.LoadFile((dir / "book.TOC").string()) == true);
    CAPTURE(reader.GetDocument()->GetParagraphText(0));
    CHECK(reader.GetDocument()->GetParagraphText(0).find("End " + std::to_string(shown)) == 0);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


namespace
{

// Text of one screen row from column 0, one character per cell.
std::string MenuRowText(const wordstartui::cScreen& screen, int row)
{
    std::string text;
    for (int col = 0; col < screen.GetCols(); ++col)
    {
        const wordstartui::sCell* cell = screen.GetCell(row, col);
        text += (cell != nullptr) ? cell->textUtf8 : std::string("?");
    }
    return text;
}

wordstartui::cMenuBar OpeningStyleMenu(void)
{
    wordstartui::cMenuBar menu;
    for (const char* title : {"File", "Utilities", "Additional", "Help"})
    {
        int index = menu.AddMenu(title, static_cast<char>(std::tolower(title[0])));
        menu.AddSubItem(index, "&Entry", [](void) {});
    }
    wordstartui::sRect bounds{};
    bounds.row = 0;
    bounds.col = 0;
    bounds.rows = 1;
    bounds.cols = 80;
    menu.SetBounds(bounds);
    return menu;
}

}


TEST_CASE("TUI menu bar - default layout puts two columns between menus")
{
    wordstartui::cScreen screen;
    screen.Resize(24, 80);
    wordstartui::cTheme theme;

    wordstartui::cMenuBar menu = OpeningStyleMenu();
    menu.Draw(screen, theme);

    CHECK(MenuRowText(screen, 0) ==
          " File  Utilities  Additional  Help                                              ");
}


TEST_CASE("TUI menu bar - gap 3 and a right-aligned last menu")
{
    wordstartui::cScreen screen;
    screen.Resize(24, 80);
    wordstartui::cTheme theme;

    wordstartui::cMenuBar menu = OpeningStyleMenu();
    menu.SetMenuGap(3);
    menu.SetLastMenuRightAligned(true);
    menu.Draw(screen, theme);

    std::string row = MenuRowText(screen, 0);
    CHECK(row.find("File") == 1);
    CHECK(row.find("Utilities") == 8);
    CHECK(row.find("Additional") == 20);
    CHECK(row.find("Help") == 74);
    CHECK(row.substr(78) == "  ");

    SUBCASE("a click on the right-aligned title opens its menu")
    {
        wordstartui::sInputEvent click{};
        click.type = wordstartui::INPUT_TYPE_MOUSE;
        click.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
        click.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
        click.mouseRow = 0;
        click.mouseCol = 75;
        CHECK(menu.HandleEvent(click) == true);
        CHECK(menu.IsOpen() == true);
    }

    SUBCASE("a click where Help sits by default opens nothing")
    {
        wordstartui::sInputEvent click{};
        click.type = wordstartui::INPUT_TYPE_MOUSE;
        click.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
        click.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
        click.mouseRow = 0;
        click.mouseCol = 32;
        menu.HandleEvent(click);
        CHECK(menu.IsOpen() == false);
    }
}


TEST_CASE("TUI menu bar - the edit-screen menu keeps the default layout")
{
    cWSWordTsar app;
    app.TestBuildMenus();
    wordstartui::cMenuBar menu = app.TestGetMenu();
    wordstartui::sRect bounds{};
    bounds.row = 0;
    bounds.col = 0;
    bounds.rows = 1;
    bounds.cols = 80;
    menu.SetBounds(bounds);

    wordstartui::cScreen screen;
    screen.Resize(24, 80);
    wordstartui::cTheme theme;
    menu.Draw(screen, theme);

    CHECK(MenuRowText(screen, 0) ==
          " File  Edit  View  Insert  Style  Layout  Utilities  Help                       ");
}


namespace
{

// True when any row of the screen contains the text.
bool ScreenHasText(const wordstartui::cScreen& screen, const std::string& text)
{
    for (int row = 0; row < screen.GetRows(); ++row)
    {
        if (MenuRowText(screen, row).find(text) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

}


TEST_CASE("TUI Opening screen - help level 4 draws the title and menu bars")
{
    cWSWordTsar app;
    app.TestGetEditor()->mHelpLevel = 4;
    app.TestEnterOpening();

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    // Row 0: the name centred in a fill of upper half blocks.
    const wordstartui::sCell* first = screen.GetCell(0, 0);
    REQUIRE(first != nullptr);
    CHECK(first->textUtf8 == "\xe2\x96\x80");
    const wordstartui::sCell* last = screen.GetCell(0, 79);
    REQUIRE(last != nullptr);
    CHECK(last->textUtf8 == "\xe2\x96\x80");
    std::string name;
    for (int col = 36; col < 44; ++col)
    {
        name += screen.GetCell(0, col)->textUtf8;
    }
    CHECK(name == "WordTsar");

    // Row 1: the Opening menu bar.
    std::string bar = MenuRowText(screen, 1);
    CHECK(bar.find("File") == 1);
    CHECK(bar.find("Utilities") == 8);
    CHECK(bar.find("Additional") == 20);
    CHECK(bar.find("Help") == 74);

    // No classic command panel.
    CHECK(ScreenHasText(screen, "O P E N I N G") == false);
    CHECK(ScreenHasText(screen, "open a document") == false);
    CHECK(ScreenHasText(screen, "speed write") == false);
}


TEST_CASE("TUI Opening screen - help level 3 draws the classic panel")
{
    cWSWordTsar app;
    app.TestGetEditor()->mHelpLevel = 3;
    app.TestEnterOpening();

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    CHECK(ScreenHasText(screen, "O P E N I N G   M E N U") == true);
    CHECK(ScreenHasText(screen, "open a document") == true);
    CHECK(MenuRowText(screen, 1).find("Utilities") == std::string::npos);
}


TEST_CASE("TUI Opening screen - each Opening menu opens")
{
    cWSWordTsar app;
    wordstartui::cMenuBar menu = app.TestGetOpeningMenu();
    const std::vector<wordstartui::sMenuItem>& items = menu.GetItems();
    REQUIRE(items.size() == 4);
    CHECK(items[0].title == "File");
    CHECK(items[1].title == "Utilities");
    CHECK(items[2].title == "Additional");
    CHECK(items[3].title == "Help");

    for (const char* letter : {"f", "u", "a", "h"})
    {
        INFO("Alt+", letter);
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_TEXT;
        event.alt = true;
        event.textUtf8 = letter;
        menu.Close();
        CHECK(menu.HandleEvent(event) == true);
        CHECK(menu.IsOpen() == true);
    }
}


namespace
{

wordstartui::sInputEvent OpeningAltText(const std::string& text)
{
    wordstartui::sInputEvent event = OpeningText(text);
    event.alt = true;
    return event;
}

wordstartui::sInputEvent OpeningFunction(int key)
{
    wordstartui::sInputEvent event{};
    event.type = wordstartui::INPUT_TYPE_FUNCTION;
    event.functionKey = key;
    return event;
}

}


TEST_CASE("TUI Opening screen - help level 4 keys open the Opening menus")
{
    cWSWordTsar app;
    app.TestGetEditor()->mHelpLevel = 4;
    app.TestEnterOpening();
    const wordstartui::cMenuBar& menu = app.TestGetOpeningMenu();
    REQUIRE(menu.IsOpen() == false);

    SUBCASE("F10 opens File and Escape closes it")
    {
        CHECK(app.TestHandleEvent(OpeningFunction(10)) == true);
        CHECK(menu.GetOpenMenu() == 0);
        CHECK(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ESCAPE)) == true);
        CHECK(menu.IsOpen() == false);
        CHECK(app.TestQuitRequested() == false);
        CHECK(app.TestInOpening() == true);
    }

    SUBCASE("plain F, U, A, H open their menus")
    {
        const char* letters[] = {"f", "u", "a", "h"};
        for (int index = 0; index < 4; ++index)
        {
            INFO("letter: ", letters[index]);
            CHECK(app.TestHandleEvent(OpeningText(letters[index])) == true);
            CHECK(menu.GetOpenMenu() == index);
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ESCAPE));
            CHECK(menu.IsOpen() == false);
        }
        CHECK(app.TestQuitRequested() == false);
    }

    SUBCASE("upper-case letters open their menus")
    {
        CHECK(app.TestHandleEvent(OpeningText("U")) == true);
        CHECK(menu.GetOpenMenu() == 1);
    }

    SUBCASE("Alt+F, U, A, H open their menus")
    {
        const char* letters[] = {"f", "u", "a", "h"};
        for (int index = 0; index < 4; ++index)
        {
            INFO("Alt+", letters[index]);
            CHECK(app.TestHandleEvent(OpeningAltText(letters[index])) == true);
            CHECK(menu.GetOpenMenu() == index);
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ESCAPE));
        }
    }

    SUBCASE("Left and Right move between menus")
    {
        app.TestHandleEvent(OpeningText("f"));
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_RIGHT));
        CHECK(menu.GetOpenMenu() == 1);
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_RIGHT));
        CHECK(menu.GetOpenMenu() == 2);
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_LEFT));
        CHECK(menu.GetOpenMenu() == 1);
    }

    SUBCASE("other classic letters still run their actions")
    {
        CHECK(app.TestHandleEvent(OpeningText("d")) == true);
        CHECK(menu.IsOpen() == false);
        CHECK(app.TestOpeningBrowserFocus() == true);
    }

    SUBCASE("plain letters go to the file list when it has focus")
    {
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_TAB));
        REQUIRE(app.TestOpeningBrowserFocus() == true);
        app.TestHandleEvent(OpeningText("f"));
        CHECK(menu.IsOpen() == false);
        CHECK(app.TestHandleEvent(OpeningFunction(10)) == true);
        CHECK(menu.GetOpenMenu() == 0);
    }
}


TEST_CASE("TUI Opening screen - help level 3 keys do not open the Opening menus")
{
    cWSWordTsar app;
    app.TestGetEditor()->mHelpLevel = 3;
    app.TestEnterOpening();
    const wordstartui::cMenuBar& menu = app.TestGetOpeningMenu();

    for (const char* letter : {"f", "u", "h"})
    {
        INFO("letter: ", letter);
        app.TestHandleEvent(OpeningText(letter));
        CHECK(menu.IsOpen() == false);
        app.TestHandleEvent(OpeningAltText(letter));
        CHECK(menu.IsOpen() == false);
    }
    app.TestHandleEvent(OpeningFunction(10));
    CHECK(menu.IsOpen() == false);
    CHECK(app.TestInOpening() == true);
    CHECK(app.TestQuitRequested() == false);
    CHECK(app.TestOpeningBrowserFocus() == false);
}


TEST_CASE("TUI menu walk - every enabled Opening menu entry resolves to a real target")
{
    cWSWordTsar app;
    const std::vector<wordstartui::sMenuItem>& items = app.TestGetOpeningMenu().GetItems();
    REQUIRE(items.size() == 4);

    for (const wordstartui::sMenuItem& item : items)
    {
        INFO("Opening menu: ", item.title);
        CHECK(item.entries.empty() == false);
        CheckEntries(item.entries, "Opening " + item.title);
    }
}


namespace
{

struct sExpectedEntry
{
    const char* title;      // nullptr marks a separator
    const char* shortcut;
    bool enabled;
};

void CheckMenuContents(const wordstartui::sMenuItem& item, const std::vector<sExpectedEntry>& expected)
{
    INFO("Opening menu: ", item.title);
    REQUIRE(item.entries.size() == expected.size());
    for (size_t index = 0; index < expected.size(); ++index)
    {
        const wordstartui::sMenuEntry& entry = item.entries[index];
        INFO("entry ", index);
        if (expected[index].title == nullptr)
        {
            CHECK(entry.isSeparator == true);
            continue;
        }
        CHECK(entry.isSeparator == false);
        CHECK(entry.title == expected[index].title);
        CHECK(entry.shortcut == expected[index].shortcut);
        CHECK(entry.enabled == expected[index].enabled);
        CHECK(entry.submenu.empty() == (entry.shortcut != "\xe2\x96\xba"));
    }
}

}


TEST_CASE("TUI Opening screen - Opening menu contents")
{
    cWSWordTsar app;
    const std::vector<wordstartui::sMenuItem>& items = app.TestGetOpeningMenu().GetItems();
    REQUIRE(items.size() == 4);

    CheckMenuContents(items[0], {
        {"New", "S", true},
        {"Open Document...", "D", true},
        {"Open Nondocument...", "N", false},
        {"Recent Files...", "", true},
        {nullptr, "", false},
        {"Print...", "P", true},
        {"Print from Keyboard...", "K", false},
        {"Fax...", "\\", false},
        {nullptr, "", false},
        {"Copy...", "O", false},
        {"Delete...", "Y", false},
        {"Rename...", "E", false},
        {"Protect/Unprotect...", "C", false},
        {nullptr, "", false},
        {"Change Drive/Directory...", "L", true},
        {"Change Filename Display...", "", false},
        {"Run DOS Command...", "R", false},
        {"Status", "?", true},
        {nullptr, "", false},
        {"Exit WordTsar", "X", true},
    });

    CheckMenuContents(items[1], {
        {"Index...", "I", true},
        {"TOC...", "T", true},
        {"Macros", "\xe2\x96\xba", true},
        {nullptr, "", false},
        {"System Preferences...", "", true},
    });

    CheckMenuContents(items[2], {
        {"MailList", "AM", false},
        {"TelMerge", "AT", false},
        {"Star Exchange", "AS", false},
    });

    REQUIRE(items[3].entries.size() == 4);
    CHECK(items[3].entries[0].title == "Help");
    CHECK(items[3].entries[0].shortcut == "F1");
    CHECK(items[3].entries[1].title == "Change Help Level...");
    CHECK(items[3].entries[2].isSeparator == true);
    CHECK(items[3].entries[3].title == "About WordTsar");
    CHECK(items[3].entries[3].enabled == true);

    SUBCASE("hotkey letters follow the reference")
    {
        std::string keys;
        for (const wordstartui::sMenuEntry& entry : items[0].entries)
        {
            if (entry.isSeparator == false)
            {
                keys.push_back(entry.hotKey);
            }
        }
        CHECK(keys == "wdnipkfotecvhrux");
    }
}


TEST_CASE("TUI Opening screen - Opening menu entries run the panel actions")
{
    cWSWordTsar app;
    app.TestGetEditor()->mHelpLevel = 4;
    app.TestEnterOpening();
    const wordstartui::cMenuBar& menu = app.TestGetOpeningMenu();

    SUBCASE("File > New starts a new document")
    {
        app.TestHandleEvent(OpeningText("f"));
        app.TestHandleEvent(OpeningText("w"));
        CHECK(menu.IsOpen() == false);
        CHECK(app.TestInEditor() == true);
        CHECK(app.TestFilename().empty() == true);
    }

    SUBCASE("File > Open Document opens the file list")
    {
        app.TestHandleEvent(OpeningText("f"));
        app.TestHandleEvent(OpeningText("d"));
        CHECK(menu.IsOpen() == false);
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantPrint() == false);
    }

    SUBCASE("File > Print opens the file list to print")
    {
        app.TestHandleEvent(OpeningText("f"));
        app.TestHandleEvent(OpeningText("p"));
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantPrint() == true);
    }

    SUBCASE("File > Change Drive/Directory opens the file list")
    {
        app.TestHandleEvent(OpeningText("f"));
        app.TestHandleEvent(OpeningText("v"));
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantPrint() == false);
    }

    SUBCASE("File > Exit WordTsar exits")
    {
        app.TestHandleEvent(OpeningText("f"));
        app.TestHandleEvent(OpeningText("x"));
        CHECK(app.TestQuitRequested() == true);
    }

    SUBCASE("Utilities > Index opens the file list to index")
    {
        app.TestHandleEvent(OpeningText("u"));
        app.TestHandleEvent(OpeningText("i"));
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantIndex() == true);
    }

    SUBCASE("Utilities > TOC opens the file list for a table of contents")
    {
        app.TestHandleEvent(OpeningText("u"));
        app.TestHandleEvent(OpeningText("t"));
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestOpeningWantTOC() == true);
    }

    SUBCASE("greyed File entries close the menu and do nothing else")
    {
        for (const char* letter : {"n", "k", "f", "o", "t", "e", "c", "h", "r"})
        {
            INFO("letter: ", std::string(letter));
            app.TestHandleEvent(OpeningText("f"));
            REQUIRE(menu.GetOpenMenu() == 0);
            CHECK(app.TestHandleEvent(OpeningText(letter)) == true);
            CHECK(menu.IsOpen() == false);
        }
        CHECK(app.TestOpeningBrowserFocus() == false);
        CHECK(app.TestInOpening() == true);
        CHECK(app.TestQuitRequested() == false);
    }

    SUBCASE("Enter on a greyed Additional entry closes the menu")
    {
        app.TestHandleEvent(OpeningText("a"));
        REQUIRE(menu.GetOpenMenu() == 2);
        CHECK(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER)) == true);
        CHECK(menu.IsOpen() == false);
        CHECK(app.TestOpeningBrowserFocus() == false);
        CHECK(app.TestInOpening() == true);
        CHECK(app.TestQuitRequested() == false);
    }
}


namespace
{

/////////////////////////////////////////////////////////////////////////////
///
/// @brief Dialog host that feeds queued events to modal dialogs, cancels
///        when the queue is empty, and counts the dialogs it runs.
///
/////////////////////////////////////////////////////////////////////////////
class cCountingHost : public iWSDialogHost
{
public:
    void QueueText(const std::string& text)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_TEXT;
        event.textUtf8 = text;
        mEvents.push_back(event);
    }

    void QueueEnter(void)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_SPECIAL;
        event.special = wordstartui::SPECIAL_KEY_ENTER;
        mEvents.push_back(event);
    }

    void HostRunModal(wordstartui::cDialog& dialog) override
    {
        mModals = mModals + 1;
        dialog.FocusFirst();
        while (dialog.GetResult() == wordstartui::DIALOG_RESULT_NONE)
        {
            if (mEvents.empty() == true)
            {
                dialog.SetResult(wordstartui::DIALOG_RESULT_CANCEL);
                break;
            }
            dialog.HandleEvent(mEvents.front());
            mEvents.pop_front();
        }
    }

    void HostRunModalRaw(
        const std::function<void(wordstartui::cScreen&, const wordstartui::cTheme&)>& draw,
        const std::function<bool(const wordstartui::sInputEvent&)>& handle) override
    {
        (void)draw;
        (void)handle;
        mModals = mModals + 1;
    }

    const wordstartui::cTheme& HostTheme(void) override
    {
        return mTheme;
    }

    wordstartui::sTerminalSize HostScreenSize(void) override
    {
        wordstartui::sTerminalSize size;
        size.rows = 25;
        size.cols = 80;
        return size;
    }

    wordstartui::sTerminalCapabilities HostCapabilities(void) override
    {
        wordstartui::sTerminalCapabilities caps{};
        return caps;
    }

    void HostShowLoadProgress(const std::string& message, int percent) override
    {
        (void)message;
        (void)percent;
    }

    void HostHideLoadProgress(void) override
    {
    }

    int mModals = 0;

private:
    std::deque<wordstartui::sInputEvent> mEvents;
    wordstartui::cTheme mTheme;
};

}


TEST_CASE("TUI help level - F1 F1 prompts for a level below 4 only")
{
    cWSWordTsar app;
    cWSEditorCtrl* editor = app.TestGetEditor();
    cCountingHost host;
    editor->SetDialogHost(&host);
    cWordStarInput input(editor);

    SUBCASE("level 4")
    {
        editor->mHelpLevel = 4;
        input.HandleSpecialKey(SPECIAL_F1);
        input.HandleSpecialKey(SPECIAL_F1);
        CHECK(host.mModals == 0);
        CHECK(editor->mHelpLevel == 4);
    }

    SUBCASE("level 3")
    {
        editor->mHelpLevel = 3;
        input.HandleSpecialKey(SPECIAL_F1);
        input.HandleSpecialKey(SPECIAL_F1);
        CHECK(host.mModals == 1);
        CHECK(editor->mHelpLevel == 3);
    }
}


TEST_CASE("TUI Opening screen - Help menu entries")
{
    cWSWordTsar app;
    cWSEditorCtrl* editor = app.TestGetEditor();
    cCountingHost host;
    editor->SetDialogHost(&host);
    editor->mHelpLevel = 4;
    app.TestEnterOpening();

    const std::vector<wordstartui::sMenuItem>& items = app.TestGetOpeningMenu().GetItems();
    REQUIRE(items.size() == 4);
    REQUIRE(items[3].entries.size() == 4);
    CHECK(items[3].entries[0].enabled == true);
    CHECK(static_cast<bool>(items[3].entries[0].callback) == true);
    CHECK(items[3].entries[1].enabled == true);

    SUBCASE("Change Help Level sets the level")
    {
        host.QueueText("3");
        host.QueueEnter();
        app.TestHandleEvent(OpeningText("h"));
        app.TestHandleEvent(OpeningText("c"));
        CHECK(host.mModals == 1);
        CHECK(editor->mHelpLevel == 3);
        CHECK(app.TestGetOpeningMenu().IsOpen() == false);
        CHECK(app.TestInOpening() == true);
    }
}


TEST_CASE("TUI edit screen - Help menu has Help and Change Help Level")
{
    cWSWordTsar app;
    app.TestBuildMenus();
    const std::vector<wordstartui::sMenuItem>& items = app.TestGetMenu().GetItems();
    REQUIRE(items.empty() == false);
    const wordstartui::sMenuItem& help = items.back();
    REQUIRE(help.title == "Help");
    REQUIRE(help.entries.size() == 4);
    CHECK(help.entries[0].title == "Help");
    CHECK(help.entries[0].shortcut == "F1");
    CHECK(help.entries[0].enabled == true);
    CHECK(help.entries[1].title == "Change Help Level...");
    CHECK(help.entries[1].enabled == true);
    CHECK(help.entries[2].isSeparator == true);
    CHECK(help.entries[3].title == "About WordTsar");

    SUBCASE("Change Help Level sets the level")
    {
        cWSEditorCtrl* editor = app.TestGetEditor();
        cCountingHost host;
        editor->SetDialogHost(&host);
        editor->mHelpLevel = 3;
        app.TestEnterOpening();
        app.TestHandleEvent(OpeningText("s"));
        REQUIRE(app.TestInEditor() == true);

        host.QueueText("4");
        host.QueueEnter();
        app.TestHandleEvent(OpeningAltText("h"));
        app.TestHandleEvent(OpeningText("c"));
        CHECK(host.mModals == 1);
        CHECK(editor->mHelpLevel == 4);
    }
}


TEST_CASE("TUI edit screen - Insert menu Mark for Index inserts an index mark")
{
    cWSWordTsar app;
    app.TestBuildMenus();
    const std::vector<wordstartui::sMenuItem>& items = app.TestGetMenu().GetItems();
    auto insert = std::find_if(items.begin(), items.end(),
                               [](const wordstartui::sMenuItem& item) { return item.title == "Insert"; });
    REQUIRE(insert != items.end());
    auto index = std::find_if(insert->entries.begin(), insert->entries.end(),
                              [](const wordstartui::sMenuEntry& entry) { return entry.title == "Index/TOC Entry"; });
    REQUIRE(index != insert->entries.end());
    REQUIRE(index->submenu.size() >= 3);
    CHECK(index->submenu[1].title == "Index Entry...");
    CHECK(index->submenu[2].title == "Mark for Index");
    CHECK(index->submenu[2].shortcut == "^PK");
    REQUIRE(static_cast<bool>(index->submenu[2].callback) == true);

    index->submenu[2].callback();
    cDocument* doc = app.TestGetEditor()->GetDocument();
    CHECK(doc->GetControlChar(0) == STYLE_INDEX);
}


TEST_CASE("TUI edit screen - Insert menu Page Break puts .pa on a line of its own above the cursor's line")
{
    cWSWordTsar app;
    app.TestBuildMenus();
    const std::vector<wordstartui::sMenuItem>& items = app.TestGetMenu().GetItems();
    auto insert = std::find_if(items.begin(), items.end(),
                               [](const wordstartui::sMenuItem& item) { return item.title == "Insert"; });
    REQUIRE(insert != items.end());
    REQUIRE(insert->entries.empty() == false);
    REQUIRE(insert->entries[0].title == "Page Break");

    cWSEditorCtrl* editor = app.TestGetEditor();
    cDocument* doc = editor->GetDocument();
    for (bool insertMode : {true, false})
    {
        CAPTURE(insertMode);
        doc->Clear();
        doc->Insert("zero\rone two");
        doc->SetPosition(8);
        editor->LayoutDocument(true);
        editor->mInsertMode = insertMode;

        insert->entries[0].callback();
        CHECK(doc->GetPlainText(0, doc->GetTextSize(), "\n") == "zero\n.pa\none two");
    }
}


namespace
{

// A scratch directory removed again when the test ends.
struct sBrowserDir
{
    std::filesystem::path path;

    explicit sBrowserDir(const std::string& tag)
    {
        const long long stamp = static_cast<long long>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        path = std::filesystem::temp_directory_path() /
               ("wt-browser-" + tag + "-" + std::to_string(stamp));
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }

    ~sBrowserDir(void)
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    void Folder(const std::string& name) const
    {
        std::filesystem::create_directories(path / name);
    }

    void File(const std::string& name, size_t bytes) const
    {
        std::ofstream out(path / name, std::ios::binary);
        out << std::string(bytes, 'x');
    }
};

// Cells [col, col + count) of a row, joined.
std::string CellRun(const wordstartui::cScreen& screen, int row, int col, int count)
{
    std::string text;
    for (int index = 0; index < count; ++index)
    {
        const wordstartui::sCell* cell = screen.GetCell(row, col + index);
        text += (cell != nullptr) ? cell->textUtf8 : std::string("?");
    }
    return text;
}

wordstartui::sRect BrowserRect(int row, int rows)
{
    wordstartui::sRect rect{};
    rect.row = row;
    rect.col = 0;
    rect.rows = rows;
    rect.cols = 80;
    return rect;
}

wordstartui::sInputEvent BrowserClick(int row, int col)
{
    wordstartui::sInputEvent event{};
    event.type = wordstartui::INPUT_TYPE_MOUSE;
    event.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
    event.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
    event.mouseRow = row;
    event.mouseCol = col;
    return event;
}

const char* const kBar = "\xe2\x94\x82";   // U+2502

}


TEST_CASE("TUI file browser - size text")
{
    CHECK(wsui::cFileBrowser::FormatSize(6) == ".0k");
    CHECK(wsui::cFileBrowser::FormatSize(57) == ".1k");
    CHECK(wsui::cFileBrowser::FormatSize(307) == ".3k");
    CHECK(wsui::cFileBrowser::FormatSize(838) == ".8k");
    CHECK(wsui::cFileBrowser::FormatSize(1024) == "1.0k");
    CHECK(wsui::cFileBrowser::FormatSize(1664) == "1.7k");
    CHECK(wsui::cFileBrowser::FormatSize(4872) == "4.9k");
    CHECK(wsui::cFileBrowser::FormatSize(9949) == "9.9k");
    CHECK(wsui::cFileBrowser::FormatSize(9950) == "10k");
    CHECK(wsui::cFileBrowser::FormatSize(13696) == "14k");
    CHECK(wsui::cFileBrowser::FormatSize(41856) == "42k");
    CHECK(wsui::cFileBrowser::FormatSize(327403) == "327k");
    CHECK(wsui::cFileBrowser::FormatSize(999499) == "999k");
    CHECK(wsui::cFileBrowser::FormatSize(999500) == "1.0M");
    CHECK(wsui::cFileBrowser::FormatSize(1234567) == "1.2M");
    CHECK(wsui::cFileBrowser::FormatSize(999949999) == "999.9M");
    CHECK(wsui::cFileBrowser::FormatSize(999950000) == "1.0G");
    CHECK(wsui::cFileBrowser::FormatSize(1100000000ULL) == "1.1G");
}


TEST_CASE("TUI file browser - a long name keeps its extension")
{
    CHECK(wsui::cFileBrowser::ShortenName("short.txt", 12) == "short.txt");
    CHECK(wsui::cFileBrowser::ShortenName("ABCDEFGHIJKLMNOPQRSTUVWXYZ.txt", 12) == "ABCDEFG\xe2\x80\xa6.txt");
    CHECK(wsui::cFileBrowser::ShortenName("abcdefghijklmnopqrstuvwxyz0123", 15) == "abcdefghijklmn\xe2\x80\xa6");
    CHECK(wsui::cFileBrowser::ShortenName("name.averylongextension", 12) == "name.averyl\xe2\x80\xa6");
}


TEST_CASE("TUI file browser - WordStar layout fills each row across four columns")
{
    sBrowserDir dir("layout");
    dir.Folder("alpha");
    dir.Folder("beta");
    dir.File("big.dat", 327403);
    dir.File("small.txt", 307);
    dir.File("tiny.bat", 6);
    dir.File("zeta.ws", 1664);

    wsui::cFileBrowser browser;
    browser.SetWordStarLayout(true);
    browser.SetDirectory(dir.path.string());
    browser.SetBounds(BrowserRect(8, 16));

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    wordstartui::cTheme theme;
    browser.Draw(screen, theme, false);

    // Row 0: "..", alpha, beta, big.dat.
    CHECK(CellRun(screen, 8, 0, 1) == " ");
    CHECK(CellRun(screen, 8, 1, 3) == ".. ");
    CHECK(CellRun(screen, 8, 17, 1) == "/");
    CHECK(CellRun(screen, 8, 18, 1) == " ");
    CHECK(CellRun(screen, 8, 19, 1) == kBar);
    CHECK(CellRun(screen, 8, 21, 6) == "alpha ");
    CHECK(CellRun(screen, 8, 37, 1) == "/");
    CHECK(CellRun(screen, 8, 39, 1) == kBar);
    CHECK(CellRun(screen, 8, 41, 5) == "beta ");
    CHECK(CellRun(screen, 8, 57, 1) == "/");
    CHECK(CellRun(screen, 8, 59, 1) == kBar);
    CHECK(CellRun(screen, 8, 61, 7) == "big.dat");
    CHECK(CellRun(screen, 8, 73, 5) == " 327k");
    CHECK(CellRun(screen, 8, 78, 2) == "  ");

    // Row 1: the remaining files, sizes ending at column 17 + 20k.
    CHECK(CellRun(screen, 9, 1, 9) == "small.txt");
    CHECK(CellRun(screen, 9, 14, 4) == " .3k");
    CHECK(CellRun(screen, 9, 19, 1) == kBar);
    CHECK(CellRun(screen, 9, 21, 8) == "tiny.bat");
    CHECK(CellRun(screen, 9, 34, 4) == " .0k");
    CHECK(CellRun(screen, 9, 41, 7) == "zeta.ws");
    CHECK(CellRun(screen, 9, 54, 4) == "1.7k");

    SUBCASE("long names are cut before the extension")
    {
        sBrowserDir longDir("long");
        longDir.Folder("abcdefghijklmnopqrstuvwxyz0123");
        longDir.File("ABCDEFGHIJKLMNOPQRSTUVWXYZ.txt", 1664);
        browser.SetDirectory(longDir.path.string());
        browser.Draw(screen, theme, false);

        CHECK(CellRun(screen, 8, 21, 16) == "abcdefghijklmn\xe2\x80\xa6 ");
        CHECK(CellRun(screen, 8, 37, 1) == "/");
        CHECK(CellRun(screen, 8, 41, 13) == "ABCDEFG\xe2\x80\xa6.txt ");
        CHECK(CellRun(screen, 8, 54, 4) == "1.7k");
    }
}


TEST_CASE("TUI file browser - the Open and Save layout is unchanged")
{
    // "..", two folders and ten files: 13 entries, 6 columns of 12, 3 rows.
    sBrowserDir dir("classic");
    dir.Folder("alpha");
    dir.Folder("beta");
    for (int index = 0; index < 10; ++index)
    {
        char name[16];
        std::snprintf(name, sizeof(name), "f%02d.txt", index);
        dir.File(name, 100);
    }

    wsui::cFileBrowser browser;
    browser.SetDirectory(dir.path.string());
    browser.SetBounds(BrowserRect(8, 3));

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    wordstartui::cTheme theme;
    browser.Draw(screen, theme, false);

    // Column-major: entries fill down each column first, names at column 0.
    CHECK(CellRun(screen, 8, 0, 3) == "../");
    CHECK(CellRun(screen, 9, 0, 6) == "alpha/");
    CHECK(CellRun(screen, 10, 0, 5) == "beta/");
    CHECK(CellRun(screen, 8, 12, 7) == "f00.txt");
    CHECK(CellRun(screen, 9, 12, 7) == "f01.txt");
    CHECK(CellRun(screen, 8, 24, 7) == "f03.txt");
    CHECK(CellRun(screen, 8, 19, 1) != kBar);

    browser.HandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
    CHECK(browser.GetSelectedName() == "alpha/");
    browser.HandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_RIGHT));
    CHECK(browser.GetSelectedName() == "f01.txt");
}


TEST_CASE("TUI file browser - WordStar layout navigation")
{
    // "..", d1-d3 and f00-f25: 30 entries in 8 rows of 4; 3 rows visible.
    sBrowserDir dir("nav");
    dir.Folder("d1");
    dir.Folder("d2");
    dir.Folder("d3");
    for (int index = 0; index < 26; ++index)
    {
        char name[16];
        std::snprintf(name, sizeof(name), "f%02d.txt", index);
        dir.File(name, 100);
    }

    wsui::cFileBrowser browser;
    browser.SetWordStarLayout(true);
    browser.SetDirectory(dir.path.string());
    browser.SetBounds(BrowserRect(10, 3));

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    wordstartui::cTheme theme;

    auto key = [&](wordstartui::eSpecialKey special)
    {
        return browser.HandleEvent(OpeningSpecial(special));
    };

    REQUIRE(browser.GetSelectedName() == "../");

    SUBCASE("arrow keys move across and down the rows")
    {
        key(wordstartui::SPECIAL_KEY_ARROW_RIGHT);
        CHECK(browser.GetSelectedName() == "d1/");
        key(wordstartui::SPECIAL_KEY_ARROW_DOWN);
        CHECK(browser.GetSelectedName() == "f01.txt");
        key(wordstartui::SPECIAL_KEY_ARROW_LEFT);
        CHECK(browser.GetSelectedName() == "f00.txt");
        key(wordstartui::SPECIAL_KEY_ARROW_UP);
        CHECK(browser.GetSelectedName() == "../");
        CHECK(key(wordstartui::SPECIAL_KEY_ARROW_UP) == wsui::cFileBrowser::ACTION_EXIT_TOP);
        key(wordstartui::SPECIAL_KEY_ARROW_LEFT);
        CHECK(browser.GetSelectedName() == "../");
    }

    SUBCASE("Page Down and Page Up move a screen of rows and scroll")
    {
        key(wordstartui::SPECIAL_KEY_PAGE_DOWN);
        CHECK(browser.GetSelectedName() == "f08.txt");
        browser.Draw(screen, theme, true);
        CHECK(CellRun(screen, 12, 1, 7) == "f08.txt");
        CHECK(CellRun(screen, 10, 1, 7) == "f00.txt");

        key(wordstartui::SPECIAL_KEY_PAGE_DOWN);
        CHECK(browser.GetSelectedName() == "f20.txt");
        key(wordstartui::SPECIAL_KEY_PAGE_DOWN);
        CHECK(browser.GetSelectedName() == "f24.txt");
        key(wordstartui::SPECIAL_KEY_PAGE_UP);
        CHECK(browser.GetSelectedName() == "f12.txt");
        key(wordstartui::SPECIAL_KEY_PAGE_UP);
        CHECK(browser.GetSelectedName() == "f00.txt");
        key(wordstartui::SPECIAL_KEY_PAGE_UP);
        CHECK(browser.GetSelectedName() == "../");
    }

    SUBCASE("Home and End go to the first and last entry and scroll")
    {
        key(wordstartui::SPECIAL_KEY_END);
        CHECK(browser.GetSelectedName() == "f25.txt");
        browser.Draw(screen, theme, true);
        CHECK(CellRun(screen, 12, 21, 7) == "f25.txt");
        CHECK(CellRun(screen, 12, 1, 7) == "f24.txt");

        key(wordstartui::SPECIAL_KEY_HOME);
        CHECK(browser.GetSelectedName() == "../");
        browser.Draw(screen, theme, true);
        CHECK(CellRun(screen, 10, 1, 2) == "..");
    }

    SUBCASE("a click picks the entry under the mouse")
    {
        browser.Draw(screen, theme, true);
        CHECK(browser.HandleEvent(BrowserClick(11, 45)) == wsui::cFileBrowser::ACTION_FILE);
        CHECK(std::filesystem::path(browser.GetSelectedFile()).filename() == "f02.txt");
    }

    SUBCASE("a click after scrolling picks the scrolled entry")
    {
        key(wordstartui::SPECIAL_KEY_END);
        browser.Draw(screen, theme, true);
        CHECK(browser.HandleEvent(BrowserClick(10, 1)) == wsui::cFileBrowser::ACTION_FILE);
        CHECK(std::filesystem::path(browser.GetSelectedFile()).filename() == "f16.txt");
    }

    SUBCASE("a typed letter jumps to the next name")
    {
        browser.HandleEvent(OpeningText("f"));
        CHECK(browser.GetSelectedName() == "f00.txt");
        browser.HandleEvent(OpeningText("d"));
        CHECK(browser.GetSelectedName() == "d1/");
    }
}


TEST_CASE("TUI Opening screen - the file list uses the WordStar layout")
{
    cWSWordTsar app;
    app.TestGetEditor()->mHelpLevel = 4;
    app.TestEnterOpening();

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    CHECK(CellRun(screen, 8, 0, 4) == " .. ");
    CHECK(CellRun(screen, 8, 17, 1) == "/");
    CHECK(CellRun(screen, 8, 19, 1) == kBar);
    CHECK(CellRun(screen, 8, 39, 1) == kBar);
    CHECK(CellRun(screen, 8, 59, 1) == kBar);
}


TEST_CASE("TUI file browser - free space text")
{
    CHECK(wsui::cFileBrowser::FormatFreeSpace(512345678) == "512M");
    CHECK(wsui::cFileBrowser::FormatFreeSpace(999499999) == "999M");
    CHECK(wsui::cFileBrowser::FormatFreeSpace(999500000) == "1.0G");
    CHECK(wsui::cFileBrowser::FormatFreeSpace(2013000000ULL) == "2.0G");
    CHECK(wsui::cFileBrowser::FormatFreeSpace(1234567890123ULL) == "1234.6G");

    CHECK(wsui::cFileBrowser::FreeSpace("/no/such/wordtsar/folder") == "");
    std::error_code ec;
    std::filesystem::space_info space = std::filesystem::space("/", ec);
    REQUIRE(!ec);
    CHECK(wsui::cFileBrowser::FreeSpace("/") == wsui::cFileBrowser::FormatFreeSpace(space.available));
}


namespace
{

// True when every cell of the row holds the glyph.
bool RowIsFilledWith(const wordstartui::cScreen& screen, int row, const std::string& glyph)
{
    for (int col = 0; col < screen.GetCols(); ++col)
    {
        if (CellRun(screen, row, col, 1) != glyph)
        {
            return false;
        }
    }
    return true;
}

const char* const kUpperHalf = "\xe2\x96\x80";   // U+2580
const char* const kLowerHalf = "\xe2\x96\x84";   // U+2584

void CheckOpeningHeader(const wordstartui::cScreen& screen, int row, const std::string& directory)
{
    CHECK(CellRun(screen, row, 0, 11) == " Filenames:");
    std::string path = "Path: " + directory + "  " + wsui::cFileBrowser::FreeSpace(directory) + " free";
    CHECK(CellRun(screen, row, 21, static_cast<int>(path.size())) == path);
    CHECK(CellRun(screen, row, 71, 1) == "\xe2\x96\xb2");   // U+25B2
    CHECK(CellRun(screen, row, 73, 1) == "\xe2\x96\xbc");   // U+25BC
    CHECK(CellRun(screen, row, 75, 1) == "\xe2\x86\x91");   // U+2191
    CHECK(CellRun(screen, row, 77, 1) == "\xe2\x86\x93");   // U+2193
}

}


TEST_CASE("TUI Opening screen - help level 4 header and bars")
{
    cWSWordTsar app;
    app.TestGetEditor()->mHelpLevel = 4;
    app.TestEnterOpening();
    app.TestSetOpeningDirectory("/");

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    CHECK(RowIsFilledWith(screen, 6, kUpperHalf) == true);
    CheckOpeningHeader(screen, 7, "/");
    CHECK(CellRun(screen, 8, 1, 2) == "..");
    CHECK(RowIsFilledWith(screen, 24, kLowerHalf) == true);

    SUBCASE("a long path is cut at its start and stops before the arrows")
    {
        sBrowserDir dir("a-folder-with-a-long-name-for-the-path-line");
        app.TestSetOpeningDirectory(dir.path.string());
        app.TestDrawOpening(screen);

        std::string row = CellRun(screen, 7, 21, 50);
        CHECK(row.rfind("Path: \xe2\x80\xa6", 0) == 0);
        CHECK(row.find(" free") != std::string::npos);
        CHECK(CellRun(screen, 7, 70, 2) == " \xe2\x96\xb2");
    }
}


TEST_CASE("TUI Opening screen - help level 3 header and bars")
{
    cWSWordTsar app;
    app.TestGetEditor()->mHelpLevel = 3;
    app.TestEnterOpening();
    app.TestSetOpeningDirectory("/");

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    // Row 13 is a single line, row 14 the header, rows 15 to 23 the list.
    CHECK(RowIsFilledWith(screen, 13, "\xe2\x94\x80") == true);   // U+2500
    CheckOpeningHeader(screen, 14, "/");
    CHECK(CellRun(screen, 15, 1, 2) == "..");
    CHECK(CellRun(screen, 15, 19, 1) == kBar);
    CHECK(RowIsFilledWith(screen, 24, kLowerHalf) == true);
}


namespace
{

wordstartui::cScreen DrawLevel3Opening(cWSWordTsar& app)
{
    app.TestGetEditor()->mHelpLevel = 3;
    app.TestEnterOpening();
    app.TestSetOpeningDirectory("/");

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);
    return screen;
}

}


TEST_CASE("TUI Opening screen - help level 3 C label reads protect/unprotect a file")
{
    cWSWordTsar app;
    wordstartui::cScreen screen = DrawLevel3Opening(app);
    CHECK(ScreenHasText(screen, "C protect/unprotect a file") == true);
}


TEST_CASE("TUI Opening screen - help level 3 own entries sit on row 12 with letters")
{
    cWSWordTsar app;
    wordstartui::cScreen screen = DrawLevel3Opening(app);

    std::string row12 = MenuRowText(screen, 12);
    CHECK(row12.find("G recent files") != std::string::npos);
    CHECK(row12.find("V preferences") != std::string::npos);
    CHECK(ScreenHasText(screen, "  recent files") == false);
    CHECK(ScreenHasText(screen, "  preferences") == false);

    eOpeningAction action{};
    CHECK(app.TestOpeningKeyAction('g', action) == true);
    CHECK(action == eOpeningAction::RECENT_FILES);
    CHECK(app.TestOpeningKeyAction('V', action) == true);
    CHECK(action == eOpeningAction::PREFERENCES);

    SUBCASE("help level 4 leaves G and V unbound")
    {
        app.TestGetEditor()->mHelpLevel = 4;
        CHECK(app.TestOpeningKeyAction('g', action) == false);
        CHECK(app.TestOpeningKeyAction('v', action) == false);
    }
}


TEST_CASE("TUI Opening screen - help level 3 A is additional and W is about WordTsar")
{
    cWSWordTsar app;
    wordstartui::cScreen screen = DrawLevel3Opening(app);

    CHECK(ScreenHasText(screen, "A additional") == true);
    CHECK(ScreenHasText(screen, "A about") == false);
    CHECK(MenuRowText(screen, 12).find("W about WordTsar") != std::string::npos);

    eOpeningAction action{};
    CHECK(app.TestOpeningKeyAction('w', action) == true);
    CHECK(action == eOpeningAction::ABOUT);

    // The Additional programs are not available: A does nothing.
    REQUIRE(app.TestOpeningKeyAction('a', action) == false);
    CHECK(app.TestHandleEvent(OpeningText("a")) == true);
    CHECK(app.TestInOpening() == true);
    CHECK(app.TestOpeningBrowserFocus() == false);
    CHECK(app.TestQuitRequested() == false);

    SUBCASE("help level 4 leaves W unbound")
    {
        app.TestGetEditor()->mHelpLevel = 4;
        CHECK(app.TestOpeningKeyAction('w', action) == false);
    }
}


TEST_CASE("TUI Opening screen - help level 3 columns follow the WordStar layout")
{
    cWSWordTsar app;
    wordstartui::cScreen screen = DrawLevel3Opening(app);

    // Letters at columns 6 and 43, labels at 8 and 45, F1 at 5 and 6.
    CHECK(CellRun(screen, 2, 4, 19) == "  D open a document");
    CHECK(CellRun(screen, 10, 4, 17) == "  X exit WordTsar");
    CHECK(CellRun(screen, 11, 4, 8) == " F1 help");
    CHECK(CellRun(screen, 2, 41, 26) == "  L change drive/directory");
    CHECK(CellRun(screen, 10, 41, 14) == "  A additional");
    CHECK(CellRun(screen, 11, 41, 18) == "  ? display status");
}


TEST_CASE("TUI Opening screen - help level 3 title row and box")
{
    cWSWordTsar app;
    wordstartui::cScreen screen = DrawLevel3Opening(app);
    const std::string line = "\xe2\x94\x80";   // U+2500
    const std::string side = "\xe2\x94\x82";   // U+2502

    // Row 0: the name centred in a fill of upper half blocks.
    CHECK(CellRun(screen, 0, 0, 1) == kUpperHalf);
    CHECK(CellRun(screen, 0, 35, 10) == " WordTsar ");
    CHECK(CellRun(screen, 0, 79, 1) == kUpperHalf);

    // Row 1: top border with the menu name in it.
    CHECK(CellRun(screen, 1, 0, 1) == "\xe2\x94\x8c");    // U+250C
    CHECK(CellRun(screen, 1, 1, 1) == line);
    CHECK(CellRun(screen, 1, 26, 27) == line + " O P E N I N G   M E N U " + line);
    CHECK(CellRun(screen, 1, 79, 1) == "\xe2\x94\x90");   // U+2510

    for (int row = 2; row <= 11; ++row)
    {
        INFO("row ", row);
        CHECK(CellRun(screen, row, 0, 1) == side);
        CHECK(CellRun(screen, row, 79, 1) == side);
    }

    // Row 12: bottom border carrying WordTsar's own entries.
    CHECK(CellRun(screen, 12, 0, 2) == "\xe2\x94\x94" + line);   // U+2514
    CHECK(CellRun(screen, 12, 78, 2) == line + "\xe2\x94\x98");  // U+2518
    std::string bottom = MenuRowText(screen, 12);
    CHECK(bottom.find(line + " G recent files " + line + line + " V preferences " +
                      line + line + " W about WordTsar " + line) != std::string::npos);
}



namespace
{

wordstartui::sInputEvent MenuAlt(char letter)
{
    wordstartui::sInputEvent event{};
    event.type = wordstartui::INPUT_TYPE_TEXT;
    event.alt = true;
    event.textUtf8 = std::string(1, letter);
    return event;
}

// Draw a copy of the menu bar on row 1 of a 25x80 screen with one menu open.
wordstartui::cScreen DrawOpenMenu(wordstartui::cMenuBar menu, char letter)
{
    wordstartui::sRect bounds{};
    bounds.row = 1;
    bounds.col = 0;
    bounds.rows = 1;
    bounds.cols = 80;
    menu.SetBounds(bounds);
    menu.HandleEvent(MenuAlt(letter));
    REQUIRE(menu.IsOpen() == true);

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    wordstartui::cTheme theme;
    menu.Draw(screen, theme);
    return screen;
}

}


TEST_CASE("TUI menu bar - a shortcut is placed by its display width")
{
    wordstartui::cMenuBar menu;
    int util = menu.AddMenu("Utilities", 'u');
    menu.AddSubItem(util, "&Index...  I", [](void) {});
    menu.AddSubItem(util, "&Macros  \xe2\x96\xba", [](void) {});   // U+25BA

    wordstartui::cScreen screen = DrawOpenMenu(menu, 'u');

    // Box columns 1 to 15; both shortcuts end directly before the border.
    CHECK(CellRun(screen, 2, 15, 1) == "\xe2\x94\x90");
    CHECK(CellRun(screen, 3, 13, 3) == " I\xe2\x94\x82");
    CHECK(CellRun(screen, 4, 13, 3) == " \xe2\x96\xba\xe2\x94\x82");
}


TEST_CASE("TUI Opening screen - pull-down boxes follow the WordStar layout")
{
    cWSWordTsar app;
    const wordstartui::cMenuBar& opening = app.TestGetOpeningMenu();
    const std::string corner = "\xe2\x94\x8c";   // U+250C
    const std::string side = "\xe2\x94\x82";     // U+2502

    SUBCASE("File")
    {
        wordstartui::cScreen screen = DrawOpenMenu(opening, 'f');
        CHECK(CellRun(screen, 2, 0, 1) == corner);
        CHECK(CellRun(screen, 2, 31, 1) == "\xe2\x94\x90");
        CHECK(CellRun(screen, 3, 0, 5) == side + " New");
        CHECK(CellRun(screen, 3, 28, 4) == " S " + side);
        CHECK(CellRun(screen, 17, 28, 4) == " L " + side);
        CHECK(CellRun(screen, 18, 2, 26) == "Change Filename Display...");
        CHECK(CellRun(screen, 18, 28, 4) == "   " + side);
        CHECK(CellRun(screen, 22, 28, 4) == " X " + side);
    }

    SUBCASE("Utilities")
    {
        wordstartui::cScreen screen = DrawOpenMenu(opening, 'u');
        // Letters at column 24 with the triangle one column right of them;
        // System Preferences... sets the right border.
        CHECK(CellRun(screen, 2, 7, 1) == corner);
        CHECK(CellRun(screen, 2, 31, 1) == "\xe2\x94\x90");
        CHECK(CellRun(screen, 3, 9, 8) == "Index...");
        CHECK(CellRun(screen, 3, 23, 3) == " I ");
        CHECK(CellRun(screen, 4, 23, 3) == " T ");
        CHECK(CellRun(screen, 5, 23, 4) == "  \xe2\x96\xba ");
        CHECK(CellRun(screen, 3, 26, 6) == "     " + side);
        CHECK(CellRun(screen, 7, 9, 21) == "System Preferences...");
        CHECK(CellRun(screen, 7, 30, 2) == " " + side);
    }

    SUBCASE("Additional")
    {
        wordstartui::cScreen screen = DrawOpenMenu(opening, 'a');
        CHECK(CellRun(screen, 2, 19, 1) == corner);
        CHECK(CellRun(screen, 2, 38, 1) == "\xe2\x94\x90");
        CHECK(CellRun(screen, 3, 21, 8) == "MailList");
        CHECK(CellRun(screen, 3, 34, 5) == " AM " + side);
        CHECK(CellRun(screen, 5, 21, 13) == "Star Exchange");
        CHECK(CellRun(screen, 5, 34, 5) == " AS " + side);
    }

    SUBCASE("Help")
    {
        wordstartui::cScreen screen = DrawOpenMenu(opening, 'h');
        // The box ends at the screen edge with F1 directly against the border.
        CHECK(CellRun(screen, 2, 52, 1) == corner);
        CHECK(CellRun(screen, 2, 79, 1) == "\xe2\x94\x90");
        CHECK(CellRun(screen, 3, 54, 4) == "Help");
        CHECK(CellRun(screen, 3, 76, 4) == " F1" + side);
    }
}


TEST_CASE("TUI menu bar - edit-screen pull-downs keep the shortcut at the border")
{
    cWSWordTsar app;
    app.TestBuildMenus();
    const wordstartui::cMenuBar& menu = app.TestGetMenu();
    const std::vector<wordstartui::sMenuItem>& items = menu.GetItems();

    for (const wordstartui::sMenuItem& item : items)
    {
        if (item.entries.empty() == true)
        {
            continue;
        }
        INFO("menu: ", item.title);
        wordstartui::cScreen screen = DrawOpenMenu(menu, item.hotKey);

        // The box opens at the title's column unless it is pushed left by
        // the right edge of the screen.
        int left = -1;
        int right = -1;
        for (int col = 0; col < 80; ++col)
        {
            if (CellRun(screen, 2, col, 1) == "\xe2\x94\x8c")
            {
                left = col;
            }
            if (CellRun(screen, 2, col, 1) == "\xe2\x94\x90")
            {
                right = col;
            }
        }
        REQUIRE(left >= 0);
        REQUIRE(right > left);
        const int titleCol = static_cast<int>(MenuRowText(screen, 1).find(item.title));
        CHECK(((left == titleCol) || (right == 79)) == true);

        for (size_t index = 0; index < item.entries.size(); ++index)
        {
            const wordstartui::sMenuEntry& entry = item.entries[index];
            if (entry.shortcut.empty() == true)
            {
                continue;
            }
            const int width = static_cast<int>(entry.shortcut.size());
            CHECK(CellRun(screen, 3 + static_cast<int>(index), right - width, width) == entry.shortcut);
        }
    }
}


namespace
{

wordstartui::cScreen DrawOpenMenuWithTheme(wordstartui::cMenuBar menu, char letter, const wordstartui::cTheme& theme)
{
    wordstartui::sRect bounds{};
    bounds.row = 1;
    bounds.col = 0;
    bounds.rows = 1;
    bounds.cols = 80;
    menu.SetBounds(bounds);
    menu.HandleEvent(MenuAlt(letter));
    REQUIRE(menu.IsOpen() == true);

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    menu.Draw(screen, theme);
    return screen;
}

const wordstartui::sCell& CellAt(const wordstartui::cScreen& screen, int row, int col)
{
    const wordstartui::sCell* cell = screen.GetCell(row, col);
    REQUIRE(cell != nullptr);
    return *cell;
}

}


TEST_CASE("TUI menu bar - the highlighted entry's hotkey uses the highlighted hotkey colours")
{
    wordstartui::sThemePalette palette = wordstartui::cTheme::GetDefaultPalette();
    palette.menuFg = wordstartui::MakeRgb(0, 0, 0);
    palette.menuBg = wordstartui::MakeRgb(170, 170, 170);
    palette.menuAccelFg = wordstartui::MakeRgb(85, 85, 255);
    palette.menuAccelBg = wordstartui::MakeRgb(170, 170, 170);
    palette.menuActiveFg = wordstartui::MakeRgb(170, 170, 170);
    palette.menuActiveBg = wordstartui::MakeRgb(0, 0, 0);
    palette.menuActiveAccelFg = wordstartui::MakeRgb(11, 12, 13);
    palette.menuActiveAccelBg = wordstartui::MakeRgb(14, 15, 16);
    wordstartui::cTheme theme;
    theme.LoadPalette(palette);

    wordstartui::cMenuBar menu;
    int file = menu.AddMenu("File", 'f');
    menu.AddSubItem(file, "&Alpha", [](void) {});
    menu.AddSubItem(file, "&Beta", [](void) {});

    wordstartui::cScreen screen = DrawOpenMenuWithTheme(menu, 'f', theme);

    // Highlighted entry on row 3: its letter in the new pair, the rest in the
    // menu highlight colours.
    const wordstartui::sCell& hot = CellAt(screen, 3, 3);
    CHECK(hot.textUtf8 == "A");
    CHECK(hot.style.fg == wordstartui::MakeRgb(11, 12, 13));
    CHECK(hot.style.bg == wordstartui::MakeRgb(14, 15, 16));
    const wordstartui::sCell& rest = CellAt(screen, 3, 4);
    CHECK(rest.style.fg == wordstartui::MakeRgb(170, 170, 170));
    CHECK(rest.style.bg == wordstartui::MakeRgb(0, 0, 0));

    // Other entry on row 4: its letter in the accelerator colour on the menu.
    const wordstartui::sCell& other = CellAt(screen, 4, 3);
    CHECK(other.textUtf8 == "B");
    CHECK(other.style.fg == wordstartui::MakeRgb(85, 85, 255));
    CHECK(other.style.bg == wordstartui::MakeRgb(170, 170, 170));
}


TEST_CASE("TUI Opening screen - WordStar 7 colours for the highlighted hotkey in a pull-down")
{
    cWSWordTsar app;
    cConfig config;
    config.ApplyTUIPalette(cConfig::GetTUIPalettes().back());
    app.TestApplyConfig(config);
    app.TestGetEditor()->mHelpLevel = 4;
    app.TestEnterOpening();
    REQUIRE(app.TestHandleEvent(OpeningText("f")) == true);
    REQUIRE(app.TestGetOpeningMenu().IsOpen() == true);

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    // "New" is highlighted; its hotkey letter "w" sits at column 4.
    const wordstartui::sCell& hot = CellAt(screen, 3, 4);
    CHECK(hot.textUtf8 == "w");
    CHECK(hot.style.fg == wordstartui::MakeRgb(170, 170, 170));
    CHECK(hot.style.bg == wordstartui::MakeRgb(0, 0, 170));
}


namespace
{

const wordstartui::sColor kWs7Black = wordstartui::MakeRgb(0, 0, 0);
const wordstartui::sColor kWs7Blue = wordstartui::MakeRgb(0, 0, 170);
const wordstartui::sColor kWs7Grey = wordstartui::MakeRgb(170, 170, 170);
const wordstartui::sColor kWs7LightBlue = wordstartui::MakeRgb(85, 85, 255);

// An app in the WordStar 7 colour preset on the Opening screen.
void EnterWs7Opening(cWSWordTsar& app, int helpLevel)
{
    cConfig config;
    config.ApplyTUIPalette(cConfig::GetTUIPalettes().back());
    REQUIRE(config.mTuiMenuHighlightAcceleratorBackground.b == 170);
    app.TestApplyConfig(config);
    app.TestGetEditor()->mHelpLevel = helpLevel;
    app.TestEnterOpening();
}

void CheckCellColours(const wordstartui::cScreen& screen, int row, int col,
                      const wordstartui::sColor& fg, const wordstartui::sColor& bg)
{
    const wordstartui::sCell& cell = CellAt(screen, row, col);
    INFO("cell ", row, ",", col, " \"", cell.textUtf8, "\"");
    CHECK(cell.style.fg == fg);
    CHECK(cell.style.bg == bg);
}

}


TEST_CASE("TUI Opening screen - help level 4 uses the palette colours")
{
    cWSWordTsar app;
    EnterWs7Opening(app, 4);

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    // Row 0: title bar colours.
    CheckCellColours(screen, 0, 0, kWs7Grey, kWs7Black);
    CheckCellColours(screen, 0, 37, kWs7Grey, kWs7Black);

    // Row 1: menu bar, hotkey letters in the accelerator colour.
    CheckCellColours(screen, 1, 1, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 1, 2, kWs7Black, kWs7Grey);
    CheckCellColours(screen, 1, 40, kWs7Black, kWs7Grey);

    // Rows 2 to 5: the editor background as an empty strip.
    for (int row = 2; row <= 5; ++row)
    {
        CHECK(CellAt(screen, row, 0).style.bg == kWs7Blue);
        CHECK(CellAt(screen, row, 79).style.bg == kWs7Blue);
    }

    // Rows 6 and 24: half-block bars in the title bar background on the panel.
    CHECK(CellAt(screen, 6, 10).textUtf8 == "\xe2\x96\x80");
    CheckCellColours(screen, 6, 10, kWs7Black, kWs7Grey);
    CHECK(CellAt(screen, 24, 10).textUtf8 == "\xe2\x96\x84");
    CheckCellColours(screen, 24, 10, kWs7Black, kWs7Grey);

    // Row 7 and the file list: black on grey.
    CheckCellColours(screen, 7, 1, kWs7Black, kWs7Grey);
    CheckCellColours(screen, 7, 18, kWs7Black, kWs7Grey);
    CheckCellColours(screen, 7, 71, kWs7Black, kWs7Grey);
    CheckCellColours(screen, 8, 1, kWs7Black, kWs7Grey);
    CheckCellColours(screen, 23, 79, kWs7Black, kWs7Grey);
}


TEST_CASE("TUI Opening screen - help level 4 open menu title")
{
    cWSWordTsar app;
    EnterWs7Opening(app, 4);
    REQUIRE(app.TestHandleEvent(OpeningText("u")) == true);
    REQUIRE(app.TestGetOpeningMenu().IsOpen() == true);

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    // Utilities sits at columns 8 to 16; the highlight covers 7 to 17.
    CheckCellColours(screen, 1, 6, kWs7Black, kWs7Grey);
    CheckCellColours(screen, 1, 7, kWs7Grey, kWs7Black);
    CHECK(CellAt(screen, 1, 8).textUtf8 == "U");
    CheckCellColours(screen, 1, 8, kWs7Grey, kWs7Blue);
    CheckCellColours(screen, 1, 9, kWs7Grey, kWs7Black);
    CheckCellColours(screen, 1, 17, kWs7Grey, kWs7Black);
    CheckCellColours(screen, 1, 18, kWs7Black, kWs7Grey);

    // The pull-down: black on grey with light blue hotkeys below the
    // highlighted first entry.
    CHECK(CellAt(screen, 4, 9).textUtf8 == "T");
    CheckCellColours(screen, 4, 9, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 4, 10, kWs7Black, kWs7Grey);
}


TEST_CASE("TUI Opening screen - help level 3 uses the palette colours")
{
    cWSWordTsar app;
    EnterWs7Opening(app, 3);

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    // Row 0: title bar colours.
    CheckCellColours(screen, 0, 37, kWs7Grey, kWs7Black);

    // The box: black lines on grey, the menu name in the accelerator colour.
    CHECK(CellAt(screen, 1, 0).textUtf8 == "\xe2\x94\x8c");
    CheckCellColours(screen, 1, 0, kWs7Black, kWs7Grey);
    CHECK(CellAt(screen, 1, 28).textUtf8 == "O");
    CheckCellColours(screen, 1, 28, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 5, 79, kWs7Black, kWs7Grey);
    CheckCellColours(screen, 5, 30, kWs7Black, kWs7Grey);

    // Letters in the accelerator colour, labels black on grey.
    CHECK(CellAt(screen, 3, 6).textUtf8 == "S");
    CheckCellColours(screen, 3, 6, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 3, 8, kWs7Black, kWs7Grey);
    CHECK(CellAt(screen, 2, 43).textUtf8 == "L");
    CheckCellColours(screen, 2, 43, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 2, 45, kWs7Black, kWs7Grey);
    CHECK(CellAt(screen, 11, 5).textUtf8 == "F");
    CheckCellColours(screen, 11, 5, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 11, 6, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 11, 8, kWs7Black, kWs7Grey);

    // An entry without an Opening action keeps the panel colours.
    CHECK(CellAt(screen, 4, 6).textUtf8 == "N");
    CheckCellColours(screen, 4, 6, kWs7LightBlue, kWs7Grey);
    CHECK(CellAt(screen, 4, 8).style.bg == kWs7Grey);

    // No selection bar: the first entry looks like the others.
    CHECK(CellAt(screen, 2, 6).textUtf8 == "D");
    CheckCellColours(screen, 2, 6, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 2, 4, kWs7Black, kWs7Grey);
    CheckCellColours(screen, 2, 8, kWs7Black, kWs7Grey);

    // WordTsar's own entries in the bottom border.
    std::string bottom = MenuRowText(screen, 12);
    size_t recent = bottom.find(" G recent files ");
    REQUIRE(recent != std::string::npos);
    int letterCol = 0;
    {
        // Column of "G" counted in cells.
        int col = 0;
        for (; col < 80; ++col)
        {
            if ((CellAt(screen, 12, col).textUtf8 == "G") && (CellAt(screen, 12, col + 2).textUtf8 == "r"))
            {
                break;
            }
        }
        letterCol = col;
    }
    REQUIRE(letterCol < 80);
    CheckCellColours(screen, 12, letterCol, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 12, letterCol + 2, kWs7Black, kWs7Grey);
}


namespace
{

// True when no cell in rows first to last carries the bold attribute.
bool NoBoldInRows(const wordstartui::cScreen& screen, int first, int last)
{
    bool clean = true;
    for (int row = first; row <= last; ++row)
    {
        for (int col = 0; col < 80; ++col)
        {
            const wordstartui::sCell& cell = CellAt(screen, row, col);
            if ((cell.style.attrs & wordstartui::CELL_ATTR_BOLD) != 0U)
            {
                INFO("bold cell ", row, ",", col, " \"", cell.textUtf8, "\"");
                CHECK(false);
                clean = false;
            }
        }
    }
    return clean;
}

}


TEST_CASE("TUI menu bar - menu titles, highlighted entries and hotkeys carry no bold")
{
    cWSWordTsar app;
    app.TestBuildMenus();
    const wordstartui::cMenuBar& menu = app.TestGetMenu();

    for (const wordstartui::sMenuItem& item : menu.GetItems())
    {
        if (item.entries.empty() == true)
        {
            continue;
        }
        INFO("edit-screen menu: ", item.title);
        wordstartui::cScreen screen = DrawOpenMenu(menu, item.hotKey);
        CHECK(NoBoldInRows(screen, 1, 24) == true);
    }

    for (const wordstartui::sMenuItem& item : app.TestGetOpeningMenu().GetItems())
    {
        INFO("Opening menu: ", item.title);
        wordstartui::cScreen screen = DrawOpenMenu(app.TestGetOpeningMenu(), item.hotKey);
        CHECK(NoBoldInRows(screen, 1, 24) == true);
    }
}


TEST_CASE("TUI menu bar - the edit-screen open title is highlighted one column wider each side")
{
    wordstartui::sThemePalette palette = wordstartui::cTheme::GetDefaultPalette();
    palette.menuFg = wordstartui::MakeRgb(0, 0, 0);
    palette.menuBg = wordstartui::MakeRgb(170, 170, 170);
    palette.menuAccelFg = wordstartui::MakeRgb(85, 85, 255);
    palette.menuAccelBg = wordstartui::MakeRgb(170, 170, 170);
    palette.menuActiveFg = wordstartui::MakeRgb(170, 170, 170);
    palette.menuActiveBg = wordstartui::MakeRgb(0, 0, 0);
    palette.menuActiveAccelFg = wordstartui::MakeRgb(11, 12, 13);
    palette.menuActiveAccelBg = wordstartui::MakeRgb(14, 15, 16);
    wordstartui::cTheme theme;
    theme.LoadPalette(palette);

    cWSWordTsar app;
    app.TestBuildMenus();
    wordstartui::cScreen screen = DrawOpenMenuWithTheme(app.TestGetMenu(), 'u', theme);

    // Utilities sits at columns 42 to 50; the highlight covers 41 to 51 and
    // the hotkey letter U is in the highlighted hotkey colours.
    const int titleCol = static_cast<int>(MenuRowText(screen, 1).find("Utilities"));
    REQUIRE(titleCol == 42);
    CheckCellColours(screen, 1, 40, wordstartui::MakeRgb(0, 0, 0), wordstartui::MakeRgb(170, 170, 170));
    CheckCellColours(screen, 1, 41, wordstartui::MakeRgb(170, 170, 170), wordstartui::MakeRgb(0, 0, 0));
    CHECK(CellAt(screen, 1, 42).textUtf8 == "U");
    CheckCellColours(screen, 1, 42, wordstartui::MakeRgb(11, 12, 13), wordstartui::MakeRgb(14, 15, 16));
    CheckCellColours(screen, 1, 43, wordstartui::MakeRgb(170, 170, 170), wordstartui::MakeRgb(0, 0, 0));
    CheckCellColours(screen, 1, 51, wordstartui::MakeRgb(170, 170, 170), wordstartui::MakeRgb(0, 0, 0));
    CheckCellColours(screen, 1, 52, wordstartui::MakeRgb(0, 0, 0), wordstartui::MakeRgb(170, 170, 170));

    // The highlighted first entry: its hotkey letter in the highlighted
    // hotkey colours, the rest of the bar in the menu highlight colours.
    CHECK(CellAt(screen, 3, 44).textUtf8 == "S");
    CheckCellColours(screen, 3, 44, wordstartui::MakeRgb(11, 12, 13), wordstartui::MakeRgb(14, 15, 16));
    CheckCellColours(screen, 3, 43, wordstartui::MakeRgb(170, 170, 170), wordstartui::MakeRgb(0, 0, 0));
    CheckCellColours(screen, 3, 45, wordstartui::MakeRgb(170, 170, 170), wordstartui::MakeRgb(0, 0, 0));
}


namespace
{

// True when no cell in the row from col for count cells carries the dim attribute.
bool NoDimInRun(const wordstartui::cScreen& screen, int row, int col, int count)
{
    bool clean = true;
    for (int c = col; c < (col + count); ++c)
    {
        const wordstartui::sCell& cell = CellAt(screen, row, c);
        if ((cell.style.attrs & wordstartui::CELL_ATTR_DIM) != 0U)
        {
            INFO("dim cell ", row, ",", c, " \"", cell.textUtf8, "\"");
            CHECK(false);
            clean = false;
        }
    }
    return clean;
}

}


TEST_CASE("TUI menu bar - an entry without an action looks like the others")
{
    cWSWordTsar app;
    EnterWs7Opening(app, 4);
    REQUIRE(app.TestHandleEvent(OpeningText("f")) == true);
    REQUIRE(app.TestGetOpeningMenu().IsOpen() == true);

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    // Open Nondocument... on row 5: black on grey, N in the accelerator colour.
    REQUIRE(CellRun(screen, 5, 2, 19) == "Open Nondocument...");
    CHECK(NoDimInRun(screen, 5, 1, 30) == true);
    CheckCellColours(screen, 5, 2, kWs7Black, kWs7Grey);
    CHECK(CellAt(screen, 5, 7).textUtf8 == "N");
    CheckCellColours(screen, 5, 7, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 5, 29, kWs7Black, kWs7Grey);

    // Edit Note on the edit screen's Edit menu.
    app.TestBuildMenus();
    const wordstartui::cMenuBar& menu = app.TestGetMenu();
    wordstartui::sThemePalette palette = wordstartui::cTheme::GetDefaultPalette();
    palette.menuFg = kWs7Black;
    palette.menuBg = kWs7Grey;
    palette.menuAccelFg = kWs7LightBlue;
    palette.menuAccelBg = kWs7Grey;
    wordstartui::cTheme theme;
    theme.LoadPalette(palette);
    wordstartui::cScreen edit = DrawOpenMenuWithTheme(menu, 'e', theme);
    int noteRow = -1;
    for (int row = 3; row < 25; ++row)
    {
        if (MenuRowText(edit, row).find("Edit Note") != std::string::npos)
        {
            noteRow = row;
        }
    }
    REQUIRE(noteRow > 0);
    const int noteCol = static_cast<int>(MenuRowText(edit, noteRow).find("Edit Note")) - 2;
    CHECK(NoDimInRun(edit, noteRow, noteCol, 20) == true);
    CHECK(CellAt(edit, noteRow, noteCol + 5).textUtf8 == "N");
    CheckCellColours(edit, noteRow, noteCol + 5, kWs7LightBlue, kWs7Grey);
    CheckCellColours(edit, noteRow, noteCol, kWs7Black, kWs7Grey);
}


TEST_CASE("TUI Opening screen - help level 3 labels without an action look like the others")
{
    cWSWordTsar app;
    EnterWs7Opening(app, 3);

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    // N open a nondocument on row 4, Y delete a file on row 6.
    REQUIRE(CellRun(screen, 4, 6, 20) == "N open a nondocument");
    CHECK(NoDimInRun(screen, 4, 6, 20) == true);
    CheckCellColours(screen, 4, 6, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 4, 8, kWs7Black, kWs7Grey);
    REQUIRE(CellRun(screen, 6, 43, 15) == "Y delete a file");
    CHECK(NoDimInRun(screen, 6, 43, 15) == true);
    CheckCellColours(screen, 6, 43, kWs7LightBlue, kWs7Grey);
}


TEST_CASE("TUI Opening screen - help level 3 panel shows no selection bar")
{
    cWSWordTsar app;
    EnterWs7Opening(app, 3);
    REQUIRE(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN)) == true);
    REQUIRE(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_RIGHT)) == true);
    REQUIRE(app.TestOpeningBrowserFocus() == false);

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);

    // Rows 2 to 11 between the box sides: panel colours, letters in the
    // accelerator colour, labels black, on both columns.
    for (int row = 2; row <= 11; ++row)
    {
        for (int col = 1; col < 79; ++col)
        {
            INFO("cell ", row, ",", col);
            CHECK(CellAt(screen, row, col).style.bg == kWs7Grey);
        }
    }
    CHECK(CellAt(screen, 3, 43).textUtf8 == "C");
    CheckCellColours(screen, 3, 43, kWs7LightBlue, kWs7Grey);
    CheckCellColours(screen, 3, 45, kWs7Black, kWs7Grey);
}


namespace
{

/////////////////////////////////////////////////////////////////////////////
///
/// @brief Dialog host that feeds queued special keys to a raw modal, draws
///        it once, keeps the drawn rows, then cancels it with Escape.
///
/////////////////////////////////////////////////////////////////////////////
class cKeysThenDrawHost : public iWSDialogHost
{
public:
    void QueueSpecial(wordstartui::eSpecialKey key, int times)
    {
        for (int step = 0; step < times; ++step)
        {
            wordstartui::sInputEvent event{};
            event.type = wordstartui::INPUT_TYPE_SPECIAL;
            event.special = key;
            mEvents.push_back(event);
        }
    }

    void HostRunModal(wordstartui::cDialog& dialog) override
    {
        dialog.SetResult(wordstartui::DIALOG_RESULT_CANCEL);
    }

    void HostRunModalRaw(
        const std::function<void(wordstartui::cScreen&, const wordstartui::cTheme&)>& draw,
        const std::function<bool(const wordstartui::sInputEvent&)>& handle) override
    {
        wordstartui::cScreen screen;
        screen.Resize(25, 80);
        draw(screen, mTheme);
        for (const wordstartui::sInputEvent& event : mEvents)
        {
            handle(event);
        }
        draw(screen, mTheme);
        for (int row = 0; row < 25; ++row)
        {
            mRows.push_back(MenuRowText(screen, row));
        }
        wordstartui::sInputEvent escape{};
        escape.type = wordstartui::INPUT_TYPE_SPECIAL;
        escape.special = wordstartui::SPECIAL_KEY_ESCAPE;
        handle(escape);
    }

    const wordstartui::cTheme& HostTheme(void) override
    {
        return mTheme;
    }

    wordstartui::sTerminalSize HostScreenSize(void) override
    {
        wordstartui::sTerminalSize size;
        size.rows = 25;
        size.cols = 80;
        return size;
    }

    wordstartui::sTerminalCapabilities HostCapabilities(void) override
    {
        wordstartui::sTerminalCapabilities caps{};
        return caps;
    }

    void HostShowLoadProgress(const std::string& message, int percent) override
    {
        (void)message;
        (void)percent;
    }

    void HostHideLoadProgress(void) override
    {
    }

    bool Shows(const std::string& text) const
    {
        for (const std::string& row : mRows)
        {
            if (row.find(text) != std::string::npos)
            {
                return true;
            }
        }
        return false;
    }

    std::vector<std::string> mRows;

private:
    std::vector<wordstartui::sInputEvent> mEvents;
    wordstartui::cTheme mTheme;
};

}


TEST_CASE("TUI System Preferences - the highlighted hotkey colour pair is labelled Selected hotkey")
{
    cConfig config;
    cKeysThenDrawHost host;
    // Right three times reaches the Colors tab; four more steps across the
    // swatches of the colour list reach the Screen sub-tab.
    host.QueueSpecial(wordstartui::SPECIAL_KEY_ARROW_RIGHT, 7);
    wsdialogs::SystemPreferences(&host, config);

    REQUIRE(host.Shows("Menu Highlight") == true);
    CHECK(host.Shows("Selected hotkey") == true);
    CHECK(host.Shows("Highlight Accel.") == false);
}


namespace
{

/////////////////////////////////////////////////////////////////////////////
///
/// @brief Dialog host for System Preferences: clicks the Display tab and
///        the entry with the given label, then presses Enter to accept.
///
/////////////////////////////////////////////////////////////////////////////
class cClickLabelHost : public cKeysThenDrawHost
{
public:
    explicit cClickLabelHost(const std::string& label) : mLabel(label) {}

    void HostRunModalRaw(
        const std::function<void(wordstartui::cScreen&, const wordstartui::cTheme&)>& draw,
        const std::function<bool(const wordstartui::sInputEvent&)>& handle) override
    {
        wordstartui::cScreen screen;
        screen.Resize(25, 80);
        draw(screen, mOwnTheme);
        ClickText(screen, "Display", handle);
        draw(screen, mOwnTheme);
        mFound = ClickText(screen, mLabel, handle);
        wordstartui::sInputEvent enter{};
        enter.type = wordstartui::INPUT_TYPE_SPECIAL;
        enter.special = wordstartui::SPECIAL_KEY_ENTER;
        handle(enter);
    }

    bool mFound = false;

private:
    // Left click on the first cell showing text; false when not shown.
    static bool ClickText(const wordstartui::cScreen& screen, const std::string& text,
                          const std::function<bool(const wordstartui::sInputEvent&)>& handle)
    {
        for (int row = 0; row < screen.GetRows(); ++row)
        {
            size_t at = MenuRowText(screen, row).find(text);
            if (at == std::string::npos)
            {
                continue;
            }
            int col = 0;
            std::string prefix;
            while ((col < screen.GetCols()) && (prefix.size() < at))
            {
                prefix += screen.GetCell(row, col)->textUtf8;
                ++col;
            }
            wordstartui::sInputEvent click{};
            click.type = wordstartui::INPUT_TYPE_MOUSE;
            click.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
            click.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
            click.mouseRow = row;
            click.mouseCol = col;
            handle(click);
            return true;
        }
        return false;
    }

    std::string mLabel;
    wordstartui::cTheme mOwnTheme;
};

}


TEST_CASE("TUI System Preferences - Show startup screen on the Display tab")
{
    for (bool start : {true, false})
    {
        CAPTURE(start);
        cConfig config;
        config.mTuiShowStartupScreen = start;
        cClickLabelHost host("Show startup screen");
        CHECK(wsdialogs::SystemPreferences(&host, config) == true);
        CHECK(host.mFound == true);
        CHECK(config.mTuiShowStartupScreen == !start);
    }
}


TEST_CASE("TUI System Preferences - numbers out of range are corrected")
{
    cConfig config;
    config.mCodePage = 437;
    config.mAutoSaveInterval = 99999;
    config.mDefaultFontSize = 0.0;
    cClickLabelHost host("Show startup screen");
    CHECK(wsdialogs::SystemPreferences(&host, config) == true);
    CHECK(config.mCodePage == CP437);
    CHECK(config.mAutoSaveInterval == 3600);
    CHECK(config.mDefaultFontSize == 4.0);
}


namespace
{

/////////////////////////////////////////////////////////////////////////////
///
/// @brief Dialog host for System Preferences: clicks the Page tab and the
///        field showing the given text, replaces it with typed text, then
///        presses Enter to accept.
///
/////////////////////////////////////////////////////////////////////////////
class cTypeInPageFieldHost : public cKeysThenDrawHost
{
public:
    cTypeInPageFieldHost(const std::string& shown, const std::string& typed) : mShown(shown), mTyped(typed) {}

    void HostRunModalRaw(
        const std::function<void(wordstartui::cScreen&, const wordstartui::cTheme&)>& draw,
        const std::function<bool(const wordstartui::sInputEvent&)>& handle) override
    {
        wordstartui::cScreen screen;
        screen.Resize(25, 80);
        draw(screen, mOwnTheme);
        ClickText(screen, "Page", handle);
        draw(screen, mOwnTheme);
        mFound = ClickText(screen, mShown, handle);

        wordstartui::sInputEvent key{};
        key.type = wordstartui::INPUT_TYPE_SPECIAL;
        key.special = wordstartui::SPECIAL_KEY_END;
        handle(key);
        key.special = wordstartui::SPECIAL_KEY_BACKSPACE;
        for (size_t count = 0; count < mShown.size(); ++count)
        {
            handle(key);
        }
        wordstartui::sInputEvent text{};
        text.type = wordstartui::INPUT_TYPE_TEXT;
        text.textUtf8 = mTyped;
        handle(text);

        key.special = wordstartui::SPECIAL_KEY_ENTER;
        handle(key);
    }

    bool mFound = false;

private:
    // Left click on the first cell showing text; false when not shown.
    static bool ClickText(const wordstartui::cScreen& screen, const std::string& text,
                          const std::function<bool(const wordstartui::sInputEvent&)>& handle)
    {
        for (int row = 0; row < screen.GetRows(); ++row)
        {
            size_t at = MenuRowText(screen, row).find(text);
            if (at == std::string::npos)
            {
                continue;
            }
            int col = 0;
            std::string prefix;
            while ((col < screen.GetCols()) && (prefix.size() < at))
            {
                prefix += screen.GetCell(row, col)->textUtf8;
                ++col;
            }
            wordstartui::sInputEvent click{};
            click.type = wordstartui::INPUT_TYPE_MOUSE;
            click.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
            click.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
            click.mouseRow = row;
            click.mouseCol = col;
            handle(click);
            return true;
        }
        return false;
    }

    std::string mShown;
    std::string mTyped;
    wordstartui::cTheme mOwnTheme;
};

}


TEST_CASE("TUI System Preferences - a left margin typed without a unit is in the selected unit")
{
    cConfig config;
    config.mMeasurement = "mm";
    config.mLeftMargin = 1234;
    std::string shown = cConfig::FormatMeasurement(config.mLeftMargin, 'm');
    cTypeInPageFieldHost host(shown, "25");
    CHECK(wsdialogs::SystemPreferences(&host, config) == true);
    CHECK(host.mFound == true);
    CHECK(config.mLeftMargin == cConfig::ParseMeasurement("25mm"));
}


TEST_CASE("TUI Opening screen - the file list starts in the current directory unless a default is set")
{
    namespace fs = std::filesystem;
    const fs::path here = fs::current_path();

    SUBCASE("no Default Directory: the process's current directory")
    {
        cWSWordTsar app;
        cConfig config;
        config.mDefaultDirectory = "";
        app.TestApplyConfig(config);
        CHECK(fs::equivalent(fs::path(app.TestOpeningDirectory()), here) == true);
        CHECK(fs::equivalent(fs::path(app.TestGetEditor()->mFileDir), here) == true);
    }

    SUBCASE("a Default Directory wins")
    {
        fs::path chosen = fs::temp_directory_path() / "wordtsar_default_directory_test";
        fs::create_directories(chosen);
        REQUIRE(fs::equivalent(chosen, here) == false);
        cWSWordTsar app;
        cConfig config;
        config.mDefaultDirectory = chosen.string();
        app.TestApplyConfig(config);
        CHECK(fs::equivalent(fs::path(app.TestOpeningDirectory()), chosen) == true);
        CHECK(fs::equivalent(fs::path(app.TestGetEditor()->mFileDir), chosen) == true);
        std::error_code ec;
        fs::remove(chosen, ec);
    }
}


namespace
{

// A unique folder with f0.txt to f7.txt; the file list shows "..", f0, f1, f2
// on its first row and f3 to f6 on the second.
struct sOpeningListDir
{
    std::filesystem::path path;

    sOpeningListDir(void)
    {
        std::string pattern = (std::filesystem::temp_directory_path() / "wt-opening-list-XXXXXX").string();
        REQUIRE(mkdtemp(pattern.data()) != nullptr);
        path = pattern;
        for (int index = 0; index < 8; ++index)
        {
            std::ofstream out(path / ("f" + std::to_string(index) + ".txt"), std::ios::binary);
            out << "text " << index << "\n";
        }
    }

    ~sOpeningListDir(void)
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void PrepareOpeningList(cWSWordTsar& app, int level, const sOpeningListDir& dir)
{
    app.TestGetEditor()->mHelpLevel = level;
    app.TestSetOpeningDirectory(dir.path.string());
    app.TestEnterOpening();
    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);
}

}


TEST_CASE("TUI Opening screen - arrows and Enter work the file list")
{
    for (int level : {3, 4})
    {
        CAPTURE(level);
        sOpeningListDir dir;

        {
            // The first arrow activates the list; the next ones move the
            // selection; Up past the first row stays.
            cWSWordTsar app;
            PrepareOpeningList(app, level, dir);
            REQUIRE(app.TestOpeningSelectedName() == "../");
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_RIGHT));
            CHECK(app.TestOpeningSelectedName() == "../");
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_RIGHT));
            CHECK(app.TestOpeningSelectedName() == "f0.txt");
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
            CHECK(app.TestOpeningSelectedName() == "f4.txt");
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_LEFT));
            CHECK(app.TestOpeningSelectedName() == "f3.txt");
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_UP));
            CHECK(app.TestOpeningSelectedName() == "../");
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_UP));
            CHECK(app.TestOpeningSelectedName() == "../");
            CHECK(app.TestOpeningBrowserFocus() == false);
            CHECK(app.TestInOpening() == true);
            CHECK(app.TestQuitRequested() == false);
        }

        {
            // Down then Enter opens the highlighted file, not a panel action.
            cWSWordTsar app;
            PrepareOpeningList(app, level, dir);
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
            CHECK(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER)) == true);
            CHECK(app.TestQuitRequested() == false);
            CHECK(app.TestInEditor() == true);
            CHECK(std::filesystem::path(app.TestFilename()).filename() == "f3.txt");
        }

        {
            // Enter on the first entry stays on the Opening screen.
            cWSWordTsar app;
            PrepareOpeningList(app, level, dir);
            CHECK(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER)) == true);
            CHECK(app.TestInOpening() == true);
            CHECK(app.TestQuitRequested() == false);
            CHECK(app.TestFilename().empty() == true);
        }

        {
            // Tab gives the letters to the list; Escape takes them back, a
            // second Escape does nothing.
            cWSWordTsar app;
            PrepareOpeningList(app, level, dir);
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_TAB));
            REQUIRE(app.TestOpeningBrowserFocus() == true);
            app.TestHandleEvent(OpeningText("f"));
            CHECK(app.TestOpeningSelectedName() == "f0.txt");
            CHECK(app.TestGetOpeningMenu().IsOpen() == false);
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ESCAPE));
            CHECK(app.TestOpeningBrowserFocus() == false);
            CHECK(app.TestQuitRequested() == false);
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ESCAPE));
            CHECK(app.TestQuitRequested() == false);
            CHECK(app.TestInOpening() == true);
            CHECK(app.TestOpeningBrowserFocus() == false);
        }
    }
}


namespace
{

// Screen row of the file list's first line, found by its ".." entry.
int OpeningListRow(const wordstartui::cScreen& screen)
{
    for (int row = 0; row < screen.GetRows(); ++row)
    {
        if ((CellAt(screen, row, 1).textUtf8 == ".") && (CellAt(screen, row, 2).textUtf8 == "."))
        {
            return row;
        }
    }
    return -1;
}

}


namespace
{

// A list entry cell drawn plain: list colours, no underline, no bold.
void CheckPlainEntry(const wordstartui::cScreen& screen, int row, int col)
{
    CheckCellColours(screen, row, col, kWs7Black, kWs7Grey);
    CHECK((CellAt(screen, row, col).style.attrs & wordstartui::CELL_ATTR_UNDERLINE) == 0);
    CHECK((CellAt(screen, row, col).style.attrs & wordstartui::CELL_ATTR_BOLD) == 0);
}

// A list entry cell drawn as the highlight bar: grey on black, no bold.
void CheckBarEntry(const wordstartui::cScreen& screen, int row, int col)
{
    CheckCellColours(screen, row, col, kWs7Grey, kWs7Black);
    CHECK((CellAt(screen, row, col).style.attrs & wordstartui::CELL_ATTR_UNDERLINE) == 0);
    CHECK((CellAt(screen, row, col).style.attrs & wordstartui::CELL_ATTR_BOLD) == 0);
}

}


TEST_CASE("TUI Opening screen - the file list shows no selection until it is active")
{
    for (int level : {0, 3, 4})
    {
        CAPTURE(level);
        sOpeningListDir dir;

        {
            // Fresh start: no entry marked; Enter does nothing.
            cWSWordTsar app;
            EnterWs7Opening(app, level);
            app.TestSetOpeningDirectory(dir.path.string());
            wordstartui::cScreen screen;
            screen.Resize(25, 80);
            app.TestDrawOpening(screen);
            const int listRow = OpeningListRow(screen);
            REQUIRE(listRow > 0);
            CheckPlainEntry(screen, listRow, 1);

            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER));
            CHECK(app.TestInOpening() == true);
            CHECK(app.TestOpeningSelectedName() == "../");
            CHECK(std::filesystem::equivalent(app.TestOpeningDirectory(), dir.path) == true);
            app.TestDrawOpening(screen);
            CheckPlainEntry(screen, listRow, 1);

            // The first Down shows the bar on ".." without moving; the next
            // moves it to f3.txt; Enter opens f3.txt.
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
            CHECK(app.TestOpeningSelectedName() == "../");
            app.TestDrawOpening(screen);
            CheckBarEntry(screen, listRow, 1);

            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
            REQUIRE(app.TestOpeningSelectedName() == "f3.txt");
            app.TestDrawOpening(screen);
            CHECK(CellAt(screen, listRow + 1, 1).textUtf8 == "f");
            CheckBarEntry(screen, listRow + 1, 1);
            CheckPlainEntry(screen, listRow, 1);

            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER));
            CHECK(app.TestInEditor() == true);
            CHECK(std::filesystem::path(app.TestFilename()).filename() == "f3.txt");
        }

        for (wordstartui::eSpecialKey key : {wordstartui::SPECIAL_KEY_ARROW_UP,
                                             wordstartui::SPECIAL_KEY_ARROW_LEFT,
                                             wordstartui::SPECIAL_KEY_ARROW_RIGHT,
                                             wordstartui::SPECIAL_KEY_PAGE_UP,
                                             wordstartui::SPECIAL_KEY_PAGE_DOWN,
                                             wordstartui::SPECIAL_KEY_HOME,
                                             wordstartui::SPECIAL_KEY_END})
        {
            // Every movement key activates the list without moving.
            CAPTURE(static_cast<int>(key));
            cWSWordTsar app;
            EnterWs7Opening(app, level);
            app.TestSetOpeningDirectory(dir.path.string());
            wordstartui::cScreen screen;
            screen.Resize(25, 80);
            app.TestDrawOpening(screen);
            const int listRow = OpeningListRow(screen);
            app.TestHandleEvent(OpeningSpecial(key));
            CHECK(app.TestOpeningSelectedName() == "../");
            app.TestDrawOpening(screen);
            CheckBarEntry(screen, listRow, 1);
        }

        {
            // D gives the list letter focus and shows the bar; Escape takes
            // focus back and clears it. Tab twice leaves it inactive.
            cWSWordTsar app;
            EnterWs7Opening(app, level);
            app.TestSetOpeningDirectory(dir.path.string());
            wordstartui::cScreen screen;
            screen.Resize(25, 80);
            app.TestDrawOpening(screen);
            const int listRow = OpeningListRow(screen);

            app.TestHandleEvent(OpeningText("d"));
            REQUIRE(app.TestOpeningBrowserFocus() == true);
            app.TestDrawOpening(screen);
            CheckBarEntry(screen, listRow, 1);

            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ESCAPE));
            REQUIRE(app.TestOpeningBrowserFocus() == false);
            app.TestDrawOpening(screen);
            CheckPlainEntry(screen, listRow, 1);

            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_TAB));
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_TAB));
            REQUIRE(app.TestOpeningBrowserFocus() == false);
            app.TestDrawOpening(screen);
            CheckPlainEntry(screen, listRow, 1);
        }
    }
}


TEST_CASE("TUI Opening screen - Alt letters never run the letter actions")
{
    for (int level : {0, 3, 4})
    {
        CAPTURE(level);
        sOpeningListDir dir;

        for (const char* letter : {"x", "d", "s", "p", "X", "l", "i", "t", "?"})
        {
            INFO("Alt+", letter);
            cWSWordTsar app;
            PrepareOpeningList(app, level, dir);
            CHECK(app.TestHandleEvent(OpeningAltText(letter)) == true);
            CHECK(app.TestQuitRequested() == false);
            CHECK(app.TestInOpening() == true);
            CHECK(app.TestOpeningBrowserFocus() == false);
            CHECK(app.TestOpeningWantPrint() == false);
            CHECK(app.TestOpeningWantTOC() == false);
            CHECK(app.TestOpeningWantIndex() == false);
            CHECK(app.TestGetOpeningMenu().IsOpen() == false);
        }

        {
            // With the letters on the list, an Alt letter does not move it.
            cWSWordTsar app;
            PrepareOpeningList(app, level, dir);
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_TAB));
            REQUIRE(app.TestOpeningBrowserFocus() == true);
            app.TestHandleEvent(OpeningAltText("x"));
            app.TestHandleEvent(OpeningAltText("f"));
            if (level == 4)
            {
                CHECK(app.TestGetOpeningMenu().GetOpenMenu() == 0);
            }
            else
            {
                CHECK(app.TestOpeningSelectedName() == "../");
            }
            CHECK(app.TestQuitRequested() == false);
        }
    }

    SUBCASE("help level 4: Alt+F, U, A and H open their menus")
    {
        sOpeningListDir dir;
        const char* letters[] = {"f", "u", "a", "h"};
        for (int index = 0; index < 4; ++index)
        {
            INFO("Alt+", letters[index]);
            cWSWordTsar app;
            PrepareOpeningList(app, 4, dir);
            CHECK(app.TestHandleEvent(OpeningAltText(letters[index])) == true);
            CHECK(app.TestGetOpeningMenu().GetOpenMenu() == index);
        }
    }
}


namespace
{

const char* const kNotAvailable = "Not available in WordTsar";

std::string StatusMessage(cWSWordTsar& app)
{
    return app.TestGetEditor()->GetStatusMessage();
}

// Screen row showing the given text, or -1.
int RowWithText(const wordstartui::cScreen& screen, const std::string& text)
{
    for (int row = 0; row < screen.GetRows(); ++row)
    {
        if (MenuRowText(screen, row).find(text) != std::string::npos)
        {
            return row;
        }
    }
    return -1;
}

wordstartui::sInputEvent LeftClick(int row, int col)
{
    wordstartui::sInputEvent event{};
    event.type = wordstartui::INPUT_TYPE_MOUSE;
    event.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
    event.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
    event.mouseRow = row;
    event.mouseCol = col;
    return event;
}

}


TEST_CASE("TUI Opening screen - entries WordTsar does not implement say so")
{
    sOpeningListDir dir;

    SUBCASE("hotkeys in the Opening pull-downs")
    {
        struct sCase
        {
            const char* menu;
            const char* letter;
            int menuIndex;
        };
        const sCase cases[] =
        {
            {"f", "n", 0}, {"f", "k", 0}, {"f", "f", 0}, {"f", "o", 0}, {"f", "t", 0},
            {"f", "e", 0}, {"f", "c", 0}, {"f", "h", 0}, {"f", "r", 0},
            {"a", "m", 2}, {"a", "t", 2}, {"a", "s", 2},
        };
        for (const sCase& entry : cases)
        {
            INFO(entry.menu, " then ", entry.letter);
            cWSWordTsar app;
            PrepareOpeningList(app, 4, dir);
            app.TestHandleEvent(OpeningText(entry.menu));
            REQUIRE(app.TestGetOpeningMenu().GetOpenMenu() == entry.menuIndex);
            CHECK(app.TestHandleEvent(OpeningText(entry.letter)) == true);
            CHECK(StatusMessage(app) == kNotAvailable);
            CHECK(app.TestGetOpeningMenu().IsOpen() == false);
            CHECK(app.TestOpeningBrowserFocus() == false);
            CHECK(app.TestInOpening() == true);
            CHECK(app.TestQuitRequested() == false);
        }
    }

    SUBCASE("Enter in the Opening pull-downs")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 4, dir);
        app.TestHandleEvent(OpeningText("f"));
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
        app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
        CHECK(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER)) == true);
        CHECK(StatusMessage(app) == kNotAvailable);
        CHECK(app.TestGetOpeningMenu().IsOpen() == false);
        CHECK(app.TestOpeningBrowserFocus() == false);
        CHECK(app.TestInOpening() == true);
    }

    SUBCASE("a click in the Opening pull-downs")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 4, dir);
        app.TestHandleEvent(OpeningText("f"));
        wordstartui::cScreen screen;
        screen.Resize(25, 80);
        app.TestDrawOpening(screen);
        const int row = RowWithText(screen, "Run DOS Command");
        REQUIRE(row > 1);
        const int col = static_cast<int>(MenuRowText(screen, row).find("Run DOS Command"));
        CHECK(app.TestHandleEvent(LeftClick(row, col + 2)) == true);
        CHECK(StatusMessage(app) == kNotAvailable);
        CHECK(app.TestGetOpeningMenu().IsOpen() == false);
        CHECK(app.TestInOpening() == true);
        CHECK(app.TestQuitRequested() == false);
    }

    SUBCASE("help level 3 panel letters")
    {
        for (const char* letter : {"n", "\\", "k", "c", "e", "o", "y", "f", "m", "r", "a"})
        {
            INFO("letter: ", letter);
            cWSWordTsar app;
            PrepareOpeningList(app, 3, dir);
            CHECK(app.TestHandleEvent(OpeningText(letter)) == true);
            CHECK(StatusMessage(app) == kNotAvailable);
            CHECK(app.TestOpeningBrowserFocus() == false);
            CHECK(app.TestInOpening() == true);
            CHECK(app.TestQuitRequested() == false);
        }
    }

    SUBCASE("implemented letters and entries show nothing")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 3, dir);
        app.TestHandleEvent(OpeningText("d"));
        CHECK(StatusMessage(app).empty() == true);
        app.TestHandleEvent(OpeningText("q"));
        CHECK(StatusMessage(app).empty() == true);
    }

    SUBCASE("the message shows on the last row of the Opening screen")
    {
        for (int level : {3, 4})
        {
            CAPTURE(level);
            cWSWordTsar app;
            PrepareOpeningList(app, level, dir);
            app.TestHandleEvent(OpeningText("n"));
            wordstartui::cScreen screen;
            screen.Resize(25, 80);
            app.TestDrawOpening(screen);
            CHECK(MenuRowText(screen, 24).find(kNotAvailable) != std::string::npos);
            CHECK(RowWithText(screen, kNotAvailable) == 24);
        }
    }
}


TEST_CASE("TUI edit screen - a menu entry WordTsar does not implement says so")
{
    cWSWordTsar app;
    app.TestBuildMenus();
    app.TestEnterOpening();
    app.TestHandleEvent(OpeningText("s"));
    REQUIRE(app.TestInEditor() == true);
    const wordstartui::cMenuBar& menu = app.TestGetMenu();

    SUBCASE("by its hotkey")
    {
        app.TestHandleEvent(OpeningAltText("u"));
        REQUIRE(menu.IsOpen() == true);
        CHECK(app.TestHandleEvent(OpeningText("c")) == true);
        CHECK(StatusMessage(app) == kNotAvailable);
        CHECK(menu.IsOpen() == false);
        CHECK(app.TestInEditor() == true);
    }

    SUBCASE("by Enter")
    {
        app.TestHandleEvent(OpeningAltText("u"));
        REQUIRE(menu.IsOpen() == true);
        for (int down = 0; down < 4; ++down)
        {
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
        }
        CHECK(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER)) == true);
        CHECK(StatusMessage(app) == kNotAvailable);
        CHECK(menu.IsOpen() == false);
    }
}


TEST_CASE("TUI Opening screen - an entry WordTsar does not implement closes the menu at 24 rows")
{
    sOpeningListDir dir;

    for (const char* letter : {"r", "f", "o"})
    {
        INFO("File then ", std::string(letter));
        cWSWordTsar app;
        PrepareOpeningList(app, 4, dir);
        app.TestHandleEvent(OpeningText("f"));
        REQUIRE(app.TestGetOpeningMenu().GetOpenMenu() == 0);
        CHECK(app.TestHandleEvent(OpeningText(letter)) == true);
        CHECK(app.TestGetOpeningMenu().IsOpen() == false);
        wordstartui::cScreen screen;
        screen.Resize(24, 80);
        app.TestDrawOpening(screen);
        CHECK(MenuRowText(screen, 23).find(kNotAvailable) != std::string::npos);
        CHECK(app.TestInOpening() == true);
    }
}


namespace
{

// A left click as the terminal driver delivers it: press, then release.
bool OpeningClick(cWSWordTsar& app, int row, int col)
{
    wordstartui::sInputEvent press = LeftClick(row, col);
    bool handled = app.TestHandleEvent(press);
    wordstartui::sInputEvent release = press;
    release.mouseAction = wordstartui::MOUSE_ACTION_RELEASE;
    app.TestHandleEvent(release);
    return handled;
}

void PrepareWs7OpeningList(cWSWordTsar& app, int level, const sOpeningListDir& dir,
                           wordstartui::cScreen& screen)
{
    EnterWs7Opening(app, level);
    app.TestSetOpeningDirectory(dir.path.string());
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);
}

}


TEST_CASE("TUI Opening screen - a click on a panel entry runs it")
{
    sOpeningListDir dir;

    for (int level : {0, 1, 2, 3})
    {
        CAPTURE(level);

        {
            // "S speed write" on row 3, clicked on its label.
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            REQUIRE(MenuRowText(screen, 3).find("S speed write") != std::string::npos);
            CHECK(OpeningClick(app, 3, 12) == true);
            CHECK(app.TestInEditor() == true);
        }

        {
            // "X exit WordTsar" on row 10, clicked on its letter.
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            REQUIRE(CellAt(screen, 10, 6).textUtf8 == "X");
            OpeningClick(app, 10, 6);
            CHECK(app.TestQuitRequested() == true);
        }

        {
            // "C protect/unprotect a file" is not implemented and says so.
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            REQUIRE(CellAt(screen, 3, 43).textUtf8 == "C");
            OpeningClick(app, 3, 50);
            CHECK(StatusMessage(app) == kNotAvailable);
            CHECK(app.TestInOpening() == true);
        }

        {
            // "D open a document" gives the list letter focus.
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            OpeningClick(app, 2, 8);
            CHECK(app.TestOpeningBrowserFocus() == true);
        }

        {
            // A panel click runs its entry while the list has letter focus.
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_TAB));
            REQUIRE(app.TestOpeningBrowserFocus() == true);
            OpeningClick(app, 3, 12);
            CHECK(app.TestInEditor() == true);
        }

        {
            // The box border, the title and the space between the columns do
            // nothing.
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            for (const std::pair<int, int>& cell : {std::make_pair(1, 0), std::make_pair(1, 10),
                                                    std::make_pair(3, 0), std::make_pair(3, 79),
                                                    std::make_pair(3, 35), std::make_pair(3, 2),
                                                    std::make_pair(12, 5)})
            {
                CAPTURE(cell.first);
                CAPTURE(cell.second);
                OpeningClick(app, cell.first, cell.second);
                CHECK(app.TestInOpening() == true);
                CHECK(app.TestQuitRequested() == false);
                CHECK(app.TestOpeningBrowserFocus() == false);
                CHECK(StatusMessage(app).empty() == true);
            }
        }
    }
}


TEST_CASE("TUI Opening screen - a click in the file list opens the entry")
{
    sOpeningListDir dir;

    for (int level : {0, 3, 4})
    {
        CAPTURE(level);

        {
            // A file opens with one click, without letter focus.
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            const int listRow = OpeningListRow(screen);
            REQUIRE(listRow > 0);
            REQUIRE(CellAt(screen, listRow + 1, 1).textUtf8 == "f");
            CHECK(OpeningClick(app, listRow + 1, 5) == true);
            CHECK(app.TestInEditor() == true);
            CHECK(std::filesystem::path(app.TestFilename()).filename() == "f3.txt");
        }

        {
            // A folder is entered; the list then shows the bar on "..".
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            const int listRow = OpeningListRow(screen);
            OpeningClick(app, listRow, 3);
            CHECK(app.TestInOpening() == true);
            CHECK(std::filesystem::equivalent(app.TestOpeningDirectory(), dir.path.parent_path()) == true);
            app.TestDrawOpening(screen);
            CheckBarEntry(screen, listRow, 1);
        }

        {
            // Empty list space does nothing; the list stays inactive.
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            const int listRow = OpeningListRow(screen);
            OpeningClick(app, listRow + 3, 30);
            CHECK(app.TestInOpening() == true);
            CHECK(app.TestOpeningSelectedName() == "../");
            CHECK(std::filesystem::equivalent(app.TestOpeningDirectory(), dir.path) == true);
            app.TestDrawOpening(screen);
            CheckPlainEntry(screen, listRow, 1);
        }

        if (level == 4)
        {
            // A menu title click still opens its menu.
            cWSWordTsar app;
            wordstartui::cScreen screen;
            PrepareWs7OpeningList(app, level, dir, screen);
            OpeningClick(app, 1, 2);
            CHECK(app.TestGetOpeningMenu().IsOpen() == true);
        }
    }
}


TEST_CASE("TUI Opening screen - Tab drops a pending print, TOC or index request")
{
    sOpeningListDir dir;

    for (int level : {3, 4})
    {
        CAPTURE(level);
        for (const char* letter : {"p", "t", "i"})
        {
            INFO("letter: ", std::string(letter));
            cWSWordTsar app;
            PrepareOpeningList(app, level, dir);
            if ((level == 4) && (std::string(letter) != "p"))
            {
                app.TestHandleEvent(OpeningText("u"));
            }
            app.TestHandleEvent(OpeningText(letter));
            REQUIRE(app.TestOpeningBrowserFocus() == true);
            REQUIRE((app.TestOpeningWantPrint() || app.TestOpeningWantTOC() || app.TestOpeningWantIndex()) == true);
            CHECK(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_TAB)) == true);
            CHECK(app.TestOpeningBrowserFocus() == false);
            REQUIRE(app.TestOpeningWantPrint() == false);
            REQUIRE(app.TestOpeningWantTOC() == false);
            REQUIRE(app.TestOpeningWantIndex() == false);
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
            app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
            CHECK(app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER)) == true);
            CHECK(app.TestInEditor() == true);
            CHECK(std::filesystem::path(app.TestFilename()).filename() == "f3.txt");
            CHECK(app.TestGetEditor()->GetStatusMessage().empty() == true);
        }
    }
}


TEST_CASE("TUI Opening screen - a print, TOC or index request replaces the pending one")
{
    sOpeningListDir dir;

    SUBCASE("help level 3: a letter after P goes to the file list")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 3, dir);
        app.TestHandleEvent(OpeningText("p"));
        REQUIRE(app.TestOpeningBrowserFocus() == true);
        app.TestHandleEvent(OpeningText("t"));
        CHECK(app.TestOpeningWantPrint() == true);
        CHECK(app.TestOpeningWantTOC() == false);
        CHECK(app.TestOpeningWantIndex() == false);
        CHECK(app.TestInOpening() == true);
    }

    SUBCASE("help level 4: P then Alt+U T leaves only the TOC request")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 4, dir);
        app.TestHandleEvent(OpeningText("p"));
        REQUIRE(app.TestOpeningWantPrint() == true);
        app.TestHandleEvent(OpeningAltText("u"));
        REQUIRE(app.TestGetOpeningMenu().GetOpenMenu() == 1);
        app.TestHandleEvent(OpeningText("t"));
        CHECK(app.TestOpeningWantPrint() == false);
        CHECK(app.TestOpeningWantTOC() == true);
        CHECK(app.TestOpeningWantIndex() == false);
        CHECK(app.TestOpeningBrowserFocus() == true);
        CHECK(app.TestInOpening() == true);
    }

    SUBCASE("help level 4: Alt+U I then Alt+F P leaves only the print request")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 4, dir);
        app.TestHandleEvent(OpeningAltText("u"));
        app.TestHandleEvent(OpeningText("i"));
        REQUIRE(app.TestOpeningWantIndex() == true);
        app.TestHandleEvent(OpeningAltText("f"));
        REQUIRE(app.TestGetOpeningMenu().GetOpenMenu() == 0);
        app.TestHandleEvent(OpeningText("p"));
        CHECK(app.TestOpeningWantPrint() == true);
        CHECK(app.TestOpeningWantTOC() == false);
        CHECK(app.TestOpeningWantIndex() == false);
        CHECK(app.TestInOpening() == true);
    }

    SUBCASE("help level 4: Alt+U T then Alt+U I leaves only the index request")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 4, dir);
        app.TestHandleEvent(OpeningAltText("u"));
        app.TestHandleEvent(OpeningText("t"));
        REQUIRE(app.TestOpeningWantTOC() == true);
        app.TestHandleEvent(OpeningAltText("u"));
        REQUIRE(app.TestGetOpeningMenu().GetOpenMenu() == 1);
        app.TestHandleEvent(OpeningText("i"));
        CHECK(app.TestOpeningWantPrint() == false);
        CHECK(app.TestOpeningWantTOC() == false);
        CHECK(app.TestOpeningWantIndex() == true);
        CHECK(app.TestInOpening() == true);
    }
}


TEST_CASE("TUI - a status message does not cross between the Opening and edit screens")
{
    sOpeningListDir dir;
    cWSWordTsar app;
    app.TestBuildMenus();
    PrepareOpeningList(app, 3, dir);

    app.TestHandleEvent(OpeningText("n"));
    REQUIRE(StatusMessage(app) == kNotAvailable);
    app.TestHandleEvent(OpeningText("s"));
    REQUIRE(app.TestInEditor() == true);
    CHECK(StatusMessage(app).empty() == true);

    app.TestHandleEvent(OpeningAltText("u"));
    REQUIRE(app.TestGetMenu().IsOpen() == true);
    app.TestHandleEvent(OpeningText("c"));
    REQUIRE(StatusMessage(app) == kNotAvailable);
    REQUIRE(app.TestGetEditor()->GetDocument()->IsModified() == false);

    wordstartui::sInputEvent controlK{};
    controlK.type = wordstartui::INPUT_TYPE_CONTROL;
    controlK.controlCode = 11;
    app.TestHandleEvent(controlK);
    app.TestHandleEvent(OpeningText("q"));
    REQUIRE(app.TestInOpening() == true);
    CHECK(StatusMessage(app).empty() == true);
    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);
    CHECK(RowWithText(screen, kNotAvailable) == -1);
}


TEST_CASE("TUI - an error message stays when ^KD or ^KQ returns to the Opening screen")
{
    sOpeningListDir dir;
    const std::string failed = "Backup save failed: x";

    for (int level : {3, 4})
    {
        CAPTURE(level);
        for (const char* letter : {"d", "q"})
        {
            INFO("^K", std::string(letter));
            cWSWordTsar app;
            PrepareOpeningList(app, level, dir);
            app.TestHandleEvent(OpeningText("s"));
            REQUIRE(app.TestInEditor() == true);
            REQUIRE(app.TestGetEditor()->GetDocument()->IsModified() == false);

            app.TestGetEditor()->SetStatusMessage(failed, false, 300);
            wordstartui::sInputEvent controlK{};
            controlK.type = wordstartui::INPUT_TYPE_CONTROL;
            controlK.controlCode = 11;
            app.TestHandleEvent(controlK);
            app.TestHandleEvent(OpeningText(letter));
            REQUIRE(app.TestInOpening() == true);
            CHECK(StatusMessage(app) == failed);
            wordstartui::cScreen screen;
            screen.Resize(25, 80);
            app.TestDrawOpening(screen);
            CHECK(RowWithText(screen, failed) == 24);
        }
    }
}


TEST_CASE("TUI - the not-available message does not replace an error message")
{
    sOpeningListDir dir;
    const std::string failed = "Backup save failed: x";
    wordstartui::sInputEvent controlK{};
    controlK.type = wordstartui::INPUT_TYPE_CONTROL;
    controlK.controlCode = 11;

    SUBCASE("an Opening menu entry")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 4, dir);
        app.TestGetEditor()->SetStatusMessage(failed, false, 300, true);
        app.TestHandleEvent(OpeningText("f"));
        REQUIRE(app.TestGetOpeningMenu().GetOpenMenu() == 0);
        CHECK(app.TestHandleEvent(OpeningText("n")) == true);
        CHECK(StatusMessage(app) == failed);
        CHECK(app.TestGetOpeningMenu().IsOpen() == false);
        CHECK(app.TestInOpening() == true);
        wordstartui::cScreen screen;
        screen.Resize(25, 80);
        app.TestDrawOpening(screen);
        CHECK(RowWithText(screen, failed) == 24);
        CHECK(RowWithText(screen, kNotAvailable) == -1);
    }

    SUBCASE("a help level 3 panel letter")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 3, dir);
        app.TestGetEditor()->SetStatusMessage(failed, false, 300, true);
        CHECK(app.TestHandleEvent(OpeningText("n")) == true);
        CHECK(StatusMessage(app) == failed);
        CHECK(app.TestInOpening() == true);
        wordstartui::cScreen screen;
        screen.Resize(25, 80);
        app.TestDrawOpening(screen);
        CHECK(RowWithText(screen, failed) == 24);
        CHECK(RowWithText(screen, kNotAvailable) == -1);
    }

    SUBCASE("an edit-screen menu entry, then ^KD or ^KQ")
    {
        for (const char* letter : {"d", "q"})
        {
            INFO("^K", std::string(letter));
            cWSWordTsar app;
            app.TestBuildMenus();
            PrepareOpeningList(app, 3, dir);
            app.TestHandleEvent(OpeningText("s"));
            REQUIRE(app.TestInEditor() == true);
            REQUIRE(app.TestGetEditor()->GetDocument()->IsModified() == false);

            app.TestGetEditor()->SetStatusMessage(failed, false, 300, true);
            app.TestHandleEvent(OpeningAltText("u"));
            REQUIRE(app.TestGetMenu().IsOpen() == true);
            CHECK(app.TestHandleEvent(OpeningText("c")) == true);
            CHECK(StatusMessage(app) == failed);
            CHECK(app.TestGetMenu().IsOpen() == false);
            CHECK(app.TestInEditor() == true);

            app.TestHandleEvent(controlK);
            app.TestHandleEvent(OpeningText(letter));
            REQUIRE(app.TestInOpening() == true);
            CHECK(StatusMessage(app) == failed);
            wordstartui::cScreen screen;
            screen.Resize(25, 80);
            app.TestDrawOpening(screen);
            CHECK(RowWithText(screen, failed) == 24);
        }
    }

    SUBCASE("a message that is not an error is replaced")
    {
        cWSWordTsar app;
        app.TestBuildMenus();
        PrepareOpeningList(app, 3, dir);
        app.TestGetEditor()->SetStatusMessage("Sent to x", false, 90);
        app.TestHandleEvent(OpeningText("n"));
        CHECK(StatusMessage(app) == kNotAvailable);

        app.TestHandleEvent(OpeningText("s"));
        REQUIRE(app.TestInEditor() == true);
        app.TestGetEditor()->SetStatusMessage("Sent to x", false, 90);
        app.TestHandleEvent(OpeningAltText("u"));
        REQUIRE(app.TestGetMenu().IsOpen() == true);
        app.TestHandleEvent(OpeningText("c"));
        CHECK(StatusMessage(app) == kNotAvailable);
        CHECK(app.TestGetMenu().IsOpen() == false);
    }

    SUBCASE("an error set after the not-available message replaces it")
    {
        cWSWordTsar app;
        PrepareOpeningList(app, 3, dir);
        app.TestHandleEvent(OpeningText("n"));
        REQUIRE(StatusMessage(app) == kNotAvailable);
        app.TestGetEditor()->SetStatusMessage(failed, false, 300, true);
        CHECK(StatusMessage(app) == failed);
        app.TestHandleEvent(OpeningText("n"));
        CHECK(StatusMessage(app) == failed);
    }
}


TEST_CASE("TUI - the not-available message does not follow ^KD to the Opening screen")
{
    sOpeningListDir dir;
    cWSWordTsar app;
    app.TestBuildMenus();
    PrepareOpeningList(app, 3, dir);
    app.TestHandleEvent(OpeningText("s"));
    REQUIRE(app.TestInEditor() == true);

    app.TestHandleEvent(OpeningAltText("u"));
    REQUIRE(app.TestGetMenu().IsOpen() == true);
    app.TestHandleEvent(OpeningText("c"));
    REQUIRE(StatusMessage(app) == kNotAvailable);
    REQUIRE(app.TestGetEditor()->GetDocument()->IsModified() == false);

    wordstartui::sInputEvent controlK{};
    controlK.type = wordstartui::INPUT_TYPE_CONTROL;
    controlK.controlCode = 11;
    app.TestHandleEvent(controlK);
    app.TestHandleEvent(OpeningText("d"));
    REQUIRE(app.TestInOpening() == true);
    CHECK(StatusMessage(app).empty() == true);
    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDrawOpening(screen);
    CHECK(RowWithText(screen, kNotAvailable) == -1);
}


TEST_CASE("TUI - a status message does not follow a file opened from the Opening list")
{
    sOpeningListDir dir;
    cWSWordTsar app;
    PrepareOpeningList(app, 3, dir);

    app.TestHandleEvent(OpeningText("n"));
    REQUIRE(StatusMessage(app) == kNotAvailable);
    app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
    app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ARROW_DOWN));
    app.TestHandleEvent(OpeningSpecial(wordstartui::SPECIAL_KEY_ENTER));
    REQUIRE(app.TestInEditor() == true);
    CHECK(StatusMessage(app).empty() == true);
}


TEST_CASE("TUI settings dialogs - OK does not store the document's folder as the default folder")
{
    namespace fs = std::filesystem;
    std::string pattern = (fs::temp_directory_path() / "wt-default-folder-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    const fs::path dir = pattern;
    {
        std::ofstream out(dir / "doc.txt", std::ios::binary);
        out << "text\n";
    }

    cConfig saved;
    saved.Load();
    cConfig config = saved;
    config.mDefaultDirectory = "";
    config.Save();

    cWSWordTsar app;
    app.TestOpenFromOpening((dir / "doc.txt").string());
    const std::string folder = app.TestGetEditor()->mFileDir;
    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDraw(screen);
    app.TestAcceptModals();

    app.TestOpenPreferences();
    config.Load();
    CHECK(config.mDefaultDirectory == "");
    CHECK(app.TestGetEditor()->mFileDir == folder);

    app.TestOpenSystemPreferences();
    config.Load();
    CHECK(config.mDefaultDirectory == "");
    CHECK(app.TestGetEditor()->mFileDir == folder);
    CHECK(app.TestModalCount() == 2);

    saved.Save();
    std::error_code ec;
    fs::remove_all(dir, ec);
}


TEST_CASE("TUI settings dialogs - OK keeps the command tags and screen settings of the running program")
{
    cConfig saved;
    saved.Load();
    cConfig config = saved;
    config.mShowControls = true;
    config.mTuiAlwaysDotCommands = true;
    config.mTuiAlwaysFlagColumn = true;
    config.mTuiShowHelp = 3;
    config.Save();

    cWSWordTsar app;
    app.TestEnterEditor();
    app.TestApplyConfig(config);
    cWSEditorCtrl* editor = app.TestGetEditor();
    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDraw(screen);
    app.TestAcceptModals();

    // ^OD: tags off, dot commands stay
    editor->ToggleShowControl();
    CHECK(editor->GetShowControls() == SHOW_DOT);
    editor->mAlwaysFlag = false;
    editor->mHelpLevel = 1;

    app.TestOpenPreferences();
    CHECK(editor->GetShowControls() == SHOW_DOT);
    CHECK(editor->mAlwaysFlag == false);
    CHECK(editor->mHelpLevel == 1);

    editor->ToggleShowControl();
    editor->ToggleShowControl();
    editor->mAlwaysFlag = false;
    editor->mHelpLevel = 1;
    config.Save();
    app.TestOpenSystemPreferences();
    CHECK(editor->GetShowControls() == SHOW_DOT);
    CHECK(editor->mAlwaysFlag == false);
    CHECK(editor->mHelpLevel == 1);
    CHECK(app.TestModalCount() == 2);

    // two states
    editor->ToggleShowControl();
    CHECK(editor->GetShowControls() == SHOW_ALL);

    saved.Save();
}


TEST_CASE("TUI edit screen - Spell Check Global starts at the beginning of the document")
{
    cWSWordTsar app;
    app.TestCountModals();
    app.TestEnterEditor();
    app.TestGetEditor()->SetDialogHost(&app);
    app.TestGetEditor()->mSpellCheckLanguage = "en_US";
    cDocument* doc = app.TestGetEditor()->GetDocument();
    doc->Clear();
    doc->Insert("recieve\rtwo\r");
    app.TestGetEditor()->RelayoutAndRedraw();
    doc->SetPosition(10);

    const std::vector<wordstartui::sMenuItem>& items = app.TestGetMenu().GetItems();
    auto utilities = std::find_if(items.begin(), items.end(),
                                  [](const wordstartui::sMenuItem& item) { return item.title == "Utilities"; });
    REQUIRE(utilities != items.end());
    const wordstartui::sMenuEntry& global = utilities->entries[0];
    CHECK(global.title == "Spell Check Global");
    CHECK(global.shortcut == "^QR^QL");
    global.callback();
    CHECK(app.TestModalCount() == 1);
    CHECK(doc->GetPosition() == 0);
}
