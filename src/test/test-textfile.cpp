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

#include <string>
#include <vector>
#include <fstream>
#include <filesystem>
#include <unistd.h>

#include "src/core/include/config.h"
#include "src/core/document/document.h"
#include "src/files/textfile.h"


/////////////////////////////////////////////////////////////////////////////
///
/// Helper: build a byte vector from a brace-init list of ints so UTF-8 test
/// sequences read like the hex in the ticket.
///
/////////////////////////////////////////////////////////////////////////////
static std::vector<unsigned char> Bytes(std::initializer_list<int> values)
{
    std::vector<unsigned char> result;
    for(int value : values)
    {
        result.push_back(static_cast<unsigned char>(value));
    }
    return result;
}


/////////////////////////////////////////////////////////////////////////////
///
/// Helper: validate a byte vector through the public static UTF-8 checker.
///
/////////////////////////////////////////////////////////////////////////////
static bool ValidUTF8(const std::vector<unsigned char> &bytes)
{
    return cTextFile::IsValidUTF8(bytes.data(), bytes.size());
}


/////////////////////////////////////////////////////////////////////////////
///
/// Helper: allocate a unique temp path in the system temp directory.
///
/////////////////////////////////////////////////////////////////////////////
static std::filesystem::path TempPath(void)
{
    static int counter = 0;
    counter++;
    std::filesystem::path path = std::filesystem::temp_directory_path();
    path /= "wordtsar_textfile_test_" + std::to_string(counter) + ".txt";
    return path;
}


/////////////////////////////////////////////////////////////////////////////
///
/// Helper: write raw bytes to a file.
///
/////////////////////////////////////////////////////////////////////////////
static void WriteFileBytes(const std::filesystem::path &path, const std::string &bytes)
{
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
}


/////////////////////////////////////////////////////////////////////////////
///
/// Helper: read a whole file back as raw bytes.
///
/////////////////////////////////////////////////////////////////////////////
static std::string ReadFileBytes(const std::filesystem::path &path)
{
    std::ifstream file(path, std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());
    return content;
}

//===========================================================================
// B1 - cTextFile::IsValidUTF8 (RFC 3629)
//===========================================================================
TEST_CASE("cTextFile::IsValidUTF8 - accepts well-formed sequences")
{
    CHECK(ValidUTF8(Bytes({})) == true);                          // empty
    CHECK(ValidUTF8(Bytes({'H', 'e', 'l', 'l', 'o'})) == true);  // ASCII
    CHECK(ValidUTF8(Bytes({0xC3, 0xA9})) == true);               // U+00E9 e-acute
    CHECK(ValidUTF8(Bytes({0xE4, 0xB8, 0x96})) == true);         // U+4E16
    CHECK(ValidUTF8(Bytes({0xF0, 0x9F, 0x8E, 0x89})) == true);   // U+1F389
}

TEST_CASE("cTextFile::IsValidUTF8 - accepts boundary codepoints")
{
    CHECK(ValidUTF8(Bytes({0xC2, 0x80})) == true);               // U+0080 min 2-byte
    CHECK(ValidUTF8(Bytes({0xE0, 0xA0, 0x80})) == true);         // U+0800 min 3-byte
    CHECK(ValidUTF8(Bytes({0xF0, 0x90, 0x80, 0x80})) == true);   // U+10000 min 4-byte
    CHECK(ValidUTF8(Bytes({0xEF, 0xBF, 0xBF})) == true);         // U+FFFF
    CHECK(ValidUTF8(Bytes({0xF4, 0x8F, 0xBF, 0xBF})) == true);   // U+10FFFF max
}

TEST_CASE("cTextFile::IsValidUTF8 - rejects overlong encodings")
{
    CHECK(ValidUTF8(Bytes({0xC0, 0x80})) == false);              // overlong NUL
    CHECK(ValidUTF8(Bytes({0xC1, 0xBF})) == false);              // overlong U+7F
    CHECK(ValidUTF8(Bytes({0xE0, 0x80, 0x80})) == false);        // overlong 3-byte
    CHECK(ValidUTF8(Bytes({0xE0, 0x9F, 0xBF})) == false);        // U+07FF as 3-byte
    CHECK(ValidUTF8(Bytes({0xF0, 0x80, 0x80, 0x80})) == false);  // overlong 4-byte
    CHECK(ValidUTF8(Bytes({0xF0, 0x8F, 0xBF, 0xBF})) == false);  // U+FFFF as 4-byte
}

TEST_CASE("cTextFile::IsValidUTF8 - rejects surrogates and out-of-range")
{
    CHECK(ValidUTF8(Bytes({0xED, 0xA0, 0x80})) == false);        // U+D800
    CHECK(ValidUTF8(Bytes({0xED, 0xBF, 0xBF})) == false);        // U+DFFF
    CHECK(ValidUTF8(Bytes({0xF4, 0x90, 0x80, 0x80})) == false);  // U+110000
    CHECK(ValidUTF8(Bytes({0xF5, 0x80, 0x80, 0x80})) == false);  // > U+10FFFF lead
    CHECK(ValidUTF8(Bytes({0xF7, 0xBF, 0xBF, 0xBF})) == false);  // > U+10FFFF lead
}

TEST_CASE("cTextFile::IsValidUTF8 - rejects structural errors")
{
    CHECK(ValidUTF8(Bytes({0x80})) == false);                    // lone continuation
    CHECK(ValidUTF8(Bytes({0xFE})) == false);                    // invalid lead
    CHECK(ValidUTF8(Bytes({0xFF})) == false);                    // invalid lead
    CHECK(ValidUTF8(Bytes({0xE4, 0xB8})) == false);              // truncated 3-byte
    CHECK(ValidUTF8(Bytes({0xC3, 0x20})) == false);              // bad continuation
}


//===========================================================================
// B2 - cTextFile::IsAcceptableFileSize and LoadFile size guard
//===========================================================================
TEST_CASE("cTextFile::IsAcceptableFileSize - rejects negative and oversized")
{
    CHECK(cTextFile::IsAcceptableFileSize(-1) == false);              // tellg() failure
    CHECK(cTextFile::IsAcceptableFileSize(0) == true);               // empty is valid
    CHECK(cTextFile::IsAcceptableFileSize(1024) == true);            // normal
    CHECK(cTextFile::IsAcceptableFileSize(MAX_TEXT_FILE_SIZE) == true);
    CHECK(cTextFile::IsAcceptableFileSize(MAX_TEXT_FILE_SIZE + 1) == false);
}

TEST_CASE("cTextFile::LoadFile - loads a small UTF-8 file")
{
    std::filesystem::path path = TempPath();
    WriteFileBytes(path, "Hello world");

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;

    CHECK(file.LoadFile(path.string()) == true);
    CHECK(doc.GetTextSize() > 0);

    std::filesystem::remove(path);
}

TEST_CASE("cTextFile::LoadFile - empty file is valid")
{
    std::filesystem::path path = TempPath();
    WriteFileBytes(path, "");

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;

    CHECK(file.LoadFile(path.string()) == true);

    std::filesystem::remove(path);
}


//===========================================================================
// B3 - plain-text output: no internal markers
//===========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// Helper: create a unique empty temp directory.
///
/////////////////////////////////////////////////////////////////////////////
static std::filesystem::path MakeTempDir(void)
{
    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-textfile-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    return std::filesystem::path(pattern);
}


/////////////////////////////////////////////////////////////////////////////
///
/// Helper: load bytes as a text file, save it again, return the saved bytes.
///
/////////////////////////////////////////////////////////////////////////////
static std::string TextRoundTrip(const std::string &bytes)
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path in = dir / "in.txt";
    std::filesystem::path out = dir / "out.txt";
    WriteFileBytes(in, bytes);

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;
    REQUIRE(file.LoadFile(in.string()));
    REQUIRE(file.SaveFile(out.string(), doc.GetTextSize()));

    std::string result = ReadFileBytes(out);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    return result;
}


TEST_CASE("cTextFile::SaveFile - codes plain text can hold are written and other markers are nothing")
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "markers.txt";

    cDocument doc;
    doc.Clear();

    sWSTab tab;
    tab.abstabsize = 0;
    tab.size = 0;
    tab.tabsize = 0;
    tab.type = TAB_TAB;

    sInternalFonts font;
    font.fontname = "Courier";
    font.size = 12.0;
    font.haveWSFont = false;
    font.name = "Courier";

    sSeqRGBColor color;
    color.red = 170; color.green = 0; color.blue = 170; color.alpha = 255;

    sNote footnote;
    footnote.symbol = NOTE_NUMBER;
    footnote.text = "a footnote";

    sNote annotation;
    annotation.kind = NOTE_KIND_ANNOTATION;
    annotation.symbol = NOTE_NUMBER;
    annotation.text = "an annotation";

    sNote comment;
    comment.kind = NOTE_KIND_COMMENT;
    comment.symbol = NOTE_NUMBER;
    comment.text = "a comment";

    sNote endnote;
    endnote.kind = NOTE_KIND_ENDNOTE;
    endnote.symbol = NOTE_NUMBER;
    endnote.text = "an endnote";

    doc.Insert("A");
    doc.InsertTab(tab);
    doc.Insert("B");
    doc.Insert(static_cast<CHAR_T>(STYLE_BOLD));
    doc.Insert("C");
    doc.Insert(static_cast<CHAR_T>(STYLE_BOLD));
    doc.Insert(static_cast<CHAR_T>(STYLE_UNDERLINE));
    doc.InsertFont(font);
    doc.InsertColor(color);
    doc.InsertVariable(VAR_DATE);
    doc.InsertFootnote(footnote);
    doc.InsertFootnote(annotation);
    doc.InsertFootnote(comment);
    doc.InsertEndnote(endnote);
    doc.Insert("D");
    doc.Insert(static_cast<CHAR_T>(STYLE_NOBREAK_SPACE));
    doc.Insert("E");
    doc.Insert(static_cast<CHAR_T>(STYLE_LINEFEED));
    doc.Insert("F");

    cTextFile file;
    file.mDocument = &doc;
    REQUIRE(file.SaveFile(path.string(), doc.GetTextSize()));
    CHECK(ReadFileBytes(path) == "A\tBC&@&D\xC2\xA0" "E\nF");

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("cTextFile - a tab in a text file is loaded as a tab marker and saved as a tab")
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "tab.txt";
    WriteFileBytes(path, "a\tb");

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;
    REQUIRE(file.LoadFile(path.string()));
    CHECK(doc.GetControlChar(1) == STYLE_TAB);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    CHECK(TextRoundTrip("a\tb") == "a\tb");
    CHECK(TextRoundTrip("\ta\t\tb\t") == "\ta\t\tb\t");
}

TEST_CASE("cTextFile - a DEL character that is not a marker is saved")
{
    CHECK(TextRoundTrip("a\x7f" "b") == "a\x7f" "b");
}


//===========================================================================
// B4 - line endings of a text file
//===========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// Helper: load bytes as a text file and return the line ending it reports.
///
/////////////////////////////////////////////////////////////////////////////
static std::string LoadedLineEnding(const std::string &bytes)
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "in.txt";
    WriteFileBytes(path, bytes);

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;
    REQUIRE(file.LoadFile(path.string()));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    return file.GetLineEnding();
}

TEST_CASE("cTextFile::LoadFile - reports the line ending of the file")
{
    CHECK(LoadedLineEnding("a\nb\n") == "\n");
    CHECK(LoadedLineEnding("a\r\nb\r\n") == "\r\n");
    CHECK(LoadedLineEnding("a\rb\r") == "\r");
    CHECK(LoadedLineEnding("a\nb\r\nc\r") == "\n");         // mixed: the first one
    CHECK(LoadedLineEnding("a\r\nb\nc\n") == "\r\n");
    CHECK(LoadedLineEnding("no line end") == "\n");         // none: LF
}

TEST_CASE("cTextFile::SaveFile - writes the document line ending")
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "out.txt";

    cDocument doc;
    doc.Clear();
    doc.Insert("a\rb\r");
    cTextFile file;
    file.mDocument = &doc;

    SUBCASE("a new document uses LF")
    {
        REQUIRE(file.SaveFile(path.string(), doc.GetTextSize()));
        CHECK(ReadFileBytes(path) == "a\nb\n");
    }

    SUBCASE("a document set to CRLF")
    {
        doc.SetLineEnding("\r\n");
        REQUIRE(file.SaveFile(path.string(), doc.GetTextSize()));
        CHECK(ReadFileBytes(path) == "a\r\nb\r\n");
    }

    SUBCASE("Clear resets to LF")
    {
        doc.SetLineEnding("\r");
        doc.Clear();
        doc.Insert("a\rb\r");
        REQUIRE(file.SaveFile(path.string(), doc.GetTextSize()));
        CHECK(ReadFileBytes(path) == "a\nb\n");
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


//===========================================================================


//===========================================================================
// B5 - 0x1A ends the text of a text file
//===========================================================================

TEST_CASE("cTextFile::LoadFile - the text ends at the first 0x1A")
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "in.txt";

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;

    SUBCASE("text, 0x1A, padding")
    {
        WriteFileBytes(path, std::string("one\ntwo\n\x1A\x1A\x1A", 11));
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n") == "one\ntwo\n");
        CHECK(file.GetTextTail() == std::string("\x1A\x1A\x1A", 3));
    }

    SUBCASE("bytes after the 0x1A are not text")
    {
        WriteFileBytes(path, std::string("one\x1A" "two\x1A", 8));
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n") == "one");
        CHECK(file.GetTextTail() == std::string("\x1A" "two\x1A", 5));
    }

    SUBCASE("a long text with a short tail")
    {
        std::string text = std::string(100, 'a') + "\n";
        WriteFileBytes(path, text + "\x1A" + "xy");
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n") == text);
        CHECK(file.GetTextTail() == "\x1A" "xy");
    }

    SUBCASE("no 0x1A: no tail")
    {
        WriteFileBytes(path, "one\ntwo\n");
        REQUIRE(file.LoadFile(path.string()));
        CHECK(file.GetTextTail() == "");
    }

    SUBCASE("a code page file")
    {
        WriteFileBytes(path, std::string("caf\xE9\n\x1A\xE9", 7));
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n") == "caf\xC3\xA9\n");
        CHECK(file.GetTextTail() == std::string("\x1A\xE9", 2));
    }

    SUBCASE("a UTF-8 BOM before the 0x1A")
    {
        WriteFileBytes(path, std::string("\xEF\xBB\xBF" "one\n\x1A" "xy", 10));
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n") == "one\n");
        CHECK(file.GetTextTail() == "\x1A" "xy");
    }

    SUBCASE("UTF-8 text with high bytes after the 0x1A stays UTF-8")
    {
        WriteFileBytes(path, std::string("caf\xC3\xA9\n\x1A\xFF\xFE", 9));
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n") == "caf\xC3\xA9\n");
        CHECK(file.GetTextTail() == std::string("\x1A\xFF\xFE", 3));
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("cTextFile::LoadFile - a UTF-16 or UTF-32 file is not cut at a 0x1A byte")
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "in.txt";

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;

    // "a", U+011A, "b", LF: U+011A has a 0x1A byte in every UTF-16 and UTF-32 form
    const std::string expected = "a\xC4\x9A" "b";

    SUBCASE("UTF-16LE")
    {
        WriteFileBytes(path, std::string("\xFF\xFE" "a\0\x1A\x01" "b\0\n\0", 10));
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n").find(expected) != std::string::npos);
        CHECK(file.GetTextTail() == "");
    }

    SUBCASE("UTF-16BE")
    {
        WriteFileBytes(path, std::string("\xFE\xFF" "\0a\x01\x1A" "\0b\0\n", 10));
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n").find(expected) != std::string::npos);
        CHECK(file.GetTextTail() == "");
    }

    SUBCASE("UTF-32LE")
    {
        WriteFileBytes(path, std::string("\xFF\xFE\0\0" "a\0\0\0" "\x1A\x01\0\0" "b\0\0\0" "\n\0\0\0", 20));
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n").find(expected) != std::string::npos);
        CHECK(file.GetTextTail() == "");
    }

    SUBCASE("UTF-32BE")
    {
        WriteFileBytes(path, std::string("\0\0\xFE\xFF" "\0\0\0a" "\0\0\x01\x1A" "\0\0\0b" "\0\0\0\n", 20));
        REQUIRE(file.LoadFile(path.string()));
        CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n").find(expected) != std::string::npos);
        CHECK(file.GetTextTail() == "");
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("cTextFile::LoadFile - control bytes after the first 0x1A do not make a file binary")
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "macro.txt";

    std::string bytes = "one\ntwo\n" + std::string("\x1A") + std::string(40, '\x01') + std::string(40, '\x1A');
    WriteFileBytes(path, bytes);

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;
    REQUIRE(file.LoadFile(path.string()));
    CHECK(doc.GetPlainText(0, doc.GetTextSize(), "\n") == "one\ntwo\n");
    CHECK(file.GetTextTail() == bytes.substr(8));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("cTextFile::LoadFile - control bytes before the first 0x1A still make a file binary")
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "bin.dat";

    WriteFileBytes(path, "ab" + std::string(40, '\x01') + std::string("\x1A") + std::string(400, 'x'));

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;
    CHECK(file.LoadFile(path.string()) == false);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("cTextFile::SaveFile - writes the document text tail after the text")
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "out.txt";

    cDocument doc;
    doc.Clear();
    doc.Insert("a\rb\r");
    cTextFile file;
    file.mDocument = &doc;

    SUBCASE("no tail")
    {
        REQUIRE(file.SaveFile(path.string(), doc.GetTextSize()));
        CHECK(ReadFileBytes(path) == "a\nb\n");
    }

    SUBCASE("a tail")
    {
        doc.SetTextTail(std::string("\x1A\x01\x1A", 3));
        REQUIRE(file.SaveFile(path.string(), doc.GetTextSize()));
        CHECK(ReadFileBytes(path) == std::string("a\nb\n\x1A\x01\x1A", 7));
    }

    SUBCASE("Clear removes the tail")
    {
        doc.SetTextTail(std::string("\x1A\x1A", 2));
        doc.Clear();
        doc.Insert("a\rb\r");
        CHECK(doc.GetTextTail() == "");
        REQUIRE(file.SaveFile(path.string(), doc.GetTextSize()));
        CHECK(ReadFileBytes(path) == "a\nb\n");
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


//===========================================================================
// B6 - encoding detection
//===========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// Helper: load bytes as a text file and return its plain text with LF.
///
/////////////////////////////////////////////////////////////////////////////
static std::string LoadedText(const std::string &bytes)
{
    std::filesystem::path dir = MakeTempDir();
    std::filesystem::path path = dir / "in.txt";
    WriteFileBytes(path, bytes);

    cDocument doc;
    doc.Clear();
    cTextFile file;
    file.mDocument = &doc;
    bool loaded = file.LoadFile(path.string());

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    REQUIRE(loaded);
    return doc.GetPlainText(0, doc.GetTextSize(), "\n");
}

TEST_CASE("cTextFile::LoadFile - a UTF-8 character across the end of the 8192-byte sample stays UTF-8")
{
    std::string text = std::string(8191, 'a') + "\xC3\xA9\n";
    CHECK(LoadedText(text).substr(8191) == "\xC3\xA9\n");
}

TEST_CASE("cTextFile::LoadFile - a UTF-16 or UTF-32 BOM is not text and the last character is kept")
{
    CHECK(LoadedText(std::string("\xFF\xFE" "A\0B\0", 6)) == "AB");
    CHECK(LoadedText(std::string("\xFE\xFF" "\0A\0B", 6)) == "AB");
    CHECK(LoadedText(std::string("\xFF\xFE\0\0" "A\0\0\0" "B\0\0\0", 12)) == "AB");
    CHECK(LoadedText(std::string("\0\0\xFE\xFF" "\0\0\0A" "\0\0\0B", 12)) == "AB");
}

TEST_CASE("cTextFile::LoadFile - a text file starting with MZ is text")
{
    CHECK(LoadedText("MZ is where the notes start.\n") == "MZ is where the notes start.\n");
}

/////////////////////////////////////////////////////////////////////////////
///
/// Helper: UTF-8 text with Ä Ö Ü ä ö ü ß as bytes of a code page; the
/// bytes are given in that order.
///
/////////////////////////////////////////////////////////////////////////////
static std::string GermanBytes(const std::string &utf8, const std::vector<int> &codes)
{
    const std::vector<std::string> letters = { "\xC3\x84", "\xC3\x96", "\xC3\x9C", "\xC3\xA4", "\xC3\xB6", "\xC3\xBC", "\xC3\x9F" };
    std::string result;
    for (size_t i = 0; i < utf8.size(); )
    {
        bool found = false;
        for (size_t letter = 0; letter < letters.size(); letter++)
        {
            if (utf8.compare(i, 2, letters[letter]) == 0)
            {
                result += static_cast<char>(codes[letter]);
                i += 2;
                found = true;
                break;
            }
        }
        if (found == false)
        {
            result += utf8[i];
            i++;
        }
    }
    return result;
}

TEST_CASE("cTextFile::LoadFile - German text in Windows-1252 CP437 and CP850 and a CP437 box table are read right")
{
    const std::vector<int> win1252 = { 0xC4, 0xD6, 0xDC, 0xE4, 0xF6, 0xFC, 0xDF };
    const std::vector<int> dos = { 0x8E, 0x99, 0x9A, 0x84, 0x94, 0x81, 0xE1 };      // the same in CP437 and CP850

    const std::string sentence = "\xC3\x84pfel, \xC3\x96l und \xC3\x9C" "bel: der B\xC3\xA4r gr\xC3\xBC\xC3\x9Ft die Gr\xC3\xB6\xC3\x9F" "e.\n";
    CHECK(LoadedText(GermanBytes(sentence, win1252)) == sentence);
    CHECK(LoadedText(GermanBytes(sentence, dos)) == sentence);                      // CP437
    CHECK(LoadedText(GermanBytes(sentence, dos)) == sentence);                      // CP850

    const std::string cheese = "K\xC3\x84SE\n";
    CHECK(LoadedText(GermanBytes(cheese, win1252)) == cheese);

    const std::string anger = "\xC3\x84rger \xC3\xBC" "ber \xC3\x96l.\n";
    CHECK(LoadedText(GermanBytes(anger, win1252)) == anger);
    CHECK(LoadedText(GermanBytes(anger, dos)) == anger);                            // CP437
    CHECK(LoadedText(GermanBytes(anger, dos)) == anger);                            // CP850

    // ┌──────┬────┐ │ Name │ Nr │ ├──────┼────┤ │ Bob  │ 12 │ └──────┴────┘
    const std::string box437 =
        "\xDA\xC4\xC4\xC4\xC4\xC4\xC4\xC2\xC4\xC4\xC4\xC4\xBF\n"
        "\xB3 Name \xB3 Nr \xB3\n"
        "\xC3\xC4\xC4\xC4\xC4\xC4\xC4\xC5\xC4\xC4\xC4\xC4\xB4\n"
        "\xB3 Bob  \xB3 12 \xB3\n"
        "\xC0\xC4\xC4\xC4\xC4\xC4\xC4\xC1\xC4\xC4\xC4\xC4\xD9\n";
    const std::string boxUtf8 =
        "\xE2\x94\x8C\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xAC\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x90\n"
        "\xE2\x94\x82 Name \xE2\x94\x82 Nr \xE2\x94\x82\n"
        "\xE2\x94\x9C\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xBC\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xA4\n"
        "\xE2\x94\x82 Bob  \xE2\x94\x82 12 \xE2\x94\x82\n"
        "\xE2\x94\x94\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xB4\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x98\n";
    CHECK(LoadedText(box437) == boxUtf8);
}

TEST_CASE("cTextFile::LoadFile - typographic quotes and box lines vote for their code page")
{
    // Windows-1252 quotes: “ 0x93, ” 0x94, „ 0x84
    CHECK(LoadedText("He said \x93Hello\x94 to me\n") == "He said \xE2\x80\x9CHello\xE2\x80\x9D to me\n");
    CHECK(LoadedText("\x84Hallo\x93\n") == "\xE2\x80\x9EHallo\xE2\x80\x9C\n");

    // ═ is 0xCD in CP437 and CP850
    const std::string menu = "Menu\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\n";
    CHECK(LoadedText("Menu\xCD\xCD\xCD\xCD\xCD\xCD\xCD\n") == menu);                // CP437
    CHECK(LoadedText("Menu\xCD\xCD\xCD\xCD\xCD\xCD\xCD\n") == menu);                // CP850

    const std::string door = "Er will die T\xC3\xBCr \xC3\xB6" "ffnen, sch\xC3\xB6n.\n";
    CHECK(LoadedText("Er will die T\x81r \x94" "ffnen, sch\x94n.\n") == door);     // CP437
    CHECK(LoadedText("Er will die T\xFCr \xF6" "ffnen, sch\xF6n.\n") == door);     // Windows-1252
}
