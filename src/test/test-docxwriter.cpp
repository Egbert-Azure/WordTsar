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

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <new>
#include <string>
#include <vector>

#include "src/core/include/config.h"
#include "src/core/document/document.h"
#include "src/gui/editor/editorctrl.h"
#include "src/files/docxfile.h"
#include "src/files/rtffile.h"
#include "src/files/rtf/write/rtfwriter.h"
#include "src/core/layout/layoutbase.h"
#include "src/files/wordstar/wordstarfile.h"
#include <QApplication>
#include "zip.h"

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// cEditorCtrl is a QWidget subclass, so constructing one requires a live
/// QApplication (see test-baseeditor.cpp for the same pattern).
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
/// Helper: pull one part (e.g. word/document.xml) back out of a saved .docx
/// as a raw string, empty if the part is missing, for checks that need to
/// see the actual markup (e.g. w:jc) rather than what LoadFile()
/// reconstructs into paragraph text.
///
/////////////////////////////////////////////////////////////////////////////
static std::string ExtractPart(const std::string &path, const char *part)
{
    zip_t *zip = zip_open(path.c_str(), ZIP_DEFAULT_COMPRESSION_LEVEL, 'r') ;
    REQUIRE(zip != nullptr) ;

    void *docbuf = nullptr ;
    size_t bufsize = 0 ;
    if (zip_entry_open(zip, part) != 0)
    {
        zip_close(zip) ;
        return "" ;
    }
    ssize_t bytesRead = zip_entry_read(zip, &docbuf, &bufsize) ;
    zip_entry_close(zip) ;
    zip_close(zip) ;

    REQUIRE(bytesRead >= 0) ;
    REQUIRE(docbuf != nullptr) ;

    std::string xml(static_cast<char *>(docbuf), bufsize) ;
    free(docbuf) ;
    return xml ;
}


static std::string ExtractDocumentXml(const std::string &path)
{
    std::string xml = ExtractPart(path, "word/document.xml") ;
    REQUIRE(!xml.empty()) ;
    return xml ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// Helper: save sourceEditor's document as a .docx at path, then load that
/// file back into a fresh editor's document and return its paragraph texts
/// for inspection. This exercises cDOCXFile::SaveFile() and LoadFile()
/// against each other -- the most meaningful check available without a
/// real Word/Pages install to cross-validate against.
///
/////////////////////////////////////////////////////////////////////////////
static std::vector<std::string> RoundTripDOCX(cEditorCtrl &sourceEditor, const std::string &path)
{
    cDOCXFile writer(&sourceEditor) ;
    bool saved = writer.SaveFile(path, sourceEditor.GetDocument()->GetTextSize()) ;
    REQUIRE(saved) ;

    cEditorCtrl targetEditor ;
    targetEditor.GetDocument()->Clear() ;
    cDOCXFile reader(&targetEditor) ;
    reader.LoadFile(path) ;

    std::vector<std::string> paragraphs ;
    cDocument *doc = targetEditor.GetDocument() ;
    for (ssize_t i = 0 ; i < doc->GetNumberofParagraphs() ; i++)
    {
        paragraphs.push_back(doc->GetParagraphText(i)) ;
    }
    return paragraphs ;
}


TEST_CASE("DOCX writer - plain text round-trips")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    editor.GetDocument()->Insert("Hello, WordTsar.") ;

    std::vector<std::string> paragraphs = RoundTripDOCX(editor, "/tmp/wordtsar_docxtest_plain.docx") ;

    bool found = false ;
    for (auto &p : paragraphs)
    {
        if (p.find("Hello, WordTsar.") != std::string::npos)
        {
            found = true ;
        }
    }
    CHECK(found) ;
}


TEST_CASE("DOCX writer - bold text round-trips with MARKER_CHAR toggles")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    editor.GetDocument()->BeginBold() ;
    editor.GetDocument()->Insert("Bold text") ;
    editor.GetDocument()->BeginBold() ;
    editor.GetDocument()->Insert(" and plain text") ;

    std::vector<std::string> paragraphs = RoundTripDOCX(editor, "/tmp/wordtsar_docxtest_bold.docx") ;

    REQUIRE(paragraphs.size() >= 1) ;

    bool sawText = false ;
    bool sawMarker = false ;
    for (auto &p : paragraphs)
    {
        if (p.find("Bold text") != std::string::npos)
        {
            sawText = true ;
        }
        for (unsigned char c : p)
        {
            if (c == static_cast<unsigned char>(MARKER_CHAR))
            {
                sawMarker = true ;
            }
        }
    }
    CHECK(sawText) ;
    CHECK(sawMarker) ;
}


TEST_CASE("DOCX writer - centered paragraph round-trips as .oj/.oc dot command")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    editor.GetDocument()->BeginCenter() ;
    editor.GetDocument()->Insert("Centered heading") ;

    std::vector<std::string> paragraphs = RoundTripDOCX(editor, "/tmp/wordtsar_docxtest_center.docx") ;

    bool sawCenterDotCommand = false ;
    for (auto &p : paragraphs)
    {
        if (!p.empty() && p[0] == '.' &&
            (p.rfind(".oc", 0) == 0 || p.rfind(".OC", 0) == 0 ||
             p.rfind(".oj", 0) == 0 || p.rfind(".OJ", 0) == 0))
        {
            sawCenterDotCommand = true ;
        }
    }
    CHECK(sawCenterDotCommand) ;
}


TEST_CASE("DOCX writer - .. comment line is not exported")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    editor.GetDocument()->Insert(".. This is a comment\r") ;
    editor.GetDocument()->Insert("Visible paragraph") ;

    std::string path = "/tmp/wordtsar_docxtest_comment.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, editor.GetDocument()->GetTextSize())) ;

    std::string xml = ExtractDocumentXml(path) ;
    CHECK(xml.find("This is a comment") == std::string::npos) ;
    CHECK(xml.find("Visible paragraph") != std::string::npos) ;
}


TEST_CASE("DOCX writer - italics and a footnote after a non-ASCII character land on the right text")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;

    doc->Insert("Rule \xC2\xA7 says ") ;
    doc->BeginItalics() ;
    doc->Insert("quoted") ;
    doc->BeginItalics() ;
    doc->Insert(" after") ;
    cDocument content ;
    REQUIRE(cWordstarFile::DecodeNote(cWordstarFile::NewNote(NOTE_KIND_FOOTNOTE), content)) ;
    content.SetPosition(2) ;
    content.Insert("Note text") ;
    doc->InsertNote(NOTE_KIND_FOOTNOTE, content) ;
    doc->Insert(" tail\rPlain ") ;
    doc->BeginItalics() ;
    doc->Insert("italic") ;
    doc->BeginItalics() ;
    doc->Insert(" word\r") ;

    std::string path = "/tmp/wordtsar_docxtest_utf8pos.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;
    std::string xml = ExtractDocumentXml(path) ;

    pugi::xml_document parsed ;
    REQUIRE(parsed.load_string(xml.c_str())) ;
    std::string italic ;
    std::string upright ;
    int references = 0 ;
    for (pugi::xpath_node node : parsed.select_nodes("//w:r"))
    {
        pugi::xml_node run = node.node() ;
        if (run.child("w:footnoteReference"))
        {
            references++ ;
        }
        std::string text = run.child("w:t").text().get() ;
        if (run.child("w:rPr").child("w:i"))
        {
            italic += text ;
        }
        else
        {
            upright += text ;
        }
    }
    CHECK(italic == "quoteditalic") ;
    CHECK(upright.find("after") != std::string::npos) ;
    CHECK(upright.find("word") != std::string::npos) ;
    CHECK(references == 1) ;
}


TEST_CASE("DOCX writer - zip container has no ZIP64 records")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    editor.GetDocument()->Insert("Plain text\r") ;

    std::string path = "/tmp/wordtsar_docxtest_zip64.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, editor.GetDocument()->GetTextSize())) ;

    std::ifstream in(path, std::ios::binary) ;
    REQUIRE(in) ;
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) ;
    CHECK(bytes.find(std::string("PK\x06\x06", 4)) == std::string::npos) ;
    CHECK(bytes.find(std::string("PK\x06\x07", 4)) == std::string::npos) ;
}


TEST_CASE("DOCX writer - paragraph and run properties follow schema order")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    doc->Insert(".lm 10\r.ls 2\r") ;
    sInternalFonts font ;
    font.fontname = "Courier" ;
    font.size = 12.0 ;
    font.haveWSFont = false ;
    font.name = "Courier" ;
    doc->InsertFont(font) ;
    doc->BeginBold() ;
    doc->Insert("Bold indented") ;
    doc->BeginBold() ;
    doc->Insert("\r") ;

    std::string path = "/tmp/wordtsar_docxtest_order.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;
    std::string xml = ExtractDocumentXml(path) ;

    pugi::xml_document parsed ;
    REQUIRE(parsed.load_string(xml.c_str())) ;
    pugi::xml_node run = parsed.select_node("//w:r[w:rPr/w:b]").node() ;
    REQUIRE(run) ;
    pugi::xml_node pPr = run.parent().child("w:pPr") ;
    REQUIRE(pPr) ;

    std::string pOrder ;
    for (pugi::xml_node child : pPr.children())
    {
        pOrder += std::string(child.name()) + " " ;
    }
    std::string rOrder ;
    for (pugi::xml_node child : run.child("w:rPr").children())
    {
        rOrder += std::string(child.name()) + " " ;
    }
    CHECK(pOrder == "w:spacing w:ind w:jc ") ;
    CHECK(rOrder == "w:rFonts w:b w:sz ") ;
}


TEST_CASE("DOCX writer - ^OC line is a centred paragraph without a tab")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    sWSTab tab ;
    tab.type = TAB_CENTER ;
    doc->InsertTab(tab) ;
    doc->Insert("Centred line\r") ;

    std::string path = "/tmp/wordtsar_docxtest_centretab.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;
    std::string xml = ExtractDocumentXml(path) ;

    pugi::xml_document parsed ;
    REQUIRE(parsed.load_string(xml.c_str())) ;
    pugi::xml_node para = parsed.select_node("//w:p[w:r/w:t='Centred line']").node() ;
    REQUIRE(para) ;
    CHECK(std::string(para.child("w:pPr").child("w:jc").attribute("w:val").value()) == "center") ;
    CHECK(xml.find("w:tab") == std::string::npos) ;
}


TEST_CASE("DOCX writer - .lh sets an exact line height")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    doc->Insert(".lh 16pt\rFixed line\r.lh a\rAutomatic line\r") ;

    std::string path = "/tmp/wordtsar_docxtest_lineheight.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;
    std::string xml = ExtractDocumentXml(path) ;

    pugi::xml_document parsed ;
    REQUIRE(parsed.load_string(xml.c_str())) ;
    pugi::xml_node fixed = parsed.select_node("//w:p[w:r/w:t='Fixed line']").node() ;
    REQUIRE(fixed) ;
    pugi::xml_node spacing = fixed.child("w:pPr").child("w:spacing") ;
    CHECK(std::string(spacing.attribute("w:line").value()) == "320") ;
    CHECK(std::string(spacing.attribute("w:lineRule").value()) == "exact") ;

    pugi::xml_node automatic = parsed.select_node("//w:p[w:r/w:t='Automatic line']").node() ;
    REQUIRE(automatic) ;
    CHECK(std::string(automatic.child("w:pPr").child("w:spacing").attribute("w:lineRule").value()) != "exact") ;
}


TEST_CASE("DOCX writer - .f1 line becomes a footer part with a PAGE field")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    doc->Insert(".f1 ") ;
    sWSTab tab ;
    tab.type = TAB_CENTER ;
    doc->InsertTab(tab) ;
    doc->Insert("Page #\rBody text\r") ;

    std::string path = "/tmp/wordtsar_docxtest_footer.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;

    pugi::xml_document footer ;
    REQUIRE(footer.load_string(ExtractPart(path, "word/footer1.xml").c_str())) ;
    pugi::xml_node para = footer.select_node("//w:p[w:r/w:t='Page ']").node() ;
    REQUIRE(para) ;
    CHECK(std::string(para.child("w:pPr").child("w:jc").attribute("w:val").value()) == "center") ;
    CHECK(std::string(para.child("w:fldSimple").attribute("w:instr").value()).find("PAGE") != std::string::npos) ;

    pugi::xml_document document ;
    REQUIRE(document.load_string(ExtractDocumentXml(path).c_str())) ;
    pugi::xml_node sectPr = document.select_node("//w:body/w:sectPr").node() ;
    REQUIRE(sectPr) ;
    pugi::xml_node reference = sectPr.first_child() ;
    CHECK(std::string(reference.name()) == "w:footerReference") ;
    std::string id = reference.attribute("r:id").value() ;

    pugi::xml_document rels ;
    REQUIRE(rels.load_string(ExtractPart(path, "word/_rels/document.xml.rels").c_str())) ;
    pugi::xml_node relationship = rels.select_node(("//Relationship[@Id='" + id + "']").c_str()).node() ;
    CHECK(std::string(relationship.attribute("Target").value()) == "footer1.xml") ;
    CHECK(ExtractPart(path, "[Content_Types].xml").find("/word/footer1.xml") != std::string::npos) ;
}


TEST_CASE("DOCX writer - a footer change at the top of a page starts a new section")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    doc->Insert(".op\r.f1 Footer text\rPage one\r.pa\r.f1\rPage two\r.pa\rPage three\r") ;

    std::string path = "/tmp/wordtsar_docxtest_sections.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;

    pugi::xml_document document ;
    REQUIRE(document.load_string(ExtractDocumentXml(path).c_str())) ;
    pugi::xml_document rels ;
    REQUIRE(rels.load_string(ExtractPart(path, "word/_rels/document.xml.rels").c_str())) ;

    // footer text of a section, "-" without a footer reference
    auto footerText = [&](pugi::xml_node sectPr)
    {
        pugi::xml_node reference = sectPr.child("w:footerReference") ;
        if (!reference)
        {
            return std::string("-") ;
        }
        std::string id = reference.attribute("r:id").value() ;
        pugi::xml_node relationship = rels.select_node(("//Relationship[@Id='" + id + "']").c_str()).node() ;
        pugi::xml_document footer ;
        std::string part = "word/" + std::string(relationship.attribute("Target").value()) ;
        REQUIRE(footer.load_string(ExtractPart(path, part.c_str()).c_str())) ;
        std::string text ;
        for (pugi::xpath_node t : footer.select_nodes("//w:t"))
        {
            text += t.node().text().get() ;
        }
        return text ;
    } ;

    pugi::xpath_node_set sections = document.select_nodes("//w:sectPr") ;
    REQUIRE(sections.size() == 2) ;
    pugi::xml_node first = sections[0].node() ;
    pugi::xml_node last = sections[1].node() ;
    CHECK(std::string(first.parent().name()) == "w:pPr") ;
    CHECK(std::string(first.child("w:type").attribute("w:val").value()) == "nextPage") ;
    CHECK(footerText(first) == "Footer text") ;
    CHECK(footerText(last) == "") ;

    // the page break before page two is the section break, the one before page three stays
    CHECK(document.select_nodes("//w:br[@w:type='page']").size() == 1) ;
}


TEST_CASE("DOCX writer - the same header on every page stays one section")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    doc->Insert(".h1 Chapter\rPage one\r.pa\r.h1 Chapter\rPage two\r.pa\r.h1 Chapter\rPage three\r") ;

    std::string path = "/tmp/wordtsar_docxtest_sameheader.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;

    pugi::xml_document document ;
    REQUIRE(document.load_string(ExtractDocumentXml(path).c_str())) ;
    CHECK(document.select_nodes("//w:sectPr").size() == 1) ;
    CHECK(ExtractPart(path, "[Content_Types].xml").find("/word/header2.xml") == std::string::npos) ;
}


TEST_CASE("DOCX writer - .tb right and decimal stops become paragraph tab stops")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    doc->Insert(".po 1.5i\r.lm 0.5i\r.pm 1i\r.tb >3i #4.5i\rItem") ;
    sWSTab tab ;
    tab.type = TAB_TAB ;
    doc->InsertTab(tab) ;
    doc->Insert("Name") ;
    doc->InsertTab(tab) ;
    doc->Insert("12.50\r") ;

    std::string path = "/tmp/wordtsar_docxtest_tabstops.docx" ;
    cDOCXFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;

    pugi::xml_document parsed ;
    REQUIRE(parsed.load_string(ExtractDocumentXml(path).c_str())) ;
    pugi::xml_node para = parsed.select_node("//w:p[w:r/w:t='Item']").node() ;
    REQUIRE(para) ;
    CHECK(std::string(parsed.select_node("//w:body/w:sectPr/w:pgMar").node().attribute("w:left").value()) == "2160") ;

    // on a paragraph's first line print puts the stops 3i and 4.5i right of
    // the page offset, the page margin in Word, plus .pm - .lm
    pugi::xml_node tabs = para.child("w:pPr").child("w:tabs") ;
    CHECK(std::string(tabs.find_child_by_attribute("w:tab", "w:pos", "5040").attribute("w:val").value()) == "right") ;
    CHECK(std::string(tabs.find_child_by_attribute("w:tab", "w:pos", "7200").attribute("w:val").value()) == "decimal") ;
}


TEST_CASE("RTF and DOCX - .pw writes the paper width and an import adds no .pw")
{
    ensureQApplication() ;
    std::filesystem::path dir = std::filesystem::temp_directory_path() / "wordtsar_pw_roundtrip" ;
    std::filesystem::create_directories(dir) ;

    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    doc->Insert(".pw 210mm\rText on A4\r") ;
    editor.GetLayout()->LayoutDocument(doc) ;

    for (const char *name : { "pw.rtf", "pw.docx" })
    {
        INFO(std::string(name)) ;
        std::string path = (dir / name).string() ;
        bool rtf = std::string(name).find(".rtf") != std::string::npos ;
        if (rtf)
        {
            cRTFFile writer(&editor) ;
            REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;
            std::ifstream in(path, std::ios::binary) ;
            std::string written((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) ;
            CHECK(written.find("\\paperw11905") != std::string::npos) ;
        }
        else
        {
            cDOCXFile writer(&editor) ;
            REQUIRE(writer.SaveFile(path, doc->GetTextSize())) ;
            CHECK(ExtractDocumentXml(path).find("w:w=\"11905\"") != std::string::npos) ;
        }

        // reading the A4 file back gives no .pw line
        cEditorCtrl target ;
        target.GetDocument()->Clear() ;
        if (rtf)
        {
            cRTFFile reader(&target) ;
            reader.LoadFile(path) ;
        }
        else
        {
            cDOCXFile reader(&target) ;
            reader.LoadFile(path) ;
        }

        int found = 0 ;
        cDocument *loaded = target.GetDocument() ;
        for (ssize_t i = 0 ; i < loaded->GetNumberofParagraphs() ; i++)
        {
            std::string text = loaded->GetParagraphText(i) ;
            if (text.rfind(".pw", 0) == 0 || text.rfind(".PW", 0) == 0)
            {
                found++ ;
            }
        }
        CHECK(found == 0) ;
    }
    std::filesystem::remove_all(dir) ;
}


TEST_CASE("RTF writer - a block over bold text and two paragraphs reads back with the same text and bold")
{
    ensureQApplication() ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    doc->Insert("Plain one ") ;
    doc->BeginBold() ;
    doc->Insert("bold words") ;
    doc->BeginBold() ;
    doc->Insert(" end\rSecond para\r") ;
    editor.GetLayout()->LayoutDocument(doc) ;

    // the block starts inside the bold run and ends inside the second paragraph
    POSITION_T start = 0 ;
    while (doc->GetPlainText(0, start, "\n") != "Plain one bold ")
    {
        start++ ;
    }
    POSITION_T end = start ;
    while (doc->GetPlainText(start, end, "\n") != "words end\nSecond")
    {
        end++ ;
    }

    cRTFFile file(&editor) ;
    std::string rtf = file.BlockRTF(start, end) ;
    REQUIRE(rtf.rfind("{\\rtf", 0) == 0) ;

    cDocument target ;
    target.Clear() ;
    cRTFParser parser(rtf, &target, nullptr) ;

    std::string text ;
    std::string bold ;
    bool inBold = false ;
    for (POSITION_T pos = 0 ; pos < target.GetTextSize() ; pos++)
    {
        // dot commands the reader makes from the page settings
        if (target.GetParagraphText(target.GetParagraphFromPosition(pos)).rfind(".", 0) == 0)
        {
            continue ;
        }
        POSITION_T at = pos ;
        std::string ch = target.GetChar(at) ;
        if (ch.size() == 1 && static_cast<unsigned char>(ch[0]) == MARKER_CHAR)
        {
            if (target.GetControlChar(pos) == STYLE_BOLD)
            {
                inBold = !inBold ;
            }
            continue ;
        }
        std::string out = (ch.size() == 1 && ch[0] == static_cast<char>(HARD_RETURN)) ? "\n" : ch ;
        text += out ;
        if (inBold)
        {
            bold += out ;
        }
    }
    while (!text.empty() && text.back() == '\n')
    {
        text.pop_back() ;
    }

    INFO(rtf) ;
    CHECK(text == "words end\nSecond") ;
    CHECK(bold == "words") ;
}


TEST_CASE("RTF round trip - a saved document reads back with the same paragraphs")
{
    ensureQApplication() ;
    auto path = std::filesystem::temp_directory_path() / "wordtsar_rtf_paragraphs.rtf" ;

    // the text lines, with hard returns as \n and without formatting codes
    auto lines = [](cDocument *doc)
    {
        std::string text ;
        for (PARAGRAPH_T para = 0 ; para < doc->GetNumberofParagraphs() ; para++)
        {
            std::string paragraph = doc->GetParagraphText(para) ;
            if (!paragraph.empty() && paragraph[0] == '.')
            {
                continue ;
            }
            for (char c : paragraph)
            {
                if (static_cast<unsigned char>(c) != MARKER_CHAR)
                {
                    text += (c == static_cast<char>(HARD_RETURN)) ? '\n' : c ;
                }
            }
        }
        return text ;
    } ;

    const std::string expected = "First line.\n\xC3\x84 second\n\nFourth\n" ;
    cEditorCtrl editor ;
    cDocument *doc = editor.GetDocument() ;
    doc->Clear() ;
    doc->Insert(".h1 Header\rFirst line.\r\xC3\x84 second\r\rFourth\r") ;
    editor.GetLayout()->LayoutDocument(doc) ;
    REQUIRE(lines(doc) == expected) ;

    cRTFFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path.string(), doc->GetTextSize())) ;

    cEditorCtrl target ;
    target.GetDocument()->Clear() ;
    cRTFFile reader(&target) ;
    REQUIRE(reader.LoadFile(path.string())) ;
    std::filesystem::remove(path) ;

    CHECK(lines(target.GetDocument()) == expected) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// Helper: saves a document with the given lines as RTF and returns the
/// paragraphs read back, without formatting codes. Hard returns are \n,
/// tabs \t.
///
/////////////////////////////////////////////////////////////////////////////
static std::vector<std::string> RTFRoundTrip(const std::string &text)
{
    ensureQApplication() ;
    auto path = std::filesystem::temp_directory_path() / "wordtsar_rtf_roundtrip.rtf" ;

    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    editor.GetDocument()->Insert(text) ;
    editor.GetLayout()->LayoutDocument(editor.GetDocument()) ;
    cRTFFile writer(&editor) ;
    REQUIRE(writer.SaveFile(path.string(), editor.GetDocument()->GetTextSize())) ;

    cEditorCtrl target ;
    target.GetDocument()->Clear() ;
    cRTFFile reader(&target) ;
    REQUIRE(reader.LoadFile(path.string())) ;
    std::filesystem::remove(path) ;

    std::vector<std::string> paragraphs ;
    cDocument *doc = target.GetDocument() ;
    for (PARAGRAPH_T para = 0 ; para < doc->GetNumberofParagraphs() ; para++)
    {
        POSITION_T start, end ;
        doc->GetParagraphStartandEnd(para, start, end) ;
        paragraphs.push_back(doc->GetPlainText(start, std::min(end + 1, doc->GetTextSize()), "\n")) ;
    }
    return paragraphs ;
}


TEST_CASE("RTF round trip - .he and .fo keep their text")
{
    std::vector<std::string> headers ;
    for (std::string line : RTFRoundTrip(".he Head\r.fo Foot\rBody\r"))
    {
        if (line.rfind(".h", 0) == 0 || line.rfind(".f", 0) == 0)
        {
            line.erase(std::remove(line.begin(), line.end(), '\t'), line.end()) ;     // the alignment tab
            headers.push_back(line) ;
        }
    }
    CHECK(headers == std::vector<std::string>{ ".h1 Head\n", ".f1 Foot\n" }) ;
}


TEST_CASE("RTF round trip - a comment line stays a line of its own")
{
    std::vector<std::string> lines = RTFRoundTrip("one\r.. A {b} \\c \xC3\xA4\rend\r.. last\r") ;
    auto line = std::find(lines.begin(), lines.end(), "one\n") ;
    REQUIRE(lines.end() - line >= 4) ;
    CHECK(*(line + 1) == ".. A {b} \\c \xC3\xA4\n") ;
    CHECK(*(line + 2) == "end\n") ;
    CHECK(*(line + 3) == ".. last\n") ;
}


TEST_CASE("RTF round trip - a tab in a comment line stays")
{
    std::vector<std::string> lines = RTFRoundTrip("one\r..\ta \xC3\xA4\tb\rend\r") ;
    auto line = std::find(lines.begin(), lines.end(), "one\n") ;
    REQUIRE(lines.end() - line >= 3) ;
    CHECK(*(line + 1) == "..\ta \xC3\xA4\tb\n") ;
    CHECK(*(line + 2) == "end\n") ;
}


TEST_CASE("RTF round trip - emoji stay in the text and in a comment")
{
    // one code point, and a family of three joined by U+200D in front of a tab
    const std::string emoji = "\xF0\x9F\x98\x80 x" ;
    const std::string family = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7\tx" ;
    std::vector<std::string> lines = RTFRoundTrip("one\r" + emoji + "\r" + family + "\r.. " + emoji + "\rend\r") ;
    auto line = std::find(lines.begin(), lines.end(), "one\n") ;
    REQUIRE(lines.end() - line >= 5) ;
    CHECK(*(line + 1) == emoji + "\n") ;
    CHECK(*(line + 2) == family + "\n") ;
    CHECK(*(line + 3) == ".. " + emoji + "\n") ;
    CHECK(*(line + 4) == "end\n") ;

    cEditorCtrl editor ;
    editor.GetDocument()->Insert(emoji) ;
    cRTFFile writer(&editor) ;
    std::vector<std::string> losses ;
    writer.CheckSave(losses) ;
    CHECK(losses.empty()) ;
}


TEST_CASE("RTF round trip - header and footer lines keep their numbers and are not repeated")
{
    std::string headers ;
    for (std::string line : RTFRoundTrip(".h1 A\r.h2 B\r.h5 E\r.f3 F\rBody\r.h1 C\rMore\r.h5 \rEnd\r"))
    {
        if (line.rfind(".h", 0) == 0 || line.rfind(".f", 0) == 0)
        {
            line.erase(std::remove(line.begin(), line.end(), '\t'), line.end()) ;     // the alignment tab
            headers += line ;
        }
    }
    // a later change writes every line in force again, and an emptied line stays empty
    CHECK(headers == ".h1 A\n.h2 B\n.h5 E\n.f3 F\n.h1 C\n.h2 B\n.h5 E\n.h1 C\n.h2 B\n.h5 \n") ;
}


TEST_CASE("RTF round trip - a dot line between header or footer lines does not repeat them")
{
    const std::vector<std::pair<std::string, std::string>> documents = {
        { ".h1 A\r.hm 2\r.h2 B\rBody\r", ".h1 A\n.h2 B\n" },
        { ".f1 A \r.mt 1\r.f2 \x02" "B\x02\r.mb 1\r.f1 C\rBody\r", ".f1 A \n.f2 B\n.f1 C\n" },
        { ".h1 A\r.h3 B # x\r.. note\r.h2 C\r.pa\r.h5 D\rBody\r", ".h1 A\n.h3 B # x\n.h2 C\n.h5 D\n" } } ;
    for (const auto& [document, expected] : documents)
    {
        CAPTURE(document) ;
        std::string headers ;
        std::string rest ;
        for (std::string line : RTFRoundTrip(document))
        {
            line.erase(std::remove(line.begin(), line.end(), '\t'), line.end()) ;         // the alignment tab
            (line.rfind(".h1", 0) == 0 || line.rfind(".h2", 0) == 0 || line.rfind(".h3", 0) == 0 ||
             line.rfind(".h5", 0) == 0 || line.rfind(".f1", 0) == 0 || line.rfind(".f2", 0) == 0 ? headers : rest) += line ;
        }
        CHECK(headers == expected) ;
        CHECK(rest.find("Body\n") != std::string::npos) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// The writer is built in memory filled with zeros, so a field it does not
/// set reads as 0, which is ALIGNCENTER.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("RTF writer - a left-aligned header is written left-aligned")
{
    ensureQApplication() ;
    auto path = std::filesystem::temp_directory_path() / "wordtsar_rtf_leftheader.rtf" ;

    cEditorCtrl editor ;
    editor.GetDocument()->Clear() ;
    editor.GetDocument()->Insert(".h1 Left\rBody\r") ;
    editor.GetLayout()->LayoutDocument(editor.GetDocument()) ;

    void *memory = std::calloc(1, sizeof(cRTFWriter)) ;
    REQUIRE(memory != nullptr) ;
    cRTFWriter *writer = new (memory) cRTFWriter(&editor) ;
    std::string name = path.string() ;
    bool written = writer->Start(name) ;
    writer->~cRTFWriter() ;
    std::free(memory) ;
    REQUIRE(written) ;

    std::ifstream file(path, std::ios::binary) ;
    std::string rtf((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>()) ;
    file.close() ;
    std::filesystem::remove(path) ;

    REQUIRE(rtf.find("\\header") != std::string::npos) ;
    CHECK(rtf.find("\\qc") == std::string::npos) ;
    CHECK(rtf.find("\\ql") != std::string::npos) ;
}


TEST_CASE("RTF round trip - the last paragraph gets no space")
{
    std::vector<std::string> lines = RTFRoundTrip("one\rlast") ;
    REQUIRE(lines.size() >= 2) ;
    CHECK(lines[lines.size() - 2] == "one\n") ;
    CHECK(lines.back() == "last") ;

    lines = RTFRoundTrip("one\rlast\r") ;
    REQUIRE(lines.size() >= 2) ;
    CHECK(lines[lines.size() - 2] == "last\n") ;
    CHECK(lines.back() == "") ;
}
