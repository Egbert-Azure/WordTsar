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


#include "doctest.h"

#include "src/tui/editor/editorctrl.h"
#include "src/tui/editor/editorview.h"
#include "src/tui/print/tuiprintout.h"
#include "src/tui/wordtsar.h"
#include "src/tui/wordstartui/src/screen.h"
#include "src/core/document/document.h"
#include "src/core/layout/layoutbase.h"
#include "src/core/include/config.h"
#include "src/input/wordtsarinput.h"
#include "src/core/spellcheck/spellcheck.h"
#include "src/files/docxfile.h"
#include "src/files/wordstar/wordstarfile.h"
#include "src/tui/dialogs/dialoghost.h"
#include "src/tui/wordstartui/src/dialog.h"
#include "src/tui/wordstartui/src/theme.h"
#include "src/tui/wordstartui/src/tuidefs.h"
#include "src/tui/debugreport/debugreport.h"

#include <sstream>
#include <iostream>
#include <algorithm>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <functional>
#include <fstream>
#include <set>
#include <string>

#include <csignal>
#include <unistd.h>

#include <CoreGraphics/CoreGraphics.h>

#include "chillout/chillout.h"
#include "zip.h"


namespace
{

// Screen column of the caret with the caret at a document position
int CaretColumnAt(cWSEditorCtrl& editor, cWSEditorView& view, POSITION_T pos)
{
    editor.GetDocument()->SetPosition(pos);
    wordstartui::cScreen screen;
    screen.Resize(60, 200);
    view.Draw(screen);
    REQUIRE(view.CaretVisible());
    return view.GetCaretCol();
}

}


TEST_CASE("cWSEditorView - reveal badges extend to the right of a centred line, the EOF takes no columns")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 200});

    SUBCASE("a centred line: document columns centre it, badges push the text right")
    {
        // !0 a1 b2 c3 ^B4 d5 e6 f7 \r8
        sWSTab centerTab;
        centerTab.type = TAB_CENTER;
        centerTab.tabsize = 0;
        centerTab.abstabsize = 0;
        centerTab.size = 0;
        doc->InsertTab(centerTab);
        doc->Insert("abc");
        doc->Insert(static_cast<CHAR_T>(STYLE_BOLD));
        doc->Insert("def\r");

        layout->SetShowControl(SHOW_NONE);
        editor.LayoutDocument(true);
        int hiddenA = CaretColumnAt(editor, view, 1);
        int hiddenD = CaretColumnAt(editor, view, 5);
        CHECK(hiddenA > 10);                                    // centred, not at the margin
        CHECK(hiddenD == hiddenA + 3);
        CHECK(CaretColumnAt(editor, view, 0) == hiddenA);       // the hidden tab takes no column

        layout->SetShowControl(SHOW_ALL);
        editor.LayoutDocument(true);
        CHECK(CaretColumnAt(editor, view, 0) == hiddenA);       // the ! badge starts the line
        int shownA = CaretColumnAt(editor, view, 1);
        CHECK(shownA == hiddenA + 1);
        int badgeCols = CaretColumnAt(editor, view, 5) - CaretColumnAt(editor, view, 4);
        CHECK(badgeCols >= 1);
        CHECK(CaretColumnAt(editor, view, 5) == hiddenD + 1 + badgeCols);
    }

    SUBCASE("the end-of-file marker is never drawn")
    {
        doc->Insert("abc");                                     // EOF at 3
        for (eShowControl mode : { SHOW_ALL, SHOW_DOT, SHOW_NONE })
        {
            CAPTURE(static_cast<int>(mode));
            layout->SetShowControl(mode);
            editor.LayoutDocument(true);
            int lastColumn = CaretColumnAt(editor, view, 2);
            CHECK(CaretColumnAt(editor, view, 3) == lastColumn + 1);
        }
    }
}


// Regression: the TUI applies the Preferences default font at startup with
// SetFont; the cached column width (cursor and ruler positions) has to follow
// the new font after the relayout
TEST_CASE("cWSEditorCtrl - a new default font updates the column width after relayout")
{
    cWSEditorCtrl editor;
    COORD_T width12 = editor.GetColumnWidth();

    editor.SetFont("Courier New|24.0|0|0|0|0|0");
    editor.LayoutDocument(true);
    CHECK(editor.GetFont() == "Courier New|24.0|0|0|0|0|0");
    CHECK(editor.GetColumnWidth() > width12);
}


TEST_CASE("cWSEditorCtrl - ^KD saves, clears and returns to the Opening screen")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-kd-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cWSEditorCtrl editor;
    cWordStarInput input(&editor);
    POSITION_T emptySize = editor.GetDocument()->GetTextSize();

    SUBCASE("a named document is saved and closed")
    {
        editor.mFileDir = dir.string();
        editor.mFileName = "kd.txt";
        editor.mFileSet = true;
        editor.GetDocument()->Insert("some text");
        REQUIRE(editor.GetDocument()->IsModified() == true);

        CHECK(input.OnControlKChar('d') == true);
        CHECK(editor.ReturnToOpeningRequested() == true);
        CHECK(editor.GetDocument()->GetTextSize() == emptySize);
        CHECK(std::filesystem::exists(dir / "kd.txt") == true);
    }

    SUBCASE("an untitled document whose Save As is cancelled stays open")
    {
        editor.GetDocument()->Insert("some text");
        REQUIRE(editor.mFileSet == false);

        CHECK(input.OnControlKChar('d') == false);
        CHECK(editor.ReturnToOpeningRequested() == false);
        CHECK(editor.GetDocument()->GetTextSize() == emptySize + 9);
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorCtrl - autosave writes the recovery file of an untitled document")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-recovery-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;
    setenv("WORDTSAR_RECOVERY_DIR", dir.c_str(), 1);

    {
        cWSEditorCtrl editor;
        editor.GetDocument()->Insert("unsaved text");
        REQUIRE(editor.mFileSet == false);

        editor.AutoSaveRecovery();

        std::filesystem::path recovery = editor.GetRecoveryPath();
        REQUIRE(recovery.empty() == false);
        CHECK(recovery.parent_path() == dir);
        CHECK(std::filesystem::exists(recovery) == true);
    }

    unsetenv("WORDTSAR_RECOVERY_DIR");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorCtrl - a failed backup marks the status message as an error")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-bakerr-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    {
        cWSEditorCtrl editor;
        editor.GetDocument()->Insert("some text");
        REQUIRE(editor.GetDocument()->IsModified() == true);
        editor.mBackupFileName = (dir / "missing" / "doc-bak.ws").string();

        editor.AutoSaveBackup();
        CHECK(editor.GetStatusMessage().rfind("Backup save failed: ", 0) == 0);
        CHECK(editor.IsStatusError() == true);

        editor.SetStatusMessage("Sent to x", false, 90);
        CHECK(editor.IsStatusError() == false);

        editor.SetStatusMessage("Backup save failed: x", false, 2, true);
        editor.TickStatusMessage();
        CHECK(editor.IsStatusError() == true);
        editor.TickStatusMessage();
        CHECK(editor.GetStatusMessage().empty() == true);
        CHECK(editor.IsStatusError() == false);
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


namespace
{

std::string ReadFileBytes(const std::filesystem::path& path)
{
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void WriteFileBytes(const std::filesystem::path& path, const std::string& bytes)
{
    std::ofstream f(path, std::ios::binary);
    f << bytes;
}

}


TEST_CASE("cWSEditorCtrl - a file opened as text saves as text, a WordStar file as WordStar")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-nondoc-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    REQUIRE(doc != nullptr);

    SUBCASE("a text file with an unknown extension")
    {
        auto path = dir / "setup.def";
        WriteFileBytes(path, "key=value\r\nother=1\r\n");
        REQUIRE(editor.LoadFile(path.string()));

        doc->SetPosition(0);
        doc->Insert("# ");
        REQUIRE(editor.SaveFile(path.string()));

        std::string expected = "# key=value\r\nother=1\r\n";
        CHECK(ReadFileBytes(path) == expected);
    }

    SUBCASE("a WordStar file with an unknown extension")
    {
        doc->Insert("Hello\r");
        REQUIRE(editor.SaveFile((dir / "doc.ws").string()));
        std::filesystem::copy_file(dir / "doc.ws", dir / "doc.def");

        REQUIRE(editor.LoadFile((dir / "doc.def").string()));
        doc->SetPosition(0);
        doc->Insert("X");
        REQUIRE(editor.SaveFile((dir / "doc.def").string()));

        std::string bytes = ReadFileBytes(dir / "doc.def");
        REQUIRE(bytes.empty() == false);
        CHECK(static_cast<unsigned char>(bytes[0]) == 0x1D);
    }

    SUBCASE("a new document saved with an unknown extension")
    {
        doc->Insert("Hello\r");
        REQUIRE(editor.SaveFile((dir / "new.def").string()));

        std::string bytes = ReadFileBytes(dir / "new.def");
        REQUIRE(bytes.empty() == false);
        CHECK(static_cast<unsigned char>(bytes[0]) == 0x1D);
    }

    SUBCASE("a new document after a text file was abandoned")
    {
        auto path = dir / "setup.def";
        WriteFileBytes(path, "key=value\r\n");
        REQUIRE(editor.LoadFile(path.string()));
        editor.AbandonFile();

        doc->Insert("Hello\r");
        REQUIRE(editor.SaveFile((dir / "new.def").string()));

        std::string bytes = ReadFileBytes(dir / "new.def");
        REQUIRE(bytes.empty() == false);
        CHECK(static_cast<unsigned char>(bytes[0]) == 0x1D);
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorCtrl - the save format follows the last save with a known extension")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-savefmt-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    REQUIRE(doc != nullptr);

    SUBCASE("a text file saved as .ws, then with an unknown extension")
    {
        auto path = dir / "notes.def";
        WriteFileBytes(path, "key=value\r\n");
        REQUIRE(editor.LoadFile(path.string()));

        REQUIRE(editor.SaveFile((dir / "x.ws").string()));
        REQUIRE(editor.SaveFile((dir / "y.def").string()));

        std::string bytes = ReadFileBytes(dir / "y.def");
        REQUIRE(bytes.empty() == false);
        CHECK(static_cast<unsigned char>(bytes[0]) == 0x1D);
    }

    SUBCASE("a WordStar file saved as .txt, then with an unknown extension")
    {
        doc->Insert("Hello\r");
        REQUIRE(editor.SaveFile((dir / "doc.ws").string()));
        REQUIRE(editor.LoadFile((dir / "doc.ws").string()));

        REQUIRE(editor.SaveFile((dir / "x.txt").string()));
        REQUIRE(editor.SaveFile((dir / "y.def").string()));

        std::string expected = "Hello\n";
        CHECK(ReadFileBytes(dir / "y.def") == expected);
    }

    SUBCASE("an unknown extension keeps the format")
    {
        auto path = dir / "notes.def";
        WriteFileBytes(path, "key=value\r\n");
        REQUIRE(editor.LoadFile(path.string()));

        REQUIRE(editor.SaveFile((dir / "x.ini").string()));
        REQUIRE(editor.SaveFile((dir / "y.def").string()));

        std::string expected = "key=value\r\n";
        CHECK(ReadFileBytes(dir / "x.ini") == expected);
        CHECK(ReadFileBytes(dir / "y.def") == expected);
    }

    SUBCASE("inserting a WordStar file into a text file keeps text")
    {
        doc->Insert("Hello\r");
        REQUIRE(editor.SaveFile((dir / "doc.ws").string()));

        auto path = dir / "notes.def";
        WriteFileBytes(path, "key=value\r\n");
        REQUIRE(editor.LoadFile(path.string()));
        doc->SetPosition(0);
        REQUIRE(editor.InsertFileAtCursor((dir / "doc.ws").string()));
        REQUIRE(editor.SaveFile((dir / "y.def").string()));

        std::string bytes = ReadFileBytes(dir / "y.def");
        REQUIRE(bytes.empty() == false);
        CHECK(static_cast<unsigned char>(bytes[0]) != 0x1D);
        CHECK(bytes.find("key=value") != std::string::npos);
    }

    SUBCASE("a failed save keeps the format")
    {
        auto path = dir / "notes.def";
        WriteFileBytes(path, "key=value\r\n");
        REQUIRE(editor.LoadFile(path.string()));

        CHECK_FALSE(editor.SaveFile((dir / "missing" / "x.ws").string()));
        REQUIRE(editor.SaveFile((dir / "y.def").string()));

        std::string expected = "key=value\r\n";
        CHECK(ReadFileBytes(dir / "y.def") == expected);
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


namespace
{

class cBlockTargetEditor : public cWSEditorCtrl
{
public:
    std::string mTarget;

    eFileExistsChoice mChoice = eFileExistsChoice::Overwrite;

    std::string PromptForWriteBlockFile(bool& asciiFormat, bool asciiLocked) override
    {
        (void)asciiFormat;
        (void)asciiLocked;
        return mTarget;
    }

    eFileExistsChoice ConfirmOverwriteOrAppend(const std::string& filename) override
    {
        (void)filename;
        return mChoice;
    }
};

}   // anonymous namespace


TEST_CASE("cWSEditorCtrl - plain-text output carries no end-of-file marker")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-noeof-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cBlockTargetEditor editor;
    cDocument* doc = editor.GetDocument();
    REQUIRE(doc != nullptr);
    doc->Insert("Hello\rWorld");

    SUBCASE("save as .txt")
    {
        REQUIRE(editor.SaveFile((dir / "a.txt").string()));
        CHECK(ReadFileBytes(dir / "a.txt") == "Hello\nWorld");
    }

    SUBCASE("a text file saved again")
    {
        auto path = dir / "notes.def";
        WriteFileBytes(path, "Hello\r\nWorld");
        REQUIRE(editor.LoadFile(path.string()));
        REQUIRE(editor.SaveFile(path.string()));
        REQUIRE(editor.LoadFile(path.string()));
        REQUIRE(editor.SaveFile(path.string()));
        CHECK(ReadFileBytes(path) == "Hello\r\nWorld");
    }

    SUBCASE("write the whole document as a block")
    {
        doc->SetPosition(0);
        doc->SetBeginBlock();
        doc->SetPosition(doc->GetTextSize());
        doc->SetEndBlock();
        doc->SetTextFile(true);
        editor.mTarget = (dir / "block.txt").string();
        editor.WriteBlockToFile();
        CHECK(ReadFileBytes(dir / "block.txt") == "Hello\nWorld");
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorCtrl - a text file saves with the line endings it was opened with")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-eol-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    REQUIRE(doc != nullptr);

    auto roundTrip = [&](const std::string& name, const std::string& bytes)
    {
        auto path = dir / name;
        WriteFileBytes(path, bytes);
        REQUIRE(editor.LoadFile(path.string()));
        REQUIRE(editor.SaveFile(path.string()));
        return ReadFileBytes(path);
    };

    SUBCASE("LF")
    {
        std::string bytes = "one\ttwo\nthree\n\nfour\n";
        CHECK(roundTrip("lf.txt", bytes) == bytes);
    }

    SUBCASE("CRLF")
    {
        std::string bytes = "one\ttwo\r\nthree\r\n\r\nfour\r\n";
        CHECK(roundTrip("crlf.txt", bytes) == bytes);
    }

    SUBCASE("CR")
    {
        std::string bytes = "one\ttwo\rthree\r\rfour\r";
        CHECK(roundTrip("cr.txt", bytes) == bytes);
    }

    SUBCASE("no newline at the end")
    {
        std::string bytes = "one\ntwo";
        CHECK(roundTrip("nonl.txt", bytes) == bytes);
    }

    SUBCASE("mixed line endings use the first one")
    {
        CHECK(roundTrip("mixed.txt", "a\nb\r\nc\r") == "a\nb\nc\n");
    }

    SUBCASE("a new document saved as .txt uses LF")
    {
        doc->Insert("Hello\rWorld\r");
        REQUIRE(editor.SaveFile((dir / "new.txt").string()));
        CHECK(ReadFileBytes(dir / "new.txt") == "Hello\nWorld\n");
    }

    SUBCASE("a WordStar file saved as .txt uses LF")
    {
        doc->Insert("Hello\rWorld\r");
        REQUIRE(editor.SaveFile((dir / "doc.ws").string()));
        REQUIRE(editor.LoadFile((dir / "doc.ws").string()));
        REQUIRE(editor.SaveFile((dir / "doc.txt").string()));
        CHECK(ReadFileBytes(dir / "doc.txt") == "Hello\nWorld\n");
    }

    SUBCASE("a CRLF text file then a WordStar file")
    {
        doc->Insert("Hello\r");
        REQUIRE(editor.SaveFile((dir / "doc.ws").string()));
        WriteFileBytes(dir / "crlf.txt", "a\r\n");
        REQUIRE(editor.LoadFile((dir / "crlf.txt").string()));
        REQUIRE(editor.LoadFile((dir / "doc.ws").string()));
        REQUIRE(editor.SaveFile((dir / "doc.txt").string()));
        CHECK(ReadFileBytes(dir / "doc.txt") == "Hello\n");
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorCtrl - a text file ends at the first 0x1A, the rest is saved back unchanged")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-eot-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    REQUIRE(doc != nullptr);

    const std::string tail = std::string("\x1A") + "TAILMARK" + std::string(3, '\x1A');

    auto shownText = [&](void)
    {
        return doc->GetPlainText(0, doc->GetTextSize(), "\n");
    };

    SUBCASE("LF: only the text is shown, an unedited save is byte-identical")
    {
        std::string bytes = "one\ttwo\nthree\n" + tail;
        WriteFileBytes(dir / "lf.txt", bytes);
        REQUIRE(editor.LoadFile((dir / "lf.txt").string()));
        CHECK(shownText() == "one\ttwo\nthree\n");
        REQUIRE(editor.SaveFile((dir / "lf.txt").string()));
        CHECK(ReadFileBytes(dir / "lf.txt") == bytes);
    }

    SUBCASE("CRLF: only the text is shown, an unedited save is byte-identical")
    {
        std::string bytes = "one\r\ntwo\r\n" + tail;
        WriteFileBytes(dir / "crlf.txt", bytes);
        REQUIRE(editor.LoadFile((dir / "crlf.txt").string()));
        CHECK(shownText() == "one\ntwo\n");
        REQUIRE(editor.SaveFile((dir / "crlf.txt").string()));
        CHECK(ReadFileBytes(dir / "crlf.txt") == bytes);
    }

    SUBCASE("an edit before the 0x1A keeps the same tail")
    {
        WriteFileBytes(dir / "edit.txt", "one\ntwo\n" + tail);
        REQUIRE(editor.LoadFile((dir / "edit.txt").string()));
        doc->SetPosition(0);
        doc->Insert("X");
        REQUIRE(editor.SaveFile((dir / "edit.txt").string()));
        CHECK(ReadFileBytes(dir / "edit.txt") == "Xone\ntwo\n" + tail);
    }

    SUBCASE("a text document saved to a name without extension keeps the tail")
    {
        WriteFileBytes(dir / "a.txt", "one\n" + tail);
        REQUIRE(editor.LoadFile((dir / "a.txt").string()));
        REQUIRE(editor.SaveFile((dir / "b").string()));
        CHECK(ReadFileBytes(dir / "b") == "one\n" + tail);
    }

    SUBCASE("a file without 0x1A gets none on save")
    {
        WriteFileBytes(dir / "none.txt", "one\ntwo");
        REQUIRE(editor.LoadFile((dir / "none.txt").string()));
        REQUIRE(editor.SaveFile((dir / "none.txt").string()));
        CHECK(ReadFileBytes(dir / "none.txt") == "one\ntwo");
    }

    SUBCASE("control bytes after the 0x1A over 5% of the file: still opens as text")
    {
        std::string bytes = "one\ntwo\n" + std::string("\x1A") + std::string(40, '\x01') + std::string(40, '\x1A');
        WriteFileBytes(dir / "macro.txt", bytes);
        REQUIRE(editor.LoadFile((dir / "macro.txt").string()));
        CHECK(doc->IsTextFile());
        CHECK(shownText() == "one\ntwo\n");
        REQUIRE(editor.SaveFile((dir / "macro.txt").string()));
        CHECK(ReadFileBytes(dir / "macro.txt") == bytes);
    }

    SUBCASE("a WordStar save drops the tail")
    {
        WriteFileBytes(dir / "ws.txt", "one\ntwo\n" + tail);
        REQUIRE(editor.LoadFile((dir / "ws.txt").string()));
        REQUIRE(editor.SaveFile((dir / "ws.ws").string()));
        CHECK(ReadFileBytes(dir / "ws.ws").find("TAILMARK") == std::string::npos);
        REQUIRE(editor.SaveFile((dir / "ws-again.txt").string()));
        CHECK(ReadFileBytes(dir / "ws-again.txt") == "one\ntwo\n");
    }

    SUBCASE("an RTF export keeps the tail for the next text save")
    {
        WriteFileBytes(dir / "rtf.txt", "one\n" + tail);
        REQUIRE(editor.LoadFile((dir / "rtf.txt").string()));
        REQUIRE(editor.SaveFile((dir / "rtf.rtf").string()));
        CHECK(ReadFileBytes(dir / "rtf.rtf").find("TAILMARK") == std::string::npos);
        REQUIRE(editor.SaveFile((dir / "rtf-again.txt").string()));
        CHECK(ReadFileBytes(dir / "rtf-again.txt") == "one\n" + tail);
        REQUIRE(editor.SaveFile((dir / "rtf.ws").string()));
        REQUIRE(editor.SaveFile((dir / "rtf-ws.txt").string()));
        CHECK(ReadFileBytes(dir / "rtf-ws.txt") == "one\n");
    }

    SUBCASE("a failed WordStar save keeps the tail")
    {
        WriteFileBytes(dir / "fail.txt", "one\n" + tail);
        REQUIRE(editor.LoadFile((dir / "fail.txt").string()));
        CHECK(editor.SaveFile((dir / "no-such-dir" / "fail.ws").string()) == false);
        CHECK(doc->IsTextFile());
        REQUIRE(editor.SaveFile((dir / "fail-again.txt").string()));
        CHECK(ReadFileBytes(dir / "fail-again.txt") == "one\n" + tail);
    }

    SUBCASE("a WordStar file saved as text gets no tail")
    {
        WriteFileBytes(dir / "src.txt", "one\n");
        REQUIRE(editor.LoadFile((dir / "src.txt").string()));
        REQUIRE(editor.SaveFile((dir / "src.ws").string()));
        REQUIRE(ReadFileBytes(dir / "src.ws").find('\x1A') != std::string::npos);
        WriteFileBytes(dir / "tail.txt", "two\n" + tail);
        REQUIRE(editor.LoadFile((dir / "tail.txt").string()));
        REQUIRE(editor.LoadFile((dir / "src.ws").string()));
        REQUIRE(editor.SaveFile((dir / "from-ws.txt").string()));
        std::string saved = ReadFileBytes(dir / "from-ws.txt");
        CHECK(saved.find("one") != std::string::npos);
        CHECK(saved.find('\x1A') == std::string::npos);
        CHECK(saved.find("TAILMARK") == std::string::npos);
    }

    SUBCASE("abandoning the document clears the tail")
    {
        WriteFileBytes(dir / "quit.txt", "one\n" + tail);
        REQUIRE(editor.LoadFile((dir / "quit.txt").string()));
        editor.AbandonFile();
        doc = editor.GetDocument();
        doc->Insert("new\r");
        REQUIRE(editor.SaveFile((dir / "new.txt").string()));
        CHECK(ReadFileBytes(dir / "new.txt") == "new\n");
    }

    SUBCASE("opening another text file replaces the tail")
    {
        WriteFileBytes(dir / "first.txt", "one\n" + tail);
        WriteFileBytes(dir / "second.txt", "two\n");
        REQUIRE(editor.LoadFile((dir / "first.txt").string()));
        REQUIRE(editor.LoadFile((dir / "second.txt").string()));
        REQUIRE(editor.SaveFile((dir / "second.txt").string()));
        CHECK(ReadFileBytes(dir / "second.txt") == "two\n");
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorCtrl - Write Block to File writes plain text from a text document")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-kwtext-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cBlockTargetEditor editor;
    cDocument* doc = editor.GetDocument();
    REQUIRE(doc != nullptr);

    auto writeWholeDocument = [&](void)
    {
        doc->SetPosition(0);
        doc->SetBeginBlock();
        doc->SetPosition(doc->GetTextSize());
        doc->SetEndBlock();
        editor.mTarget = (dir / "block.txt").string();
        editor.WriteBlockToFile();
        return ReadFileBytes(dir / "block.txt");
    };

    SUBCASE("a CRLF text file with a tab")
    {
        WriteFileBytes(dir / "crlf.txt", "a\tb\r\nc\r\n");
        REQUIRE(editor.LoadFile((dir / "crlf.txt").string()));
        CHECK(writeWholeDocument() == "a\tb\nc\n");
    }

    SUBCASE("a line that starts with a dot")
    {
        WriteFileBytes(dir / "dot.txt", "a\n.pa\n\tb\n");
        REQUIRE(editor.LoadFile((dir / "dot.txt").string()));
        CHECK(writeWholeDocument() == "a\n.pa\n\tb\n");
    }

    SUBCASE("append to an LF text file")
    {
        WriteFileBytes(dir / "doc.txt", "a\tb\n.pa x\n");
        REQUIRE(editor.LoadFile((dir / "doc.txt").string()));
        WriteFileBytes(dir / "block.txt", "x\n");
        editor.mChoice = cEditorBase::eFileExistsChoice::Append;
        CHECK(writeWholeDocument() == "x\na\tb\n.pa x\n");
    }

    SUBCASE("append to a CRLF text file")
    {
        WriteFileBytes(dir / "doc.txt", "a\tb\n.pa x\n");
        REQUIRE(editor.LoadFile((dir / "doc.txt").string()));
        WriteFileBytes(dir / "block.txt", "x\r\n");
        editor.mChoice = cEditorBase::eFileExistsChoice::Append;
        CHECK(writeWholeDocument() == "x\r\na\tb\r\n.pa x\r\n");
    }

    SUBCASE("markers in a text document")
    {
        sWSTab tab;
        tab.type = TAB_TAB;
        tab.tabsize = 0;
        tab.abstabsize = 0;
        tab.size = 0;

        doc->SetTextFile(true);
        doc->Insert("A");
        doc->InsertTab(tab);
        doc->Insert(static_cast<CHAR_T>(STYLE_BOLD));
        doc->Insert("B");
        doc->Insert(static_cast<CHAR_T>(STYLE_BOLD));
        doc->InsertVariable(VAR_DATE);
        editor.InsertPastedText("\rC\x7f" "D");       // 0x7F as a raw byte
        doc->Insert(static_cast<CHAR_T>(MARKER_CHAR)); // a bare marker
        CHECK(writeWholeDocument() == "A\tB\nC\x7f" "D");
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorCtrl - clipboard copy writes plain text with LF line endings")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    REQUIRE(doc != nullptr);

    sWSTab tab;
    tab.type = TAB_TAB;
    tab.tabsize = 0;
    tab.abstabsize = 0;
    tab.size = 0;

    sInternalFonts font;
    font.fontname = "Courier";
    font.size = 12.0;
    font.haveWSFont = false;
    font.name = "Courier";

    sNote footnote;
    footnote.symbol = NOTE_NUMBER;
    footnote.text = "a footnote";

    doc->Insert("A");
    doc->InsertTab(tab);
    doc->Insert(static_cast<CHAR_T>(STYLE_BOLD));
    doc->Insert("B");
    doc->Insert(static_cast<CHAR_T>(STYLE_BOLD));
    doc->InsertFont(font);
    doc->InsertFootnote(footnote);
    doc->SetTextFile(true);
    editor.InsertPastedText("\rC\x7f" "D\r");      // 0x7F as a raw byte
    doc->Insert(static_cast<CHAR_T>(MARKER_CHAR));   // a bare marker

    doc->SetPosition(0);
    doc->SetBeginBlock();
    doc->SetPosition(doc->GetTextSize());
    doc->SetEndBlock();

    std::string expected = "A\tB\nC\x7f" "D\n";
    CHECK(editor.GetClipboardText() == expected);
}


TEST_CASE("cWSEditorCtrl - an export format leaves the save format unchanged")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-exportfmt-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    REQUIRE(doc != nullptr);

    SUBCASE("a text file saved as .rtf, then with an unknown extension")
    {
        auto path = dir / "notes.def";
        WriteFileBytes(path, "key=value\r\n");
        REQUIRE(editor.LoadFile(path.string()));

        REQUIRE(editor.SaveFile((dir / "x.rtf").string()));
        REQUIRE(editor.SaveFile((dir / "y.def").string()));

        std::string expected = "key=value\r\n";
        CHECK(ReadFileBytes(dir / "y.def").substr(0, expected.size()) == expected);
    }

    SUBCASE("a WordStar file saved as .rtf, then with an unknown extension")
    {
        doc->Insert("Hello\r");
        REQUIRE(editor.SaveFile((dir / "doc.ws").string()));
        REQUIRE(editor.LoadFile((dir / "doc.ws").string()));

        REQUIRE(editor.SaveFile((dir / "x.rtf").string()));
        REQUIRE(editor.SaveFile((dir / "y.def").string()));

        std::string bytes = ReadFileBytes(dir / "y.def");
        REQUIRE(bytes.empty() == false);
        CHECK(static_cast<unsigned char>(bytes[0]) == 0x1D);
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorView - cursor up moves past every automatic page-break line")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 30, 120});
    cWordStarInput input(&editor);

    for (int para = 0; para < 60; ++para)
    {
        doc->Insert("Absatz " + std::to_string(para) +
                    ": Die Größe der Übung wird später geprüft, und zwar "
                    "für alle Seiten des Dokuments gleichermaßen.\r");
    }
    editor.LayoutDocument(true);

    LINE_T total = layout->GetNumberOfLines();
    int pageBreaks = 0;
    int splitParagraphs = 0;
    for (LINE_T ln = 1; ln < total; ++ln)
    {
        if (layout->GetLineByRawLineNumber(ln)->pagenumber !=
            layout->GetLineByRawLineNumber(ln - 1)->pagenumber)
        {
            pageBreaks++;
            if (doc->GetParagraphFromPosition(layout->GetLineByRawLineNumber(ln)->documentPosition) ==
                doc->GetParagraphFromPosition(layout->GetLineByRawLineNumber(ln - 1)->documentPosition))
            {
                splitParagraphs++;
            }
        }
    }
    REQUIRE(pageBreaks >= 2);
    REQUIRE(splitParagraphs >= 1);

    for (eShowControl mode : { SHOW_ALL, SHOW_DOT, SHOW_NONE })
    {
        CAPTURE(static_cast<int>(mode));
        layout->SetShowControl(mode);
        editor.LayoutDocument(true);

        // Walk to the top from column 0 of the last line and from column 30 of
        // the line above it; every Up must land one line higher.
        total = layout->GetNumberOfLines();
        REQUIRE(total >= 2);
        for (POSITION_T column : { POSITION_T(0), POSITION_T(30) })
        {
            CAPTURE(column);
            LINE_T startLine = (column == 0) ? total - 1 : total - 2;
            const sLineLayout* first = layout->GetLineByRawLineNumber(startLine);
            REQUIRE(first != nullptr);
            if (column == 0)
            {
                editor.MoveCaretToDocEnd();
            }
            else
            {
                doc->SetPosition(first->documentPosition + column + 1);
                editor.MoveCaretLeft();
            }
            REQUIRE(layout->GetLineFromPosition(doc->GetPosition()) == startLine);
            wordstartui::cScreen screen;
            screen.Resize(30, 120);
            view.Draw(screen);

            for (LINE_T expected = startLine - 1; expected >= 0; --expected)
            {
                CAPTURE(expected);
                input.HandleSpecialKey(SPECIAL_UP);
                view.Draw(screen);
                CHECK(layout->GetLineFromPosition(doc->GetPosition()) == expected);
                if (layout->GetLineFromPosition(doc->GetPosition()) != expected)
                {
                    break;
                }
            }
        }
    }
}


namespace
{

// Dialog host that feeds queued key events to modal dialogs; an empty queue
// cancels the dialog.
class cSpellScriptHost : public iWSDialogHost
{
public:
    void QueueSpecial(wordstartui::eSpecialKey key)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_SPECIAL;
        event.special = key;
        mEvents.push_back(event);
    }

    void QueueText(const std::string& text)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_TEXT;
        event.textUtf8 = text;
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
        mModals = mModals + 1;
        wordstartui::cScreen screen;
        screen.Resize(40, 120);
        draw(screen, mTheme);
        wordstartui::sInputEvent escape{};
        escape.type = wordstartui::INPUT_TYPE_SPECIAL;
        escape.special = wordstartui::SPECIAL_KEY_ESCAPE;
        while (true)
        {
            wordstartui::sInputEvent event = escape;
            if (mEvents.empty() == false)
            {
                event = mEvents.front();
                mEvents.pop_front();
            }
            if (handle(event) == false)
            {
                break;
            }
        }
    }

    const wordstartui::cTheme& HostTheme(void) override
    {
        return mTheme;
    }

    wordstartui::sTerminalSize HostScreenSize(void) override
    {
        wordstartui::sTerminalSize size;
        size.rows = 40;
        size.cols = 120;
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


TEST_CASE("cWSEditorCtrl - spell check Replace with a suggestion that ends in the following period")
{
    const std::string language = "de_DE";
    cSpellChecker checker(language);
    REQUIRE(checker.CheckWord("evtl") == false);
    std::vector<std::string> suggestions = checker.suggestions("evtl");
    auto found = std::find(suggestions.begin(), suggestions.end(), "evtl.");
    INFO("suggestions: ", doctest::toString(suggestions.size()));
    REQUIRE(found != suggestions.end());
    size_t index = static_cast<size_t>(found - suggestions.begin());

    cWSEditorCtrl editor;
    cSpellScriptHost host;
    editor.SetDialogHost(&host);
    editor.mSpellCheckLanguage = language;
    cDocument* doc = editor.GetDocument();
    doc->Insert("evtl.");
    editor.LayoutDocument(true);

    // M shows the next five suggestions, a digit picks one on the page.
    for (size_t page = 0; page < index / 5; ++page)
    {
        host.QueueText("M");
    }
    host.QueueText(std::to_string(index % 5 + 1));

    editor.SpellCheckDocument();

    std::string text = doc->GetText();
    text = text.substr(0, text.find('\x1A'));
    text = text.substr(0, text.find('\x7F'));
    CHECK(host.mModals >= 1);
    CHECK(text == "evtl.");
}


TEST_CASE("cWSEditorCtrl - spell check Replace in overwrite mode keeps the text after the word")
{
    const std::string language = "en_US";
    cSpellChecker checker(language);
    REQUIRE(checker.CheckWord("subjct") == false);
    std::vector<std::string> suggestions = checker.suggestions("subjct");
    REQUIRE(suggestions.empty() == false);

    cWSEditorCtrl editor;
    cSpellScriptHost host;
    editor.SetDialogHost(&host);
    editor.mSpellCheckLanguage = language;
    editor.mInsertMode = false;
    cDocument* doc = editor.GetDocument();
    doc->Insert("subjct cat sat");
    editor.LayoutDocument(true);
    doc->SetPosition(0);

    host.QueueText("1");
    editor.SpellCheckDocument();

    std::string text = doc->GetText();
    text = text.substr(0, text.find('\x1A'));
    text = text.substr(0, text.find('\x7F'));
    CHECK(text == suggestions[0] + " cat sat");
}


TEST_CASE("cWSEditorCtrl - ^KS on an opened Word file saves NAME.ws, Save As .docx writes a Word file")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-docxsave-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    // The text lines of the document, without dot commands and empty lines
    auto plainText = [](cWSEditorCtrl& editor)
    {
        std::string text = editor.GetDocument()->GetText();
        text = text.substr(0, text.find('\x1A'));
        text = text.substr(0, text.find('\x7F'));
        std::string lines;
        size_t start = 0;
        while (start < text.size())
        {
            size_t end = text.find('\r', start);
            if (end == std::string::npos)
            {
                end = text.size();
            }
            std::string line = text.substr(start, end - start);
            if ((line.empty() == false) && (line[0] != '.'))
            {
                lines += line + "\n";
            }
            start = end + 1;
        }
        return lines;
    };

    std::filesystem::path original = dir / "report.docx";
    {
        cWSEditorCtrl source;
        source.GetDocument()->Insert("Hello Word\r");
        cDOCXFile writer(&source);
        REQUIRE(writer.SaveFile(original.string(), source.GetDocument()->GetTextSize()));
    }
    std::string originalBytes = ReadFileBytes(original);

    cWSEditorCtrl editor;
    cSpellScriptHost host;
    editor.SetDialogHost(&host);
    REQUIRE(editor.LoadFile(original.string()));
    std::string text = plainText(editor);
    REQUIRE(text == "Hello Word\n");

    // ^KS: the Save As name field holds report.ws; Enter accepts it
    host.QueueSpecial(wordstartui::SPECIAL_KEY_ENTER);
    editor.mInput->HandleKey(CTRL_K, false);
    editor.mInput->HandleKey('s', false);

    CHECK(ReadFileBytes(original) == originalBytes);
    CHECK(std::filesystem::exists(dir / "report.ws"));
    CHECK(editor.mFileName == "report.ws");

    // ^KT to a new .docx name exports a Word file
    host.QueueText("copy.docx");
    host.QueueSpecial(wordstartui::SPECIAL_KEY_ENTER);
    editor.mInput->HandleKey(CTRL_K, false);
    editor.mInput->HandleKey('t', false);

    REQUIRE(std::filesystem::exists(dir / "copy.docx"));
    cWSEditorCtrl reloaded;
    cDOCXFile reader(&reloaded);
    CHECK(reader.LoadFile((dir / "copy.docx").string()));
    CHECK(plainText(reloaded) == text);
    CHECK(ReadFileBytes(original) == originalBytes);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


namespace
{

// Dialog host that focuses a dialog as cWSWordTsar::HostRunModal does and
// feeds it queued key events; an empty queue is Esc.
class cRunFocusScriptHost : public iWSDialogHost
{
public:
    void QueueSpecial(wordstartui::eSpecialKey key)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_SPECIAL;
        event.special = key;
        mEvents.push_back(event);
    }

    void QueueText(const std::string& text)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_TEXT;
        event.textUtf8 = text;
        mEvents.push_back(event);
    }

    void HostRunModal(wordstartui::cDialog& dialog) override
    {
        dialog.FocusForRun();
        while (dialog.GetResult() == wordstartui::DIALOG_RESULT_NONE)
        {
            dialog.HandleEvent(NextEvent());
        }
    }

    void HostRunModalRaw(
        const std::function<void(wordstartui::cScreen&, const wordstartui::cTheme&)>& draw,
        const std::function<bool(const wordstartui::sInputEvent&)>& handle) override
    {
        wordstartui::cScreen screen;
        screen.Resize(40, 120);
        draw(screen, mTheme);
        while (handle(NextEvent()) == true)
        {
        }
    }

    const wordstartui::cTheme& HostTheme(void) override
    {
        return mTheme;
    }

    wordstartui::sTerminalSize HostScreenSize(void) override
    {
        wordstartui::sTerminalSize size;
        size.rows = 40;
        size.cols = 120;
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

private:
    wordstartui::sInputEvent NextEvent(void)
    {
        wordstartui::sInputEvent event{};
        event.type = wordstartui::INPUT_TYPE_SPECIAL;
        event.special = wordstartui::SPECIAL_KEY_ESCAPE;
        if (mEvents.empty() == false)
        {
            event = mEvents.front();
            mEvents.pop_front();
        }
        return event;
    }

    std::deque<wordstartui::sInputEvent> mEvents;
    wordstartui::cTheme mTheme;
};

}


TEST_CASE("cWSEditorCtrl - Save As onto another existing file, Enter at the replace question leaves it unchanged")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-saveas-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    std::filesystem::path mine = dir / "mine.ws";
    std::filesystem::path other = dir / "other.ws";
    for (const std::filesystem::path& path : { mine, other })
    {
        cWSEditorCtrl source;
        source.GetDocument()->Insert("Text of " + path.filename().string() + "\r");
        cWordstarFile writer(&source);
        REQUIRE(writer.SaveFile(path.string(), source.GetDocument()->GetTextSize()));
    }
    std::string otherBytes = ReadFileBytes(other);

    cWSEditorCtrl editor;
    cRunFocusScriptHost host;
    editor.SetDialogHost(&host);
    REQUIRE(editor.LoadFile(mine.string()));
    editor.GetDocument()->Insert("Changed ");

    // ^KT, other.ws, Enter in Save As, Enter at the replace question
    host.QueueText("other.ws");
    host.QueueSpecial(wordstartui::SPECIAL_KEY_ENTER);
    host.QueueSpecial(wordstartui::SPECIAL_KEY_ENTER);
    editor.mInput->HandleKey(CTRL_K, false);
    editor.mInput->HandleKey('t', false);

    CHECK(ReadFileBytes(other) == otherBytes);
    CHECK(editor.mFileName == "mine.ws");
    CHECK(editor.GetDocument()->IsModified() == true);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


namespace
{

// Counts which print command a key reaches.
class cPrintCountEditor : public cWSEditorCtrl
{
public:
    void Print(void)
    {
        mPrints = mPrints + 1;
    }

    void PrintPreview(void)
    {
        mPreviews = mPreviews + 1;
    }

    int mPrints = 0;
    int mPreviews = 0;
};

}


TEST_CASE("cWSEditorCtrl - ^KP prints and ^QL spell checks from the cursor's paragraph")
{
    cPrintCountEditor printer;
    printer.SetInputMode(INPUT_WORDSTAR);
    printer.mInput->HandleKey(CTRL_K, false);
    printer.mInput->HandleKey('p', false);
    CHECK(printer.mPrints == 1);
    CHECK(printer.mPreviews == 0);

    const std::string language = "en_US";
    cSpellChecker checker(language);
    REQUIRE(checker.CheckWord("recieve") == false);
    REQUIRE(checker.suggestions("recieve").empty() == false);

    cWSEditorCtrl editor;
    cSpellScriptHost host;
    editor.SetDialogHost(&host);
    editor.SetInputMode(INPUT_WORDSTAR);
    editor.mSpellCheckLanguage = language;
    cDocument* doc = editor.GetDocument();
    doc->Insert("recieve\rrecieve\r");
    editor.LayoutDocument(true);
    POSITION_T secondStart = 0;
    POSITION_T secondEnd = 0;
    doc->GetParagraphStartandEnd(1, secondStart, secondEnd);
    doc->SetPosition(secondStart + 1);

    host.QueueText("1");
    editor.mInput->HandleKey(CTRL_Q, false);
    editor.mInput->HandleKey('l', false);

    CHECK(doc->GetParagraphText(0) == "recieve\r");
    CHECK(doc->GetParagraphText(1) != "recieve\r");
}


TEST_CASE("cWSEditorCtrl - a tab inserted as text is stored as the Tab key stores it")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-texttab-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    SUBCASE("text document: typed and pasted tabs save as 0x09")
    {
        cWSEditorCtrl editor;
        cDocument* doc = editor.GetDocument();
        auto path = dir / "tabs.txt";
        WriteFileBytes(path, "XY\n");
        REQUIRE(editor.LoadFile(path.string()));
        REQUIRE(doc->IsTextFile());

        doc->SetPosition(1);
        editor.Tab();
        editor.InsertPastedText("a\tb");
        CHECK(doc->GetControlChar(3) == STYLE_TAB);

        REQUIRE(editor.SaveFile(path.string()));
        CHECK(ReadFileBytes(path) == "X\ta\tbY\n");
    }

    SUBCASE("WordStar document: a pasted tab saves the same as a typed one")
    {
        cWSEditorCtrl typed;
        typed.InsertText("a");
        typed.Tab();
        typed.InsertText("b");
        REQUIRE(typed.SaveFile((dir / "typed.ws").string()));

        cWSEditorCtrl pasted;
        pasted.InsertPastedText("a\tb");
        REQUIRE(pasted.SaveFile((dir / "pasted.ws").string()));

        CHECK(pasted.GetDocument()->GetControlChar(1) == STYLE_TAB);
        CHECK(ReadFileBytes(dir / "pasted.ws") == ReadFileBytes(dir / "typed.ws"));
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


namespace
{

// "abc", byte, "def" and two long lines so the file loads as text
std::string TuiOneByteFile(unsigned char byte)
{
    std::string filler = "a line of plain text, long enough to keep the file text";
    std::string bytes = "abc";
    bytes += static_cast<char>(byte);
    bytes += "def\n" + filler + "\n" + filler + "\n";
    return bytes;
}

}   // anonymous namespace


TEST_CASE("cWSEditorCtrl - ^KR and paste keep a control byte in a text document only")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-rawinsert-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    REQUIRE(doc != nullptr);

    auto base = dir / "base.txt";
    WriteFileBytes(base, "XY\n");
    auto insert = dir / "insert.txt";
    WriteFileBytes(insert, TuiOneByteFile(0x02));

    auto wholeText = [&](void)
    {
        return doc->GetPlainText(0, doc->GetTextSize(), "\n");
    };

    SUBCASE("^KR of a text file into a text document")
    {
        REQUIRE(editor.LoadFile(base.string()));
        REQUIRE(doc->IsTextFile());
        doc->SetPosition(1);
        REQUIRE(editor.InsertFileAtCursor(insert.string()));
        CHECK(wholeText() == "X" + TuiOneByteFile(0x02) + "Y\n");
        CHECK(doc->GetControlChar(4) != STYLE_BOLD);

        REQUIRE(editor.SaveFile(base.string()));
        CHECK(ReadFileBytes(base) == "X" + TuiOneByteFile(0x02) + "Y\n");
    }

    SUBCASE("^KR of a text file into a WordStar document")
    {
        REQUIRE(doc->IsTextFile() == false);
        REQUIRE(editor.InsertFileAtCursor(insert.string()));
        CHECK(doc->GetControlChar(3) == STYLE_BOLD);
        CHECK(doc->GetPlainText(0, 8, "\n") == "abcdef\n");
    }

    SUBCASE("plain-text paste into a text document")
    {
        REQUIRE(editor.LoadFile(base.string()));
        REQUIRE(doc->IsTextFile());
        doc->SetPosition(1);
        editor.InsertPastedText("a\x02" "b\x1B" "c\x7F");
        CHECK(wholeText() == "Xa\x02" "b\x1B" "c\x7FY\n");
        CHECK(doc->GetControlChar(2) != STYLE_BOLD);

        doc->SetPosition(0);
        doc->SetBeginBlock();
        doc->SetPosition(doc->GetTextSize());
        doc->SetEndBlock();
        CHECK(editor.GetClipboardText() == "Xa\x02" "b\x1B" "c\x7FY\n");

        REQUIRE(editor.SaveFile(base.string()));
        CHECK(ReadFileBytes(base) == "Xa\x02" "b\x1B" "c\x7FY\n");
    }

    SUBCASE("plain-text paste into a WordStar document is unchanged")
    {
        REQUIRE(doc->IsTextFile() == false);
        editor.InsertPastedText("a\x02" "b\x02" "c");
        CHECK(doc->GetControlChar(1) == STYLE_BOLD);
        CHECK(doc->GetControlChar(3) == STYLE_BOLD);
        CHECK(wholeText() == "abc");
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorView - a raw byte shows as ^B in the control code colours with ^OD on and off")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 200});

    // A0 ^B1 B2 \r3
    doc->Insert("A");
    doc->InsertRawByte(0x02);
    doc->Insert("B\r");

    for (eShowControl mode : { SHOW_ALL, SHOW_NONE })
    {
        CAPTURE(static_cast<int>(mode));
        layout->SetShowControl(mode);
        editor.LayoutDocument(true);

        int colA = CaretColumnAt(editor, view, 0);
        int colByte = CaretColumnAt(editor, view, 1);
        int colB = CaretColumnAt(editor, view, 2);
        CHECK(colByte == colA + 1);
        CHECK(colB == colByte + 2);

        doc->SetPosition(0);
        wordstartui::cScreen screen;
        screen.Resize(60, 200);
        view.Draw(screen);
        int row = view.GetCaretRow();

        const wordstartui::sCell* caret = screen.GetCell(row, colByte);
        const wordstartui::sCell* letter = screen.GetCell(row, colByte + 1);
        const wordstartui::sCell* b = screen.GetCell(row, colB);
        REQUIRE(caret != nullptr);
        REQUIRE(letter != nullptr);
        REQUIRE(b != nullptr);
        CHECK(caret->textUtf8 == "^");
        CHECK(letter->textUtf8 == "B");
        CHECK(caret->style.fg == editor.mHighlightFgColour);
        CHECK(caret->style.bg == editor.mHighlightColour);
        CHECK(letter->style.bg == editor.mHighlightColour);
        CHECK(b->textUtf8 == "B");
        CHECK((b->style.attrs & wordstartui::CELL_ATTR_BOLD) == 0);
    }
}


TEST_CASE("cWSEditorView - ^PX text uses the strikethrough attribute or else its colours")
{
    for (bool supported : { true, false })
    {
        CAPTURE(supported);
        cWSEditorCtrl editor;
        cDocument* doc = editor.GetDocument();
        cLayoutBase* layout = editor.GetLayout();
        REQUIRE(layout != nullptr);
        editor.SetTermCapabilities(true, true, true, supported);

        cWSEditorView view(&editor);
        view.SetBounds({0, 0, 60, 200});

        // A0 ^X1 B2 ^X3 C4 \r5
        doc->Insert("A");
        doc->BeginStrikeThrough();
        doc->Insert("B");
        doc->EndStrikeThrough();
        doc->Insert("C\r");
        layout->SetShowControl(SHOW_NONE);
        editor.LayoutDocument(true);

        int colB = CaretColumnAt(editor, view, 2);
        int colC = CaretColumnAt(editor, view, 4);

        doc->SetPosition(5);
        wordstartui::cScreen screen;
        screen.Resize(60, 200);
        view.Draw(screen);
        int row = view.GetCaretRow();

        const wordstartui::sCell* b = screen.GetCell(row, colB);
        const wordstartui::sCell* c = screen.GetCell(row, colC);
        REQUIRE(b != nullptr);
        REQUIRE(c != nullptr);
        REQUIRE(b->textUtf8 == "B");
        REQUIRE(c->textUtf8 == "C");
        CHECK(((b->style.attrs & wordstartui::CELL_ATTR_STRIKETHROUGH) != 0) == supported);
        CHECK((c->style.attrs & wordstartui::CELL_ATTR_STRIKETHROUGH) == 0);
        if (supported == false)
        {
            CHECK(b->style.fg == editor.mStrikethroughColour);
            CHECK(b->style.bg == editor.mStrikethroughBgColour);
            CHECK(c->style.fg != editor.mStrikethroughColour);
        }
    }
}


namespace
{

void CountStroke(CGPDFScannerRef, void* info)
{
    ++*static_cast<int*>(info);
}

// Number of stroke operators (S) on the first page of a PDF, or -1
int CountPDFStrokes(const std::string& path)
{
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(path.c_str()),
        static_cast<CFIndex>(path.length()),
        false);
    if (url == nullptr)
    {
        return -1;
    }
    CGPDFDocumentRef pdf = CGPDFDocumentCreateWithURL(url);
    CFRelease(url);
    if (pdf == nullptr)
    {
        return -1;
    }

    int strokes = 0;
    CGPDFOperatorTableRef table = CGPDFOperatorTableCreate();
    CGPDFOperatorTableSetCallback(table, "S", CountStroke);
    CGPDFContentStreamRef stream = CGPDFContentStreamCreateWithPage(CGPDFDocumentGetPage(pdf, 1));
    CGPDFScannerRef scanner = CGPDFScannerCreate(stream, table, &strokes);
    CGPDFScannerScan(scanner);
    CGPDFScannerRelease(scanner);
    CGPDFContentStreamRelease(stream);
    CGPDFOperatorTableRelease(table);
    CGPDFDocumentRelease(pdf);
    return strokes;
}

void AddShownText(CGPDFStringRef text, std::vector<std::string>* shown)
{
    shown->push_back(std::string(reinterpret_cast<const char*>(CGPDFStringGetBytePtr(text)),
                                 CGPDFStringGetLength(text)));
}

void CollectTj(CGPDFScannerRef scanner, void* info)
{
    CGPDFStringRef text = nullptr;
    if (CGPDFScannerPopString(scanner, &text))
    {
        AddShownText(text, static_cast<std::vector<std::string>*>(info));
    }
}

void CollectTJ(CGPDFScannerRef scanner, void* info)
{
    CGPDFArrayRef array = nullptr;
    if (CGPDFScannerPopArray(scanner, &array))
    {
        for (size_t i = 0; i < CGPDFArrayGetCount(array); i++)
        {
            CGPDFStringRef text = nullptr;
            if (CGPDFArrayGetString(array, i, &text))
            {
                AddShownText(text, static_cast<std::vector<std::string>*>(info));
            }
        }
    }
}

// Glyph strings shown on a page of a PDF, in drawing order.
std::vector<std::string> PDFPageGlyphs(const std::string& path, size_t page)
{
    std::vector<std::string> shown;
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(path.c_str()),
        static_cast<CFIndex>(path.length()),
        false);
    if (!url)
    {
        return shown;
    }
    CGPDFDocumentRef pdf = CGPDFDocumentCreateWithURL(url);
    CFRelease(url);
    if (!pdf)
    {
        return shown;
    }

    CGPDFPageRef pdfPage = CGPDFDocumentGetPage(pdf, page);
    if (pdfPage)
    {
        CGPDFOperatorTableRef table = CGPDFOperatorTableCreate();
        CGPDFOperatorTableSetCallback(table, "Tj", CollectTj);
        CGPDFOperatorTableSetCallback(table, "TJ", CollectTJ);
        CGPDFContentStreamRef stream = CGPDFContentStreamCreateWithPage(pdfPage);
        CGPDFScannerRef scanner = CGPDFScannerCreate(stream, table, &shown);
        CGPDFScannerScan(scanner);
        CGPDFScannerRelease(scanner);
        CGPDFContentStreamRelease(stream);
        CGPDFOperatorTableRelease(table);
    }
    CGPDFDocumentRelease(pdf);
    return shown;
}

}   // anonymous namespace


TEST_CASE("cTUIPrintout - the PDF draws a line through ^PX text")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();

    doc->Insert("Plain ");
    doc->BeginStrikeThrough();
    doc->Insert("struck");
    doc->EndStrikeThrough();
    doc->Insert(" plain");
    editor.LayoutDocument(true);

    std::string path = (std::filesystem::temp_directory_path()
                        / ("WordTsar-test-ws-strikethrough-" + std::to_string(getpid()) + ".pdf")).string();

    cTUIPrintout printout(&editor);
    REQUIRE(printout.GeneratePDF(path));
    CHECK(CountPDFStrokes(path) == 1);

    std::remove(path.c_str());
}


// Each page shows the page variable, then its number typed as text
TEST_CASE("cTUIPrintout - the page variable in the text prints each page's own number")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();

    doc->Insert(".op\r");
    doc->InsertVariable(VAR_PAGE_NUMBER);
    doc->Insert("1\r.pa\r");
    doc->InsertVariable(VAR_PAGE_NUMBER);
    doc->Insert("2\r");
    editor.LayoutDocument(true);

    std::string path = (std::filesystem::temp_directory_path()
                        / ("WordTsar-test-ws-pagevariable-" + std::to_string(getpid()) + ".pdf")).string();

    cTUIPrintout printout(&editor);
    REQUIRE(printout.GeneratePDF(path));

    for (size_t page = 1; page <= 2; page++)
    {
        CAPTURE(page);
        std::vector<std::string> glyphs = PDFPageGlyphs(path, page);
        REQUIRE(glyphs.size() == 2);
        CHECK(glyphs[0] == glyphs[1]);
    }

    std::remove(path.c_str());
}


namespace
{

// text of screen columns col..col+count-1 of row
std::string ScreenText(wordstartui::cScreen& screen, int row, int col, int count)
{
    std::string text;
    for (int c = col; c < col + count; c++)
    {
        const wordstartui::sCell* cell = screen.GetCell(row, c);
        text += (cell != nullptr) ? cell->textUtf8 : std::string("?");
    }
    return text;
}

}   // anonymous namespace


TEST_CASE("cWSEditorView - a kept index item shows, moves the caret and deletes as a bold marker does")
{
    // A0 B1 <code>2 C3 D4 \r5, the code a kept index item or a bold marker
    auto build = [](cWSEditorCtrl& editor, bool kept)
    {
        cDocument* doc = editor.GetDocument();
        doc->Insert("AB");
        if (kept)
        {
            sRawSequence sequence;
            sequence.type = 0x0E;
            sequence.body = "Alpha";
            doc->InsertRawSequence(sequence);
        }
        else
        {
            doc->Insert(static_cast<CHAR_T>(STYLE_BOLD));
        }
        doc->Insert("CD\r");
    };

    auto plainText = [](cDocument* doc)
    {
        return doc->GetPlainText(0, doc->GetTextSize(), "\n") + std::to_string(doc->GetTextSize()) +
               std::to_string(doc->GetPosition());
    };

    // the caret stops on Right and Left presses, and the text and caret after
    // Backspace behind the code and Delete on it; the line as drawn, whether
    // the code cell has the control code colours, and whether every Right
    // press moved the caret to a new column
    auto run = [&](bool kept, eShowControl mode, std::string& line, bool& coloured, bool& advances)
    {
        std::vector<std::string> result;
        cWSEditorCtrl editor;
        build(editor, kept);
        editor.GetLayout()->SetShowControl(mode);
        editor.LayoutDocument(true);
        cDocument* doc = editor.GetDocument();
        cWSEditorView view(&editor);
        view.SetBounds({0, 0, 60, 200});

        int colA = CaretColumnAt(editor, view, 0);
        int colCode = colA + 2;
        doc->SetPosition(0);
        wordstartui::cScreen screen;
        screen.Resize(60, 200);
        view.Draw(screen);
        line = ScreenText(screen, view.GetCaretRow(), colA, 12);
        const wordstartui::sCell* cell = screen.GetCell(view.GetCaretRow(), colCode);
        REQUIRE(cell != nullptr);
        coloured = (cell->style.bg == editor.mHighlightColour);

        std::string stops;
        advances = true;
        int lastCol = colA;
        for (int i = 0; i < 4; i++)
        {
            editor.MoveCaretRight();
            int col = CaretColumnAt(editor, view, doc->GetPosition());
            advances = advances && (col > lastCol);
            lastCol = col;
            stops += std::to_string(doc->GetPosition());
        }
        for (int i = 0; i < 4; i++)
        {
            editor.MoveCaretLeft();
            stops += std::to_string(doc->GetPosition());
        }
        result.push_back(stops);

        doc->SetPosition(3);
        editor.Backspace();
        result.push_back(plainText(doc));

        cWSEditorCtrl other;
        build(other, kept);
        other.GetLayout()->SetShowControl(mode);
        other.LayoutDocument(true);
        other.GetDocument()->SetPosition(2);
        other.DeleteKey();
        result.push_back(plainText(other.GetDocument()));
        return result;
    };

    for (eShowControl mode : { SHOW_ALL, SHOW_NONE })
    {
        CAPTURE(static_cast<int>(mode));
        std::string line;
        std::string boldLine;
        bool coloured = false;
        bool boldColoured = false;
        bool advances = false;
        bool boldAdvances = false;
        CHECK(run(true, mode, line, coloured, advances) == run(false, mode, boldLine, boldColoured, boldAdvances));
        CHECK(coloured == boldColoured);
        CHECK(advances == boldAdvances);
        CHECK(line == std::string((mode == SHOW_ALL) ? "AB<Index>CD " : "ABCD        "));
        CHECK(boldLine == std::string((mode == SHOW_ALL) ? "ABBCD       " : "ABCD        "));
    }
}


TEST_CASE("cWSEditorCtrl - ^PK inserts the index mark and ^PX strikethrough")
{
    for (eInputMode mode : { INPUT_WORDSTAR, INPUT_MODERN })
    {
        for (char key : { 'K', 'X', 'k', 'x', static_cast<char>(11), static_cast<char>(24) })
        {
            CAPTURE(static_cast<int>(mode));
            CAPTURE(static_cast<int>(key));

            cWSEditorCtrl editor;
            cDocument* doc = editor.GetDocument();
            editor.SetInputMode(mode);
            doc->Insert("Hello World\r");
            editor.LayoutDocument(true);
            doc->SetPosition(5);

            if (mode == INPUT_WORDSTAR)
            {
                editor.mInput->HandleKey(CTRL_P, false);
            }
            else
            {
                editor.mInput->HandleKey('p', false, true);
            }
            editor.mInput->HandleKey(key, false);

            CHECK(editor.mInput->CheckControlMode() == false);
            CHECK(doc->GetParagraphText(0) == "Hello\x7F World\r");
            bool index = (key == 'K' || key == 'k' || key == 11);
            CHECK(doc->GetControlChar(5) == (index ? STYLE_INDEX : STYLE_STRIKETHROUGH));
        }
    }
}


TEST_CASE("cWSEditorView - an index mark shows K in the control code colours with ^OD on, nothing with it off")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 200});

    // A0 ^K1 w2 o3 r4 d5 ^K6 B7 \r8
    doc->Insert("A");
    doc->BeginIndex();
    doc->Insert("word");
    doc->BeginIndex();
    doc->Insert("B\r");

    for (eShowControl mode : { SHOW_ALL, SHOW_DOT, SHOW_NONE })
    {
        CAPTURE(static_cast<int>(mode));
        layout->SetShowControl(mode);
        editor.LayoutDocument(true);

        doc->SetPosition(0);
        wordstartui::cScreen screen;
        screen.Resize(60, 200);
        view.Draw(screen);
        int row = view.GetCaretRow();
        int colA = CaretColumnAt(editor, view, 0);

        if (mode == SHOW_ALL)
        {
            CHECK(ScreenText(screen, row, colA, 8) == "AKwordKB");
            for (int col : { colA + 1, colA + 6 })
            {
                CAPTURE(col);
                const wordstartui::sCell* tag = screen.GetCell(row, col);
                REQUIRE(tag != nullptr);
                CHECK(tag->style.fg == editor.mHighlightFgColour);
                CHECK(tag->style.bg == editor.mHighlightColour);
            }
            const wordstartui::sCell* letter = screen.GetCell(row, colA + 2);
            REQUIRE(letter != nullptr);
            CHECK(letter->style.bg != editor.mHighlightColour);
        }
        else
        {
            CHECK(ScreenText(screen, row, colA, 7) == "AwordB ");
        }
    }
}


TEST_CASE("cWSEditorView - Esc then - inserts an en dash, not a hyphen")
{
    cWSEditorCtrl editor;
    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 30, 120});
    POSITION_T before = editor.GetDocument()->GetTextSize();

    wordstartui::sInputEvent event{};
    event.type = wordstartui::INPUT_TYPE_TEXT;
    event.textUtf8 = "-";
    event.codepoint = '-';
    event.alt = true;
    view.HandleEvent(event);

    CHECK(editor.GetDocument()->GetTextSize() == before + 1);
    CHECK(editor.GetDocument()->GetText().find("\xE2\x80\x93") != std::string::npos);
    CHECK(editor.GetDocument()->GetText().find('-') == std::string::npos);
}


TEST_CASE("ws - ^ONF opens a footnote pane below the text that ^KD writes as one undo step")
{
    cWSWordTsar app;
    app.TestEnterEditor();
    cWSEditorCtrl* editor = app.TestGetEditor();
    REQUIRE(editor != nullptr);
    cDocument* doc = editor->GetDocument();
    doc->Clear();
    doc->Insert("One two\r");
    doc->ClearUndoHistory();
    doc->SetPosition(3);
    editor->RelayoutAndRedraw();
    POSITION_T size = doc->GetTextSize();

    auto type = [&app](const std::string& keys)
    {
        for (char ch : keys)
        {
            wordstartui::sInputEvent event{};
            if (static_cast<unsigned char>(ch) < ' ')
            {
                event.type = wordstartui::INPUT_TYPE_CONTROL;
                event.controlCode = ch;
            }
            else
            {
                event.type = wordstartui::INPUT_TYPE_TEXT;
                event.textUtf8 = std::string(1, ch);
                event.codepoint = static_cast<unsigned char>(ch);
            }
            app.TestHandleEvent(event);
        }
    };
    auto rowOf = [](wordstartui::cScreen& screen, const std::string& text)
    {
        for (int row = 0; row < screen.GetRows(); ++row)
        {
            if (ScreenText(screen, row, 0, screen.GetCols()).find(text) != std::string::npos)
            {
                return row;
            }
        }
        return -1;
    };

    wordstartui::cScreen screen;
    screen.Resize(25, 80);

    type("\x0F" "nf");
    REQUIRE(editor->IsNoteOpen());
    type("See page 4");
    CHECK(doc->GetTextSize() == size);

    app.TestDraw(screen);
    int textRow = rowOf(screen, "One two");
    int titleRow = rowOf(screen, "Footnote 1");
    int noteRow = rowOf(screen, "See page 4");
    CHECK(textRow >= 0);
    CHECK(titleRow > textRow);
    CHECK(noteRow > titleRow);
    CHECK(app.TestCaretRow() == noteRow);

    type("\x0B" "d");
    CHECK_FALSE(editor->IsNoteOpen());
    app.TestDraw(screen);
    CHECK(rowOf(screen, "Footnote 1") < 0);
    CHECK(app.TestCaretRow() == rowOf(screen, "One"));

    CHECK(doc->GetControlChar(3) == STYLE_FOOTNOTE);
    sNote note{};
    CHECK(doc->GetNote(3, note));
    CHECK(note.kind == NOTE_KIND_FOOTNOTE);

    // the marker shows the note's first words as a tag, or its number with tags off
    editor->GetLayout()->SetShowControl(SHOW_ALL);
    editor->RelayoutAndRedraw();
    app.TestDraw(screen);
    CHECK(rowOf(screen, "One<See page 4> two") >= 0);
    editor->GetLayout()->SetShowControl(SHOW_NONE);
    editor->RelayoutAndRedraw();
    app.TestDraw(screen);
    CHECK(rowOf(screen, "One1 two") >= 0);

    type("\x15");
    CHECK(doc->GetTextSize() == size);
    CHECK_FALSE(doc->GetNote(3, note));
    CHECK_FALSE(doc->CanUndo());
}


TEST_CASE("cWSEditorView - the footnote number is a superscript segment with ^OD on and off")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);

    sNote note;
    note.symbol = NOTE_NUMBER;
    note.text = "a note";

    doc->Insert("Hello");
    doc->InsertFootnote(note);
    doc->Insert(" world\r");

    for (eShowControl mode : { SHOW_ALL, SHOW_NONE })
    {
        CAPTURE(static_cast<int>(mode));
        layout->SetShowControl(mode);
        editor.LayoutDocument(true);

        const sLineLayout* line = layout->GetLineByRawLineNumber(0);
        REQUIRE(line != nullptr);
        const sSegmentLayout* number = nullptr;
        for (const sSegmentLayout& seg : line->segments)
        {
            if (seg.startPosition == 5)
            {
                number = &seg;
            }
        }
        REQUIRE(number != nullptr);
        CHECK(number->isSuperscript);
    }
}


TEST_CASE("cWSEditorView - two tabs in a row in a .tb table put the text at the second stop")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 200});

    sWSTab tab;
    tab.type = TAB_TAB;
    tab.tabsize = 0;
    tab.abstabsize = 0;
    tab.size = 0;

    doc->Insert(".tb 1.35i 4.8i 6.15i\r");
    POSITION_T cursorPos = doc->GetPosition();
    doc->Insert("CURSOR");
    doc->InsertTab(tab);
    doc->InsertTab(tab);
    POSITION_T deletePos = doc->GetPosition();
    doc->Insert("DELETE\r");

    layout->SetShowControl(SHOW_NONE);
    editor.LayoutDocument(true);

    COORD_T twipsPerCol = editor.GetColumnWidth();
    REQUIRE(twipsPerCol > 0);
    int stopCols = static_cast<int>(4.8 * TWIPSPERINCH / twipsPerCol);

    int cursorCol = CaretColumnAt(editor, view, cursorPos);
    int deleteCol = CaretColumnAt(editor, view, deletePos);
    CHECK(deleteCol == cursorCol + stopCols);

    doc->SetPosition(cursorPos);
    wordstartui::cScreen screen;
    screen.Resize(60, 200);
    view.Draw(screen);
    CHECK(ScreenText(screen, view.GetCaretRow(), cursorCol + stopCols, 6) == "DELETE");
}


TEST_CASE("cWSEditorView - each .tb table puts its rows at its own stops")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 200});

    sWSTab tab;
    tab.type = TAB_TAB;
    tab.tabsize = 0;
    tab.abstabsize = 0;
    tab.size = 0;

    doc->Insert(".tb 1i 5i\r");
    POSITION_T firstPos = doc->GetPosition();
    doc->Insert("A");
    doc->InsertTab(tab);
    doc->Insert("FIRST\r");
    doc->Insert(".tb 3i 5i\r");
    POSITION_T secondPos = doc->GetPosition();
    doc->Insert("A");
    doc->InsertTab(tab);
    doc->Insert("SECOND\r");

    layout->SetShowControl(SHOW_NONE);
    editor.LayoutDocument(true);

    COORD_T twipsPerCol = editor.GetColumnWidth();
    REQUIRE(twipsPerCol > 0);
    int firstStop = static_cast<int>(1 * TWIPSPERINCH / twipsPerCol);
    int secondStop = static_cast<int>(3 * TWIPSPERINCH / twipsPerCol);

    int firstCol = CaretColumnAt(editor, view, firstPos);
    int firstRow = view.GetCaretRow();
    int secondCol = CaretColumnAt(editor, view, secondPos);
    int secondRow = view.GetCaretRow();

    wordstartui::cScreen screen;
    screen.Resize(60, 200);
    view.Draw(screen);
    CHECK(ScreenText(screen, firstRow, firstCol + firstStop, 5) == "FIRST");
    CHECK(ScreenText(screen, secondRow, secondCol + secondStop, 6) == "SECOND");
}


TEST_CASE("cWSEditorView - right and decimal .tb stops line up their columns as in print")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 200});

    sWSTab tab;
    tab.type = TAB_TAB;
    tab.tabsize = 0;
    tab.abstabsize = 0;
    tab.size = 0;

    doc->Insert(".tb >3i #5i\r");
    POSITION_T firstPos = doc->GetPosition();
    doc->Insert("Total");
    doc->InsertTab(tab);
    doc->Insert("Amount");
    doc->InsertTab(tab);
    doc->Insert("12.50\r");
    POSITION_T secondPos = doc->GetPosition();
    doc->Insert("Sum");
    doc->InsertTab(tab);
    doc->Insert("Tax");
    doc->InsertTab(tab);
    doc->Insert("1234.5\r");

    layout->SetShowControl(SHOW_NONE);
    editor.LayoutDocument(true);

    COORD_T twipsPerCol = editor.GetColumnWidth();
    REQUIRE(twipsPerCol > 0);
    int rightStop = static_cast<int>(3 * TWIPSPERINCH / twipsPerCol);
    int decimalStop = static_cast<int>(5 * TWIPSPERINCH / twipsPerCol);

    int firstCol = CaretColumnAt(editor, view, firstPos);
    int firstRow = view.GetCaretRow();
    int secondCol = CaretColumnAt(editor, view, secondPos);
    int secondRow = view.GetCaretRow();

    wordstartui::cScreen screen;
    screen.Resize(60, 200);
    view.Draw(screen);
    CHECK(ScreenText(screen, firstRow, firstCol + rightStop - 6, 6) == "Amount");
    CHECK(ScreenText(screen, secondRow, secondCol + rightStop - 3, 3) == "Tax");
    CHECK(ScreenText(screen, firstRow, firstCol + decimalStop - 2, 5) == "12.50");
    CHECK(ScreenText(screen, secondRow, secondCol + decimalStop - 4, 6) == "1234.5");
}


TEST_CASE("cWSEditorView - a decimal stop lines up proportional text in screen columns")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 200});

    sWSTab tab;
    tab.type = TAB_TAB;
    tab.tabsize = 0;
    tab.abstabsize = 0;
    tab.size = 0;

    sInternalFonts font;
    font.fontname = "Helvetica";
    font.size = 10.0;
    font.haveWSFont = false;
    font.name = "Helvetica";

    doc->InsertFont(font);
    POSITION_T firstPos = doc->GetPosition();
    doc->Insert("Opening balance carried in");
    POSITION_T firstTabPos = doc->GetPosition();
    doc->InsertTab(tab);
    POSITION_T firstNumberPos = doc->GetPosition();
    doc->Insert("12.50\r");
    POSITION_T secondPos = doc->GetPosition();
    doc->Insert("Sum");
    doc->InsertTab(tab);
    doc->Insert("12.50\r");
    POSITION_T thirdPos = doc->GetPosition();
    doc->Insert("Tax");
    doc->InsertTab(tab);
    doc->Insert("1234567.5\r");

    layout->SetShowControl(SHOW_NONE);
    editor.LayoutDocument(true);
    COORD_T twipsPerCol = editor.GetColumnWidth();
    REQUIRE(twipsPerCol > 0);

    // The 26 column label is wider than the stop in ws but fits before it in print
    int stopCol = 25;
    std::string tb = ".tb #" + std::to_string(stopCol * twipsPerCol / 20) + "p\r";
    doc->SetPosition(0);
    doc->Insert(tb);
    POSITION_T shift = static_cast<POSITION_T>(tb.size());
    editor.LayoutDocument(true);
    REQUIRE(editor.GetColumnWidth() == twipsPerCol);

    int firstCol = CaretColumnAt(editor, view, firstPos + shift);
    int firstRow = view.GetCaretRow();
    int labelEndCol = CaretColumnAt(editor, view, firstTabPos + shift);
    int numberCol = CaretColumnAt(editor, view, firstNumberPos + shift);
    int secondCol = CaretColumnAt(editor, view, secondPos + shift);
    int secondRow = view.GetCaretRow();
    int thirdCol = CaretColumnAt(editor, view, thirdPos + shift);
    int thirdRow = view.GetCaretRow();

    wordstartui::cScreen screen;
    screen.Resize(60, 200);
    view.Draw(screen);
    CHECK(labelEndCol - firstCol == 26);
    CHECK(numberCol > labelEndCol);
    CHECK(ScreenText(screen, firstRow, numberCol, 5) == "12.50");
    CHECK(ScreenText(screen, secondRow, secondCol + stopCol - 2, 5) == "12.50");
    CHECK(ScreenText(screen, thirdRow, thirdCol + stopCol - 7, 9) == "1234567.5");
}


TEST_CASE("cWSEditorView - a whole number ends where a decimal stop's units digit is, in ws's own column width")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);
    COORD_T courierX = layout->GetTextWidth("x", "Courier New|12.0|0|0|0|0|0");
    REQUIRE(courierX > 0);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 200});

    sWSTab tab;
    tab.type = TAB_TAB;
    tab.tabsize = 0;
    tab.abstabsize = 0;
    tab.size = 0;

    sInternalFonts font;
    font.fontname = "Helvetica";
    font.size = 10.0;
    font.haveWSFont = false;
    font.name = "Helvetica";

    doc->Insert(".tb #3i\r");
    POSITION_T firstPos = doc->GetPosition();
    doc->Insert("Fee");
    doc->InsertTab(tab);
    doc->Insert("10");
    POSITION_T zeroPos = doc->GetPosition();
    doc->Insert("0\r");
    POSITION_T secondPos = doc->GetPosition();
    doc->Insert("Tax");
    doc->InsertTab(tab);
    doc->Insert("1");
    POSITION_T twoPos = doc->GetPosition();
    doc->Insert("2.50\r");
    doc->InsertFont(font);
    doc->Insert("Note\r");

    layout->SetShowControl(SHOW_NONE);
    editor.LayoutDocument(true);
    CHECK(editor.GetColumnWidth() == courierX);

    int firstCol = CaretColumnAt(editor, view, firstPos);
    int zeroCol = CaretColumnAt(editor, view, zeroPos);
    int secondCol = CaretColumnAt(editor, view, secondPos);
    int twoCol = CaretColumnAt(editor, view, twoPos);
    CHECK(zeroCol - firstCol == twoCol - secondCol);
}


TEST_CASE("cWSEditorCtrl - a full layout after the screen layout ends the busy indicator")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 80});
    wordstartui::cScreen screen;
    screen.Resize(60, 80);

    // Draw as ws does: one idle layout pass, then the editor view
    auto draw = [&](void)
    {
        if (editor.HasPendingLayout() == true)
        {
            editor.IdleLayout();
        }
        view.Draw(screen);
    };

    for (int line = 0; line < 200; ++line)
    {
        doc->Insert("line\r");
    }
    editor.LayoutDocument(true);
    editor.ResetDocumentDirty();
    doc->SetPosition(0);
    draw();

    doc->Insert("x");
    draw();
    sStatus status;
    editor.GetStatus(status);
    REQUIRE(status.backgroundBusy == true);

    editor.LayoutDocument(true);
    editor.GetStatus(status);
    CHECK(status.backgroundBusy == false);

    draw();
    editor.GetStatus(status);
    CHECK(status.backgroundBusy == false);
}


TEST_CASE("cWSEditorCtrl - Print Preview passes a file name with shell characters to the viewer as one argument")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-spawn-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = std::filesystem::canonical(pattern);

    // Stand-in "open" that records its arguments and, while it runs, the permissions of the PDF's folder
    std::filesystem::path record = dir / "args";
    {
        std::ofstream script(dir / "open");
        script << "#!/bin/sh\n"
               << "printf '%s\\n' \"$#\" \"$@\" > '" << (dir / "args.tmp").string() << "'\n"
               << "for last in \"$@\"; do :; done\n"
               << "/usr/bin/stat -f %Lp \"${last%/*}\" >> '" << (dir / "args.tmp").string() << "'\n"
               << "mv '" << (dir / "args.tmp").string() << "' '" << record.string() << "'\n";
    }
    std::filesystem::permissions(dir / "open", std::filesystem::perms::owner_all);

    std::string oldPath = std::getenv("PATH") ? std::getenv("PATH") : "";
    std::string oldTmp = std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "";
    std::filesystem::path oldCwd = std::filesystem::current_path();
    setenv("PATH", (dir.string() + ":" + oldPath).c_str(), 1);
    setenv("TMPDIR", (dir.string() + "/").c_str(), 1);
    unsetenv("SSH_CONNECTION");
    std::filesystem::current_path(dir);

    {
        cWSEditorCtrl editor;
        editor.mFileDir = dir.string();
        editor.mFileName = "x$(touch pwned).ws";
        editor.GetDocument()->Insert("some text");
        editor.PrintPreview();
    }

    for (int i = 0; (i < 100) && (std::filesystem::exists(record) == false); i++)
    {
        usleep(50000);
    }

    std::filesystem::current_path(oldCwd);
    setenv("PATH", oldPath.c_str(), 1);
    if (oldTmp.empty())
    {
        unsetenv("TMPDIR");
    }
    else
    {
        setenv("TMPDIR", oldTmp.c_str(), 1);
    }

    std::ifstream in(record);
    std::string count;
    std::string option;
    std::string arg;
    std::string permissions;
    std::getline(in, count);
    std::getline(in, option);
    std::getline(in, arg);
    std::getline(in, permissions);
    CHECK(count == "2");
    CHECK(option == "-W");
    // in a folder of its own that only the user can open
    std::filesystem::path file(arg);
    CHECK(file.filename().string() == "WordTsar-x$(touch pwned)-preview.pdf");
    CHECK(file.parent_path().parent_path() == dir);
    CHECK(file.parent_path().filename().string().rfind("WordTsar-", 0) == 0);
    CHECK(permissions == "700");
    CHECK(std::filesystem::exists(dir / "pwned") == false);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


// Stand-ins for lp and lpstat; nothing reaches a printer
TEST_CASE("cWSEditorCtrl - Print takes copies and a page range and saves as PDF")
{
    std::string pattern = (std::filesystem::temp_directory_path() / "wordtsar-print-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = std::filesystem::canonical(pattern);
    std::filesystem::path record = dir / "args";
    std::ofstream(dir / "lp") << "#!/bin/sh\nprintf '%s ' \"$@\" > '" << record.string() << "'\n";
    std::ofstream(dir / "lpstat") << "#!/bin/sh\necho 'printer Test is idle'\n";
    std::filesystem::permissions(dir / "lp", std::filesystem::perms::owner_all);
    std::filesystem::permissions(dir / "lpstat", std::filesystem::perms::owner_all);

    std::string oldPath = std::getenv("PATH") ? std::getenv("PATH") : "";
    std::string oldTmp = std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp";
    setenv("PATH", (dir.string() + ":/bin").c_str(), 1);
    setenv("TMPDIR", dir.c_str(), 1);

    cSpellScriptHost host;
    cWSEditorCtrl editor;
    editor.SetDialogHost(&host);
    editor.mFileDir = dir.string();
    editor.mFileName = "letter.ws";
    editor.GetDocument()->Insert(".op\ra\r.pa\rbb\r.pa\rccc\r");
    editor.LayoutDocument(true);

    // Page 9 does not exist, then page 2 to letter.pdf: copies, from, to, box
    host.QueueSpecial(wordstartui::SPECIAL_KEY_TAB);
    host.QueueText("9");
    host.QueueSpecial(wordstartui::SPECIAL_KEY_TAB);
    host.QueueSpecial(wordstartui::SPECIAL_KEY_TAB);
    host.QueueText(" ");
    host.QueueSpecial(wordstartui::SPECIAL_KEY_TAB);
    host.QueueSpecial(wordstartui::SPECIAL_KEY_ENTER);
    host.QueueSpecial(wordstartui::SPECIAL_KEY_ENTER);
    host.QueueSpecial(wordstartui::SPECIAL_KEY_TAB);
    host.QueueSpecial(wordstartui::SPECIAL_KEY_BACKSPACE);
    host.QueueText("2");
    host.QueueSpecial(wordstartui::SPECIAL_KEY_TAB);
    host.QueueText("2");
    host.QueueSpecial(wordstartui::SPECIAL_KEY_ENTER);
    editor.Print();
    const std::string pdf = (dir / "letter.pdf").string();
    std::vector<size_t> glyphs;
    for (size_t page = 1; page <= 2; ++page)
    {
        size_t bytes = 0;
        for (const std::string& shown : PDFPageGlyphs(pdf, page))
        {
            bytes += shown.size();
        }
        glyphs.push_back(bytes);
    }
    const bool printedFirst = std::filesystem::exists(record);

    // Three copies to the printer
    host.QueueText("3");
    host.QueueSpecial(wordstartui::SPECIAL_KEY_ENTER);
    editor.Print();
    std::string args;
    std::ifstream in(record);
    std::getline(in, args);

    int folders = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir))
    {
        folders += (entry.is_directory() == true) ? 1 : 0;
    }
    setenv("PATH", oldPath.c_str(), 1);
    setenv("TMPDIR", oldTmp.c_str(), 1);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    CHECK(glyphs[0] == 2);        // bb
    CHECK(glyphs[1] == 0);
    CHECK(printedFirst == false);
    CHECK(args.rfind("-d ", 0) == 0);
    CHECK(args.find(" -n 3 -o collate=true ") != std::string::npos);
    CHECK(args.find("-print.pdf ") != std::string::npos);
    CHECK(folders == 0);
}


namespace
{

// Records the format loss questions and messages instead of showing them
class cWSFormatLossEditor : public cWSEditorCtrl
{
public:
    bool AskSaveLosses(const std::string& filename, const std::vector<std::string>& losses) override
    {
        UNUSED_ARGUMENT(filename);
        mAsked++;
        mSaveLosses = losses;
        return mSave;
    }

    void ShowOpenLosses(const std::string& filename, const std::vector<std::string>& losses) override
    {
        UNUSED_ARGUMENT(filename);
        mShown++;
        mOpenLosses = losses;
    }

    bool mSave = false;
    int mAsked = 0;
    int mShown = 0;
    std::vector<std::string> mSaveLosses;
    std::vector<std::string> mOpenLosses;
};

}


TEST_CASE("cWSEditorCtrl - saving as text asks before bold is left out; No writes nothing")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-savelosses-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    cWSFormatLossEditor editor;
    cDocument* doc = editor.GetDocument();
    doc->Insert("a");
    doc->Insert(static_cast<CHAR_T>(STYLE_BOLD));
    doc->Insert("b");
    doc->Insert(static_cast<CHAR_T>(STYLE_BOLD));
    REQUIRE(editor.SaveFile((dir / "NAME.ws").string()));
    CHECK(editor.mAsked == 0);

    doc->Insert("c");
    REQUIRE(doc->IsModified());
    std::string before = doc->GetText();

    CHECK(editor.SaveFile((dir / "NAME.txt").string()) == false);
    CHECK(editor.mAsked == 1);
    CHECK(editor.mSaveLosses == std::vector<std::string>{ "Bold, italics, underline and other character formatting (1)" });
    CHECK(std::filesystem::exists(dir / "NAME.txt") == false);
    CHECK(editor.mFileName == "NAME.ws");
    CHECK(doc->IsModified());
    CHECK(doc->GetText() == before);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cWSEditorCtrl - opening an RTF file names the picture and the footnote it left out")
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-tui-openlosses-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;
    WriteFileBytes(dir / "NAME.rtf", "{\\rtf1\\ansi{\\fonttbl{\\f0 Times;}}\\f0 Text{\\pict\\pngblip 89504e47}"
                                     " more{\\footnote Note text}\\par}");

    cWSFormatLossEditor editor;
    REQUIRE(editor.LoadFile((dir / "NAME.rtf").string()));
    CHECK(editor.mShown == 1);
    CHECK(editor.mOpenLosses == std::vector<std::string>{ "Pictures (1)", "Footnote and endnote text (1)" });

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


// CJK, emoji, flags and emoji sequences take two cells: drawn whole with a
// tail cell, the caret and clicks count two columns, a wide grapheme cut by
// the edge of the text area shows as blanks, and a cell written over either
// half of a wide cell blanks the other half
TEST_CASE("cWSEditorView - wide graphemes take two cells")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    REQUIRE(layout != nullptr);
    layout->SetShowControl(SHOW_NONE);

    // A0 世1 😀2 flag3 heart+VS16 4 family(ZWJ)5 b6 \r7
    const std::string world = "\xE4\xB8\x96";
    const std::string smile = "\xF0\x9F\x98\x80";
    const std::string flag = "\xF0\x9F\x87\xA8\xF0\x9F\x87\xA6";
    const std::string heart = "\xE2\x9D\xA4\xEF\xB8\x8F";
    const std::string family = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";
    doc->Insert("A" + world + smile + flag + heart + family + "b\r");
    editor.LayoutDocument(true);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 60, 200});

    int start = CaretColumnAt(editor, view, 0);
    int row = view.GetCaretRow();

    SUBCASE("the cells and the caret")
    {
        std::vector<int> expected = {0, 1, 3, 5, 7, 9, 11, 12};
        for (size_t pos = 0; pos < expected.size(); ++pos)
        {
            CAPTURE(pos);
            CHECK(CaretColumnAt(editor, view, static_cast<POSITION_T>(pos)) == start + expected[pos]);
        }

        doc->SetPosition(0);
        wordstartui::cScreen screen;
        screen.Resize(60, 200);
        view.Draw(screen);
        std::vector<std::string> heads = {"A", world, smile, flag, heart, family, "b"};
        int col = start;
        for (const std::string& head : heads)
        {
            CAPTURE(col);
            const wordstartui::sCell* cell = screen.GetCell(row, col);
            REQUIRE(cell != nullptr);
            CHECK(cell->textUtf8 == head);
            CHECK(cell->wideTail == false);
            if (head.size() > 1)
            {
                CHECK(cell->width == 2);
                const wordstartui::sCell* tail = screen.GetCell(row, col + 1);
                REQUIRE(tail != nullptr);
                CHECK(tail->wideTail == true);
                col += 2;
            }
            else
            {
                CHECK(cell->width == 1);
                col += 1;
            }
        }

        // x on the tail of 世 blanks 世; y on the head of 😀 blanks its tail
        wordstartui::sStyle style = screen.GetCell(row, start)->style;
        screen.PutCell(row, start + 2, "x", style);
        screen.PutCell(row, start + 3, "y", style);
        CHECK(screen.GetCell(row, start + 1)->textUtf8 == " ");
        CHECK(screen.GetCell(row, start + 1)->width == 1);
        CHECK(screen.GetCell(row, start + 2)->textUtf8 == "x");
        CHECK(screen.GetCell(row, start + 3)->textUtf8 == "y");
        CHECK(screen.GetCell(row, start + 4)->textUtf8 == " ");
        CHECK(screen.GetCell(row, start + 4)->wideTail == false);
    }

    SUBCASE("a click on either half picks the grapheme")
    {
        std::vector<POSITION_T> clicked = {0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6};
        for (size_t cell = 0; cell < clicked.size(); ++cell)
        {
            CAPTURE(cell);
            wordstartui::sInputEvent click{};
            click.type = wordstartui::INPUT_TYPE_MOUSE;
            click.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
            click.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
            click.mouseRow = row;
            click.mouseCol = start + static_cast<int>(cell);
            view.HandleEvent(click);
            CHECK(doc->GetPosition() == clicked[cell]);
        }
    }

    SUBCASE("cut by the edge of the text area: blanks, never half")
    {
        for (const std::string& lead : {std::string("a"), std::string("ab")})
        {
            CAPTURE(lead);
            doc->Clear();
            std::string line = lead;
            for (int i = 0; i < 40; ++i)
            {
                line += world;
            }
            doc->Insert(line + "\r");
            editor.LayoutDocument(true);

            for (int width : {30, 31})
            {
                CAPTURE(width);
                cWSEditorView narrow(&editor);
                narrow.SetBounds({0, 0, 20, width});
                for (POSITION_T caret : {POSITION_T(0), static_cast<POSITION_T>(lead.size() + 30)})
                {
                    CAPTURE(caret);
                    doc->SetPosition(caret);
                    narrow.EnsureCaretVisible();
                    wordstartui::cScreen screen;
                    screen.Resize(20, width);
                    narrow.Draw(screen);
                    REQUIRE(narrow.CaretVisible());
                    int caretRow = narrow.GetCaretRow();
                    for (int c = 0; c < width; ++c)
                    {
                        CAPTURE(c);
                        const wordstartui::sCell* cell = screen.GetCell(caretRow, c);
                        REQUIRE(cell != nullptr);
                        if (cell->wideTail == true)
                        {
                            CHECK((c > 0 && screen.GetCell(caretRow, c - 1)->width == 2));
                        }
                        if (cell->width == 2)
                        {
                            CHECK((c + 1 < width && screen.GetCell(caretRow, c + 1)->wideTail == true));
                        }
                    }
                }
            }
        }
    }
}


TEST_CASE("cScreen - a wide character cut by the edge of its box shows as a space")
{
    const std::string world = "\xE4\xB8\x96";
    wordstartui::sStyle style{};
    wordstartui::cScreen screen;
    screen.Resize(1, 6);
    screen.FillRect({0, 0, 1, 6}, "#", style);
    screen.PushClip({0, 0, 1, 4});
    screen.PutText(0, 1, world + world, style);
    screen.PopClip();
    screen.PutCell(0, 5, world, style);

    CHECK(screen.GetCell(0, 1)->textUtf8 == world);
    CHECK(screen.GetCell(0, 2)->wideTail == true);
    CHECK(screen.GetCell(0, 3)->textUtf8 == " ");
    CHECK(screen.GetCell(0, 3)->width == 1);
    CHECK(screen.GetCell(0, 4)->textUtf8 == "#");
    CHECK(screen.GetCell(0, 5)->textUtf8 == " ");
}


// A justified line ends at the right margin in ws, .uj on or off: its soft
// spaces take columns, shown as dots when Soft Space Dots is on
TEST_CASE("cWSEditorView - soft space dots show on justified lines")
{
    for (bool wholeSpaces : {true, false})
    {
        CAPTURE(wholeSpaces);
        cWSEditorCtrl editor;
        cDocument* doc = editor.GetDocument();
        doc->Insert(wholeSpaces ? ".uj off\r.oj on\r" : ".uj on\r.oj on\r");
        for (int word = 0; word < 60; ++word)
        {
            doc->Insert("word" + std::to_string(word * 7) + " ");
        }
        doc->Insert("end\r");
        doc->SetPosition(0);
        editor.LayoutDocument(true);

        cWSEditorView view(&editor);
        view.SetBounds({0, 0, 20, 100});
        wordstartui::cScreen screen;
        screen.Resize(20, 100);

        const sParagraphLayout* paragraph = editor.GetLayout()->GetParagraphLayout(2);
        REQUIRE(paragraph != nullptr);
        REQUIRE(paragraph->lines.size() >= 3);
        int marginCol = static_cast<int>((editor.GetLayout()->GetBoxRight() - editor.GetLayout()->GetBoxLeft())
                                         / editor.GetColumnWidth());

        for (int setting : {SOFT_DOTS_OFF, SOFT_DOTS_ON})
        {
            CAPTURE(setting);
            editor.mSoftSpaceDots = setting;
            view.Draw(screen);
            for (size_t li = 0; li + 1 < paragraph->lines.size(); ++li)
            {
                CAPTURE(li);
                int row = 2 + static_cast<int>(li);
                int dots = 0;
                int lastCol = -1;
                for (int col = 0; col < 98; ++col)
                {
                    const wordstartui::sCell* cell = screen.GetCell(row, col);
                    REQUIRE(cell != nullptr);
                    dots += (cell->textUtf8 == "\xc2\xb7") ? 1 : 0;
                    lastCol = (cell->textUtf8 != " ") ? col : lastCol;
                }
                CHECK(paragraph->lines[li].justifyUnits > 0);
                CHECK(dots == ((setting == SOFT_DOTS_ON) ? paragraph->lines[li].justifyUnits : 0));
                CHECK(lastCol + 1 == marginCol);
            }
        }
    }
}


TEST_CASE("cWSEditorView - a click past the end of a line stays on that line")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    for (int word = 0; word < 30; ++word)
    {
        doc->Insert("word" + std::to_string(word) + " ");
    }
    doc->Insert("end\rone\rlast");
    doc->SetPosition(0);
    editor.LayoutDocument(true);

    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 20, 120});
    LINE_T lines = layout->GetNumberOfLines();
    REQUIRE(lines >= 5);
    for (LINE_T line = 0; line < lines; ++line)
    {
        CAPTURE(line);
        wordstartui::sInputEvent click{};
        click.type = wordstartui::INPUT_TYPE_MOUSE;
        click.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
        click.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
        click.mouseRow = static_cast<int>(line);
        click.mouseCol = 115;
        CHECK(view.HandleEvent(click) == true);
        CHECK(layout->GetLineFromPosition(doc->GetPosition()) == line);
        POSITION_T clicked = doc->GetPosition();
        editor.MoveCursorEndLine();
        CHECK(doc->GetPosition() == clicked);
    }
}


TEST_CASE("ws - the cursor stays on screen when the window gets smaller")
{
    cWSWordTsar app;
    app.TestCountModals();
    app.TestEnterEditor();
    cWSEditorCtrl* editor = app.TestGetEditor();
    for (int line = 0; line < 60; ++line)
    {
        editor->GetDocument()->Insert("line " + std::to_string(line) + "\r");
    }
    editor->GetDocument()->SetPosition(0);
    editor->LayoutDocument(true);

    auto shows = [](const wordstartui::cScreen& screen)
    {
        std::string text;
        for (int cell = 0; cell < screen.GetRows() * screen.GetCols(); ++cell)
        {
            text += screen.GetCell(cell / screen.GetCols(), cell % screen.GetCols())->textUtf8;
        }
        return text.find("line 30 ") != std::string::npos;
    };

    wordstartui::cScreen large;
    large.Resize(50, 80);
    app.TestResize(50, 80);
    app.TestDraw(large);
    editor->GetDocument()->SetPosition(editor->GetLayout()->GetLineByRawLineNumber(30)->documentPosition);
    app.TestDraw(large);
    REQUIRE(shows(large) == true);

    wordstartui::cScreen small;
    small.Resize(20, 80);
    app.TestResize(20, 80);
    app.TestDraw(small);
    CHECK(shows(small) == true);
}


TEST_CASE("cWSEditorView - a mouse click ends the typing group")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 10, 80});
    doc->Insert("one two\rthree");
    doc->SetPosition(3);
    editor.LayoutDocument(true);

    editor.InsertText("a");
    editor.InsertText("b");
    editor.LayoutDocument(true);
    wordstartui::sInputEvent click{};
    click.type = wordstartui::INPUT_TYPE_MOUSE;
    click.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
    click.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
    click.mouseRow = 1;
    click.mouseCol = 2;
    CHECK(view.HandleEvent(click) == true);
    editor.InsertText("x");
    editor.Undo();
    CHECK(doc->GetPlainText(0, doc->GetTextSize(), "\n") == "oneab two\nthree");
}


TEST_CASE("cWSEditorView - a key or a click clears the search highlight")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 10, 80});
    doc->Insert("one two three");
    editor.LayoutDocument(true);

    // the cells that change when the highlight goes
    auto draw = [&view]()
    {
        wordstartui::cScreen screen;
        screen.Resize(10, 80);
        view.Draw(screen);
        return screen.GetCell(0, 5)->style.bg;
    };
    auto find = [&editor, doc]()
    {
        doc->SetPosition(0);
        editor.mSearchText = "two";
        editor.FindAgain();
    };
    wordstartui::sColor plain = draw();

    find();
    CHECK((draw() == plain) == false);
    wordstartui::sInputEvent key{};
    key.type = wordstartui::INPUT_TYPE_SPECIAL;
    key.special = wordstartui::SPECIAL_KEY_ARROW_RIGHT;
    CHECK(view.HandleEvent(key) == true);
    CHECK(draw() == plain);

    find();
    CHECK((draw() == plain) == false);
    wordstartui::sInputEvent click{};
    click.type = wordstartui::INPUT_TYPE_MOUSE;
    click.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
    click.mouseAction = wordstartui::MOUSE_ACTION_PRESS;
    click.mouseCol = 2;
    CHECK(view.HandleEvent(click) == true);
    CHECK(draw() == plain);
}


namespace
{

// The rows of the view as text
std::string ViewText(cWSEditorView& view, int rows, int cols)
{
    wordstartui::cScreen screen;
    screen.Resize(rows, cols);
    view.Draw(screen);
    std::string text;
    for (int row = 0; row < rows; ++row)
    {
        for (int col = 0; col < cols; ++col)
        {
            text += screen.GetCell(row, col)->textUtf8;
        }
        text += "\n";
    }
    return text;
}

// One event as the edit screen handles it
void Feed(cWSEditorView& view, const wordstartui::sInputEvent& event)
{
    CHECK(view.HandleEvent(event) == true);
    if (view.DidScrollByBar() == false)
    {
        view.EnsureCaretVisible();
    }
}

}


TEST_CASE("cWSEditorView - line scroll and wheel and sideways scroll move the view")
{
    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    cLayoutBase* layout = editor.GetLayout();
    cWSEditorView view(&editor);
    view.SetBounds({0, 0, 10, 40});

    wordstartui::sInputEvent key{};
    key.type = wordstartui::INPUT_TYPE_CONTROL;
    wordstartui::sInputEvent wheel{};
    wheel.type = wordstartui::INPUT_TYPE_MOUSE;
    wheel.mouseAction = wordstartui::MOUSE_ACTION_WHEEL;

    SUBCASE("^W, ^Z, Ctrl+Page Up and Ctrl+Page Down move the view one line")
    {
        for (int line = 0; line < 60; ++line)
        {
            doc->Insert("line " + std::to_string(line) + "\r");
        }
        editor.LayoutDocument(true);
        doc->SetPosition(layout->GetLineStartDocumentPosition(30));
        view.EnsureCaretVisible();
        doc->SetPosition(layout->GetLineStartDocumentPosition(26));
        view.EnsureCaretVisible();
        LINE_T top = view.GetFirstLine();
        REQUIRE(top == 21);

        key.controlCode = 26;
        Feed(view, key);
        CHECK(view.GetFirstLine() == top + 1);
        CHECK(layout->GetLineFromPosition(doc->GetPosition()) == 27);
        key.controlCode = 23;
        Feed(view, key);
        Feed(view, key);
        CHECK(view.GetFirstLine() == top - 1);
        CHECK(layout->GetLineFromPosition(doc->GetPosition()) == 25);

        key.type = wordstartui::INPUT_TYPE_SPECIAL;
        key.ctrl = true;
        key.special = wordstartui::SPECIAL_KEY_PAGE_DOWN;
        Feed(view, key);
        CHECK(view.GetFirstLine() == top);
        key.special = wordstartui::SPECIAL_KEY_PAGE_UP;
        Feed(view, key);
        CHECK(view.GetFirstLine() == top - 1);
        CHECK(layout->GetLineFromPosition(doc->GetPosition()) == 25);

        // ^QE goes to the first line on screen after the wheel moved the view
        wheel.mouseWheel = 5;
        Feed(view, wheel);
        CHECK(view.GetFirstLine() == top + 14);
        editor.MoveCursorTopLeft();
        CHECK(layout->GetLineFromPosition(doc->GetPosition()) == top + 14);

        // at the end of the document ^Z keeps the view full
        editor.MoveCaretToDocEnd();
        view.EnsureCaretVisible();
        top = view.GetFirstLine();
        key = wordstartui::sInputEvent{};
        key.type = wordstartui::INPUT_TYPE_CONTROL;
        key.controlCode = 26;
        Feed(view, key);
        CHECK(view.GetFirstLine() == top);
    }

    SUBCASE("the wheel and the scroll bar show the last line with .ls 2 and a page break")
    {
        doc->Insert(".ls 2\r");
        for (int line = 0; line < 40; ++line)
        {
            doc->Insert("line " + std::to_string(line) + (line == 37 ? "\r.pa\r" : "\r"));
        }
        doc->Insert("the end");
        editor.LayoutDocument(true);
        doc->SetPosition(0);

        for (int rows = 4; rows <= 12; ++rows)
        {
            CAPTURE(rows);
            view.SetBounds({0, 0, rows, 40});
            wheel.mouseWheel = 100;
            Feed(view, wheel);
            CHECK(ViewText(view, rows, 40).find("the end") != std::string::npos);
        }
        view.SetBounds({0, 0, 10, 40});

        wheel.mouseWheel = -100;
        Feed(view, wheel);
        CHECK(view.GetFirstLine() == 0);
        wordstartui::sInputEvent drag{};
        drag.type = wordstartui::INPUT_TYPE_MOUSE;
        drag.mouseAction = wordstartui::MOUSE_ACTION_DRAG;
        drag.mouseButton = wordstartui::MOUSE_BUTTON_LEFT;
        drag.mouseRow = 9;
        drag.mouseCol = 39;
        Feed(view, drag);
        CHECK(ViewText(view, 10, 40).find("the end") != std::string::npos);
    }

    SUBCASE("the sideways scroll goes back to 0 when the cursor fits")
    {
        doc->Insert("0123456789 123456789 123456789 123456789 123456789 12345678");
        editor.LayoutDocument(true);
        doc->SetPosition(58);
        view.EnsureCaretVisible();
        CHECK(ViewText(view, 10, 40).find("0123456789") == std::string::npos);
        doc->SetPosition(10);
        view.EnsureCaretVisible();
        CHECK(ViewText(view, 10, 40).find("0123456789") == 0);
    }
}


TEST_CASE("cWSEditorCtrl - inserting a file that cannot be read shows a message")
{
    class cErrorTextEditor : public cWSEditorCtrl
    {
    public:
        void ShowError(const std::string& /*title*/, const std::string& message) override
        {
            mError = message;
        }

        std::string mError;
    };

    cErrorTextEditor editor;
    editor.GetDocument()->Insert("text");
    std::filesystem::path missing = std::filesystem::temp_directory_path() / "wt-insert-none" / "missing.txt";
    CHECK(editor.InsertFileAtCursor(missing.string()) == false);
    CHECK(editor.mError.find("Cannot insert") == 0);
    CHECK(editor.mError.find("missing.txt") != std::string::npos);
}


TEST_CASE("cWSEditorCtrl::LoadFile - a skipped color record is named on the status line")
{
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("wt-record-" + std::to_string(getpid()) + ".ws");
    WriteFileBytes(path, std::string("Hi\x1D\x05\x00\x01\x01\x05\x00\x1D!\r\n", 13));

    cWSEditorCtrl editor;
    REQUIRE(editor.LoadFile(path.string()));
    CHECK(editor.GetStatusMessage().find("record was skipped") != std::string::npos);
    std::filesystem::remove(path);
}


TEST_CASE("cWSEditorCtrl - Undo and Redo of an inserted file take out and put back its text")
{
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("wt-undo-insert-" + std::to_string(getpid()) + ".txt");
    WriteFileBytes(path, "new\nline\n");

    cWSEditorCtrl editor;
    cDocument* doc = editor.GetDocument();
    doc->Insert("one two\r");
    doc->SetPosition(3);
    REQUIRE(editor.InsertFileAtCursor(path.string()));
    std::filesystem::remove(path);

    editor.Undo();
    CHECK(doc->GetPlainText(0, doc->GetTextSize(), "\n") == "one two\n");
    CHECK(doc->GetPosition() == 3);
    editor.Redo();
    CHECK(doc->GetPlainText(0, doc->GetTextSize(), "\n") == "onenew\nline\n two\n");
}


TEST_CASE("ws ruler - caret on an even page with its own offset, and the paragraph margin from the left margin")
{
    cWSWordTsar app;
    app.TestEnterEditor();
    cWSEditorCtrl* editor = app.TestGetEditor();
    REQUIRE(editor != nullptr);
    cDocument* doc = editor->GetDocument();
    doc->Clear();
    const std::string text = ".poo 1\"\r.poe 2\"\r.lm 1\"\r.pm 2\"\r.pa\rText\r";
    doc->Insert(text);
    doc->SetPosition(static_cast<POSITION_T>(text.find("Text")));
    editor->RelayoutAndRedraw();
    cLayoutBase* layout = editor->GetLayout();
    LINE_T line = layout->GetLineFromPosition(doc->GetPosition());
    REQUIRE(layout->GetLinePageNumber(line) == 2);
    REQUIRE(layout->GetPageOffsetEven() != layout->GetPageOffsetOdd());

    wordstartui::cScreen screen;
    screen.Resize(25, 80);
    app.TestDraw(screen);
    editor->LayoutDocument(true);
    app.TestDraw(screen);
    REQUIRE(layout->GetLeftMargin() == TWIPSPERINCH);
    REQUIRE(layout->GetParagraphMargin() == 2 * TWIPSPERINCH);

    int caretCol = -1;
    int marginCol = -1;
    for (int row = 0; row < 25; ++row)
    {
        if (screen.GetCell(row, 0)->textUtf8 != "\xe2\x94\x9c")
        {
            continue;
        }
        for (int col = 0; col < 80; ++col)
        {
            const wordstartui::sCell* cell = screen.GetCell(row, col);
            if (cell->textUtf8 == "\xc2\xb6")
            {
                marginCol = col;
            }
            if ((cell->style.attrs & wordstartui::CELL_ATTR_INVERSE) != 0)
            {
                caretCol = col;
            }
        }
    }

    // the first line starts at the paragraph margin, one inch right of the left margin
    int expected = static_cast<int>(TWIPSPERINCH / editor->GetTwipsPerColumn());
    CHECK(marginCol == expected);
    CHECK(caretCol == expected);
}


TEST_CASE("cWSEditorCtrl - spell check leaves dot command lines alone unless they are to be checked")
{
    const std::string language = "en_US";
    cSpellChecker checker(language);
    REQUIRE(checker.CheckWord("recieve") == false);
    REQUIRE(checker.suggestions("recieve").empty() == false);
    const std::string fixed = checker.suggestions("recieve")[0];

    for (bool dots : { false, true })
    {
        CAPTURE(dots);
        cWSEditorCtrl editor;
        cSpellScriptHost host;
        editor.SetDialogHost(&host);
        editor.mSpellCheckLanguage = language;
        editor.mSpellCheckDotCommands = dots;
        cDocument* doc = editor.GetDocument();
        doc->Insert(".he recieve\rrecieve\r");
        editor.LayoutDocument(true);
        doc->SetPosition(0);

        host.QueueText("1");
        editor.SpellCheckDocument();

        CHECK(doc->GetParagraphText(0) == ".he " + (dots ? fixed : std::string("recieve")) + "\r");
        CHECK(doc->GetParagraphText(1) == (dots ? std::string("recieve") : fixed) + "\r");
    }
}


TEST_CASE("cWSEditorCtrl - ^QN replaces the misspelled word at the cursor with the picked suggestion")
{
    const std::string language = "en_US";
    cSpellChecker checker(language);
    REQUIRE(checker.CheckWord("recieve") == false);
    REQUIRE(checker.suggestions("recieve").empty() == false);

    cWSEditorCtrl editor;
    cSpellScriptHost host;
    editor.SetDialogHost(&host);
    editor.SetInputMode(INPUT_WORDSTAR);
    editor.mSpellCheckLanguage = language;
    cDocument* doc = editor.GetDocument();
    doc->Insert("cat recieve sat");
    editor.LayoutDocument(true);
    doc->SetPosition(4);

    host.QueueText("1");
    editor.mInput->HandleKey(CTRL_Q, false);
    editor.mInput->HandleKey('n', false);
    CHECK(doc->GetPlainText(0, doc->GetTextSize(), "\n") == "cat " + checker.suggestions("recieve")[0] + " sat");

    // one Undo puts the word back
    editor.Undo();
    CHECK(doc->GetPlainText(0, doc->GetTextSize(), "\n") == "cat recieve sat");
}


TEST_CASE("ws - Print Preview deletes its PDF when the viewer quits and at the latest when ws exits")
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("wstuitest-preview-" + std::to_string(getpid()));
    const fs::path temp = dir / "tmp";
    const fs::path started = dir / "started";
    const fs::path quit = dir / "quit";
    fs::create_directories(temp / "WordTsar-other");
    std::ofstream(temp / "WordTsar-other" / "saved.pdf") << "a PDF ws did not make";

    // stands in for /usr/bin/open -W: runs until the file quit exists, 10 seconds at most
    std::ofstream(dir / "open") << "#!/bin/sh\necho $$ > '" << started.string() << "'\nn=0\n"
                                << "while [ ! -e '" << quit.string() << "' ] && [ $n -lt 200 ]; do sleep 0.05; n=$((n+1)); done\n";
    fs::permissions(dir / "open", fs::perms::owner_all);

    auto keep = [](const char* name)
    {
        const char* value = std::getenv(name);
        return std::pair<bool, std::string>(value != nullptr, value != nullptr ? value : "");
    };
    const auto path = keep("PATH");
    const auto tmpdir = keep("TMPDIR");
    const auto ssh = keep("SSH_CONNECTION");
    setenv("PATH", (dir.string() + ":" + path.second).c_str(), 1);
    setenv("TMPDIR", temp.c_str(), 1);
    unsetenv("SSH_CONNECTION");

    // waits up to 5 seconds
    auto until = [](const std::function<bool(void)>& condition)
    {
        for (int i = 0; (i < 500) && (condition() == false); ++i)
        {
            usleep(10000);
        }
        return condition();
    };
    auto previews = [&temp](void)
    {
        return std::distance(fs::directory_iterator(temp), fs::directory_iterator()) - 1;
    };

    pid_t viewer = 0;
    {
        cWSWordTsar app;
        app.TestGetEditor()->GetDocument()->Insert("Text\r");
        app.TestGetEditor()->PrintPreview();
        CHECK(until([&](void) { return fs::exists(started); }));
        CHECK(previews() == 1);
        std::ofstream(quit) << "";
        CHECK(until([&](void) { return previews() == 0; }));

        fs::remove(quit);
        fs::remove(started);
        app.TestGetEditor()->PrintPreview();
        CHECK(until([&](void) { return fs::exists(started) && (fs::file_size(started) > 0); }));
        CHECK(previews() >= 1);
        std::ifstream(started) >> viewer;
    }
    CHECK(previews() == 0);
    CHECK(until([&](void) { return (viewer > 0) && (kill(viewer, 0) != 0); }));
    CHECK(fs::exists(temp / "WordTsar-other" / "saved.pdf"));

    std::ofstream(quit) << "";
    auto restore = [](const char* name, const std::pair<bool, std::string>& value)
    {
        value.first ? setenv(name, value.second.c_str(), 1) : unsetenv(name);
    };
    restore("PATH", path);
    restore("TMPDIR", tmpdir);
    restore("SSH_CONNECTION", ssh);
    usleep(200000);
    fs::remove_all(dir);
}


TEST_CASE("ws - the crash report goes to the log folder and names the issue page of this project")
{
    namespace fs = std::filesystem;
    const fs::path before = fs::current_path();
    const fs::path dir = fs::temp_directory_path() / ("wstuitest-crash-" + std::to_string(getpid()));
    const fs::path logs = dir / "home" / "Library" / "Logs" / "WordTsar";
    const std::string home = std::getenv("HOME");
    fs::create_directories(dir / "home");
    fs::create_directories(dir / "cwd");
    fs::current_path(dir / "cwd");
    setenv("HOME", (dir / "home").c_str(), 1);

    std::ostringstream captured;
    std::streambuf* old = std::cerr.rdbuf(captured.rdbuf());
    cTUIDebugReport report;
    report.SetName("ws");
    report.Coalesce();
    std::cerr.rdbuf(old);

    setenv("HOME", home.c_str(), 1);
    fs::current_path(before);
    CHECK(fs::is_empty(dir / "cwd"));
    CHECK(fs::exists(logs));
    fs::remove_all(dir);

    CHECK(captured.str().find("A crash report has been created:\n  " + (logs / "crashreport_").string()) != std::string::npos);
    CHECK(captured.str().find("Please report it at https://github.com/Egbert-Azure/WordTsar/issues and attach the ZIP.") != std::string::npos);
    CHECK(captured.str().find("A file attached to a GitHub issue is public.") != std::string::npos);
    CHECK(captured.str().find('@') == std::string::npos);
}


TEST_CASE("ws - the crash report has the stack trace the crash handler wrote and no older one")
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("wstuitest-trace-" + std::to_string(getpid()));
    const fs::path logs = dir / "Library" / "Logs" / "WordTsar";
    const std::string home = std::getenv("HOME");
    fs::create_directories(logs);
    setenv("HOME", dir.c_str(), 1);

    // the crash handler takes over these signals until the trace is written
    const int signals[] = { SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGPIPE, SIGTERM };
    std::vector<struct sigaction> actions(std::size(signals));
    for (size_t i = 0; i < std::size(signals); ++i)
    {
        sigaction(signals[i], nullptr, &actions[i]);
    }
    auto& chillout = Debug::Chillout::getInstance();
    chillout.init("wsw", logs.string());
    chillout.setBacktraceCallback([](const char* const) {});
    chillout.backtrace();
    for (size_t i = 0; i < std::size(signals); ++i)
    {
        sigaction(signals[i], &actions[i], nullptr);
    }
    const fs::path own = chillout.getBacktraceFilePath();
    REQUIRE(own.parent_path() == logs);
    REQUIRE(fs::exists(own));

    // the names of the files in the ZIP of one report; removes the ZIP
    std::string text;
    auto report = [&]()
    {
        std::ostringstream captured;
        std::streambuf* old = std::cerr.rdbuf(captured.rdbuf());
        cTUIDebugReport crash;
        crash.SetName("ws");
        crash.SetBacktraceFile(own.string());
        crash.Coalesce();
        std::cerr.rdbuf(old);
        text = captured.str();

        std::set<std::string> names;
        fs::path path;
        for (const auto& entry : fs::directory_iterator(logs))
        {
            if (entry.path().extension() == ".zip")
            {
                path = entry.path();
            }
        }
        zip_t* zip = zip_open(path.c_str(), 0, 'r');
        REQUIRE(zip != nullptr);
        for (ssize_t i = 0; i < zip_entries_total(zip); ++i)
        {
            zip_entry_openbyindex(zip, i);
            names.insert(zip_entry_name(zip));
            zip_entry_close(zip);
        }
        zip_close(zip);
        fs::remove(path);
        return names;
    };

    std::ofstream(logs / "wsw_20991231_235959.bktr") << "0 another crash\n";
    CHECK(report() == std::set<std::string>{ "debug_report.txt", own.filename().string() });
    CHECK(text.find("A stack trace showing where the crash occurred") != std::string::npos);

    // the crash handler could not write a trace
    fs::remove(own);
    CHECK(report() == std::set<std::string>{ "debug_report.txt" });
    CHECK(text.find("stack trace") == std::string::npos);

    setenv("HOME", home.c_str(), 1);
    fs::remove_all(dir);
}
