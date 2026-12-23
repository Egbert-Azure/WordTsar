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

#include <filesystem>
#include <string>
#include <vector>

#include "src/core/include/config.h"
#include "src/core/document/document.h"
#include "src/gui/editor/editorctrl.h"
#include "src/files/docxfile.h"
#include "src/files/rtffile.h"
#include "src/files/wordstar/wordstarfile.h"
#include <QApplication>
#include "zip.h"

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// cEditorCtrl is a QWidget subclass, so constructing one requires a live
/// QApplication (see test-docxwriter.cpp for the same pattern).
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
/// Helper: hand-build a minimal loadable .docx with a caller-supplied
/// word/document.xml body and optional word/numbering.xml, bypassing
/// cDOCXFile's own writer entirely -- it has no concept of tables or
/// numbering to write, so the only way to exercise the *reader* side of
/// either is to construct the raw XML directly, the same way a real Word
/// document would contain it.
///
/////////////////////////////////////////////////////////////////////////////
static void BuildTestDocx(const std::string &path, const std::string &bodyXml, const std::string &numberingXml = "",
                          const std::string &footnotesXml = "", const std::string &styleXml = "")
{
    zip_t *zip = zip_open(path.c_str(), ZIP_DEFAULT_COMPRESSION_LEVEL, 'w') ;
    REQUIRE(zip != nullptr) ;

    auto writeEntry = [zip](const char *name, const std::string &content) -> bool
    {
        if (zip_entry_open(zip, name) != 0)
        {
            return false ;
        }
        bool ok = zip_entry_write(zip, content.data(), content.size()) == 0 ;
        zip_entry_close(zip) ;
        return ok ;
    } ;

    std::string stylesXml =
        "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">" + styleXml + "</w:styles>" ;

    std::string documentXml =
        "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
        "<w:body>" + bodyXml + "</w:body></w:document>" ;

    REQUIRE(writeEntry("word/styles.xml", stylesXml)) ;
    REQUIRE(writeEntry("word/document.xml", documentXml)) ;

    if (!numberingXml.empty())
    {
        std::string wrapped =
            "<w:numbering xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
            + numberingXml + "</w:numbering>" ;
        REQUIRE(writeEntry("word/numbering.xml", wrapped)) ;
    }

    if (!footnotesXml.empty())
    {
        std::string wrapped =
            "<w:footnotes xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
            + footnotesXml + "</w:footnotes>" ;
        REQUIRE(writeEntry("word/footnotes.xml", wrapped)) ;
    }

    zip_close(zip) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// Helper: load path into a fresh editor's document and return every
/// paragraph's text for inspection.
///
/////////////////////////////////////////////////////////////////////////////
static std::vector<std::string> LoadDOCXParagraphs(const std::string &path)
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;

    cDOCXFile reader(&editor) ;
    reader.LoadFile(path) ;

    std::vector<std::string> paragraphs ;
    cDocument *doc = editor.GetDocument() ;
    for (ssize_t i = 0 ; i < doc->GetNumberofParagraphs() ; i++)
    {
        paragraphs.push_back(doc->GetParagraphText(i)) ;
    }
    return paragraphs ;
}


TEST_CASE("DOCX reader - table imports as tab-separated rows, not a placeholder")
{
    std::string body =
        "<w:tbl>"
        "<w:tr><w:tc><w:p><w:r><w:t>Name</w:t></w:r></w:p></w:tc>"
               "<w:tc><w:p><w:r><w:t>Age</w:t></w:r></w:p></w:tc></w:tr>"
        "<w:tr><w:tc><w:p><w:r><w:t>Alice</w:t></w:r></w:p></w:tc>"
               "<w:tc><w:p><w:r><w:t>30</w:t></w:r></w:p></w:tc></w:tr>"
        "</w:tbl>" ;

    std::string path = "/tmp/wordtsar_docxtest_table.docx" ;
    BuildTestDocx(path, body) ;
    std::vector<std::string> paragraphs = LoadDOCXParagraphs(path) ;

    std::string all ;
    for (auto &p : paragraphs)
    {
        all += p ;
    }

    // No more placeholder marker.
    CHECK(all.find("<<< TABLE >>>") == std::string::npos) ;

    // Real cell text made it in.
    CHECK(all.find("Name") != std::string::npos) ;
    CHECK(all.find("Age") != std::string::npos) ;
    CHECK(all.find("Alice") != std::string::npos) ;
    CHECK(all.find("30") != std::string::npos) ;

    // Cells within a row are tab-separated (a real inserted tab stop, stored
    // as MARKER_CHAR with tab metadata alongside it -- not a literal '\t').
    bool sawTabBetweenCells = false ;
    for (auto &p : paragraphs)
    {
        size_t namePos = p.find("Name") ;
        size_t agePos = p.find("Age") ;
        if (namePos != std::string::npos && agePos != std::string::npos && agePos > namePos)
        {
            for (size_t i = namePos ; i < agePos ; i++)
            {
                if (static_cast<unsigned char>(p[i]) == static_cast<unsigned char>(MARKER_CHAR))
                {
                    sawTabBetweenCells = true ;
                }
            }
        }
    }
    CHECK(sawTabBetweenCells) ;

    // A real .tb dot command was emitted to align the columns.
    bool sawTabStopCommand = false ;
    for (auto &p : paragraphs)
    {
        if (p.rfind(".tb", 0) == 0 || p.rfind(".TB", 0) == 0)
        {
            sawTabStopCommand = true ;
        }
    }
    CHECK(sawTabStopCommand) ;
}


TEST_CASE("DOCX reader - table columns keep the source w:tblGrid proportions, not equal width")
{
    // 1440 twips = 1 inch. A 1in / 3in / 2in split (6in total, same nominal
    // total the old equal-width fallback used) makes an equal-width guess
    // (2.00i / 4.00i / 6.00i) easy to tell apart from the real proportions
    // (1.00i / 4.00i / 6.00i).
    std::string body =
        "<w:tbl>"
        "<w:tblGrid><w:gridCol w:w=\"1440\"/><w:gridCol w:w=\"4320\"/><w:gridCol w:w=\"2880\"/></w:tblGrid>"
        "<w:tr><w:tc><w:p><w:r><w:t>Ort</w:t></w:r></w:p></w:tc>"
               "<w:tc><w:p><w:r><w:t>Taetigkeit</w:t></w:r></w:p></w:tc>"
               "<w:tc><w:p><w:r><w:t>Datum</w:t></w:r></w:p></w:tc></w:tr>"
        "</w:tbl>" ;

    std::string path = "/tmp/wordtsar_docxtest_tablegrid.docx" ;
    BuildTestDocx(path, body) ;
    std::vector<std::string> paragraphs = LoadDOCXParagraphs(path) ;

    std::string tabcmd ;
    for(auto &p : paragraphs)
    {
        if(p.rfind(".tb", 0) == 0 || p.rfind(".TB", 0) == 0)
        {
            tabcmd = p ;
        }
    }

    REQUIRE(!tabcmd.empty()) ;
    CHECK(tabcmd.find("1.00i") != std::string::npos) ;   // end of column 1 (1in)
    CHECK(tabcmd.find("4.00i") != std::string::npos) ;   // end of column 2 (1in + 3in)
    CHECK(tabcmd.find("6.00i") != std::string::npos) ;   // end of column 3 (1in + 3in + 2in)
    CHECK(tabcmd.find("2.00i") == std::string::npos) ;   // would only appear for an equal-width guess
}


TEST_CASE("DOCX reader - a merged cell (w:gridSpan) keeps later cells on their own column")
{
    std::string body =
        "<w:tbl>"
        "<w:tblGrid><w:gridCol w:w=\"1440\"/><w:gridCol w:w=\"1440\"/><w:gridCol w:w=\"1440\"/></w:tblGrid>"
        "<w:tr><w:tc><w:p><w:r><w:t>A</w:t></w:r></w:p></w:tc>"
               "<w:tc><w:p><w:r><w:t>B</w:t></w:r></w:p></w:tc>"
               "<w:tc><w:p><w:r><w:t>C</w:t></w:r></w:p></w:tc></w:tr>"
        "<w:tr><w:tc><w:tcPr><w:gridSpan w:val=\"2\"/></w:tcPr><w:p><w:r><w:t>Merged</w:t></w:r></w:p></w:tc>"
               "<w:tc><w:p><w:r><w:t>Solo</w:t></w:r></w:p></w:tc></w:tr>"
        "</w:tbl>" ;

    std::string path = "/tmp/wordtsar_docxtest_gridspan.docx" ;
    BuildTestDocx(path, body) ;
    std::vector<std::string> paragraphs = LoadDOCXParagraphs(path) ;

    std::string all ;
    for(auto &p : paragraphs)
    {
        all += p ;
    }
    CHECK(all.find("Merged") != std::string::npos) ;
    CHECK(all.find("Solo") != std::string::npos) ;

    // The merged cell spans 2 grid columns, so "Solo" must be reached by
    // TWO tab stops after "Merged", not one -- otherwise it lands under
    // column 2 instead of column 3, out of alignment with the row above.
    int tabsBetween = 0 ;
    for(auto &p : paragraphs)
    {
        size_t mergedPos = p.find("Merged") ;
        size_t soloPos = p.find("Solo") ;
        if(mergedPos != std::string::npos && soloPos != std::string::npos && soloPos > mergedPos)
        {
            for(size_t i = mergedPos ; i < soloPos ; i++)
            {
                if(static_cast<unsigned char>(p[i]) == static_cast<unsigned char>(MARKER_CHAR))
                {
                    tabsBetween++ ;
                }
            }
        }
    }
    CHECK(tabsBetween == 2) ;
}


TEST_CASE("DOCX reader - numbered and bulleted lists get real marker text")
{
    std::string body =
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"1\"/></w:numPr></w:pPr>"
        "<w:r><w:t>First</w:t></w:r></w:p>"
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"1\"/></w:numPr></w:pPr>"
        "<w:r><w:t>Second</w:t></w:r></w:p>"
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"2\"/></w:numPr></w:pPr>"
        "<w:r><w:t>Bullet item</w:t></w:r></w:p>" ;

    std::string numbering =
        "<w:abstractNum w:abstractNumId=\"10\">"
        "<w:lvl w:ilvl=\"0\"><w:start w:val=\"1\"/><w:numFmt w:val=\"decimal\"/><w:lvlText w:val=\"%1.\"/></w:lvl>"
        "</w:abstractNum>"
        "<w:abstractNum w:abstractNumId=\"20\">"
        "<w:lvl w:ilvl=\"0\"><w:numFmt w:val=\"bullet\"/><w:lvlText w:val=\"\"/></w:lvl>"
        "</w:abstractNum>"
        "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"10\"/></w:num>"
        "<w:num w:numId=\"2\"><w:abstractNumId w:val=\"20\"/></w:num>" ;

    std::string path = "/tmp/wordtsar_docxtest_numbering.docx" ;
    BuildTestDocx(path, body, numbering) ;
    std::vector<std::string> paragraphs = LoadDOCXParagraphs(path) ;

    REQUIRE(paragraphs.size() >= 3) ;

    // Real, correctly-incrementing decimal markers -- not stuck at "1." twice.
    bool sawFirst = false ;
    bool sawSecond = false ;
    bool sawBullet = false ;
    for (auto &p : paragraphs)
    {
        if (p.find("1.") != std::string::npos && p.find("First") != std::string::npos)
        {
            sawFirst = true ;
        }
        if (p.find("2.") != std::string::npos && p.find("Second") != std::string::npos)
        {
            sawSecond = true ;
        }
        if (p.find("-") != std::string::npos && p.find("Bullet item") != std::string::npos)
        {
            sawBullet = true ;
        }
    }
    CHECK(sawFirst) ;
    CHECK(sawSecond) ;
    CHECK(sawBullet) ;
}


TEST_CASE("DOCX reader - multi-level numbering substitutes every ancestor placeholder and restarts honoring w:start")
{
    // Level 0 starts at 5; level 1 (a sub-item) starts at 3 and uses a
    // compound lvlText referencing BOTH its own counter (%2) and its
    // parent's (%1) -- real outline/legal numbering shape.
    std::string body =
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"3\"/></w:numPr></w:pPr>"
        "<w:r><w:t>Top A</w:t></w:r></w:p>"
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"1\"/><w:numId w:val=\"3\"/></w:numPr></w:pPr>"
        "<w:r><w:t>Sub A1</w:t></w:r></w:p>"
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"1\"/><w:numId w:val=\"3\"/></w:numPr></w:pPr>"
        "<w:r><w:t>Sub A2</w:t></w:r></w:p>"
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"3\"/></w:numPr></w:pPr>"
        "<w:r><w:t>Top B</w:t></w:r></w:p>"
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"1\"/><w:numId w:val=\"3\"/></w:numPr></w:pPr>"
        "<w:r><w:t>Sub B1</w:t></w:r></w:p>" ;

    std::string numbering =
        "<w:abstractNum w:abstractNumId=\"30\">"
        "<w:lvl w:ilvl=\"0\"><w:start w:val=\"5\"/><w:numFmt w:val=\"decimal\"/><w:lvlText w:val=\"%1.\"/></w:lvl>"
        "<w:lvl w:ilvl=\"1\"><w:start w:val=\"3\"/><w:numFmt w:val=\"lowerLetter\"/><w:lvlText w:val=\"%1.%2)\"/></w:lvl>"
        "</w:abstractNum>"
        "<w:num w:numId=\"3\"><w:abstractNumId w:val=\"30\"/></w:num>" ;

    std::string path = "/tmp/wordtsar_docxtest_multilevel.docx" ;
    BuildTestDocx(path, body, numbering) ;
    std::vector<std::string> paragraphs = LoadDOCXParagraphs(path) ;

    REQUIRE(paragraphs.size() >= 5) ;

    auto hasMarkerAndText = [&](const std::string &marker, const std::string &text) -> bool
    {
        for (auto &p : paragraphs)
        {
            if (p.find(marker) != std::string::npos && p.find(text) != std::string::npos)
            {
                return true ;
            }
        }
        return false ;
    } ;

    // Level 0 starts at its own w:start (5), not 1.
    CHECK(hasMarkerAndText("5.", "Top A")) ;
    // Compound lvlText substitutes BOTH the parent's placeholder (%1 -> 5)
    // and its own (%2 -> c, since level 1 starts at 3 -- the third letter).
    CHECK(hasMarkerAndText("5.c)", "Sub A1")) ;
    CHECK(hasMarkerAndText("5.d)", "Sub A2")) ;
    // Level 0's second use advances to 6...
    CHECK(hasMarkerAndText("6.", "Top B")) ;
    // ...and restarting level 1 honors ITS OWN w:start (3 -> "c") again,
    // rather than resuming from 0 (which would wrongly read "6.a)").
    CHECK(hasMarkerAndText("6.c)", "Sub B1")) ;
}


TEST_CASE("DOCX reader - custom tab stops emit a real .tb dot command")
{
    std::string body =
        "<w:p><w:pPr><w:tabs>"
        "<w:tab w:val=\"center\" w:pos=\"2880\"/>"
        "<w:tab w:val=\"right\" w:pos=\"5760\"/>"
        "</w:tabs></w:pPr>"
        "<w:r><w:t>Tabbed line</w:t></w:r></w:p>" ;

    std::string path = "/tmp/wordtsar_docxtest_tabs.docx" ;
    BuildTestDocx(path, body) ;
    std::vector<std::string> paragraphs = LoadDOCXParagraphs(path) ;

    bool sawTabCommand = false ;
    for (auto &p : paragraphs)
    {
        if ((p.rfind(".tb", 0) == 0 || p.rfind(".TB", 0) == 0) &&
            p.find("^2.00i") != std::string::npos && p.find(">4.00i") != std::string::npos)
        {
            sawTabCommand = true ;
        }
    }
    CHECK(sawTabCommand) ;
}


TEST_CASE("DOCX reader - links, tracked changes, fields and content controls import as accepted text")
{
    std::string body =
        "<w:p>"
        "<w:r><w:t xml:space=\"preserve\">Plain </w:t></w:r>"
        "<w:hyperlink w:anchor=\"top\"><w:r><w:rPr><w:b/></w:rPr><w:t>link</w:t></w:r></w:hyperlink>"
        "<w:ins w:id=\"1\" w:author=\"A\"><w:r><w:t xml:space=\"preserve\"> inserted</w:t></w:r></w:ins>"
        "<w:del w:id=\"2\" w:author=\"A\"><w:r><w:delText xml:space=\"preserve\"> deleted</w:delText></w:r></w:del>"
        "<w:fldSimple w:instr=\" DATE \"><w:r><w:t xml:space=\"preserve\"> field</w:t></w:r></w:fldSimple>"
        "<w:sdt><w:sdtPr/><w:sdtContent><w:r><w:t xml:space=\"preserve\"> control</w:t></w:r></w:sdtContent></w:sdt>"
        "</w:p>"
        "<w:sdt><w:sdtPr/><w:sdtContent><w:p><w:r><w:t>Block</w:t></w:r></w:p></w:sdtContent></w:sdt>" ;

    std::string path = "/tmp/wordtsar_docxtest_wrappers.docx" ;
    BuildTestDocx(path, body) ;

    ensureQApplication() ;
    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    cDOCXFile reader(&editor) ;
    reader.LoadFile(path) ;

    // Visible text with bold toggles shown as <b>; other markers dropped.
    cDocument *doc = editor.GetDocument() ;
    std::string text ;
    for (POSITION_T pos = 0 ; pos < doc->GetTextSize() - 1 ; pos++)
    {
        std::string g = doc->GetCharNoAdvance(pos) ;
        if (g.size() == 1 && static_cast<unsigned char>(g[0]) == MARKER_CHAR)
        {
            if (doc->GetControlChar(pos) == STYLE_BOLD)
            {
                text += "<b>" ;
            }
        }
        else if (g == "\r")
        {
            text += "|" ;
        }
        else
        {
            text += g ;
        }
    }

    CHECK(text == "Plain <b>link<b> inserted field control|Block|") ;
}


TEST_CASE("DOCX reader - a run holding only a space keeps the space")
{
    std::string body =
        "<w:p>"
        "<w:r><w:rPr><w:b/></w:rPr><w:t>bold</w:t></w:r>"
        "<w:r><w:t xml:space=\"preserve\"> </w:t></w:r>"
        "<w:r><w:t>word</w:t></w:r>"
        "</w:p>" ;

    std::string path = "/tmp/wordtsar_docxtest_spacerun.docx" ;
    BuildTestDocx(path, body) ;
    std::vector<std::string> paragraphs = LoadDOCXParagraphs(path) ;
    REQUIRE(!paragraphs.empty()) ;

    std::string text ;
    for (char c : paragraphs[0])
    {
        if (static_cast<unsigned char>(c) != static_cast<unsigned char>(MARKER_CHAR) && c != '\r')
        {
            text += c ;
        }
    }
    CHECK(text == "bold word") ;
}


TEST_CASE("DOCX reader - a table cell keeps all text of a run with a tab or break")
{
    std::string body =
        "<w:tbl>"
        "<w:tr><w:tc><w:p><w:r><w:t>a</w:t></w:r></w:p></w:tc>"
               "<w:tc><w:p><w:r><w:t>b</w:t><w:tab/><w:t>c</w:t><w:br/><w:t>d</w:t></w:r></w:p></w:tc></w:tr>"
        "</w:tbl>" ;

    std::string path = "/tmp/wordtsar_docxtest_cellrun.docx" ;
    BuildTestDocx(path, body) ;
    std::vector<std::string> paragraphs = LoadDOCXParagraphs(path) ;

    // The row: "a", one tab stop, then the whole second cell on the same line.
    std::string row ;
    for (auto &p : paragraphs)
    {
        if (p.rfind("a", 0) == 0)
        {
            row = p ;
        }
    }
    std::string expected = std::string("a") + static_cast<char>(MARKER_CHAR) + "b c d" ;
    CHECK(row.substr(0, row.find_last_not_of("\r\n") + 1) == expected) ;
}


TEST_CASE("DOCX reader - footnotes and endnotes come back as notes at their places")
{
    ensureQApplication() ;
    cEditorCtrl source ;
    cDocument *doc = source.GetDocument() ;
    doc->Clear() ;

    auto addNote = [doc](eNoteKind kind, const char *text)
    {
        cDocument content ;
        REQUIRE(cWordstarFile::DecodeNote(cWordstarFile::NewNote(kind), content)) ;
        content.SetPosition(2) ;
        content.Insert(text) ;
        doc->InsertNote(kind, content) ;
    } ;
    doc->Insert("First") ;
    addNote(NOTE_KIND_FOOTNOTE, "Alpha note") ;
    doc->Insert(" middle") ;
    addNote(NOTE_KIND_ENDNOTE, "Gamma note") ;
    doc->Insert(" then") ;
    addNote(NOTE_KIND_FOOTNOTE, "Beta note") ;
    doc->Insert(" end\r") ;

    std::string path = "/tmp/wordtsar_docxtest_notes.docx" ;
    cDOCXFile writer(&source) ;
    REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;

    // kind and text of each note without number sequence, tab and paragraph end, and the body with [note] for each
    auto load = [](const std::string &file, std::string &notes, std::string &body)
    {
        cEditorCtrl target ;
        target.GetDocument()->Clear() ;
        cDOCXFile reader(&target) ;
        REQUIRE(reader.LoadFile(file)) ;

        cDocument *loaded = target.GetDocument() ;
        for (POSITION_T pos = 0 ; pos < loaded->GetTextSize() ; pos++)
        {
            sNote note ;
            if (loaded->GetNote(pos, note) &&
                (note.kind == NOTE_KIND_FOOTNOTE || note.kind == NOTE_KIND_ENDNOTE))
            {
                cDocument content ;
                REQUIRE(cWordstarFile::DecodeNote(note, content)) ;
                std::string text ;
                for (PARAGRAPH_T para = 0 ; para < content.GetNumberofParagraphs() ; para++)
                {
                    for (char c : content.GetParagraphText(para))
                    {
                        if (c != static_cast<char>(MARKER_CHAR) && c != '\t' && c != '\r' && c != '\n')
                        {
                            text += c ;
                        }
                    }
                }
                notes += std::string(note.kind == NOTE_KIND_ENDNOTE ? "E:" : "F:") + text + "|" ;
                body += "[note]" ;
            }
            else
            {
                POSITION_T at = pos ;
                std::string grapheme = loaded->GetChar(at) ;
                if (grapheme != std::string(1, static_cast<char>(MARKER_CHAR)))
                {
                    body += grapheme ;
                }
            }
        }
    } ;
    std::string notes ;
    std::string body ;
    load(path, notes, body) ;
    CHECK(notes == "F:Alpha note|E:Gamma note|F:Beta note|") ;
    CHECK(body.find("First[note] middle[note] then[note] end") != std::string::npos) ;

    // a custom mark in the reference run and at the start of the note is left out; a table cell keeps its note
    std::string marked = "/tmp/wordtsar_docxtest_notemark.docx" ;
    BuildTestDocx(marked,
                  "<w:p><w:r><w:t>Star</w:t></w:r>"
                  "<w:r><w:footnoteReference w:customMarkFollows=\"1\" w:id=\"1\"/><w:t>*</w:t></w:r>"
                  "<w:r><w:t xml:space=\"preserve\"> after</w:t></w:r></w:p>"
                  "<w:tbl><w:tr><w:tc><w:p><w:r><w:t>Cell</w:t></w:r>"
                  "<w:r><w:footnoteReference w:id=\"2\"/></w:r></w:p></w:tc></w:tr></w:tbl>",
                  "",
                  "<w:footnote w:id=\"1\"><w:p><w:r><w:t>*</w:t></w:r>"
                  "<w:r><w:t xml:space=\"preserve\"> Star note</w:t></w:r></w:p></w:footnote>"
                  "<w:footnote w:id=\"2\"><w:p><w:r><w:footnoteRef/></w:r>"
                  "<w:r><w:t xml:space=\"preserve\"> Cell note</w:t></w:r></w:p></w:footnote>") ;
    notes.clear() ;
    body.clear() ;
    load(marked, notes, body) ;
    CHECK(notes == "F:Star note|F:Cell note|") ;
    CHECK(body.find("Star[note] after") != std::string::npos) ;
    CHECK(body.find("Cell[note]") != std::string::npos) ;
}


TEST_CASE("DOCX reader - a huge list start number stays short")
{
    auto path = std::filesystem::temp_directory_path() / "wordtsar_docxtest_liststart.docx" ;
    std::string numbering =
        "<w:abstractNum w:abstractNumId=\"0\">"
        "<w:lvl w:ilvl=\"0\"><w:start w:val=\"30000\"/><w:numFmt w:val=\"lowerLetter\"/><w:lvlText w:val=\"%1.\"/></w:lvl>"
        "</w:abstractNum>"
        "<w:abstractNum w:abstractNumId=\"1\">"
        "<w:lvl w:ilvl=\"0\"><w:start w:val=\"2000000000\"/><w:numFmt w:val=\"decimal\"/><w:lvlText w:val=\"%1.\"/></w:lvl>"
        "</w:abstractNum>"
        "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>"
        "<w:num w:numId=\"2\"><w:abstractNumId w:val=\"1\"/></w:num>" ;
    std::string body =
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"1\"/></w:numPr></w:pPr><w:r><w:t>One</w:t></w:r></w:p>"
        "<w:p><w:pPr><w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"2\"/></w:numPr></w:pPr><w:r><w:t>Two</w:t></w:r></w:p>" ;
    BuildTestDocx(path.string(), body, numbering) ;

    std::string text ;
    for (const std::string &paragraph : LoadDOCXParagraphs(path.string()))
    {
        text += paragraph ;
    }
    std::filesystem::remove(path) ;

    CHECK(text.find("30000.  One") != std::string::npos) ;
    CHECK(text.find("32767.  Two") != std::string::npos) ;
}


TEST_CASE("DOCX reader - a note referenced more than once is imported once")
{
    ensureQApplication() ;
    auto path = std::filesystem::temp_directory_path() / "wordtsar_docxtest_noterefs.docx" ;
    std::string reference = "<w:r><w:footnoteReference w:id=\"1\"/></w:r>" ;
    BuildTestDocx(path.string(),
                  "<w:p><w:r><w:t>One</w:t></w:r>" + reference + "<w:r><w:t>two</w:t></w:r>" + reference +
                  "<w:r><w:t>three</w:t></w:r>" + reference + "</w:p>",
                  "",
                  "<w:footnote w:id=\"1\"><w:p><w:r><w:t>Note text</w:t></w:r></w:p></w:footnote>") ;

    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    cDOCXFile reader(&editor) ;
    CHECK(reader.LoadFile(path.string())) ;
    std::filesystem::remove(path) ;

    std::vector<std::pair<POSITION_T, eNoteKind>> notes ;
    doc->GetNotePositions(notes) ;
    CHECK(notes.size() == 1) ;
    CHECK(doc->GetPlainText(0, doc->GetTextSize(), "\n").find("two") != std::string::npos) ;
}


TEST_CASE("DOCX reader - line and page breaks separate the text around them")
{
    auto path = std::filesystem::temp_directory_path() / "wordtsar_docxtest_breaks.docx" ;
    BuildTestDocx(path.string(),
                  "<w:p><w:r><w:t>One</w:t><w:br/><w:t>Two</w:t></w:r></w:p>"
                  "<w:p><w:r><w:t>Three</w:t></w:r><w:r><w:br w:type=\"textWrapping\"/></w:r>"
                  "<w:r><w:t>Four</w:t><w:cr/><w:t>Five</w:t></w:r></w:p>"
                  "<w:p><w:r><w:t>Six</w:t><w:br w:type=\"page\"/><w:t>Seven</w:t></w:r></w:p>") ;

    std::string text ;
    for (const std::string &paragraph : LoadDOCXParagraphs(path.string()))
    {
        for (char c : paragraph)
        {
            if (static_cast<unsigned char>(c) != static_cast<unsigned char>(MARKER_CHAR))
            {
                text += (c == static_cast<char>(HARD_RETURN)) ? '\n' : c ;
            }
        }
    }
    std::filesystem::remove(path) ;

    CHECK(text.find("One\nTwo\nThree\nFour\nFive\nSix\n.pa\nSeven\n") != std::string::npos) ;
}


TEST_CASE("DOCX reader - a huge grid span and a style based on itself or on a missing style still load")
{
    auto path = std::filesystem::temp_directory_path() / "wordtsar_docxtest_badstyles.docx" ;

    // a span is read as 63 columns at most
    BuildTestDocx(path.string(),
                  "<w:tbl><w:tr>"
                  "<w:tc><w:tcPr><w:gridSpan w:val=\"1000\"/></w:tcPr><w:p><w:r><w:t>Left</w:t></w:r></w:p></w:tc>"
                  "<w:tc><w:p><w:r><w:t>Right</w:t></w:r></w:p></w:tc>"
                  "</w:tr></w:tbl>") ;
    std::string row ;
    for (const std::string &paragraph : LoadDOCXParagraphs(path.string()))
    {
        if (paragraph.rfind("Left", 0) == 0)
        {
            row = paragraph ;
        }
    }
    std::string expected = "Left" + std::string(63, static_cast<char>(MARKER_CHAR)) + "Right" ;
    CHECK(row.substr(0, row.find_last_not_of("\r\n") + 1) == expected) ;

    // paragraph and character styles based on themselves, on each other and on a missing style
    BuildTestDocx(path.string(),
                  "<w:p><w:pPr><w:pStyle w:val=\"Self\"/></w:pPr><w:r><w:t>One</w:t></w:r></w:p>"
                  "<w:p><w:pPr><w:pStyle w:val=\"PairA\"/></w:pPr><w:r><w:t>Two</w:t></w:r></w:p>"
                  "<w:p><w:pPr><w:pStyle w:val=\"Orphan\"/></w:pPr><w:r><w:t>Three</w:t></w:r></w:p>"
                  "<w:p><w:r><w:rPr><w:rStyle w:val=\"CharSelf\"/></w:rPr><w:t>Four</w:t></w:r></w:p>"
                  "<w:p><w:r><w:rPr><w:rStyle w:val=\"CharOrphan\"/></w:rPr><w:t>Five</w:t></w:r></w:p>",
                  "", "",
                  "<w:style w:type=\"paragraph\" w:styleId=\"Self\"><w:basedOn w:val=\"Self\"/></w:style>"
                  "<w:style w:type=\"paragraph\" w:styleId=\"PairA\"><w:basedOn w:val=\"PairB\"/></w:style>"
                  "<w:style w:type=\"paragraph\" w:styleId=\"PairB\"><w:basedOn w:val=\"PairA\"/></w:style>"
                  "<w:style w:type=\"paragraph\" w:styleId=\"Orphan\"><w:basedOn w:val=\"Gone\"/></w:style>"
                  "<w:style w:type=\"character\" w:styleId=\"CharSelf\"><w:basedOn w:val=\"CharSelf\"/></w:style>"
                  "<w:style w:type=\"character\" w:styleId=\"CharOrphan\"><w:basedOn w:val=\"Gone\"/></w:style>") ;
    std::string text ;
    for (const std::string &paragraph : LoadDOCXParagraphs(path.string()))
    {
        text += paragraph ;
    }
    std::filesystem::remove(path) ;
    for (const char *word : { "One", "Two", "Three", "Four", "Five" })
    {
        CHECK(text.find(word) != std::string::npos) ;
    }
}


TEST_CASE("DOCX reader - special hyphens and symbols are read")
{
    ensureQApplication() ;
    auto path = std::filesystem::temp_directory_path() / "wordtsar_docxtest_symbols.docx" ;
    BuildTestDocx(path.string(),
                  "<w:p><w:r><w:t>a</w:t><w:noBreakHyphen/><w:t>b</w:t><w:softHyphen/><w:t>c</w:t></w:r></w:p>"
                  "<w:p><w:r><w:sym w:font=\"Symbol\" w:char=\"F061\"/></w:r><w:r><w:t>d</w:t></w:r></w:p>"
                  "<w:p><w:r><w:t>e</w:t><w:sym w:font=\"Wingdings\" w:char=\"F0FC\"/><w:t>f</w:t></w:r></w:p>"
                  "<w:tbl><w:tr><w:tc><w:p><w:r><w:t>g</w:t><w:noBreakHyphen/><w:sym w:font=\"Symbol\" w:char=\"F0B7\"/>"
                  "<w:t>h</w:t></w:r></w:p></w:tc></w:tr></w:tbl>") ;

    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    cDOCXFile reader(&editor) ;
    REQUIRE(reader.LoadFile(path.string())) ;
    std::filesystem::remove(path) ;

    // the text, with a font change as [name]
    std::string text ;
    for (POSITION_T pos = 0 ; pos < doc->GetTextSize() ; pos++)
    {
        sInternalFonts font ;
        if (doc->GetControlChar(pos) == STYLE_FONT1)
        {
            REQUIRE(doc->GetFont(pos, font)) ;
            text += "[" + font.name + "]" ;
        }
        else
        {
            text += doc->GetCharNoAdvance(pos) ;
        }
    }
    INFO(text) ;
    CHECK(text.find("a\xE2\x80\x91" "b\xC2\xAD" "c\r") != std::string::npos) ;
    CHECK(text.find("\xCE\xB1" "d\r") != std::string::npos) ;
    CHECK(text.find("g\xE2\x80\x91\xE2\x80\xA2h\r") != std::string::npos) ;

    // a Wingdings character has no Unicode equivalent: it keeps its code and its font
    std::string symbol = "e[Wingdings]\xEF\x83\xBC[" ;
    size_t found = text.find(symbol) ;
    REQUIRE(found != std::string::npos) ;
    size_t end = text.find("]", found + symbol.size()) ;
    REQUIRE(end != std::string::npos) ;
    CHECK(text.substr(found + symbol.size(), end - found - symbol.size()) != "Wingdings") ;
    CHECK(text.substr(end + 1, 2) == "f\r") ;
}


TEST_CASE("DOCX reader - a line that starts with a dot after a line break is text")
{
    ensureQApplication() ;
    auto path = std::filesystem::temp_directory_path() / "wordtsar_docxtest_dotline.docx" ;
    BuildTestDocx(path.string(), "<w:p><w:r><w:t>One</w:t><w:br/><w:t>.5 percent</w:t><w:br/></w:r>"
                                 "<w:r><w:t>.pa stays</w:t></w:r></w:p>") ;
    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    cDOCXFile reader(&editor) ;
    REQUIRE(reader.LoadFile(path.string())) ;
    std::filesystem::remove(path) ;

    // also after a save as a WordStar file
    auto wspath = std::filesystem::temp_directory_path() / "wordtsar_docxtest_dotline.ws" ;
    cWordstarFile writer(&editor) ;
    REQUIRE(writer.SaveFile(wspath.string(), editor.GetDocument()->GetTextSize())) ;
    cEditorCtrl target ;
    target.GetDocument()->Clear() ;
    cWordstarFile wsreader(&target) ;
    REQUIRE(wsreader.LoadFile(wspath.string())) ;
    std::filesystem::remove(wspath) ;

    for (cEditorCtrl *pane : { &editor, &target })
    {
        std::string text ;
        cDocument *doc = pane->GetDocument() ;
        for (PARAGRAPH_T para = 0 ; para < doc->GetNumberofParagraphs() ; para++)
        {
            std::string paragraph = doc->GetParagraphText(para) ;
            if (paragraph.empty() || paragraph[0] == '.')
            {
                continue ;
            }
            for (char c : paragraph)
            {
                if (static_cast<unsigned char>(c) != static_cast<unsigned char>(MARKER_CHAR))
                {
                    text += (c == static_cast<char>(HARD_RETURN)) ? '\n' : c ;
                }
            }
        }
        CHECK(text.find("One\n.5 percent\n.pa stays") != std::string::npos) ;
    }
}


TEST_CASE("DOCX and RTF readers - very deep nesting loads")
{
    ensureQApplication() ;
    const size_t depth = 200000 ;
    auto repeat = [](const std::string &text, size_t count)
    {
        std::string out ;
        for (size_t i = 0 ; i < count ; i++)
        {
            out += text ;
        }
        return out ;
    } ;

    auto path = std::filesystem::temp_directory_path() / "wordtsar_docxtest_nested.docx" ;
    BuildTestDocx(path.string(), repeat("<w:customXml>", depth) + "<w:p>" + repeat("<w:ins>", depth) +
                                 "<w:r><w:t>deep</w:t></w:r>" + repeat("</w:ins>", depth) +
                                 "<w:r><w:t> after</w:t></w:r></w:p>" + repeat("</w:customXml>", depth) +
                                 "<w:p><w:r><w:t>last</w:t></w:r></w:p>") ;
    std::string docx ;
    for (const std::string &paragraph : LoadDOCXParagraphs(path.string()))
    {
        docx += paragraph ;
    }
    std::filesystem::remove(path) ;
    CHECK(docx.find("deep after\r") != std::string::npos) ;
    CHECK(docx.find("last\r") != std::string::npos) ;

    // RTF groups past the limit are left out and reported
    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    cRTFFile reader(&editor) ;
    REQUIRE(reader.LoadRTFString("{\\rtf1 before" + repeat("{x\\}", depth) + repeat("}", depth) + " after\\par}")) ;
    std::string rtf = editor.GetDocument()->GetPlainText(0, editor.GetDocument()->GetTextSize(), "\n") ;
    CHECK(rtf.find("before") != std::string::npos) ;
    CHECK(rtf.find(" after") != std::string::npos) ;
    CHECK(reader.GetImportLosses() == std::vector<std::string>{ "Groups nested too deeply, with their text (1)" }) ;
}
