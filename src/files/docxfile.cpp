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
// Parser based off of https://github.com/kschroeer/rtf-html-java (MIT License)
//
//////////////////////////////////////////////////////////////////////////////

/**
 * @class cDocxFile
 *
 * @brief DOCX file format loader for WordTsar.
 *
 * Implements the cDOCXFile class which provides partial DOCX import by
 * extracting word/document.xml and word/styles.xml from the ZIP archive
 * using miniz, then walking the XML tree with pugixml.
 *
 * @section docx_extraction ZIP Extraction
 * The DOCX format is a ZIP archive containing XML files. This implementation
 * extracts word/document.xml (body content) and word/styles.xml (style
 * definitions) into memory buffers using the miniz library.
 *
 * @section docx_formatting Supported Formatting
 * - Paragraph styles: heading levels, body text, list styles via sDOCXParagraphStyle
 * - Character formatting: bold, italic, underline, strikethrough, super/subscript
 *   via sCharacterProperties
 * - Font and color selection from style sheets and inline run properties
 * - Section properties: page size, margins, orientation, columns
 *
 * @section docx_limitations Current Limitations
 * - Images and embedded objects are not imported; a placeholder marker is
 *   inserted in their place instead
 * - Tables are imported as tab-delimited text (real w:tr/w:tc traversal,
 *   one row per line, columns aligned via a real .tb dot command) rather
 *   than a native table structure -- WordStar has no table/column concept
 *   to map DOCX's actual cell grid onto, so column widths are approximated
 *   as equal-width rather than mirroring the source document's own widths
 * - List numbering (w:numPr/w:numId/w:ilvl, resolved against
 *   word/numbering.xml's abstractNum definitions) is emitted as literal
 *   marker text ("1. ", "a) ", "-  " for bullets, etc.) inserted before the
 *   paragraph's own text, since WordStar has no live auto-numbering field
 *   to bind it to. Multi-level lists renumber correctly (a level-1 item
 *   resets deeper levels' counters), but the hanging indent a real bullet
 *   needs isn't applied -- left/right paragraph indent emission is a
 *   separate, pre-existing gap (EmitIndent only ever emits first-line
 *   indent), not something this pass changed
 * - Custom tab stops (w:pPr/w:tabs) are emitted as a real .tb dot command
 * - Paragraph borders and shading (w:pBdr, w:shd) are still not emitted --
 *   deliberately parked, not a gap: WordStar has no paragraph-border or
 *   shading concept at all, and approximating one with literal ASCII art
 *   wasn't part of what this pass was asked to cover
 * - Header/footer text content is not imported (only the page margin
 *   distances reserved for them are read from w:pgMar)
 * - Tracked changes import as accepted; comments are skipped
 * - Links import as their text; the address is dropped
 *
 * @author Gerald Brandt
 * @copyright GNU Affero General Public License v3.0
 *
 * @see cDOCXFile DOCX file handler class
 * @see cFile Base file handler class
 * @see sCharacterProperties Character formatting state during DOCX parsing
 * @see sDOCXParagraphStyle Paragraph style definition structure
 * @see sDOCXCharacterStyle Character style definition structure
 * @see cDocument Document model receiving imported content
 */


#include <cstdlib>
#include <stdlib.h>
#include <stdexcept>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <deque>
#include <iomanip>
#include <cstring>
#include <algorithm>
#include <cmath>

#include "docxfile.h"

#include "src/core/include/utils.h"
#include "src/core/document/document.h"
#include "src/core/editor/editorbase.h"
#include "src/core/layout/layoutbase.h"
#include "src/core/layout/dotcommandparser.h"
#include "src/core/utils/safefile.h"
#include "src/files/rtf/symbolpua.h"
#include "src/files/wordstar/wordstarfile.h"
#include "unicodelib_encodings.h"

#include "zip.h"
#define MINIZ_HEADER_FILE_ONLY
#include "miniz.h"


/// @ingroup Editor
/// @{


//extern sExtendedChars gCodePage437[] ;
//extern int gExtendedSize ;
extern sSeqRGBColor gBaseWSColors[] ;

/////////////////////////////////////////////////////////////////////////////
///
/// @param  editor [in] pointer to the editor for document access
///
/// @return nothing
///
/// @brief
/// Constructor. Delegates to cFile base class.
///
/////////////////////////////////////////////////////////////////////////////
cDOCXFile::cDOCXFile(cEditorBase *editor)
    : cFile(editor)
{
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Destructor.
///
/////////////////////////////////////////////////////////////////////////////
cDOCXFile::~cDOCXFile(void)
{
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file path to check
///
/// @return true if filename has .docx extension, false otherwise
///
/// @brief
/// Check if a file is a DOCX file by examining its extension.
///
/////////////////////////////////////////////////////////////////////////////
bool cDOCXFile::CheckType(std::string filename)
{
    std::string ext;

    size_t found = filename.find_last_of(".") ;
    ext = filename.substr(found + 1) ;

    for(size_t loop = 0; loop < ext.size(); loop++)
    {
        ext[loop] = tolower(ext[loop]) ;
    }

    return (ext == "docx");
}

const char* node_types[] =
{
    "null", "document", "element", "pcdata", "cdata", "comment", "pi", "declaration"
};


cDOCXFile * gDOCXFile = nullptr ;

/////////////////////////////////////////////////////////////////////////////
///
/// @param  parent [in] a w:p or an inline wrapper inside one
/// @param  runs [out] receives the w:r nodes in document order
///
/// @brief
/// Collect the runs of a paragraph, including runs inside links, tracked
/// insertions, moves, smart tags, custom XML, bidi wrappers, simple fields
/// and inline content controls. Runs in w:del and w:moveFrom are left out.
///
/////////////////////////////////////////////////////////////////////////////
static void CollectRuns(pugi::xml_node parent, std::vector<pugi::xml_node> &runs)
{
    // the next node to visit on each open level
    std::vector<pugi::xml_node> levels{ parent.first_child() } ;
    while(!levels.empty())
    {
        pugi::xml_node child = levels.back() ;
        if(!child)
        {
            levels.pop_back() ;
            continue ;
        }
        levels.back() = child.next_sibling() ;

        std::string name = child.name() ;
        if(name == "w:r")
        {
            runs.push_back(child) ;
        }
        else if(name == "w:hyperlink" || name == "w:ins" || name == "w:moveTo" ||
                name == "w:smartTag" || name == "w:customXml" || name == "w:dir" ||
                name == "w:bdo" || name == "w:fldSimple")
        {
            levels.push_back(child.first_child()) ;
        }
        else if(name == "w:sdt")
        {
            levels.push_back(child.child("w:sdtContent").first_child()) ;
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  paragraph [in] a w:p node
///
/// @return the paragraph's runs in document order (see CollectRuns)
///
/////////////////////////////////////////////////////////////////////////////
static std::vector<pugi::xml_node> ParagraphRuns(pugi::xml_node paragraph)
{
    std::vector<pugi::xml_node> runs ;
    CollectRuns(paragraph, runs) ;
    return runs ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] a child of a w:r node
/// @param  font [out] the symbol font the text needs, else empty
///
/// @return the text of a w:t, w:noBreakHyphen, w:softHyphen or w:sym node,
///         empty for any other
///
/// @brief
/// A character of the Symbol font becomes its Unicode equivalent. One of
/// another symbol font, such as Wingdings, has none: it keeps its private
/// use code point (U+F020 to U+F0FF) and needs its font.
///
/////////////////////////////////////////////////////////////////////////////
static std::string CharacterText(pugi::xml_node node, std::string &font)
{
    font.clear() ;
    std::string name = node.name() ;
    if(name == "w:t")
    {
        return node.text().get() ;
    }
    if(name == "w:noBreakHyphen")
    {
        return "\xE2\x80\x91" ;         // U+2011
    }
    if(name == "w:softHyphen")
    {
        return "\xC2\xAD" ;             // U+00AD
    }

    std::string text ;
    if(name == "w:sym")
    {
        std::string symbolfont = node.attribute("w:font").value() ;
        unsigned long code = strtoul(node.attribute("w:char").value(), nullptr, 16) ;
        bool symbol = symbolfont == "Symbol" || symbolfont == "Webdings" || symbolfont.rfind("Wingdings", 0) == 0 ;
        if(symbol && code >= 0x20 && code <= 0xFF)
        {
            code += 0xF000 ;
        }
        if(code < 0x20 || code > 0xFFFF || (code >= 0xD800 && code <= 0xDFFF))
        {
            return text ;
        }
        if(symbolfont == "Symbol")
        {
            code = SymbolPUAToUnicode(static_cast<CHAR_T>(code)) ;
        }
        if(code >= 0xF020 && code <= 0xF0FF)
        {
            font = symbolfont ;
        }
        unicode::utf8::encode_codepoint(static_cast<char32_t>(code), text) ;
    }
    return text ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  run [in] a w:r node
///
/// @return the text of the run's children (see CharacterText)
///
/////////////////////////////////////////////////////////////////////////////
static std::string RunText(pugi::xml_node run)
{
    std::string text ;
    std::string font ;
    for(pugi::xml_node child = run.first_child() ; child ; child = child.next_sibling())
    {
        text += CharacterText(child, font) ;
    }
    return text ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] a w:br or w:cr node
///
/// @return true for a page break, false for a line or column break
///
/////////////////////////////////////////////////////////////////////////////
static bool IsPageBreak(pugi::xml_node node)
{
    return std::string(node.attribute("w:type").value()) == "page" ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  parent [in] a container (w:body, w:tbl, w:tr, w:tc)
/// @param  names [in] element names to collect
/// @param  out [out] receives the matching nodes in document order
///
/// @brief
/// Collect the children of a container with one of the given names,
/// looking through w:sdt/w:sdtContent and w:customXml at any depth.
///
/////////////////////////////////////////////////////////////////////////////
static void CollectBlocks(pugi::xml_node parent, std::initializer_list<const char *> names, std::vector<pugi::xml_node> &out)
{
    // the next node to visit on each open level
    std::vector<pugi::xml_node> levels{ parent.first_child() } ;
    while(!levels.empty())
    {
        pugi::xml_node child = levels.back() ;
        if(!child)
        {
            levels.pop_back() ;
            continue ;
        }
        levels.back() = child.next_sibling() ;

        std::string name = child.name() ;
        if(name == "w:sdt")
        {
            levels.push_back(child.child("w:sdtContent").first_child()) ;
        }
        else if(name == "w:customXml")
        {
            levels.push_back(child.first_child()) ;
        }
        else if(std::find(names.begin(), names.end(), name) != names.end())
        {
            out.push_back(child) ;
        }
    }
}

static std::vector<pugi::xml_node> ChildBlocks(pugi::xml_node parent, std::initializer_list<const char *> names)
{
    std::vector<pugi::xml_node> out ;
    CollectBlocks(parent, names, out) ;
    return out ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] path to the DOCX file to load
///
/// @return true on success, false on failure, also when reading throws
///
/////////////////////////////////////////////////////////////////////////////
bool cDOCXFile::LoadFile(std::string filename)
{
    mLoadError.clear() ;
    try
    {
        return ReadFile(filename) ;
    }
    catch(const std::exception &)
    {
        mLoadError = TOO_LARGE_OR_DAMAGED ;
        return false ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] path to the DOCX file to load
///
/// @return true on success, false on failure
///
/// @brief
/// The reading part of LoadFile(). Opens the ZIP archive, extracts word/styles.xml
/// and word/document.xml, parses styles, processes section properties,
/// then walks the XML tree inserting paragraphs and tables into the
/// document.
///
/////////////////////////////////////////////////////////////////////////////
bool cDOCXFile::ReadFile(const std::string &filename)
{
    bool retval = false ;

    mFontName.clear() ;
    mFontSize = 24 ;
    mActiveFont = sInternalFonts() ;
    if(mEditor != nullptr && mEditor->GetLayout() != nullptr)
    {
        // the default font as "name|size|..."
        std::string font = mEditor->GetLayout()->GetDefaultFont() ;
        size_t bar = font.find('|') ;
        if(bar != std::string::npos)
        {
            mActiveFont.name = font.substr(0, bar) ;
            mActiveFont.size = atof(font.c_str() + bar + 1) ;
        }
    }
    mSpaceBefore = 0 ;
    mSpaceAfter = 0 ;
    mAlign = JUST_LEFT ;

    mBold = false ;
    mItalics = false ;
    mUnderline = false ;
    mStrikethrough = false ;
    mSuperscript = false ;
    mSubscript = false ;
    mSmallcaps = false ;
    mShadow = false ;

    void *stylebuf = nullptr ;
    void *docbuf = nullptr ;
    size_t bufsize = 0;

    pugi::xml_node parent;

    // Open file and load "xml" content to the document variable
    zip_t *zip = zip_open(filename.c_str(), ZIP_DEFAULT_COMPRESSION_LEVEL, 'r');
    if(zip != nullptr)
    {
        retval = true ;

        // open Style Sheets
        zip_entry_open(zip, "word/styles.xml");
        zip_entry_read(zip, &stylebuf, &bufsize);

        zip_entry_close(zip);

        styles.load_buffer(stylebuf, bufsize);

        parent = styles.child("w:styles").child("w:style") ;

        free(stylebuf);

        ParseStyles(parent) ;

        // Numbering definitions (word/numbering.xml) are optional -- a DOCX
        // with no lists at all won't have this part in the archive.
        if(zip_entry_open(zip, "word/numbering.xml") == 0)
        {
            void *numberingbuf = nullptr ;
            size_t numberingsize = 0 ;
            zip_entry_read(zip, &numberingbuf, &numberingsize) ;
            zip_entry_close(zip) ;

            pugi::xml_document numberingDoc ;
            numberingDoc.load_buffer(numberingbuf, numberingsize) ;
            ParseNumbering(numberingDoc.child("w:numbering")) ;

            free(numberingbuf) ;
        }

        // footnotes and endnotes are optional parts
        mFootnotesXml.reset() ;
        mEndnotesXml.reset() ;
        for(int part = 0 ; part < 2 ; part++)
        {
            if(zip_entry_open(zip, part == 0 ? "word/footnotes.xml" : "word/endnotes.xml") == 0)
            {
                void *notebuf = nullptr ;
                size_t notesize = 0 ;
                zip_entry_read(zip, &notebuf, &notesize) ;
                zip_entry_close(zip) ;
                if(notebuf != nullptr)
                {
                    (part == 0 ? mFootnotesXml : mEndnotesXml).load_buffer(notebuf, notesize, pugi::parse_default | pugi::parse_ws_pcdata_single) ;
                    free(notebuf) ;
                }
            }
        }

        // open document; an archive without a readable word/document.xml is no Word file
        if(zip_entry_open(zip, "word/document.xml") != 0)
        {
            zip_close(zip);
            return false ;
        }
        zip_entry_read(zip, &docbuf, &bufsize);

        zip_entry_close(zip);
        zip_close(zip);

        pugi::xml_parse_result parsed = document.load_buffer(docbuf, bufsize, pugi::parse_default | pugi::parse_ws_pcdata_single);
        if(!parsed || !document.child("w:document"))
        {
            free(docbuf);
            return false ;
        }

        parent = document.child("w:document").child("w:body") ;

        pugi::xml_node sect = document.child("w:document").child("w:body").child("w:sectPr") ;
        if(sect)
        {
            HandleSection(sect) ;
        }

        free(docbuf);

        gDOCXFile = this ;

        // walk the body's blocks, including those inside content controls
        for(pugi::xml_node node : ChildBlocks(parent, {"w:p", "w:tbl", "w:sectPr"}))
        {
            std::string name = node.name() ;
            if(name == "w:p")
            {
                HandleParagraphNode(node, 0) ;
            }
            else if(name == "w:tbl")
            {
                HandleTableNode(node, 0) ;
            }
            else if(name == "w:sectPr")
            {
                HandleSection(node) ;
            }
        }

        NoteDocumentLosses() ;
    }

    return retval ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Counts in word/document.xml what LoadFile() leaves out: pictures and
/// objects, text boxes, comments, link addresses, header and footer text
/// and hidden text. The fallback copy of an alternate content block is not
/// counted.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::NoteDocumentLosses(void)
{
    struct sQuery
    {
        const char *what ;
        const char *xpath ;
    } ;
    static const sQuery queries[] =
    {
        { "Pictures and objects", "//w:drawing[not(ancestor::mc:Fallback)] | "
                                  "//w:pict[not(ancestor::mc:Fallback) and not(ancestor::w:object)] | "
                                  "//w:object[not(ancestor::mc:Fallback)]" },
        { "Text boxes", "//w:txbxContent[not(ancestor::mc:Fallback)]" },
        { "Comments", "//w:commentReference" },
        { "Link addresses", "//w:hyperlink[@r:id]" },
        { "Header and footer text", "//w:sectPr/w:headerReference | //w:sectPr/w:footerReference" },
        { "Hidden text", "//w:r[w:rPr/w:vanish]" },
    } ;
    for (const sQuery &query : queries)
    {
        try
        {
            NoteImportLoss(query.what, document.select_nodes(query.xpath).size()) ;
        }
        catch (const pugi::xpath_exception &)
        {
        }
    }
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] path to save to
/// @param  length [in] document length (unused -- walked via GetNumberofParagraphs)
///
/// @return true on success
///
/// @brief
/// Save the document as a DOCX file.
///
/////////////////////////////////////////////////////////////////////////////
bool cDOCXFile::SaveFile(std::string filename, POSITION_T length)
{
    UNUSED_ARGUMENT(length) ;
    return WriteDocx(filename) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] a dot command line
///
/// @return true when SaveDotCommand() writes the line into the Word file:
///         .tb, .rr, .pa, .he/.h1-.h5, .fo/.f1-.f5 (not the odd and even page
///         lines), .hm, .fm, .op, .pg, .oj, .oc, .lm, .rm, .pm, .po, .mt,
///         .mb, .psb, .psa, .lh and .ls
///
/////////////////////////////////////////////////////////////////////////////
static bool DocxTakesDotCommand(const std::string &text)
{
    std::string lowtext = text ;
    for (auto &c : lowtext)
    {
        c = static_cast<char>(tolower(static_cast<unsigned char>(c))) ;
    }
    if (lowtext.size() >= 3 && (lowtext[1] == 'h' || lowtext[1] == 'f') &&
        (lowtext[2] == (lowtext[1] == 'h' ? 'e' : 'o') || (lowtext[2] >= '1' && lowtext[2] <= '5')))
    {
        return !(lowtext.size() > 3 && (lowtext[3] == 'o' || lowtext[3] == 'e')) ;
    }
    for (const char *prefix : { ".tb", ".rr", ".pa", ".hm", ".fm", ".op", ".pg", ".oj", ".oc", ".lm",
                                ".rm", ".pm", ".po", ".mt", ".mb", ".psb", ".psa", ".lh", ".ls" })
    {
        if (lowtext.rfind(prefix, 0) == 0)
        {
            return true ;
        }
    }
    return false ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  losses [out] what the Word writer leaves out of the document:
///                      comments and annotations, variables, index marks,
///                      line feed and non-breaking space codes, control
///                      bytes, paragraph numbers, index entries, paragraph
///                      styles and the style library kept from a WordStar
///                      file, comment lines and the dot commands
///                      DocxTakesDotCommand() does not take
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::CheckSave(std::vector<std::string> &losses)
{
    sContentCount count ;
    CountContent(count) ;

    size_t commentLines = 0 ;
    size_t dotCommands = 0 ;
    std::vector<std::string> names ;
    PARAGRAPH_T paragraphs = (mDocument != nullptr) ? mDocument->GetNumberofParagraphs() : 0 ;
    for (PARAGRAPH_T para = 0; para < paragraphs; para++)
    {
        std::string text = mDocument->GetParagraphText(para) ;
        if (text.empty() || text[0] != '.')
        {
            continue ;
        }
        std::string lowtext = text.substr(0, 3) ;
        for (auto &c : lowtext)
        {
            c = static_cast<char>(tolower(static_cast<unsigned char>(c))) ;
        }
        if (lowtext.rfind("..", 0) == 0 || lowtext == ".ig")
        {
            commentLines++ ;
        }
        else if (DocxTakesDotCommand(text) == false)
        {
            dotCommands++ ;
            std::string name = "." ;
            for (size_t i = 1; i < text.size() && name.size() < 4; i++)
            {
                unsigned char c = static_cast<unsigned char>(text[i]) ;
                if (isalnum(c) == 0 && c != '#')
                {
                    break ;
                }
                name += static_cast<char>(tolower(c)) ;
            }
            if (std::find(names.begin(), names.end(), name) == names.end())
            {
                names.push_back(name) ;
            }
        }
    }

    AddLoss(losses, "Comments and annotations", count.comments) ;
    AddLoss(losses, "Variables", count.variables) ;
    AddLoss(losses, "Index marks", count.index) ;
    AddLoss(losses, "Line feed and non-breaking space codes", count.lineCodes) ;
    AddLoss(losses, "Control characters", count.controlBytes) ;
    AddLoss(losses, "Paragraph numbers and index entries", count.sequences) ;
    AddLoss(losses, "Paragraph styles", count.styles) ;
    AddLoss(losses, "Style library", count.styleLibrary) ;
    AddLoss(losses, "Comment lines", commentLines) ;
    std::string list ;
    for (size_t i = 0; i < names.size() && i < 6; i++)
    {
        list += " " + names[i] ;
    }
    if (names.size() > 6)
    {
        list += " ..." ;
    }
    AddLoss(losses, "Dot commands Word does not take:" + list, dotCommands) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true
///
/// @brief
/// Report that this handler can load files.
///
/////////////////////////////////////////////////////////////////////////////
bool cDOCXFile::CanLoad(void)
{
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true
///
/// @brief
/// Report that this handler can save files.
///
/////////////////////////////////////////////////////////////////////////////
bool cDOCXFile::CanSave(void)
{
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return file filter string for DOCX files
///
/// @brief
/// Return the file extension filter string for open/save dialogs.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::GetExtensions(void)
{
    return "DOCX Files (*.docx *.DOCX)" ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  style [in] first w:style XML node from styles.xml
///
/// @return nothing
///
/// @brief
/// Walk the w:styles XML tree extracting paragraph and character style
/// definitions into mParagraphStyles and mCharacterStyles vectors.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::ParseStyles(pugi::xml_node style)
{
    // fill all styles
    while(!style.empty())
    {

        std::string type = style.attribute("w:type").value() ;

        if(type == "paragraph")
        {
            struct sDOCXParagraphStyle pstyle ;

            pstyle.id = style.attribute("w:styleId").value() ;
            pstyle.name = style.child("w:name").attribute("w:val").value() ;
            pstyle.basedon = style.child("w:basedOn").attribute("w:val").value() ;
            pstyle.rsid = style.child("w:rsid").attribute("w:val").value() ;

            pstyle.asciifont = style.child("w:rPr").child("w:rFonts").attribute("w:ascii").value() ;
            pstyle.ansifont = style.child("w:rPr").child("w:rFonts").attribute("w:hAnsi").value() ;
            pstyle.csfont = style.child("w:rPr").child("w:rFonts").attribute("w:cs").value() ;


            pstyle.before = style.child("w:pPr").child("w:spacing").attribute("w:before").value() ;
            pstyle.after = style.child("w:pPr").child("w:spacing").attribute("w:after").value() ;
            pstyle.linespace = style.child("w:pPr").child("w:spacing").attribute("w:line").value() ;
            pstyle.linetype = style.child("w:pPr").child("w:spacing").attribute("w:lineRule").value() ;

            pstyle.outlinelevel = style.child("w:pPr").child("w:outlineLvl").attribute("w:val").value() ;

            // 2006 spec says 'left' 2011 spec says 'start'
            pstyle.left = style.child("w:pPr").child("w:ind").attribute("w:left").value() ;
            if(pstyle.left.empty())
            {
                pstyle.left = style.child("w:pPr").child("w:ind").attribute("w:start").value() ;
            }
            // 2006 spec says 'right' 2011 spec says 'end'
            pstyle.right = style.child("w:pPr").child("w:ind").attribute("w:right").value() ;
            if(pstyle.right.empty())
            {
                pstyle.right = style.child("w:pPr").child("w:ind").attribute("w:end").value() ;
            }
            pstyle.hanging = style.child("w:pPr").child("w:ind").attribute("w:hanging").value() ;
            pstyle.firstline = style.child("w:pPr").child("w:ind").attribute("w:firstLine").value() ;

            pstyle.justify = style.child("w:pPr").child("w:jc").attribute("w:val").value() ;

            for(pugi::xml_node tab = style.child("w:pPr").child("w:tabs").child("w:tab") ; tab ; tab = tab.next_sibling("w:tab"))
            {
                sDOCXTabStop tabstop ;
                tabstop.val = tab.attribute("w:val").value() ;
                tabstop.pos = tab.attribute("w:pos").value() ;
                pstyle.tabs.push_back(tabstop) ;
            }

            GetCharacterStyle(style, pstyle.charprops) ;


            mParagraphStyles.push_back(pstyle) ;
        }
        else if(type == "character")
        {
            struct sDOCXCharacterStyle cstyle ;

            cstyle.id = style.attribute("w:styleId").value() ;
            cstyle.name = style.child("w:name").attribute("w:val").value() ;
            cstyle.basedon = style.child("w:basedOn").attribute("w:val").value() ;
            cstyle.rsid = style.child("w:rsid").attribute("w:val").value() ;

            GetCharacterStyle(style, cstyle.charprops) ;

            mCharacterStyles.push_back(cstyle) ;
        }

        style = style.next_sibling() ;
    }

    printf("done") ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  style [in] XML node containing w:rPr child
/// @param  cstyle [out] character properties structure to fill
///
/// @return nothing
///
/// @brief
/// Extract character formatting properties (font size, color, bold,
/// italic, underline, strikethrough, superscript, subscript, smallcaps,
/// shadow) from a w:rPr XML node.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::GetCharacterStyle(pugi::xml_node &style, sCharacterProperties &cstyle)
{
    pugi::xml_node attr ;

    cstyle.size = style.child("w:rPr").child("w:sz").attribute("w:val").value() ;
    cstyle.cssize = style.child("w:rPr").child("w:szCs").attribute("w:val").value() ;

    cstyle.color = style.child("w:rPr").child("w:color").attribute("w:val").value() ;

    attr = style.child("w:rPr").child("w:b") ;
    if(attr)
    {
        cstyle.bold = true ;
    }
    else
    {
        cstyle.bold = false ;
    }

    attr = style.child("w:rPr").child("w:i") ;
    if(attr)
    {
        cstyle.italics = true ;
    }
    else
    {
        cstyle.italics = false ;
    }

    attr = style.child("w:rPr").child("w:u") ;
    if(attr)
    {
        cstyle.underline = true ;
    }
    else
    {
        cstyle.underline = false ;
    }

    std::string val = style.child("w:rPr").child("w:strike").attribute("w:val").value() ;
    if(val == "true")
    {
        cstyle.strikethrough = true ;
    }
    else
    {
        cstyle.strikethrough = false ;
    }

    val = style.child("w:rPr").child("w:vertAlign").attribute("w:val").value() ;
    if(val == "superscript")
    {
        cstyle.superscript = true ;
    }
    else
    {
        cstyle.superscript = false ;
    }

    if(val == "subscript")
    {
        cstyle.subscript = true ;
    }
    else
    {
        cstyle.subscript = false ;
    }

    val = style.child("w:rPr").child("w:smallCaps").attribute("w:val").value() ;
    if(val == "true")
    {
        cstyle.smallcaps = true ;
    }
    else
    {
        cstyle.smallcaps = false ;
    }

    val = style.child("w:rPr").child("w:shadow").attribute("w:val").value() ;
    if(val == "true")
    {
        cstyle.shadow = true ;
    }
    else
    {
        cstyle.shadow = false ;
    }
}





/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:p XML node to process
/// @param  depth [in] XML tree depth (unused)
///
/// @return nothing
///
/// @brief
/// Process a DOCX paragraph node. Resolves paragraph and run styles,
/// emits spacing, indent, justification, font, and attribute formatting,
/// then walks child nodes inserting text, tabs, breaks and image placeholders.
/// A line or column break becomes a hard return, a page break a .pa line.
/// Appends a hard return after each paragraph.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::HandleParagraphNode(pugi::xml_node node, int depth)
{
    UNUSED_ARGUMENT(depth) ;
#ifdef NOPE
    cout << setw(5) << depth ;
    for (int i = 0; i < depth; ++i) std::cout << "  "; // indentation
    depth++ ;

    std::cout << "Paragraph  " << node_types[node.type()] << ": name='" << node.name() << "', value='" << node.value() << "'" ;
    if(node.first_attribute())
    {
        cout << "  " << node.first_attribute().name() << "=" << node.first_attribute().value() << " " ;
        pugi::xml_attribute node1 = node.first_attribute().next_attribute() ;
        while(node1)
        {
            cout << node1.name() << "=" << node1.value() << " " ;
            node1 = node1.next_attribute() ;
        }
    }
    cout << "\n" ;
#endif

    // see if we have a style associated with this paragraph
    std::string stylename = node.child("w:pPr").child("w:pStyle").attribute("w:val").value() ;
    int styleindex = 0 ;
    if(!stylename.empty())
    {
        styleindex = FindParagraphStyle(stylename) ;
    }

    // Tabs and numbering are paragraph-level concepts (not per-run), so they're
    // resolved and emitted once, before the first run's text -- unlike the
    // Emit* calls inside the loop below, which re-check per run because they
    // can carry inline run-level overrides.
    sDOCXParagraphStyle basestyle = MergeParagraphStyles(styleindex) ;
    if(!mNoteText)
    {
        EmitTabs(node, basestyle) ;
    }
    EmitNumbering(node) ;

    std::vector<pugi::xml_node> runs = ParagraphRuns(node) ;
    for(size_t index = 0 ; index < runs.size() ; index++)
    {
        pugi::xml_node run = runs[index] ;
        size_t skip = 0 ;
        if(ImportNoteReference(runs, index, skip))
        {
            index += skip ;
            continue ;
        }

        // a run counts if it holds text, a tab or a line break
        bool content = false ;
        std::string symbolfont ;
        for(pugi::xml_node child = run.first_child() ; child && !content ; child = child.next_sibling())
        {
            std::string name = child.name() ;
            content = !CharacterText(child, symbolfont).empty() || name == "w:tab" || name == "w:ptab" ||
                      name == "w:cr" || (name == "w:br" && !IsPageBreak(child)) ;
        }
        // hidden runs (w:vanish) are not imported
        bool hidden = !run.child("w:rPr").child("w:vanish").empty() ;
        // a run holding only white space or the custom mark before a note's text
        if(content && mNoteLead && StripNoteLead(RunText(run), false).empty())
        {
            StripNoteLead(RunText(run), true) ;
            continue ;
        }
        if(content && !hidden)
        {
            // see if we have a style associated with this run
            std::string stylename = run.child("w:rPr").child("w:rStyle").attribute("w:val").value() ;
            int runstyle = -1 ;
            if(!stylename.empty())
            {
                runstyle = FindCharacterStyle(stylename) ;
            }

            // follow all the based ons we need
            sDOCXParagraphStyle parastyle = MergeParagraphStyles(styleindex) ;

            sDOCXParagraphStyle newstyle ;
            if(runstyle != -1)
            {
                sDOCXCharacterStyle charstyle = MergeCharacterStyles(runstyle) ;

                // now merge both styles for the final output
                newstyle = MergeStyles(parastyle, charstyle) ;
            }
            else
            {
                newstyle = parastyle ;
            }

            // a note has no dot command lines
            if(!mNoteText)
            {
                EmitParagraphSpace(node, run, newstyle) ;
//                EmitKeepLines(node, run, newstyle) ;
//                EmitKeepNext(node, run, newstyle) ;
                EmitIndent(node, run, newstyle) ;
//                EmitOutlineLevel(node, run, newstyle) ;
//                EmitBorder(node, run, newstyle) ;    -- parked: WordStar has no paragraph-border concept
//                EmitShading(node, run, newstyle) ;   -- parked: WordStar has no paragraph-shading concept
                EmitJustify(node, run, newstyle) ;
            }
            EmitFont(node, run, newstyle) ;
            EmitAttributes(node, run, newstyle) ;

            // now we loop through the entire run looking for stuff to insert

            // walk the node
            struct simple_walker: pugi::xml_tree_walker
            {
                virtual bool for_each(pugi::xml_node& node)
                {
                    std::string name = node.name() ;
                    if((name == "w:tab" || name == "w:ptab") && gDOCXFile->mNoteLead)
                    {
                    }
                    else if(name == "w:tab" || name == "w:ptab")
                    {
                        sWSTab tab ;
                        tab.abstabsize = 0 ;
                        tab.size = 0 ;
                        tab.tabsize = 0 ;
                        tab.type = TAB_TAB ;

                        gDOCXFile->mDocument->InsertTab(tab) ;
                        gDOCXFile->mAfterBreak = false ;
                    }
                    else if((name == "w:br" || name == "w:cr") && !gDOCXFile->mNoteLead)
                    {
                        if(IsPageBreak(node) && !gDOCXFile->mNoteText)
                        {
                            gDOCXFile->EmitPage() ;
                        }
                        else
                        {
                            gDOCXFile->mDocument->Insert(HARD_RETURN) ;
                            gDOCXFile->mAfterBreak = true ;
                        }
                    }
                    else if(name == "w:drawing")
                    {
                        gDOCXFile->mDocument->Insert("<<< INLINE IMAGE >>>\n") ;
                    }
                    else if(name == "w:anchor>")
                    {
                        gDOCXFile->mDocument->Insert("<< FLOATING IMAGE >>") ;          // no cr, embeded in paragraph
                    }
                    else if(name == "w:t" || name == "w:noBreakHyphen" || name == "w:softHyphen" || name == "w:sym")
                    {
                        std::string font ;
                        std::string text = CharacterText(node, font) ;
                        if(gDOCXFile->mNoteLead)
                        {
                            text = gDOCXFile->StripNoteLead(text, true) ;
                            gDOCXFile->mNoteLead = text.empty() ;
                        }
                        if(!text.empty())
                        {
                            // a line that starts with a formatting code is no dot command
                            sInternalFonts active = gDOCXFile->mActiveFont ;
                            if(gDOCXFile->mAfterBreak && !gDOCXFile->mNoteText && text[0] == '.' &&
                               !active.name.empty() && active.size > 0)
                            {
                                gDOCXFile->mDocument->InsertFont(active) ;
                            }
                            gDOCXFile->mAfterBreak = false ;
                        }
                        gDOCXFile->InsertCharacters(text, font) ;
                    }

                    return true; // continue traversal
                }
            };

            simple_walker walker ;
            run.traverse(walker) ;
        }
        else if(!mNoteText)
        {
            for(pugi::xml_node child = run.child("w:br") ; child ; child = child.next_sibling("w:br"))
            {
                if(IsPageBreak(child))
                {
                    EmitPage() ;
                }
            }
        }
    }

    // ImportNote() separates the paragraphs of a note
    if(mNoteText)
    {
        return ;
    }

    mDocument->Insert(HARD_RETURN) ;
    mAfterBreak = false ;

    /// @todo - really parse the section break
    std::string pagebreak = node.child("w:pPr").child("w:sectPr").child("w:type").attribute("w:val").value() ;
    if(!pagebreak.empty())
    {
        if(pagebreak == "nextPage")
        {
            EmitPage() ;
        }
    }

//    for (pugi::xml_node_iterator it = node.begin(); it != node.end(); ++it)
//    {
//        std::cout << "node: ";
//
//        HandleParagraphNode(*it, depth) ;
//    }
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  runs  [in]  the runs of a paragraph
/// @param  index [in]  the run to look at
/// @param  skip  [out] number of runs after index that hold the note's custom mark
///
/// @return true if runs[index] holds a footnote or endnote reference
///
/// @brief
/// Imports the note of a reference run outside a note. With
/// w:customMarkFollows the mark is the text or symbol of the reference run,
/// or the next run when the reference run has neither; that run is skipped.
///
/////////////////////////////////////////////////////////////////////////////
bool cDOCXFile::ImportNoteReference(const std::vector<pugi::xml_node> &runs, size_t index, size_t &skip)
{
    skip = 0 ;
    pugi::xml_node run = runs[index] ;
    pugi::xml_node reference = run.child("w:footnoteReference") ;
    if(!reference)
    {
        reference = run.child("w:endnoteReference") ;
    }
    if(!reference)
    {
        return false ;
    }
    if(mNoteText)
    {
        return true ;
    }

    std::string custom = reference.attribute("w:customMarkFollows").value() ;
    std::string mark ;
    if(custom == "1" || custom == "true" || custom == "on")
    {
        if(run.child("w:t") || run.child("w:sym"))
        {
            mark = RunText(run) ;
        }
        else if(index + 1 < runs.size())
        {
            mark = RunText(runs[index + 1]) ;
            skip = 1 ;
        }
    }
    ImportNote(reference, mark) ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text    [in] text at the start of a note
/// @param  consume [in] a custom mark found is used up
///
/// @return text without leading white space and without mNoteMark before
///         the first other text
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::StripNoteLead(std::string text, bool consume)
{
    text.erase(0, text.find_first_not_of(" \t")) ;
    if(!mNoteMark.empty() && text.compare(0, mNoteMark.size(), mNoteMark) == 0)
    {
        text.erase(0, mNoteMark.size()) ;
        text.erase(0, text.find_first_not_of(" \t")) ;
        if(consume)
        {
            mNoteMark.clear() ;
        }
    }
    return text ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  reference [in] a w:footnoteReference or w:endnoteReference node
///
/// @return nothing
///
/// @brief
/// Inserts the footnote or endnote the reference names at the current
/// position, as ^ONF or ^ONE makes it: the number sequence, a tab, then
/// the note's paragraphs with their character formatting, starting in the
/// notes font set in Preferences. White space and the custom mark before
/// the note's first text, separator notes and notes that are not found are
/// left out. A note is taken out of the parsed part once it is inserted, so
/// a further reference to it inserts nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::ImportNote(pugi::xml_node reference, const std::string &mark)
{
    bool endnote = std::string(reference.name()) == "w:endnoteReference" ;
    pugi::xml_node root = endnote ? mEndnotesXml.child("w:endnotes") : mFootnotesXml.child("w:footnotes") ;
    const char *noteName = endnote ? "w:endnote" : "w:footnote" ;
    std::string id = reference.attribute("w:id").value() ;

    pugi::xml_node noteNode ;
    for(pugi::xml_node candidate = root.child(noteName) ; candidate ; candidate = candidate.next_sibling(noteName))
    {
        std::string type = candidate.attribute("w:type").value() ;
        if(id == candidate.attribute("w:id").value() && (type.empty() || type == "normal"))
        {
            noteNode = candidate ;
            break ;
        }
    }
    if(!noteNode)
    {
        return ;
    }

    eNoteKind kind = endnote ? NOTE_KIND_ENDNOTE : NOTE_KIND_FOOTNOTE ;
    sNote note = cWordstarFile::NewNote(kind, mEditor) ;
    cDocument content ;
    if(cWordstarFile::DecodeNote(note, content, mEditor) == false || content.GetTextSize() < 1)
    {
        return ;
    }
    content.SetPosition(content.GetTextSize() - 1) ;

    cDocument *savedDocument = mDocument ;
    std::string savedFontName = mFontName ;
    double savedFontSize = mFontSize ;
    sInternalFonts savedActiveFont = mActiveFont ;
    bool savedBold = mBold ;
    bool savedItalics = mItalics ;
    bool savedUnderline = mUnderline ;
    bool savedStrikethrough = mStrikethrough ;
    bool savedSuperscript = mSuperscript ;
    bool savedSubscript = mSubscript ;
    bool savedSmallcaps = mSmallcaps ;
    bool savedShadow = mShadow ;

    mBold = false ;
    mItalics = false ;
    mUnderline = false ;
    mStrikethrough = false ;
    mSuperscript = false ;
    mSubscript = false ;
    mSmallcaps = false ;
    mShadow = false ;
    std::string noteFontName ;
    double noteFontSize = 0.0 ;
    if(mEditor != nullptr && mEditor->GetLayout() != nullptr &&
       mEditor->GetLayout()->GetNoteFont(kind, noteFontName, noteFontSize))
    {
        mFontName = noteFontName ;
        mFontSize = noteFontSize ;
        mActiveFont.name = noteFontName ;
        mActiveFont.size = noteFontSize ;
    }

    mDocument = &content ;
    mNoteText = true ;
    mNoteLead = true ;
    mNoteMark = mark ;
    bool first = true ;
    for(pugi::xml_node para : ChildBlocks(noteNode, {"w:p"}))
    {
        if(!first)
        {
            mDocument->Insert(HARD_RETURN) ;
        }
        first = false ;
        HandleParagraphNode(para, 0) ;
    }
    mNoteText = false ;
    mNoteLead = false ;
    mNoteMark.clear() ;
    mDocument = savedDocument ;

    mFontName = savedFontName ;
    mFontSize = savedFontSize ;
    mActiveFont = savedActiveFont ;
    mBold = savedBold ;
    mItalics = savedItalics ;
    mUnderline = savedUnderline ;
    mStrikethrough = savedStrikethrough ;
    mSuperscript = savedSuperscript ;
    mSubscript = savedSubscript ;
    mSmallcaps = savedSmallcaps ;
    mShadow = savedShadow ;

    cWordstarFile::EncodeNote(content, note, mEditor) ;
    if(endnote)
    {
        mDocument->InsertEndnote(note) ;
    }
    else
    {
        mDocument->InsertFootnote(note) ;
    }
    root.remove_child(noteNode) ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] text to insert
/// @param  font [in] symbol font the text needs, empty for the font in force
///
/// @brief
/// Inserts text at the current position. Text that needs a symbol font gets
/// a font change before it and one back after it.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::InsertCharacters(const std::string &text, const std::string &font)
{
    if(text.empty())
    {
        return ;
    }
    bool change = !font.empty() && !mActiveFont.name.empty() && mActiveFont.size > 0 ;
    if(change)
    {
        sInternalFonts symbolfont = mActiveFont ;
        symbolfont.name = font ;
        mDocument->InsertFont(symbolfont) ;
    }
    mDocument->Insert(text) ;
    if(change)
    {
        mDocument->InsertFont(mActiveFont) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  cellNode [in] a w:tc table-cell XML node
///
/// @return nothing
///
/// @brief
/// Insert the plain text of every run in every paragraph of a table cell,
/// one space between paragraphs, tabs and newlines flattened to spaces.
/// Footnote and endnote references become notes. Nested tables inside a
/// cell are not descended into.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::InsertCellText(pugi::xml_node cellNode)
{
    std::string text ;
    bool firstParagraph = true ;

    // A cell's own tab/newline would otherwise break the one-line-per-row
    // layout the caller builds around real .tb tab stops.
    auto flush = [this, &text]()
    {
        for(char &c : text)
        {
            if(c == '\t' || c == '\n' || c == '\r')
            {
                c = ' ' ;
            }
        }
        if(!text.empty())
        {
            mDocument->Insert(text) ;
        }
        text.clear() ;
    } ;

    for(pugi::xml_node para : ChildBlocks(cellNode, {"w:p"}))
    {
        if(!firstParagraph)
        {
            text += " " ;
        }
        firstParagraph = false ;

        std::vector<pugi::xml_node> runs = ParagraphRuns(para) ;
        for(size_t index = 0 ; index < runs.size() ; index++)
        {
            pugi::xml_node run = runs[index] ;
            if(run.child("w:footnoteReference") || run.child("w:endnoteReference"))
            {
                flush() ;
                size_t skip = 0 ;
                ImportNoteReference(runs, index, skip) ;
                index += skip ;
                continue ;
            }

            // tabs and line breaks inside a cell become spaces
            for(pugi::xml_node child = run.first_child() ; child ; child = child.next_sibling())
            {
                std::string name = child.name() ;
                std::string font ;
                std::string characters = CharacterText(child, font) ;
                if(!font.empty())
                {
                    flush() ;
                    InsertCharacters(characters, font) ;
                }
                else if(!characters.empty())
                {
                    text += characters ;
                }
                else if(name == "w:tab" || name == "w:ptab" || name == "w:br" || name == "w:cr")
                {
                    text += " " ;
                }
            }
        }
    }
    flush() ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cell [in] a w:tc table-cell XML node
///
/// @return the number of grid columns the cell occupies (w:gridSpan), 1 if
///         absent, MAX_TABLE_COLUMNS at most
///
/// @brief
/// Read a table cell's horizontal span so a merged cell can be counted as
/// occupying multiple grid columns instead of just one.
///
/////////////////////////////////////////////////////////////////////////////
static const int MAX_TABLE_COLUMNS = 63 ;      // Word's limit

static int GetCellGridSpan(pugi::xml_node cell)
{
    std::string val = cell.child("w:tcPr").child("w:gridSpan").attribute("w:val").value() ;
    if(val.empty())
    {
        return 1 ;
    }

    int span = atoi(val.c_str()) ;
    return (span > 0) ? std::min(span, MAX_TABLE_COLUMNS) : 1 ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:tbl XML node
/// @param  depth [in] XML tree depth (unused)
///
/// @return nothing
///
/// @brief
/// Handle a DOCX table node. Real w:tr/w:tc traversal: each row becomes
/// one line of tab-separated cell text, columns aligned with a real .tb
/// dot command. Column widths are read from the table's own w:tblGrid
/// (falling back to equal division of a nominal 6-inch text width only
/// when the grid is missing or malformed) and merged cells (w:gridSpan)
/// are accounted for so following cells still land on the right tab stop.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::HandleTableNode(pugi::xml_node node, int depth)
{
    UNUSED_ARGUMENT(depth) ;

    // Column count from the widest row, each cell counted by its grid span.
    // Rows and cells inside w:sdt or w:customXml count as direct children.
    std::vector<pugi::xml_node> rows = ChildBlocks(node, {"w:tr"}) ;
    int columnCount = 0 ;
    for(pugi::xml_node row : rows)
    {
        int rowCells = 0 ;
        for(pugi::xml_node cell : ChildBlocks(row, {"w:tc"}))
        {
            rowCells += GetCellGridSpan(cell) ;
        }
        if(rowCells > columnCount)
        {
            columnCount = rowCells ;
        }
    }
    if(columnCount == 0)
    {
        return ;
    }

    // Prefer the table's own w:tblGrid column widths (in twips) so uneven
    // columns (a narrow "Ort" next to a wide "Tätigkeit") keep their source
    // proportions instead of being forced to equal width.
    std::vector<double> colWidthInches ;
    for(pugi::xml_node gridCol = node.child("w:tblGrid").child("w:gridCol") ; gridCol ; gridCol = gridCol.next_sibling("w:gridCol"))
    {
        std::string val = gridCol.attribute("w:w").value() ;
        if(val.empty())
        {
            colWidthInches.clear() ;
            break ;
        }
        colWidthInches.push_back(atof(val.c_str()) / TWIPSPERINCH) ;
    }

    if(static_cast<int>(colWidthInches.size()) != columnCount)
    {
        // Missing, absent, or ragged grid -- fall back to the previous
        // equal-width approximation rather than trusting a partial grid.
        const double TABLE_WIDTH_INCHES = 6.0 ;
        double colwidth = TABLE_WIDTH_INCHES / columnCount ;

        colWidthInches.assign(columnCount, colwidth) ;
    }

    std::string tabcmd = ".tb " ;
    double cumulative = 0.0 ;
    for(int loop = 0 ; loop < columnCount ; loop++)
    {
        cumulative += colWidthInches[loop] ;
        tabcmd += string_sprintf("%.2fi ", cumulative) ;
    }
    tabcmd += "\n" ;
    mDocument->Insert(tabcmd) ;

    for(pugi::xml_node row : rows)
    {
        int prevSpan = 0 ;
        for(pugi::xml_node cell : ChildBlocks(row, {"w:tc"}))
        {
            // Advance one tab stop per grid column the previous cell spanned,
            // so a cell after a merged cell still lands on its own column
            // instead of the one right after the merge.
            for(int loop = 0 ; loop < prevSpan ; loop++)
            {
                sWSTab tab ;
                tab.abstabsize = 0 ;
                tab.size = 0 ;
                tab.tabsize = 0 ;
                tab.type = TAB_TAB ;

                mDocument->InsertTab(tab) ;
            }

            InsertCellText(cell) ;

            prevSpan = GetCellGridSpan(cell) ;
        }
        mDocument->Insert(HARD_RETURN) ;
    }

    // The table's own .tb overrides whatever the surrounding paragraphs had
    // set; force the next real paragraph's EmitTabs() to re-assert its own
    // state rather than comparing against this table's stale tab stops.
    mCurrentTabs.clear() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  style [in] style ID string to search for
///
/// @return index into mParagraphStyles, or -1 if not found
///
/// @brief
/// Search the paragraph styles vector for a style matching the given ID.
///
/////////////////////////////////////////////////////////////////////////////
int cDOCXFile::FindParagraphStyle(std::string &style)
{
    size_t loop ;
    for(loop = 0; loop < mParagraphStyles.size(); loop++)
    {
        if(style == mParagraphStyles[loop].id)
        {
            break ;
        }
    }

    if(loop == mParagraphStyles.size())
    {
        return -1 ;
    }
    else
    {
        return loop ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  style [in] style ID string to search for
///
/// @return index into mCharacterStyles, or -1 if not found
///
/// @brief
/// Search the character styles vector for a style matching the given ID.
///
/////////////////////////////////////////////////////////////////////////////
int cDOCXFile::FindCharacterStyle(std::string &style)
{
    if(mCharacterStyles.size() == 0)
    {
        return -1 ;
    }

    size_t loop ;
    for(loop = 0; loop < mCharacterStyles.size(); loop++)
    {
        if(style == mCharacterStyles[loop].id)
        {
            break ;
        }
    }

    if(loop == mCharacterStyles.size())
    {
        return -1 ;
    }
    else
    {
        return loop ;
    }
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  style [in] index into mParagraphStyles for the leaf style
///
/// @return merged paragraph style with all inherited properties resolved
///
/// @brief
/// Walk the basedOn chain for a paragraph style, collecting all ancestor
/// styles into a deque, then merge from root to leaf. String properties
/// override when non-empty. Boolean attributes use XOR to toggle
/// inheritance. Returns a default-constructed style for an out-of-range
/// index -- callers pass 0 when a paragraph has no explicit w:pStyle, and
/// FindParagraphStyle() returns -1 for an unresolved one, either of which
/// is a real, unbounded index into mParagraphStyles when styles.xml
/// defines no paragraph styles at all, or references one that's missing.
/// The chain ends at a missing base style or at one already in it.
///
/////////////////////////////////////////////////////////////////////////////
sDOCXParagraphStyle cDOCXFile::MergeParagraphStyles(int style)
{
    if(style < 0 || static_cast<size_t>(style) >= mParagraphStyles.size())
    {
        return sDOCXParagraphStyle() ;
    }

    std::deque<int> styles ;    // our styles inheritance
    styles.push_back(style) ;

    while(mParagraphStyles[style].basedon.length() != 0)
    {
        style = FindParagraphStyle(mParagraphStyles[style].basedon) ;
        if(style < 0 || std::find(styles.begin(), styles.end(), style) != styles.end())
        {
            break ;
        }
        styles.push_front(style) ;
    }

    sDOCXParagraphStyle pstyle = mParagraphStyles[styles[0]] ;
    for(size_t loop = 1 ; loop < styles.size(); loop++)
    {
        // check for font overrides
        if(mParagraphStyles[styles[loop]].asciifont != "")
        {
            pstyle.asciifont = mParagraphStyles[styles[loop]].asciifont ;
        }
        if(mParagraphStyles[styles[loop]].ansifont != "")
        {
            pstyle.ansifont = mParagraphStyles[styles[loop]].ansifont ;
        }
        if(mParagraphStyles[styles[loop]].asciifont != "")
        {
            pstyle.csfont = mParagraphStyles[styles[loop]].csfont ;
        }

        // check for spacing overrides
        if(mParagraphStyles[styles[loop]].before != "")
        {
            pstyle.before = mParagraphStyles[styles[loop]].before ;
        }
        if(mParagraphStyles[styles[loop]].after != "")
        {
            pstyle.after = mParagraphStyles[styles[loop]].after ;
        }
        if(mParagraphStyles[styles[loop]].linespace != "")
        {
            pstyle.linespace = mParagraphStyles[styles[loop]].linespace ;
        }
        if(mParagraphStyles[styles[loop]].linetype != "")
        {
            pstyle.linetype = mParagraphStyles[styles[loop]].linetype ;
        }
        if(mParagraphStyles[styles[loop]].outlinelevel != "")
        {
            pstyle.outlinelevel = mParagraphStyles[styles[loop]].outlinelevel ;
        }

        // indents
        if(mParagraphStyles[styles[loop]].left != "")
        {
            pstyle.left = mParagraphStyles[styles[loop]].left ;
        }
        if(mParagraphStyles[styles[loop]].right != "")
        {
            pstyle.right = mParagraphStyles[styles[loop]].right ;
        }
        if(mParagraphStyles[styles[loop]].hanging != "")
        {
            pstyle.hanging = mParagraphStyles[styles[loop]].hanging ;
        }
        if(mParagraphStyles[styles[loop]].firstline != "")
        {
            pstyle.firstline = mParagraphStyles[styles[loop]].firstline ;
        }

        // justification
        if(mParagraphStyles[styles[loop]].justify != "")
        {
            pstyle.justify = mParagraphStyles[styles[loop]].justify ;
        }

        // custom tab stops -- a derived style's own tabs replace the
        // base style's wholesale, they don't merge stop-by-stop
        if(!mParagraphStyles[styles[loop]].tabs.empty())
        {
            pstyle.tabs = mParagraphStyles[styles[loop]].tabs ;
        }

        // character properties - font size
        if(mParagraphStyles[styles[loop]].charprops.size != "")
        {
            pstyle.charprops.size = mParagraphStyles[styles[loop]].charprops.size ;
        }
        if(mParagraphStyles[styles[loop]].charprops.cssize != "")
        {
            pstyle.charprops.cssize = mParagraphStyles[styles[loop]].charprops.cssize ;
        }

        // character properties - attributes (xor with previous value)
        pstyle.charprops.bold = mParagraphStyles[styles[loop]].charprops.bold ^ mParagraphStyles[styles[loop - 1]].charprops.bold ;
        pstyle.charprops.italics = mParagraphStyles[styles[loop]].charprops.italics ^ mParagraphStyles[styles[loop - 1]].charprops.italics ;
        pstyle.charprops.underline = mParagraphStyles[styles[loop]].charprops.underline ^ mParagraphStyles[styles[loop - 1]].charprops.underline ;
        pstyle.charprops.strikethrough = mParagraphStyles[styles[loop]].charprops.strikethrough ^ mParagraphStyles[styles[loop - 1]].charprops.strikethrough ;
        pstyle.charprops.superscript = mParagraphStyles[styles[loop]].charprops.superscript ^ mParagraphStyles[styles[loop - 1]].charprops.superscript ;
        pstyle.charprops.subscript = mParagraphStyles[styles[loop]].charprops.subscript ^ mParagraphStyles[styles[loop - 1]].charprops.subscript ;
        pstyle.charprops.smallcaps = mParagraphStyles[styles[loop]].charprops.smallcaps ^ mParagraphStyles[styles[loop - 1]].charprops.smallcaps ;
        pstyle.charprops.shadow = mParagraphStyles[styles[loop]].charprops.shadow ^ mParagraphStyles[styles[loop - 1]].charprops.shadow ;
    }

    return pstyle ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  style [in] index into mCharacterStyles for the leaf style
///
/// @return merged character style with all inherited properties resolved
///
/// @brief
/// Walk the basedOn chain for a character style, collecting all ancestor
/// styles, then merge from root to leaf. Font size overrides when
/// non-empty. Boolean attributes use XOR to toggle inheritance.
/// The chain ends at a missing base style or at one already in it.
///
/////////////////////////////////////////////////////////////////////////////
sDOCXCharacterStyle cDOCXFile::MergeCharacterStyles(int style)
{
    std::deque<int> styles ;    // our styles inheritance
    styles.push_back(style) ;

    while(mCharacterStyles[style].basedon.length() != 0)
    {
        style = FindCharacterStyle(mCharacterStyles[style].basedon) ;
        if(style < 0 || std::find(styles.begin(), styles.end(), style) != styles.end())
        {
            break ;
        }
        styles.push_front(style) ;
    }

    sDOCXCharacterStyle cstyle = mCharacterStyles[styles[0]] ;
    for(size_t loop = 1 ; loop < styles.size(); loop++)
    {
        // character properties - font size
        if(mCharacterStyles[styles[loop]].charprops.size != "")
        {
            cstyle.charprops.size = mCharacterStyles[styles[loop]].charprops.size ;
        }
        if(mCharacterStyles[styles[loop]].charprops.cssize != "")
        {
            cstyle.charprops.cssize = mCharacterStyles[styles[loop]].charprops.cssize ;
        }

        // character properties - attributes (xor with previous value)
        cstyle.charprops.bold = mCharacterStyles[styles[loop]].charprops.bold ^ mCharacterStyles[styles[loop - 1]].charprops.bold ;
        cstyle.charprops.italics = mCharacterStyles[styles[loop]].charprops.italics ^ mCharacterStyles[styles[loop - 1]].charprops.italics ;
        cstyle.charprops.underline = mCharacterStyles[styles[loop]].charprops.underline ^ mCharacterStyles[styles[loop - 1]].charprops.underline ;
        cstyle.charprops.strikethrough = mCharacterStyles[styles[loop]].charprops.strikethrough ^ mCharacterStyles[styles[loop - 1]].charprops.strikethrough ;
        cstyle.charprops.superscript = mCharacterStyles[styles[loop]].charprops.superscript ^ mCharacterStyles[styles[loop - 1]].charprops.superscript ;
        cstyle.charprops.subscript = mCharacterStyles[styles[loop]].charprops.subscript ^ mCharacterStyles[styles[loop - 1]].charprops.subscript ;
        cstyle.charprops.smallcaps = mCharacterStyles[styles[loop]].charprops.smallcaps ^ mCharacterStyles[styles[loop - 1]].charprops.smallcaps ;
        cstyle.charprops.shadow = mCharacterStyles[styles[loop]].charprops.shadow ^ mCharacterStyles[styles[loop - 1]].charprops.shadow ;
    }

    return cstyle ;
}




/////////////////////////////////////////////////////////////////////////////
///
/// @param  pstyle [in] merged paragraph style
/// @param  cstyle [in] merged character style
///
/// @return final paragraph style with character style overrides applied
///
/// @brief
/// Merge a character style into a paragraph style. Font size overrides
/// when non-empty. Boolean attributes use XOR between the two styles.
///
/////////////////////////////////////////////////////////////////////////////
sDOCXParagraphStyle cDOCXFile::MergeStyles(sDOCXParagraphStyle &pstyle, sDOCXCharacterStyle &cstyle)
{
    sDOCXParagraphStyle finalstyle = pstyle ;

    // character properties - font size
    if(cstyle.charprops.size != "")
    {
        finalstyle.charprops.size = cstyle.charprops.size ;
    }
    if(cstyle.charprops.cssize != "")
    {
        finalstyle.charprops.cssize = cstyle.charprops.cssize ;
    }

    // character properties - attributes (xor with previous value)
    finalstyle.charprops.bold = cstyle.charprops.bold ^ pstyle.charprops.bold ;
    finalstyle.charprops.italics = cstyle.charprops.italics ^ pstyle.charprops.italics ;
    finalstyle.charprops.underline = cstyle.charprops.underline ^ pstyle.charprops.underline ;
    finalstyle.charprops.strikethrough = cstyle.charprops.strikethrough ^ pstyle.charprops.strikethrough ;
    finalstyle.charprops.superscript = cstyle.charprops.subscript ^ pstyle.charprops.superscript ;
    finalstyle.charprops.subscript = cstyle.charprops.subscript ^ pstyle.charprops.subscript ;
    finalstyle.charprops.smallcaps = cstyle.charprops.smallcaps ^ pstyle.charprops.smallcaps ;
    finalstyle.charprops.shadow = cstyle.charprops.shadow ^ pstyle.charprops.shadow ;

    return finalstyle ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:sectPr XML node
///
/// @return nothing
///
/// @brief
/// Read section properties (page size, margins, header/footer margins)
/// from the w:sectPr XML node and emit corresponding WordStar dot
/// commands (.po, .rm, .mt, .mb, .hm, .fm).
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::HandleSection(pugi::xml_node node)
{
    // headers and footers here

    std::string temp ;
    int left = 0 ;
//    int height = 0 ;
    int width = 0 ;
    temp = node.child("w:pgSz").attribute("w:w").value() ;
    if(!temp.empty())
    {
        width = atoi(temp.c_str()) ;
    }

    temp = node.child("w:pgSz").attribute("w:h").value() ;
    {
//        height = atoi(temp.c_str()) ;
    }

    temp = node.child("w:pgMar").attribute("w:left").value() ;
    if(!temp.empty())
    {
        left = atoi(temp.c_str()) ;
        double in = atof(temp.c_str()) / TWIPSPERINCH ;
        std::string out ;
        out = string_sprintf(".po %.2fi\n", in) ;
        mDocument->Insert(out) ;
    }

    temp = node.child("w:pgMar").attribute("w:right").value() ;
    if(!temp.empty())
    {
        double in = width - left - atoi(temp.c_str()) ;
        in = in / TWIPSPERINCH ;
        std::string out ;
        out = string_sprintf(".rm %.2fi\n", in) ;
        mDocument->Insert(out) ;
    }

    temp = node.child("w:pgMar").attribute("w:top").value() ;
    if(!temp.empty())
    {
        double in = atof(temp.c_str()) / TWIPSPERINCH ;
        std::string out ;
        out = string_sprintf(".mt %.2fi\n", in) ;
        mDocument->Insert(out) ;
    }

    temp = node.child("w:pgMar").attribute("w:bottom").value() ;
    if(!temp.empty())
    {
        double in = atof(temp.c_str()) / TWIPSPERINCH ;
        std::string out ;
        out = string_sprintf(".mb %.2fi\n", in) ;
        mDocument->Insert(out) ;
    }

    temp = node.child("w:pgMar").attribute("w:header").value() ;
    if(!temp.empty())
    {
        double in = atof(temp.c_str()) / TWIPSPERINCH ;
        std::string out ;
        out = string_sprintf(".hm %.2fi\n", in) ;
        mDocument->Insert(out) ;
    }

    temp = node.child("w:pgMar").attribute("w:footer").value() ;
    if(!temp.empty())
    {
        double in = atof(temp.c_str()) / TWIPSPERINCH ;
        std::string out ;
        out = string_sprintf(".fm %.2fi\n", in) ;
        mDocument->Insert(out) ;
    }

    temp = node.child("w:pgMar").attribute("w:gutter").value() ;
    if(!temp.empty())
    {
//        double in = atof(temp.c_str()) / TWIPSPERINCH ;
//        std::string out ;
//        out = string_sprintf(".lm %.2fi\n", in) ;
//        mDocument->Insert(out) ;
    }


}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:p XML node for inline overrides
/// @param  run [in] the current w:r run node (unused)
/// @param  style [in] resolved paragraph style
///
/// @return nothing
///
/// @brief
/// Emit paragraph spacing dot commands (.psb, .psa, .ls) when the
/// current paragraph spacing differs from the previous. Checks for
/// inline overrides in the paragraph's w:pPr node.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::EmitParagraphSpace(pugi::xml_node &node, pugi::xml_node run, sDOCXParagraphStyle &style)
{
    UNUSED_ARGUMENT(run) ;

    // get the space before and after from the paragraph style
    std::string stylename = node.child("w:pPr").child("w:pStyle").attribute("w:val").value() ;

    int spacebefore = atoi(style.before.c_str()) ;
    int spaceafter = atoi(style.after.c_str()) ;
    int linespace = atoi(style.linespace.c_str()) ;
    std::string linetype = style.linetype ;


    // see if there are overrides in this paragraph
    std::string temp ;
    temp = node.child("w:pPr").child("w:spacing").attribute("w:before").value() ;
    if(!temp.empty())
    {
        spacebefore = atoi(temp.c_str()) ;
    }
    temp = node.child("w:pPr").child("w:spacing").attribute("w:after").value() ;
    if(!temp.empty())
    {
        spaceafter = atoi(temp.c_str()) ;
    }
    temp = node.child("w:pPr").child("w:spacing").attribute("w:line").value() ;
    if(!temp.empty())
    {
        linespace = atoi(temp.c_str()) ;
    }
    temp = node.child("w:pPr").child("w:spacing").attribute("w:lineRule").value() ;
    if(!temp.empty())
    {
        linetype = temp.c_str() ;
    }

    if((spacebefore != mSpaceBefore) && !style.before.empty())
    {
        double before = static_cast<double>(spacebefore) / TWIPSPERINCH ;
        std::string out ;
        out = string_sprintf(".psb %.2fi\n", before) ;

        mDocument->Insert(out) ;
        mSpaceBefore = spacebefore ;
    }

    if((spaceafter != mSpaceAfter) && !style.after.empty())
    {
        double after = static_cast<double>(spaceafter) / TWIPSPERINCH ;
        std::string out ;
        out = string_sprintf(".psa %.2fi\n", after) ;

        mDocument->Insert(out) ;
        mSpaceAfter = spaceafter ;
    }

    bool changels = false ;
    if((linespace != mLineSpace) && !style.linespace.empty())
    {
        changels = true ;
    }
    if((linetype != mLineType) && !style.linetype.empty())
    {
        changels = true ;
    }
    if(changels)
    {
        if(linetype == "auto")
        {
            double ls = linespace / 240.0 ;
            std::string out ;
            out = string_sprintf(".ls %.2fi\n", ls) ;

            mDocument->Insert(out) ;
            mLineSpace = linespace ;
            mLineType = linetype ;
        }
        else
        {
            /// @todo not quite sure what to do here, so duplicating the above
            double ls = linespace / 240.0 ;
            std::string out ;
            out = string_sprintf(".ls %.2fi\n", ls) ;

            mDocument->Insert(out) ;
            mLineSpace = linespace ;
            mLineType = linetype ;
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:p XML node (unused)
/// @param  run [in] the current w:r run node for inline font overrides
/// @param  style [in] resolved paragraph style for default font
///
/// @return nothing
///
/// @brief
/// Emit a font change if the current run's font name or size differs
/// from the active font. Checks inline run properties for w:rFonts and
/// w:sz overrides, then calls InsertFont() when changed.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::EmitFont(pugi::xml_node &node, pugi::xml_node run, sDOCXParagraphStyle &style)
{
    UNUSED_ARGUMENT(node) ;
    std::string fname = style.asciifont ;
    double fsize = atof(style.charprops.size.c_str()) / 2.0 ;

    std::string temp ;
    temp = run.child("w:rPr").child("w:rFonts").attribute("w:ascii").value() ;
    if(!temp.empty())
    {
        fname = temp ;
    }
    temp = run.child("w:rPr").child("w:sz").attribute("w:val").value() ;
    if(!temp.empty())
    {
        fsize = atof(temp.c_str()) / 2.0 ;
    }

    bool newfont = false ;

    if(!fname.empty())
    {
        if(fname != mFontName)
        {
            mFontName = fname ;
            newfont = true ;
        }
    }

    if(fsize != 0 && !style.charprops.size.empty())
    {
        if(fsize != mFontSize)
        {
            mFontSize = fsize ;
            newfont = true ;
        }
    }

    if(newfont)
    {
        sInternalFonts font ;

        font.name = mFontName ;
        font.size = mFontSize ;
        font.haveWSFont = false ;

        mDocument->InsertFont(font) ;
        if(font.name.empty())
        {
            font.name = mActiveFont.name ;
        }
        mActiveFont = font ;
    }
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:p XML node (unused)
/// @param  run [in] the current w:r run node for inline attribute overrides
/// @param  style [in] resolved paragraph style for base attributes
///
/// @return nothing
///
/// @brief
/// Emit text attribute toggles (bold, italic, underline, strikethrough,
/// superscript, subscript, smallcaps, shadow). XORs the style attributes
/// with inline run properties, then toggles any attributes that differ
/// from the current state.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::EmitAttributes(pugi::xml_node &node, pugi::xml_node run, sDOCXParagraphStyle &style)
{
    UNUSED_ARGUMENT(node) ;
    // get the styles attributes
    bool bold = style.charprops.bold ;
    bool italics = style.charprops.italics ;
    bool underline = style.charprops.underline ;
    bool strikethrough = style.charprops.strikethrough ;
    bool superscript = style.charprops.superscript ;
    bool subscript = style.charprops.subscript ;
    bool smallcaps = style.charprops.smallcaps ;
    bool shadow = style.charprops.shadow ;

    // and xor with the runs attributes
    pugi::xml_node attr ;

    attr = run.child("w:rPr").child("w:b") ;
    if(attr)
    {
        bold = true ^ bold ;
    }
    else
    {
        bold = false ^ bold ;
    }

    attr = run.child("w:rPr").child("w:i") ;
    if(attr)
    {
        italics = true ^ italics ;
    }
    else
    {
        italics = false ^ italics ;
    }

    attr = run.child("w:rPr").child("w:u") ;
    if(attr)
    {
        underline = true ^ underline ;
    }
    else
    {
        underline = false ^ underline ;
    }

    std::string val = run.child("w:rPr").child("w:strike").attribute("w:val").value() ;
    if(val == "true")
    {
        strikethrough = true ^ strikethrough ;
    }
    else
    {
        strikethrough = false ^ strikethrough ;
    }

    val = run.child("w:rPr").child("w:vertAlign").attribute("w:val").value() ;
    if(val == "superscript")
    {
        superscript = true ^ superscript;
    }
    else
    {
        superscript = false ^ superscript ;
    }

    if(val == "subscript")
    {
        subscript = true ^ subscript ;
    }
    else
    {
        subscript = false ^ subscript ;
    }

    val = run.child("w:rPr").child("w:smallCaps").attribute("w:val").value() ;
    if(val == "true")
    {
        smallcaps = true ^ smallcaps ;
    }
    else
    {
        smallcaps = false ^ smallcaps ;
    }

    val = run.child("w:rPr").child("w:shadow").attribute("w:val").value() ;
    if(val == "true")
    {
        shadow = true ^ shadow ;
    }
    else
    {
        shadow = false ^ shadow ;
    }

    // apply attributes
    if(mBold != bold)
    {
        mDocument->BeginBold() ;
        mBold = bold ;
    }

    if(mItalics != italics)
    {
        mDocument->BeginItalics() ;
        mItalics = italics ;
    }

    if(mUnderline != underline)
    {
        mDocument->BeginUnderline() ;
        mUnderline = underline ;
    }

    if(mStrikethrough != strikethrough)
    {
        mDocument->BeginStrikeThrough() ;
        mStrikethrough = strikethrough ;
    }

    if(mSuperscript != superscript)
    {
        mDocument->BeginSuperscript() ;
        mSuperscript = superscript ;
    }

    if(mSubscript != subscript)
    {
        mDocument->BeginSubscript() ;
        mSubscript = subscript ;
    }

    if(mSmallcaps != smallcaps)
    {
//        mDocument->BeginBold() ;
        mSmallcaps = smallcaps ;
    }

    if(mShadow != shadow)
    {
//        mDocument->Begin() ;
        mShadow = shadow ;
    }

}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:p XML node for inline justification override
/// @param  run [in] the current w:r run node (unused)
/// @param  style [in] resolved paragraph style for default justification
///
/// @return nothing
///
/// @brief
/// Emit justification changes. Maps DOCX justification values (both,
/// right, center, left) to WordStar justification commands and emits
/// when changed.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::EmitJustify(pugi::xml_node &node, pugi::xml_node run, sDOCXParagraphStyle &style)
{
    UNUSED_ARGUMENT(run) ;
    std::string tmp = node.child("w:pPr").child("w:jc").attribute("w:val").value() ;
    if(tmp.empty())
    {
        tmp = style.justify ;
    }

    eJustification align = JUST_LEFT ;

    if(tmp == "both")
    {
        align = JUST_JUST ;
    }
    else if(tmp == "right")
    {
        align = JUST_RIGHT ;
    }
    else if(tmp == "center")
    {
        align = JUST_CENTER ;
    }
    else
    {
        align = JUST_LEFT ;
    }

    if(align != mAlign)
    {
        switch(align)
        {
            case JUST_JUST :
                mDocument->BeginJustify() ;
                break ;

            case JUST_CENTER :
                mDocument->BeginCenter() ;
                break ;

            case JUST_RIGHT :
                mDocument->BeginRight() ;
                break ;

            case JUST_LEFT :
                mDocument->BeginLeft() ;
                break ;
        }

        mAlign = align ;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Insert a WordStar page break dot command (.pa) into the document, on a
/// line of its own.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::EmitPage(void)
{
    POSITION_T start, end ;
    POSITION_T position = mDocument->GetPosition() ;
    mDocument->GetParagraphStartandEnd(mDocument->GetParagraphFromPosition(position), start, end) ;
    if(position > start)
    {
        mDocument->Insert(HARD_RETURN) ;
    }
    mDocument->Insert(".pa\n") ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:p XML node for inline indent overrides
/// @param  run [in] the current w:r run node (unused)
/// @param  style [in] resolved paragraph style for default indents
///
/// @return nothing
///
/// @brief
/// Emit first-line indent changes as a .pm dot command. Checks for
/// inline w:firstLine override and emits when the value differs from
/// the current state.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::EmitIndent(pugi::xml_node &node, pugi::xml_node run, sDOCXParagraphStyle &style)
{
    UNUSED_ARGUMENT(run) ;
//    double left = atof(style.left.c_str()) ;
//    double right = atof(style.right.c_str()) ;
    double firstline = atof(style.firstline.c_str()) ;
/*
    // 2006 spec says 'left' 2011 spec says 'start'
    std::string tmp = node.child("w:pPr").child("w:ind").attribute("w:left").value() ;
    if(tmp.empty())
    {
        tmp = node.child("w:pPr").child("w:ind").attribute("w:start").value() ;
    }
    if(!tmp.empty())
    {
        left = atof(tmp.c_str()) ;
        space = space / TWIPSPERINCH ;

        std::string out = string_sprintf(".lm %.2fi\n", space) ;
        mDocument->Insert(out) ;
    }

    // 2006 spec says 'right' 2011 spec says 'end'
    tmp = node.child("w:pPr").child("w:ind").attribute("w:right").value() ;
    if(tmp.empty())
    {
        tmp = node.child("w:pPr").child("w:ind").attribute("w:end").value() ;
    }
    if(!tmp.empty())
    {
        right = atof(tmp.c_str()) ;
        space = space / TWIPSPERINCH ;

        std::string out = string_sprintf(".rm %.2fi\n", space) ;
        mDocument->Insert(out) ;
    }


    tmp = node.child("w:pPr").child("w:ind").attribute("w:hanging").value() ;
    if(!tmp.empty())
    {
        ///< @todo hanging
    }
*/
    std::string tmp = node.child("w:pPr").child("w:ind").attribute("w:firstLine").value() ;
    if(!tmp.empty())
    {
        firstline = atof(tmp.c_str()) ;
    }

    if((firstline != mFirstline) && !style.firstline.empty())
    {
        double space = firstline / TWIPSPERINCH ;

        std::string out = string_sprintf(".pm %.2fi\n", space) ;
        mDocument->Insert(out) ;
        mFirstline = firstline ;
    }
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:p XML node for inline tab-stop overrides
/// @param  style [in] resolved paragraph style carrying any style-level tabs
///
/// @return nothing
///
/// @brief
/// Emit a .tb dot command for custom tab stops (w:pPr/w:tabs), when the
/// paragraph or its style define any and they differ from the last ones
/// emitted. A paragraph with no explicit tabs of its own, and no inherited
/// style tabs, is left alone rather than reverting to a default -- the
/// same simplification EmitIndent already makes for indents.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::EmitTabs(pugi::xml_node &node, sDOCXParagraphStyle &style)
{
    std::vector<sDOCXTabStop> tabs = style.tabs ;

    pugi::xml_node inlineTabs = node.child("w:pPr").child("w:tabs") ;
    if(inlineTabs)
    {
        tabs.clear() ;
        for(pugi::xml_node tab = inlineTabs.child("w:tab") ; tab ; tab = tab.next_sibling("w:tab"))
        {
            sDOCXTabStop tabstop ;
            tabstop.val = tab.attribute("w:val").value() ;
            tabstop.pos = tab.attribute("w:pos").value() ;
            tabs.push_back(tabstop) ;
        }
    }

    if(tabs.empty())
    {
        return ;
    }

    bool same = (tabs.size() == mCurrentTabs.size()) ;
    if(same)
    {
        for(size_t loop = 0 ; loop < tabs.size() ; loop++)
        {
            if(tabs[loop].pos != mCurrentTabs[loop].pos || tabs[loop].val != mCurrentTabs[loop].val)
            {
                same = false ;
                break ;
            }
        }
    }
    if(same)
    {
        return ;
    }

    std::string out = ".tb " ;
    for(const sDOCXTabStop &tab : tabs)
    {
        if(tab.val == "clear")
        {
            continue ;
        }

        double in = atof(tab.pos.c_str()) / TWIPSPERINCH ;

        std::string prefix ;
        if(tab.val == "center")
        {
            prefix = "^" ;
        }
        else if(tab.val == "right")
        {
            prefix = ">" ;
        }
        else if(tab.val == "decimal")
        {
            prefix = "#" ;
        }

        out += string_sprintf("%s%.2fi ", prefix.c_str(), in) ;
    }
    out += "\n" ;

    mDocument->Insert(out) ;
    mCurrentTabs = tabs ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  count [in] the 1-based counter value for this list item
/// @param  format [in] the w:numFmt value (decimal, bullet, lowerLetter, ...)
///
/// @return the formatted counter text, e.g. "3", "c", "iii", "III"
///
/// @brief
/// Format a numbering counter per a DOCX w:numFmt. Unrecognized formats
/// and letters past 780 (30 times z) fall back to plain decimal rather
/// than emitting nothing.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::FormatNumberingCounter(int count, const std::string &format)
{
    if(count < 1)
    {
        count = 1 ;
    }

    if((format == "lowerLetter" || format == "upperLetter") && count <= 780)
    {
        // Word's own scheme: 1-26 = a..z, 27-52 = aa..zz, 53-78 = aaa..zzz, ...
        int cycle = (count - 1) / 26 + 1 ;
        char letter = static_cast<char>('a' + ((count - 1) % 26)) ;

        std::string result(static_cast<size_t>(cycle), letter) ;
        if(format == "upperLetter")
        {
            for(char &c : result)
            {
                c = static_cast<char>(toupper(c)) ;
            }
        }
        return result ;
    }

    if(format == "lowerRoman")
    {
        return ToRomanNumeralLower(count) ;
    }
    if(format == "upperRoman")
    {
        return ToRomanNumeralUpper(count) ;
    }

    if(format == "decimalZero")
    {
        std::string result = std::to_string(count) ;
        if(result.length() < 2)
        {
            result = "0" + result ;
        }
        return result ;
    }

    // "decimal" and anything unrecognized
    return std::to_string(count) ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  node [in] the w:p XML node
///
/// @return nothing
///
/// @brief
/// Emit a literal list marker (e.g. "1. ", "b) ", "-  ") before a numbered
/// or bulleted paragraph's own text, resolved from word/numbering.xml
/// against the paragraph's w:pPr/w:numPr. WordStar has no live
/// auto-numbering field, so the marker is plain inserted text -- correct
/// once, not automatically renumbered if the source list is edited later.
/// A shallower level advancing resets any deeper levels of the same list,
/// matching Word's own outline-numbering behavior.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::EmitNumbering(pugi::xml_node &node)
{
    pugi::xml_node numPr = node.child("w:pPr").child("w:numPr") ;
    if(!numPr)
    {
        return ;
    }

    std::string numId = numPr.child("w:numId").attribute("w:val").value() ;
    if(numId.empty())
    {
        return ;
    }

    std::string ilvlstr = numPr.child("w:ilvl").attribute("w:val").value() ;
    int ilvl = ilvlstr.empty() ? 0 : atoi(ilvlstr.c_str()) ;

    auto numIt = mNumIdToAbstractId.find(numId) ;
    if(numIt == mNumIdToAbstractId.end())
    {
        return ;
    }
    auto defIt = mNumberingDefs.find(numIt->second) ;
    if(defIt == mNumberingDefs.end())
    {
        return ;
    }
    auto lvlIt = defIt->second.levels.find(ilvl) ;
    if(lvlIt == defIt->second.levels.end())
    {
        return ;
    }
    const sDOCXNumberingLevel &level = lvlIt->second ;

    if(level.format == "none")
    {
        return ;
    }

    // A shallower level advancing restarts any deeper levels of this list --
    // erase them rather than zero them, so the next use of that level applies
    // its own w:start instead of silently resuming from 0.
    for(auto it = mNumberingCounters.begin() ; it != mNumberingCounters.end() ; )
    {
        if(it->first.first == numId && it->first.second > ilvl)
        {
            it = mNumberingCounters.erase(it) ;
        }
        else
        {
            ++it ;
        }
    }

    std::pair<std::string, int> key(numId, ilvl) ;
    auto countIt = mNumberingCounters.find(key) ;
    int count = (countIt == mNumberingCounters.end()) ? level.start : countIt->second + 1 ;
    mNumberingCounters[key] = count ;

    std::string marker ;
    if(level.format == "bullet")
    {
        marker = "-  " ;    // a plain-text stand-in; the real lvlText is usually a symbol-font glyph
    }
    else
    {
        // A compound lvlText like "%1.%2." (common outline/legal numbering)
        // needs every ancestor level's own placeholder substituted with that
        // level's own current counter and its own number format, not just
        // this level's.
        std::string text = level.text ;
        bool foundOwnPlaceholder = false ;

        for(int ancestorLvl = 0 ; ancestorLvl <= ilvl ; ancestorLvl++)
        {
            int ancestorCount ;
            std::string ancestorFormat ;

            if(ancestorLvl == ilvl)
            {
                ancestorCount = count ;
                ancestorFormat = level.format ;
            }
            else
            {
                std::pair<std::string, int> ancestorKey(numId, ancestorLvl) ;
                auto ancestorCountIt = mNumberingCounters.find(ancestorKey) ;
                auto ancestorLvlIt = defIt->second.levels.find(ancestorLvl) ;
                if(ancestorCountIt == mNumberingCounters.end() || ancestorLvlIt == defIt->second.levels.end())
                {
                    continue ;    // that ancestor level was never actually used -- leave its placeholder as-is
                }
                ancestorCount = ancestorCountIt->second ;
                ancestorFormat = ancestorLvlIt->second.format ;
            }

            std::string placeholder = string_sprintf("%%%d", ancestorLvl + 1) ;
            size_t pos = text.find(placeholder) ;
            if(pos != std::string::npos)
            {
                text.replace(pos, placeholder.length(), FormatNumberingCounter(ancestorCount, ancestorFormat)) ;
                if(ancestorLvl == ilvl)
                {
                    foundOwnPlaceholder = true ;
                }
            }
        }

        marker = foundOwnPlaceholder ? (text + "  ") : (FormatNumberingCounter(count, level.format) + ".  ") ;
    }

    mDocument->Insert(marker) ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  numbering [in] the root w:numbering node from word/numbering.xml
///
/// @return nothing
///
/// @brief
/// Parse abstract numbering definitions (w:abstractNum, one per w:lvl) and
/// the w:num -> w:abstractNumId mapping that paragraphs' w:numId values
/// resolve through.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::ParseNumbering(pugi::xml_node numbering)
{
    for(pugi::xml_node abstractNum = numbering.child("w:abstractNum") ; abstractNum ; abstractNum = abstractNum.next_sibling("w:abstractNum"))
    {
        std::string abstractId = abstractNum.attribute("w:abstractNumId").value() ;

        sDOCXNumberingDefinition def ;
        for(pugi::xml_node lvl = abstractNum.child("w:lvl") ; lvl ; lvl = lvl.next_sibling("w:lvl"))
        {
            int ilvl = atoi(lvl.attribute("w:ilvl").value()) ;

            sDOCXNumberingLevel level ;
            level.format = lvl.child("w:numFmt").attribute("w:val").value() ;
            level.text = lvl.child("w:lvlText").attribute("w:val").value() ;

            std::string startstr = lvl.child("w:start").attribute("w:val").value() ;
            level.start = startstr.empty() ? 1 : std::min(atoi(startstr.c_str()), 32767) ;

            def.levels[ilvl] = level ;
        }

        mNumberingDefs[abstractId] = def ;
    }

    for(pugi::xml_node num = numbering.child("w:num") ; num ; num = num.next_sibling("w:num"))
    {
        std::string numId = num.attribute("w:numId").value() ;
        std::string abstractId = num.child("w:abstractNumId").attribute("w:val").value() ;
        mNumIdToAbstractId[numId] = abstractId ;
    }
}



//=============================================================================
// DOCX writing (Save As Word)
//
// Walks the document exactly the way cRTFWriter does (see rtf/write/rtfwriter.cpp):
// one pass over GetNumberofParagraphs()/GetParagraphText(), dot-command paragraphs
// update running formatting state, text paragraphs are emitted as one <w:p> each
// with that state applied to w:pPr (OOXML has no persistent state between
// paragraphs the way RTF control words do, so it's re-applied every time).
// Character-level formatting is scanned the same way CreateText() does: MARKER_CHAR
// bytes trigger GetControlChar()/GetFont()/GetColor() lookups that flip the current
// run's attributes.
//
// First-cut scope (see WordTsar macOS roadmap): plain paragraphs/runs, character
// formatting (bold/italic/underline/strikethrough/super/subscript/font/color),
// paragraph justification/indent/spacing, page size/margins, page breaks.
// Tables, headers/footers, columns, indexing and other dot commands are not
// translated -- unrecognized dot commands are silently skipped rather than
// producing broken output.
//=============================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] RGB color to format
///
/// @return 6-digit uppercase hex string (RRGGBB), "000000" for the default sentinel
///
/// @brief
/// Formats a document color as a DOCX w:color hex value.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::ColorToHex(sSeqRGBColor &color)
{
    if (color.IsDefault())
    {
        return "000000" ;
    }

    char buf[8] ;
    snprintf(buf, sizeof(buf), "%02X%02X%02X",
             static_cast<unsigned char>(color.red),
             static_cast<unsigned char>(color.green),
             static_cast<unsigned char>(color.blue)) ;
    return std::string(buf) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  paragraph [in] the w:p node to append the run to
/// @param  buffer [in/out] accumulated run text; cleared after flushing
///
/// @return nothing
///
/// @brief
/// Emits the buffered text as a single w:r run with rPr reflecting the
/// current character-formatting state (mWBold, mWItalics, etc.), then
/// clears the buffer. No-op if the buffer is empty.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::FlushRun(pugi::xml_node &paragraph, std::string &buffer)
{
    if (buffer.empty())
    {
        return ;
    }

    pugi::xml_node run = paragraph.append_child("w:r") ;
    pugi::xml_node rPr = run.append_child("w:rPr") ;

    if (!mWFontName.empty())
    {
        pugi::xml_node rFonts = rPr.append_child("w:rFonts") ;
        rFonts.append_attribute("w:ascii") = mWFontName.c_str() ;
        rFonts.append_attribute("w:hAnsi") = mWFontName.c_str() ;
    }
    if (mWBold)
    {
        rPr.append_child("w:b") ;
    }
    if (mWItalics)
    {
        rPr.append_child("w:i") ;
    }
    if (mWStrikethrough)
    {
        rPr.append_child("w:strike") ;
    }
    if (!mWColor.IsDefault())
    {
        rPr.append_child("w:color").append_attribute("w:val") = ColorToHex(mWColor).c_str() ;
    }
    if (mWFontSize > 0.0)
    {
        rPr.append_child("w:sz").append_attribute("w:val") = static_cast<int>(mWFontSize * 2.0) ;
    }
    if (mWUnderline)
    {
        rPr.append_child("w:u").append_attribute("w:val") = "single" ;
    }
    if (mWSuperscript)
    {
        rPr.append_child("w:vertAlign").append_attribute("w:val") = "superscript" ;
    }
    else if (mWSubscript)
    {
        rPr.append_child("w:vertAlign").append_attribute("w:val") = "subscript" ;
    }

    if (!rPr.first_child())
    {
        run.remove_child(rPr) ;
    }

    pugi::xml_node t = run.append_child("w:t") ;
    t.append_attribute("xml:space") = "preserve" ;
    t.text().set(buffer.c_str()) ;

    buffer.clear() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  body [in] the w:body node to append the paragraph to
/// @param  text [in] the paragraph's text (including embedded MARKER_CHAR
///                    control bytes), trailing newline stripped in place
///
/// @return nothing
///
/// @brief
/// Emits one text paragraph as a w:p element: paragraph properties from the
/// current running state (justification/indent/spacing), then one or more
/// w:r runs built by scanning the text for MARKER_CHAR-coded style toggles,
/// tabs, font changes, and color changes -- the same control-byte protocol
/// cRTFWriter::CreateText() reads.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::SaveParagraph(pugi::xml_node &body, std::string &text)
{
    // GetParagraphText() includes the trailing paragraph terminator; strip it
    // so it doesn't end up as a stray run of text.
    while (!text.empty() && (text.back() == '\n' || text.back() == static_cast<char>(HARD_RETURN)))
    {
        text.pop_back() ;
    }

    pugi::xml_node para = body.append_child("w:p") ;

    pugi::xml_node pPr = para.append_child("w:pPr") ;

    if (!mWTabs.empty())
    {
        pugi::xml_node tabs = pPr.append_child("w:tabs") ;
        for (const sDOCXTabStop &stop : mWTabs)
        {
            pugi::xml_node tab = tabs.append_child("w:tab") ;
            tab.append_attribute("w:val") = stop.val.c_str() ;
            tab.append_attribute("w:pos") = stop.pos.c_str() ;
        }
        mWTabs.clear() ;
    }

    if (mWSpaceBefore != 0 || mWSpaceAfter != 0 || mWLineSpaceMult > 0.0 || mWLineHeight > 0.0)
    {
        pugi::xml_node spacing = pPr.append_child("w:spacing") ;
        if (mWSpaceBefore != 0)
        {
            spacing.append_attribute("w:before") = mWSpaceBefore ;
        }
        if (mWSpaceAfter != 0)
        {
            spacing.append_attribute("w:after") = mWSpaceAfter ;
        }
        if (mWLineHeight > 0.0)
        {
            // exact line height: .lh times .ls
            double multiplier = (mWLineSpaceMult > 0.0) ? mWLineSpaceMult : 1.0 ;
            spacing.append_attribute("w:line") = static_cast<int>(mWLineHeight * multiplier + 0.5) ;
            spacing.append_attribute("w:lineRule") = "exact" ;
        }
        else if (mWLineSpaceMult > 0.0)
        {
            spacing.append_attribute("w:line") = static_cast<int>(mWLineSpaceMult * 240.0) ;
            spacing.append_attribute("w:lineRule") = "auto" ;
        }
    }

    if (mWLeftMargin != 0 || mWFirstLine != 0)
    {
        pugi::xml_node ind = pPr.append_child("w:ind") ;
        if (mWLeftMargin != 0)
        {
            ind.append_attribute("w:left") = mWLeftMargin ;
        }

        // .pm is absolute from the page offset, like RTF's \fi is relative to \li:
        // relative first-line offset = .pm - .lm.
        int firstlineRelative = mWFirstLine - mWLeftMargin ;
        if (firstlineRelative > 0)
        {
            ind.append_attribute("w:firstLine") = firstlineRelative ;
        }
        else if (firstlineRelative < 0)
        {
            ind.append_attribute("w:hanging") = -firstlineRelative ;
        }
    }

    pugi::xml_node jc = pPr.append_child("w:jc") ;
    switch (mWAlign)
    {
        case JUST_CENTER :
            jc.append_attribute("w:val") = "center" ;
            break ;
        case JUST_RIGHT :
            jc.append_attribute("w:val") = "right" ;
            break ;
        case JUST_JUST :
            jc.append_attribute("w:val") = "both" ;
            break ;
        default :
            jc.append_attribute("w:val") = "left" ;
            break ;
    }

    // a ^OC or ^O] marker aligns the whole line
    bool centerLine = false ;
    bool rightLine = false ;
    std::string buffer ;
    size_t pos = 0 ;
    while (pos < text.size())
    {
        unsigned char byte = static_cast<unsigned char>(text[pos]) ;

        // in a header or footer '#' is the page number, '\#' a literal '#'
        if (mWHeaderFooterText && byte == '\\' && pos + 1 < text.size() && text[pos + 1] == '#')
        {
            buffer += '#' ;
            pos += 2 ;
            mWCurrentPosition += 2 ;
            continue ;
        }
        if (mWHeaderFooterText && byte == '#')
        {
            FlushRun(para, buffer) ;
            pugi::xml_node field = para.append_child("w:fldSimple") ;
            field.append_attribute("w:instr") = " PAGE " ;
            std::string number = "1" ;
            FlushRun(field, number) ;
            pos++ ;
            mWCurrentPosition++ ;
            continue ;
        }

        if (byte == static_cast<unsigned char>(MARKER_CHAR))
        {
            unsigned char ch = static_cast<unsigned char>(mDocument->GetControlChar(mWCurrentPosition)) ;

            // the number sequence of a note prints the note's number
            if (mWCurrentPosition == mWNoteNumberPos)
            {
                FlushRun(para, buffer) ;
                FillNoteRun(para.append_child("w:r"), mWNoteIsEndnote ? "w:endnoteRef" : "w:footnoteRef", -1) ;
            }

            switch (ch)
            {
                case STYLE_BOLD :
                    FlushRun(para, buffer) ;
                    mWBold = !mWBold ;
                    break ;

                case STYLE_ITALICS :
                    FlushRun(para, buffer) ;
                    mWItalics = !mWItalics ;
                    break ;

                case STYLE_UNDERLINE :
                    FlushRun(para, buffer) ;
                    mWUnderline = !mWUnderline ;
                    break ;

                case STYLE_STRIKETHROUGH :
                    FlushRun(para, buffer) ;
                    mWStrikethrough = !mWStrikethrough ;
                    break ;

                case STYLE_SUPERSCRIPT :
                    FlushRun(para, buffer) ;
                    mWSuperscript = !mWSuperscript ;
                    if (mWSuperscript)
                    {
                        mWSubscript = false ;
                    }
                    break ;

                case STYLE_SUBSCRIPT :
                    FlushRun(para, buffer) ;
                    mWSubscript = !mWSubscript ;
                    if (mWSubscript)
                    {
                        mWSuperscript = false ;
                    }
                    break ;

                case STYLE_TAB :
                {
                    sWSTab tab = mDocument->GetTab(mWCurrentPosition) ;
                    if (tab.type == TAB_CENTER)
                    {
                        centerLine = true ;
                    }
                    else if ((tab.type == TAB_RIGHT) || (tab.type == TAB_RIGHT1))
                    {
                        rightLine = true ;
                    }
                    else
                    {
                        FlushRun(para, buffer) ;
                        pugi::xml_node tabRun = para.append_child("w:r") ;
                        tabRun.append_child("w:tab") ;
                    }
                    break ;
                }

                case STYLE_FONT1 :
                {
                    sInternalFonts font ;
                    if (mDocument->GetFont(mWCurrentPosition, font))
                    {
                        FlushRun(para, buffer) ;
                        mWFontName = font.fontname ;
                        mWFontSize = font.size ;
                    }
                    break ;
                }

                case STYLE_INTERNAL_COLOR :
                    FlushRun(para, buffer) ;
                    mDocument->GetColor(mWCurrentPosition, mWColor) ;
                    break ;

                case STYLE_FOOTNOTE :
                case STYLE_ENDNOTE :
                    FlushRun(para, buffer) ;
                    SaveNote(para) ;
                    break ;

                default :
                    break ;
            }

            pos++ ;
            mWCurrentPosition++ ;
            continue ;
        }

        // one document position per character, however many bytes it takes
        uint32_t code = 0 ;
        size_t byteCount = DecodeUtf8CodePoint(text.data() + pos, text.size() - pos, code) ;
        buffer.append(text, pos, byteCount) ;
        pos += byteCount ;
        mWCurrentPosition++ ;
    }

    FlushRun(para, buffer) ;

    if (rightLine)
    {
        jc.attribute("w:val") = "right" ;
    }
    else if (centerLine)
    {
        jc.attribute("w:val") = "center" ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  run     [in] the w:r node to fill
/// @param  element [in] w:footnoteReference, w:endnoteReference, w:footnoteRef
///                      or w:endnoteRef
/// @param  id      [in] note id, -1 for none
///
/// @return nothing
///
/// @brief
/// Makes run a superscript note number.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::FillNoteRun(pugi::xml_node run, const char *element, int id)
{
    run.append_child("w:rPr").append_child("w:vertAlign").append_attribute("w:val") = "superscript" ;
    pugi::xml_node reference = run.append_child(element) ;
    if (id >= 0)
    {
        reference.append_attribute("w:id") = id ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  paragraph [in] the w:p node holding the note marker
///
/// @return nothing
///
/// @brief
/// Writes the footnote or endnote whose marker is at mWCurrentPosition: a
/// w:footnoteReference or w:endnoteReference run in paragraph, and a
/// w:footnote or w:endnote in mWFootnotes or mWEndnotes (created with its
/// separator notes on first use) holding the note's paragraphs, written by
/// SaveParagraph() from the note's own document. The note's number
/// sequence becomes w:footnoteRef / w:endnoteRef. Empty paragraphs at the
/// end of the note and dot command lines in it are left out.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::SaveNote(pugi::xml_node &paragraph)
{
    sNote note ;
    if (mDocument->GetNote(mWCurrentPosition, note) == false ||
        (note.kind != NOTE_KIND_FOOTNOTE && note.kind != NOTE_KIND_ENDNOTE))
    {
        return ;
    }
    cDocument content ;
    if (cWordstarFile::DecodeNote(note, content, mEditor) == false)
    {
        return ;
    }

    bool endnote = (note.kind == NOTE_KIND_ENDNOTE) ;
    pugi::xml_document &part = endnote ? mWEndnotes : mWFootnotes ;
    const char *rootName = endnote ? "w:endnotes" : "w:footnotes" ;
    const char *noteName = endnote ? "w:endnote" : "w:footnote" ;
    pugi::xml_node root = part.child(rootName) ;
    if (!root)
    {
        pugi::xml_node decl = part.append_child(pugi::node_declaration) ;
        decl.append_attribute("version") = "1.0" ;
        decl.append_attribute("encoding") = "UTF-8" ;
        decl.append_attribute("standalone") = "yes" ;
        root = part.append_child(rootName) ;
        root.append_attribute("xmlns:w") = "http://schemas.openxmlformats.org/wordprocessingml/2006/main" ;

        pugi::xml_node separator = root.append_child(noteName) ;
        separator.append_attribute("w:type") = "separator" ;
        separator.append_attribute("w:id") = -1 ;
        separator.append_child("w:p").append_child("w:r").append_child("w:separator") ;

        pugi::xml_node continuation = root.append_child(noteName) ;
        continuation.append_attribute("w:type") = "continuationSeparator" ;
        continuation.append_attribute("w:id") = 0 ;
        continuation.append_child("w:p").append_child("w:r").append_child("w:continuationSeparator") ;
    }

    int id = endnote ? ++mWEndnoteCount : ++mWFootnoteCount ;
    FillNoteRun(paragraph.append_child("w:r"), endnote ? "w:endnoteReference" : "w:footnoteReference", id) ;

    pugi::xml_node noteNode = root.append_child(noteName) ;
    noteNode.append_attribute("w:id") = id ;

    cDocument *savedDocument = mDocument ;
    POSITION_T savedPosition = mWCurrentPosition ;
    bool savedBold = mWBold ;
    bool savedItalics = mWItalics ;
    bool savedUnderline = mWUnderline ;
    bool savedStrikethrough = mWStrikethrough ;
    bool savedSuperscript = mWSuperscript ;
    bool savedSubscript = mWSubscript ;
    std::string savedFontName = mWFontName ;
    double savedFontSize = mWFontSize ;
    sSeqRGBColor savedColor = mWColor ;

    mWBold = false ;
    mWItalics = false ;
    mWUnderline = false ;
    mWStrikethrough = false ;
    mWSuperscript = false ;
    mWSubscript = false ;
    mWFontName.clear() ;
    mWFontSize = 0.0 ;
    mWColor.red = -1 ;
    mWColor.green = -1 ;
    mWColor.blue = -1 ;
    mWColor.alpha = -1 ;

    // the note starts in the notes font set in Preferences
    std::string noteFontName ;
    double noteFontSize = 0.0 ;
    if (mEditor != nullptr && mEditor->GetLayout() != nullptr &&
        mEditor->GetLayout()->GetNoteFont(note.kind, noteFontName, noteFontSize))
    {
        mWFontName = noteFontName ;
        mWFontSize = noteFontSize ;
    }

    mDocument = &content ;
    mWNoteIsEndnote = endnote ;
    mWNoteNumberPos = -1 ;
    for (POSITION_T pos = 0; pos < content.GetTextSize(); pos++)
    {
        if (content.GetControlChar(pos) == STYLE_RAW_SEQUENCE)
        {
            mWNoteNumberPos = pos ;
            break ;
        }
    }

    // a paragraph holding only white space and kept WordStar bytes prints nothing
    auto blank = [&content](PARAGRAPH_T para)
    {
        POSITION_T start, end ;
        content.GetParagraphStartandEnd(para, start, end) ;
        if (end <= start)
        {
            return true ;
        }
        std::string text = content.GetParagraphText(para) ;
        for (size_t i = 0; i < text.size(); i++)
        {
            unsigned char byte = static_cast<unsigned char>(text[i]) ;
            eModifiers control = content.GetControlChar(start + static_cast<POSITION_T>(i)) ;
            bool kept = byte == static_cast<unsigned char>(MARKER_CHAR) &&
                        (control == STYLE_RAW_BYTE || control == STYLE_RAW_SEQUENCE) ;
            if (!kept && byte != ' ' && byte != '\t' && byte != '\r' && byte != '\n')
            {
                return false ;
            }
        }
        return true ;
    } ;

    PARAGRAPH_T last = content.GetNumberofParagraphs() - 1 ;
    while (last > 0 && blank(last))
    {
        last-- ;
    }
    for (PARAGRAPH_T para = 0; para <= last; para++)
    {
        POSITION_T start, end ;
        std::string text = content.GetParagraphText(para) ;
        content.GetParagraphStartandEnd(para, start, end) ;
        mWCurrentPosition = start ;
        if (text.empty() || text[0] == '.')
        {
            continue ;
        }
        SaveParagraph(noteNode, text) ;
    }

    // a note without a number sequence starts with its number
    pugi::xml_node first = noteNode.child("w:p") ;
    if (mWNoteNumberPos < 0 && first)
    {
        FillNoteRun(first.insert_child_after("w:r", first.child("w:pPr")),
                    endnote ? "w:endnoteRef" : "w:footnoteRef", -1) ;
    }
    if (!first)
    {
        FillNoteRun(noteNode.append_child("w:p").append_child("w:r"),
                    endnote ? "w:endnoteRef" : "w:footnoteRef", -1) ;
    }

    mWNoteNumberPos = -1 ;
    mDocument = savedDocument ;
    mWCurrentPosition = savedPosition ;
    mWBold = savedBold ;
    mWItalics = savedItalics ;
    mWUnderline = savedUnderline ;
    mWStrikethrough = savedStrikethrough ;
    mWSuperscript = savedSuperscript ;
    mWSubscript = savedSubscript ;
    mWFontName = savedFontName ;
    mWFontSize = savedFontSize ;
    mWColor = savedColor ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  sectPr [in] the w:sectPr node
///
/// @return nothing
///
/// @brief
/// Writes w:footnotePr and w:endnotePr after the header and footer
/// references of sectPr when the document has notes: number
/// format and start from the first .f# and .e# lines, footnotes restarting
/// on each page (the default) or continuous (.f# d), endnotes continuous.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::SaveNoteProperties(pugi::xml_node &sectPr)
{
    if (mWFootnoteCount == 0 && mWEndnoteCount == 0)
    {
        return ;
    }

    char footnoteMode = 0 ;
    std::string footnoteStart ;
    std::string endnoteStart ;
    cDotCommandParser::FirstNoteNumbering(mDocument, footnoteMode, footnoteStart, endnoteStart) ;

    // number format and start: a letter starts at its place in the alphabet
    pugi::xml_node after ;
    for (pugi::xml_node child : sectPr.children())
    {
        std::string name = child.name() ;
        if (name == "w:headerReference" || name == "w:footerReference")
        {
            after = child ;
        }
    }

    auto properties = [&sectPr, &after](const char *name, const std::string &start, const char *restart)
    {
        std::string format = "decimal" ;
        long number = 1 ;
        if (!start.empty())
        {
            unsigned char first = static_cast<unsigned char>(start[0]) ;
            if (isalpha(first))
            {
                format = isupper(first) ? "upperLetter" : "lowerLetter" ;
                number = toupper(first) - 'A' + 1 ;
            }
            else
            {
                number = std::stol(start) ;
            }
        }
        pugi::xml_node pr = after ? sectPr.insert_child_after(name, after) : sectPr.prepend_child(name) ;
        after = pr ;
        pr.append_child("w:numFmt").append_attribute("w:val") = format.c_str() ;
        pr.append_child("w:numStart").append_attribute("w:val") = number ;
        pr.append_child("w:numRestart").append_attribute("w:val") = restart ;
    } ;

    properties("w:footnotePr", footnoteStart, (footnoteMode == 'D') ? "continuous" : "eachPage") ;
    properties("w:endnotePr", endnoteStart, "continuous") ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] the header / footer dot command paragraph text
/// @param  slot [in] 0-4 for .h1-.h5, 5-9 for .f1-.f5
///
/// @return nothing
///
/// @brief
/// Writes the line of a header / footer definition at mWCurrentPosition as
/// a w:p in mWHeaderFooterLines and makes it the definition of slot. The
/// line starts plain in the default font, left aligned without indents, at
/// the .lh in effect; '#' becomes a PAGE field. A definition without text
/// leaves the slot empty.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::SaveHeaderFooterLine(std::string &text, int slot)
{
    size_t textStart = 3 ;
    while (textStart < text.size() && (text[textStart] == ' ' || text[textStart] == '\t'))
    {
        textStart++ ;
    }
    std::string line = text.substr(std::min(textStart, text.size())) ;
    if (line.find_first_not_of(" \t\r\n") == std::string::npos)
    {
        mWSlots[static_cast<size_t>(slot)] = -1 ;
        return ;
    }

    POSITION_T start = mWCurrentPosition ;
    pugi::xml_node root = mWHeaderFooterLines.child("lines") ;
    if (!root)
    {
        root = mWHeaderFooterLines.append_child("lines") ;
    }
    pugi::xml_node holder = root.append_child("line") ;
    holder.append_attribute("pos") = static_cast<long long>(start) ;

    int savedLeftMargin = mWLeftMargin ;
    int savedFirstLine = mWFirstLine ;
    int savedSpaceBefore = mWSpaceBefore ;
    int savedSpaceAfter = mWSpaceAfter ;
    double savedLineSpaceMult = mWLineSpaceMult ;
    eJustification savedAlign = mWAlign ;
    bool savedBold = mWBold ;
    bool savedItalics = mWItalics ;
    bool savedUnderline = mWUnderline ;
    bool savedStrikethrough = mWStrikethrough ;
    bool savedSuperscript = mWSuperscript ;
    bool savedSubscript = mWSubscript ;
    std::string savedFontName = mWFontName ;
    double savedFontSize = mWFontSize ;
    sSeqRGBColor savedColor = mWColor ;

    mWLeftMargin = 0 ;
    mWFirstLine = 0 ;
    mWSpaceBefore = 0 ;
    mWSpaceAfter = 0 ;
    mWLineSpaceMult = 0.0 ;
    mWAlign = JUST_LEFT ;
    mWBold = false ;
    mWItalics = false ;
    mWUnderline = false ;
    mWStrikethrough = false ;
    mWSuperscript = false ;
    mWSubscript = false ;
    mWFontName.clear() ;
    mWFontSize = 0.0 ;
    mWColor.red = -1 ;
    mWColor.green = -1 ;
    mWColor.blue = -1 ;
    mWColor.alpha = -1 ;

    mWHeaderFooterText = true ;
    mWCurrentPosition = start + static_cast<POSITION_T>(textStart) ;
    SaveParagraph(holder, line) ;
    mWHeaderFooterText = false ;

    mWCurrentPosition = start ;
    mWLeftMargin = savedLeftMargin ;
    mWFirstLine = savedFirstLine ;
    mWSpaceBefore = savedSpaceBefore ;
    mWSpaceAfter = savedSpaceAfter ;
    mWLineSpaceMult = savedLineSpaceMult ;
    mWAlign = savedAlign ;
    mWBold = savedBold ;
    mWItalics = savedItalics ;
    mWUnderline = savedUnderline ;
    mWStrikethrough = savedStrikethrough ;
    mWSuperscript = savedSuperscript ;
    mWSubscript = savedSubscript ;
    mWFontName = savedFontName ;
    mWFontSize = savedFontSize ;
    mWColor = savedColor ;

    mWSlots[static_cast<size_t>(slot)] = start ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  isHeader   [in] true for word/headerN.xml, false for word/footerN.xml
/// @param  lines      [in] the w:p of each line, top first
/// @param  pageNumber [in] add a centred PAGE field line
///
/// @return the relationship id of the new part
///
/// @brief
/// Adds a header or footer part holding copies of lines to
/// mWHeaderFooterParts. A part without lines holds one empty paragraph.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::AddHeaderFooterPart(bool isHeader, const std::vector<pugi::xml_node> &lines, bool pageNumber)
{
    pugi::xml_document part ;
    pugi::xml_node decl = part.append_child(pugi::node_declaration) ;
    decl.append_attribute("version") = "1.0" ;
    decl.append_attribute("encoding") = "UTF-8" ;
    decl.append_attribute("standalone") = "yes" ;
    pugi::xml_node root = part.append_child(isHeader ? "w:hdr" : "w:ftr") ;
    root.append_attribute("xmlns:w") = "http://schemas.openxmlformats.org/wordprocessingml/2006/main" ;
    root.append_attribute("xmlns:r") = "http://schemas.openxmlformats.org/officeDocument/2006/relationships" ;

    for (const pugi::xml_node &line : lines)
    {
        root.append_copy(line) ;
    }
    if (pageNumber)
    {
        pugi::xml_node para = root.append_child("w:p") ;
        para.append_child("w:pPr").append_child("w:jc").append_attribute("w:val") = "center" ;
        pugi::xml_node field = para.append_child("w:fldSimple") ;
        field.append_attribute("w:instr") = " PAGE " ;
        field.append_child("w:r").append_child("w:t").text().set("1") ;
    }
    if (!root.child("w:p"))
    {
        root.append_child("w:p") ;
    }

    int count = 1 ;
    for (const auto &existing : mWHeaderFooterParts)
    {
        if (existing.first.rfind(isHeader ? "word/header" : "word/footer", 0) == 0)
        {
            count++ ;
        }
    }
    std::ostringstream oss ;
    part.save(oss) ;
    mWHeaderFooterParts.emplace_back(std::string(isHeader ? "word/header" : "word/footer") + std::to_string(count) + ".xml",
                                     oss.str()) ;
    return "rId" + std::to_string(3 + mWHeaderFooterParts.size()) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the content of the header and footer definitions in mWSlots, the
///         automatic page number state and the page margins, header and
///         footer distances
///
/// @brief
/// Two states with the same key give the same header and footer parts and
/// the same w:pgMar. The latest definition of a header or footer applies,
/// so a definition repeated with the same text gives the same key.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::SectionKey(void)
{
    pugi::xml_node root = mWHeaderFooterLines.child("lines") ;
    std::ostringstream key ;
    for (POSITION_T start : mWSlots)
    {
        if (start >= 0)
        {
            root.find_child_by_attribute("line", "pos", std::to_string(start).c_str()).child("w:p").print(key, "", pugi::format_raw) ;
        }
        key << '\n' ;
    }
    key << mWPageNumbers << ' ' << mWTopMargin << ' ' << mWBottomMargin << ' ' << mWPageOffset << ' '
        << mWRightMarginPos << ' ' << mWHeaderMargin << ' ' << mWFooterMargin ;
    return key.str() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// A header, footer or page number change at the top of a page applies to
/// that page: the .pa before it becomes a section break holding the
/// properties of the section it ends, and the section being written takes
/// the new definitions. A change below the top of a page waits for the
/// next .pa. A definition that gives the same SectionKey() is no change.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::SaveSectionChange(void)
{
    std::string key = SectionKey() ;
    if (!mWAtPageTop || (key == mWSectionKey))
    {
        return ;
    }
    if (mWLastBreak && !mWLastBreakIsSection)
    {
        while (mWLastBreak.first_child())
        {
            mWLastBreak.remove_child(mWLastBreak.first_child()) ;
        }
        SaveSectionProperties(mWLastBreak.append_child("w:pPr").append_child("w:sectPr"), true) ;
        mWLastBreakIsSection = true ;
    }
    mWSectionSlots = mWSlots ;
    mWSectionPageNumbers = mWPageNumbers ;
    mWSectionKey = key ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  sectPr       [in] the w:sectPr node, still without children
/// @param  sectionBreak [in] the section ends at a .pa
///
/// @return nothing
///
/// @brief
/// Writes the properties of the section being written: header and footer
/// references for the definitions in mWSectionSlots (headers from slot 1
/// down, footers from slot 1 up, the automatic page number when there is
/// no footer and .op is not in effect; an empty part when there is none
/// but an earlier section has one), the next page section type for a
/// section break, page size and margins, with the header and footer
/// distances .mt - .hm and .mb - .fm. Note properties are added by
/// BuildDocumentXml() once all notes are written.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::SaveSectionProperties(pugi::xml_node sectPr, bool sectionBreak)
{
    pugi::xml_node root = mWHeaderFooterLines.child("lines") ;
    auto line = [&root](POSITION_T start)
    {
        return root.find_child_by_attribute("line", "pos", std::to_string(start).c_str()).child("w:p") ;
    } ;

    std::vector<pugi::xml_node> headerLines ;
    std::vector<pugi::xml_node> footerLines ;
    for (int slot = 0 ; slot < HF_SLOTS / 2 ; slot++)
    {
        if (mWSectionSlots[static_cast<size_t>(slot)] >= 0)
        {
            headerLines.push_back(line(mWSectionSlots[static_cast<size_t>(slot)])) ;
        }
    }
    for (int slot = HF_SLOTS - 1 ; slot >= HF_SLOTS / 2 ; slot--)
    {
        if (mWSectionSlots[static_cast<size_t>(slot)] >= 0)
        {
            footerLines.push_back(line(mWSectionSlots[static_cast<size_t>(slot)])) ;
        }
    }

    if (!headerLines.empty() || mWHeaderWritten)
    {
        pugi::xml_node reference = sectPr.append_child("w:headerReference") ;
        reference.append_attribute("w:type") = "default" ;
        reference.append_attribute("r:id") = AddHeaderFooterPart(true, headerLines, false).c_str() ;
        mWHeaderWritten = true ;
    }
    bool pageNumber = footerLines.empty() && mWSectionPageNumbers ;
    if (!footerLines.empty() || pageNumber || mWFooterWritten)
    {
        pugi::xml_node reference = sectPr.append_child("w:footerReference") ;
        reference.append_attribute("w:type") = "default" ;
        reference.append_attribute("r:id") = AddHeaderFooterPart(false, footerLines, pageNumber).c_str() ;
        mWFooterWritten = true ;
    }

    if (sectionBreak)
    {
        sectPr.append_child("w:type").append_attribute("w:val") = "nextPage" ;
    }

    pugi::xml_node pgSz = sectPr.append_child("w:pgSz") ;
    pgSz.append_attribute("w:w") = mWPaperWidth ;
    pgSz.append_attribute("w:h") = mWPaperHeight ;

    int marginRight = mWPaperWidth - mWPageOffset - mWRightMarginPos ;
    if (marginRight < 0)
    {
        marginRight = 0 ;
    }

    pugi::xml_node pgMar = sectPr.append_child("w:pgMar") ;
    pgMar.append_attribute("w:top") = mWTopMargin ;
    pgMar.append_attribute("w:right") = marginRight ;
    pgMar.append_attribute("w:bottom") = mWBottomMargin ;
    pgMar.append_attribute("w:left") = mWPageOffset ;
    pgMar.append_attribute("w:header") = std::max(mWTopMargin - mWHeaderMargin, 0) ;
    pgMar.append_attribute("w:footer") = std::max(mWBottomMargin - mWFooterMargin, 0) ;
    pgMar.append_attribute("w:gutter") = 0 ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  body [in] the w:body node (a page break is appended here directly)
/// @param  text [in] the dot command paragraph text
///
/// @return nothing
///
/// @brief
/// Updates running paragraph/page formatting state from a WordStar dot
/// command, mirroring the subset of cRTFWriter::CreateDot() this first cut
/// supports: margins (.po/.lm/.rm/.pm/.mt/.mb), justification (.oj/.oc),
/// spacing (.psb/.psa/.ls/.lh), page breaks (.pa, emitted immediately since
/// unlike the other commands it isn't paragraph state), header and footer
/// lines (.he/.h1-.h5/.fo/.f1-.f5), their margins (.hm/.fm) and automatic
/// page numbers (.op/.pg). A header, footer or page number change makes
/// the next .pa a section break, or the last one when it is at the top of
/// a page. Comment lines
/// (../.ig) produce nothing. Anything else is silently ignored -- see the
/// file-level comment above for what's left out.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::SaveDotCommand(pugi::xml_node &body, std::string &text)
{
    std::string lowtext = text ;
    for (auto &c : lowtext)
    {
        c = static_cast<char>(tolower(static_cast<unsigned char>(c))) ;
    }

    bool incdec ;

    auto startsWith = [&](const char *prefix) -> bool
    {
        return lowtext.rfind(prefix, 0) == 0 ;
    } ;

    if (startsWith(".tb") || startsWith(".rr"))
    {
        mWTabsSet = true ;
    }

    if (startsWith(".pa"))
    {
        // a header, footer or page number change since the section began ends it here
        pugi::xml_node para = body.append_child("w:p") ;
        std::string key = SectionKey() ;
        mWLastBreakIsSection = (key != mWSectionKey) ;
        if (mWLastBreakIsSection)
        {
            SaveSectionProperties(para.append_child("w:pPr").append_child("w:sectPr"), true) ;
            mWSectionSlots = mWSlots ;
            mWSectionPageNumbers = mWPageNumbers ;
            mWSectionKey = key ;
        }
        else
        {
            para.append_child("w:r").append_child("w:br").append_attribute("w:type") = "page" ;
        }
        mWLastBreak = para ;
        mWAtPageTop = true ;
    }
    else if (lowtext.size() >= 3 && (lowtext[1] == 'h' || lowtext[1] == 'f') &&
             (lowtext[2] == (lowtext[1] == 'h' ? 'e' : 'o') || (lowtext[2] >= '1' && lowtext[2] <= '5')))
    {
        // .he/.h1-.h5, .fo/.f1-.f5; the odd and even page variants are not written
        bool sided = lowtext.size() > 3 && (lowtext[3] == 'o' || lowtext[3] == 'e') ;
        int number = (lowtext[2] >= '1' && lowtext[2] <= '5') ? lowtext[2] - '1' : 0 ;
        int slot = number + ((lowtext[1] == 'f') ? HF_SLOTS / 2 : 0) ;
        if (!sided)
        {
            SaveHeaderFooterLine(text, slot) ;
            SaveSectionChange() ;
        }
    }
    else if (startsWith(".hm") || startsWith(".fm"))
    {
        // bare number is lines of the line height
        double lineHeight = (mWLineHeight > 0.0) ? mWLineHeight : TWIPSPERINCH / 6.0 ;
        double twips = 0.0 ;
        int &margin = startsWith(".hm") ? mWHeaderMargin : mWFooterMargin ;
        if (mDocument->EvaluateMeasurement(text.substr(3), lineHeight, twips, incdec))
        {
            margin = std::max(static_cast<int>(incdec ? margin + twips : twips), 0) ;
        }
    }
    else if (startsWith(".op"))
    {
        mWPageNumbers = false ;
        SaveSectionChange() ;
    }
    else if (startsWith(".pg"))
    {
        mWPageNumbers = true ;
        SaveSectionChange() ;
    }
    else if (startsWith(".oj"))
    {
        std::string rest = text.size() > 3 ? text.substr(3) : "" ;
        char c = rest.empty() ? 0 : static_cast<char>(tolower(static_cast<unsigned char>(rest[0]))) ;
        if (c == 'c')
        {
            mWAlign = JUST_CENTER ;
        }
        else if (c == 'r')
        {
            mWAlign = JUST_RIGHT ;
        }
        else if (c == 'j')
        {
            mWAlign = JUST_JUST ;
        }
        else
        {
            mWAlign = JUST_LEFT ;
        }
    }
    else if (startsWith(".oc"))
    {
        std::string rest = text.size() > 3 ? text.substr(3) : "" ;
        size_t start = rest.find_first_not_of(" \t") ;
        std::string trimmed = (start == std::string::npos) ? "" : rest.substr(start) ;
        for (auto &c : trimmed)
        {
            c = static_cast<char>(tolower(static_cast<unsigned char>(c))) ;
        }
        mWAlign = (trimmed.rfind("off", 0) == 0) ? JUST_LEFT : JUST_CENTER ;
    }
    else if (startsWith(".lm"))
    {
        double value = mDocument->GetValueOrZero(text.substr(3), incdec) ;
        char type = mDocument->GetType(text.substr(3)) ;
        mWLeftMargin = static_cast<int>(mDocument->ConvertToTwips(value, type)) ;
    }
    else if (startsWith(".rm"))
    {
        double value = mDocument->GetValueOrZero(text.substr(3), incdec) ;
        char type = mDocument->GetType(text.substr(3)) ;
        mWRightMarginPos = static_cast<int>(mDocument->ConvertToTwips(value, type)) ;
    }
    else if (startsWith(".pm"))
    {
        double value = mDocument->GetValueOrZero(text.substr(3), incdec) ;
        char type = mDocument->GetType(text.substr(3)) ;
        mWFirstLine = static_cast<int>(mDocument->ConvertToTwips(value, type)) ;
    }
    else if (startsWith(".po"))
    {
        std::string rest = text.substr(3) ;
        if (!rest.empty() && (rest[0] == 'o' || rest[0] == 'e'))
        {
            rest = rest.substr(1) ;   // .poo/.poe (odd/even) -- treated the same as .po here
        }
        double value = mDocument->GetValueOrZero(rest, incdec) ;
        char type = mDocument->GetType(rest) ;
        mWPageOffset = static_cast<int>(mDocument->ConvertToTwips(value, type)) ;
    }
    else if (startsWith(".mt"))
    {
        double value = mDocument->GetValueOrZero(text.substr(3), incdec) ;
        char type = mDocument->GetType(text.substr(3)) ;
        mWTopMargin = static_cast<int>(mDocument->ConvertToTwips(value, type)) ;
    }
    else if (startsWith(".mb"))
    {
        double value = mDocument->GetValueOrZero(text.substr(3), incdec) ;
        char type = mDocument->GetType(text.substr(3)) ;
        mWBottomMargin = static_cast<int>(mDocument->ConvertToTwips(value, type)) ;
    }
    else if (startsWith(".psb"))
    {
        double value = mDocument->GetValueOrZero(text.substr(4), incdec) ;
        char type = mDocument->GetType(text.substr(4)) ;
        mWSpaceBefore = static_cast<int>(mDocument->ConvertToTwips(value, type)) ;
    }
    else if (startsWith(".psa"))
    {
        double value = mDocument->GetValueOrZero(text.substr(4), incdec) ;
        char type = mDocument->GetType(text.substr(4)) ;
        mWSpaceAfter = static_cast<int>(mDocument->ConvertToTwips(value, type)) ;
    }
    else if (startsWith(".lh"))
    {
        // 1/48 inch or a unit, 'a' is automatic, +/- is relative to 8/48 inch when automatic
        std::string param = text.substr(3) ;
        param.erase(0, param.find_first_not_of(" \t")) ;
        param.erase(param.find_last_not_of(" \t\r\n") + 1) ;
        bool hasUnits = false ;
        double height = 0.0 ;
        if (param == "a" || param == "A")
        {
            mWLineHeight = 0.0 ;
        }
        else if (mDocument->EvaluateMeasurement(param, TWIPSPERINCH / 48.0, height, incdec, &hasUnits) &&
                 (incdec || height >= (hasUnits ? 1.0 : TWIPSPERINCH / 48.0)))
        {
            if (incdec)
            {
                height += (mWLineHeight > 0.0) ? mWLineHeight : TWIPSPERINCH / 6.0 ;
            }
            mWLineHeight = std::max(height, 120.0) ;
        }
    }
    else if (startsWith(".ls"))
    {
        std::string rest = text.size() > 3 ? text.substr(3) : "" ;
        try
        {
            mWLineSpaceMult = std::stod(rest) ;
        }
        catch (...)
        {
            mWLineSpaceMult = 0.0 ;
        }
    }
    // Anything else (odd/even headers/footers, columns, indexing, page numbering,
    // printer options, kerning, line numbering, ...) is intentionally not
    // translated in this first cut. Left out rather than guessed at.
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  para [in] the text paragraph about to be written
///
/// @return nothing
///
/// @brief
/// After a .tb or .rr line, sets mWTabs to the tab stops layout uses for
/// para. Layout measures the stops from the origin GetParagraphTabs()
/// gives, Word from the page margin mWPageOffset. Word applies one set of
/// stops to all lines, so a paragraph whose first line starts at .pm gets
/// the stops of its first line holding a tab. Of stops at the same
/// position the first is kept, the one layout finds.
///
/////////////////////////////////////////////////////////////////////////////
void cDOCXFile::SaveParagraphTabs(PARAGRAPH_T para)
{
    mWTabs.clear() ;
    if (!mWTabsSet || mEditor == nullptr || mEditor->GetLayout() == nullptr)
    {
        return ;
    }
    if (!mWLaidOut)
    {
        mEditor->LayoutWholeDocument() ;
        mWLaidOut = true ;
    }

    COORD_T origin = 0 ;
    std::vector<sTabStop> stops = mEditor->GetLayout()->GetParagraphTabs(para, origin) ;
    std::vector<long> positions ;
    for (const sTabStop &stop : stops)
    {
        long pos = std::lround(stop.position + origin - mWPageOffset) ;
        if (std::find(positions.begin(), positions.end(), pos) != positions.end())
        {
            continue ;
        }
        positions.push_back(pos) ;

        sDOCXTabStop tab ;
        tab.pos = std::to_string(pos) ;
        switch (stop.type)
        {
            case TAB_RIGHT :
            case TAB_RIGHT1 :
                tab.val = "right" ;
                break ;
            case TAB_CENTER :
                tab.val = "center" ;
                break ;
            case TAB_DECIMAL :
                tab.val = "decimal" ;
                break ;
            default :
                tab.val = "left" ;
                break ;
        }
        mWTabs.push_back(tab) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the serialized word/document.xml content
///
/// @brief
/// Builds word/document.xml by walking the document paragraph by paragraph
/// (same traversal as cRTFWriter::CreateRTF()), then appends the final
/// w:sectPr with page size and margins.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::BuildDocumentXml(void)
{
    pugi::xml_document doc ;

    pugi::xml_node decl = doc.append_child(pugi::node_declaration) ;
    decl.append_attribute("version") = "1.0" ;
    decl.append_attribute("encoding") = "UTF-8" ;
    decl.append_attribute("standalone") = "yes" ;

    pugi::xml_node root = doc.append_child("w:document") ;
    root.append_attribute("xmlns:w") = "http://schemas.openxmlformats.org/wordprocessingml/2006/main" ;
    root.append_attribute("xmlns:r") = "http://schemas.openxmlformats.org/officeDocument/2006/relationships" ;

    pugi::xml_node body = root.append_child("w:body") ;

    size_t paras = mDocument->GetNumberofParagraphs() ;
    for (size_t loop = 0 ; loop < paras ; loop++)
    {
        std::string text = mDocument->GetParagraphText(loop) ;
        POSITION_T start, end ;
        mDocument->GetParagraphStartandEnd(loop, start, end) ;
        mWCurrentPosition = start ;

        if (text.empty())
        {
            continue ;
        }

        if (text[0] == '.')
        {
            SaveDotCommand(body, text) ;
        }
        else
        {
            if (!mWLastBreak && mWAtPageTop)
            {
                // the first section starts with the state in effect at its first line
                mWSectionSlots = mWSlots ;
                mWSectionPageNumbers = mWPageNumbers ;
                mWSectionKey = SectionKey() ;
            }
            SaveParagraphTabs(static_cast<PARAGRAPH_T>(loop)) ;
            SaveParagraph(body, text) ;
            mWAtPageTop = false ;
        }
    }

    SaveSectionProperties(body.append_child("w:sectPr"), false) ;
    for (pugi::xpath_node section : body.select_nodes("//w:sectPr"))
    {
        pugi::xml_node sectPr = section.node() ;
        SaveNoteProperties(sectPr) ;
    }

    std::ostringstream oss ;
    doc.save(oss) ;
    return oss.str() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the serialized [Content_Types].xml content
///
/// @brief
/// Package part declaring the content type of every part in the archive.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::BuildContentTypesXml(bool footnotes, bool endnotes,
                                            const std::vector<std::pair<std::string, std::string>> &headerFooterParts)
{
    std::string notes ;
    if (footnotes)
    {
        notes += "<Override PartName=\"/word/footnotes.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.footnotes+xml\"/>" ;
    }
    if (endnotes)
    {
        notes += "<Override PartName=\"/word/endnotes.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.endnotes+xml\"/>" ;
    }
    for (const auto &part : headerFooterParts)
    {
        bool header = part.first.rfind("word/header", 0) == 0 ;
        notes += "<Override PartName=\"/" + part.first + "\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml." +
                 (header ? "header" : "footer") + "+xml\"/>" ;
    }
    return
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
        "<Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
        "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
        "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.extended-properties+xml\"/>"
        + notes +
        "</Types>" ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the serialized _rels/.rels content
///
/// @brief
/// Package-level relationships: points at the main document part and the
/// core/app property parts.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::BuildRelsXml(void)
{
    return
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
        "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/extended-properties\" Target=\"docProps/app.xml\"/>"
        "</Relationships>" ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the serialized word/_rels/document.xml.rels content
///
/// @brief
/// Relationships local to the main document part: points at the styles,
/// note, header and footer parts.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::BuildDocumentRelsXml(bool footnotes, bool endnotes,
                                            const std::vector<std::pair<std::string, std::string>> &headerFooterParts)
{
    std::string notes ;
    if (footnotes)
    {
        notes += "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/footnotes\" Target=\"footnotes.xml\"/>" ;
    }
    if (endnotes)
    {
        notes += "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/endnotes\" Target=\"endnotes.xml\"/>" ;
    }
    // header and footer parts are rId4 and up, in the order they were added
    int id = 4 ;
    for (const auto &part : headerFooterParts)
    {
        bool header = part.first.rfind("word/header", 0) == 0 ;
        notes += "<Relationship Id=\"rId" + std::to_string(id++) +
                 "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/" +
                 (header ? "header" : "footer") + "\" Target=\"" + part.first.substr(5) + "\"/>" ;
    }
    return
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
        + notes +
        "</Relationships>" ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the serialized word/styles.xml content
///
/// @brief
/// Minimal style sheet: default run properties (Times New Roman 12pt,
/// matching WordTsar's own default) plus a Normal paragraph style. Full
/// style definitions aren't written -- SaveParagraph/FlushRun apply
/// formatting directly on each paragraph/run instead of referencing styles.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::BuildStylesXml(void)
{
    return
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
        "<w:docDefaults>"
        "<w:rPrDefault><w:rPr><w:rFonts w:ascii=\"Times New Roman\" w:hAnsi=\"Times New Roman\"/><w:sz w:val=\"24\"/></w:rPr></w:rPrDefault>"
        "</w:docDefaults>"
        "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/></w:style>"
        "</w:styles>" ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the serialized docProps/core.xml content
///
/// @brief
/// Core document properties (Dublin Core creator metadata).
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::BuildCoreXml(void)
{
    return
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
        "<dc:creator>WordTsar</dc:creator>"
        "</cp:coreProperties>" ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the serialized docProps/app.xml content
///
/// @brief
/// Extended (application) document properties.
///
/////////////////////////////////////////////////////////////////////////////
std::string cDOCXFile::BuildAppXml(void)
{
    return
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\">"
        "<Application>WordTsar</Application>"
        "</Properties>" ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] path to write the .docx to
///
/// @return true on success
///
/// @brief
/// Writes the document as a DOCX (OOXML) package: builds word/document.xml
/// from the document model, then zips it up with the fixed boilerplate
/// parts (content types, relationships, a minimal style sheet, core/app
/// properties) in memory with miniz, and writes the package through
/// safefile::Write(). The temporary file must open as a zip archive with
/// exactly these parts (DocxHasParts) before it replaces the file.
///
/////////////////////////////////////////////////////////////////////////////
bool cDOCXFile::WriteDocx(const std::string &filename)
{
    mWPageOffset = 1440 ;           // .po 1" default
    mWLeftMargin = 0 ;
    mWFirstLine = 0 ;
    mWRightMarginPos = 9360 ;       // .rm 6.5" default
    mWTopMargin = 1440 ;
    mWBottomMargin = 1440 ;
    mWSpaceBefore = 0 ;
    mWSpaceAfter = 0 ;
    mWLineSpaceMult = 0.0 ;
    mWLineHeight = 0.0 ;
    mWAlign = JUST_LEFT ;

    mWBold = false ;
    mWItalics = false ;
    mWUnderline = false ;
    mWStrikethrough = false ;
    mWSuperscript = false ;
    mWSubscript = false ;
    mWFontName.clear() ;
    mWFontSize = 0.0 ;
    mWColor.red = -1 ;
    mWColor.green = -1 ;
    mWColor.blue = -1 ;
    mWColor.alpha = -1 ;

    mWPaperWidth = 12240 ;          // 8.5" fallback if no editor/layout available
    mWPaperHeight = 15840 ;         // 11" fallback
    if (mEditor != nullptr && mEditor->GetLayout() != nullptr)
    {
        mWPaperWidth = static_cast<int>(mEditor->GetLayout()->GetPrintPaperWidth()) ;
        mWPaperHeight = static_cast<int>(mEditor->GetLayout()->GetPrintPaperHeight()) ;
    }

    mWFootnotes.reset() ;
    mWEndnotes.reset() ;
    mWFootnoteCount = 0 ;
    mWEndnoteCount = 0 ;
    mWNoteNumberPos = -1 ;
    mWNoteIsEndnote = false ;

    mWHeaderMargin = 475 ;
    mWFooterMargin = 475 ;
    mWPageNumbers = true ;
    mWSlots.fill(-1) ;
    mWSectionSlots.fill(-1) ;
    mWSectionPageNumbers = true ;
    mWSectionKey = SectionKey() ;
    mWAtPageTop = true ;
    mWLastBreak = pugi::xml_node() ;
    mWLastBreakIsSection = false ;
    mWHeaderWritten = false ;
    mWFooterWritten = false ;
    mWHeaderFooterLines.reset() ;
    mWHeaderFooterText = false ;
    mWHeaderFooterParts.clear() ;
    mWTabsSet = false ;
    mWLaidOut = false ;
    mWTabs.clear() ;

    std::string documentXml = BuildDocumentXml() ;
    bool footnotes = mWFootnoteCount > 0 ;
    bool endnotes = mWEndnoteCount > 0 ;

    std::vector<std::pair<const char *, std::string>> parts ;
    parts.emplace_back("[Content_Types].xml", BuildContentTypesXml(footnotes, endnotes, mWHeaderFooterParts)) ;
    parts.emplace_back("_rels/.rels", BuildRelsXml()) ;
    parts.emplace_back("word/document.xml", documentXml) ;
    parts.emplace_back("word/_rels/document.xml.rels", BuildDocumentRelsXml(footnotes, endnotes, mWHeaderFooterParts)) ;
    if (footnotes)
    {
        std::ostringstream oss ;
        mWFootnotes.save(oss) ;
        parts.emplace_back("word/footnotes.xml", oss.str()) ;
    }
    if (endnotes)
    {
        std::ostringstream oss ;
        mWEndnotes.save(oss) ;
        parts.emplace_back("word/endnotes.xml", oss.str()) ;
    }
    for (const auto &part : mWHeaderFooterParts)
    {
        parts.emplace_back(part.first.c_str(), part.second) ;
    }
    parts.emplace_back("word/styles.xml", BuildStylesXml()) ;
    parts.emplace_back("docProps/core.xml", BuildCoreXml()) ;
    parts.emplace_back("docProps/app.xml", BuildAppXml()) ;

    mz_zip_archive zip ;
    mz_zip_zero_struct(&zip) ;
    if (mz_zip_writer_init_heap(&zip, 0, 0) == MZ_FALSE)
    {
        return false ;
    }

    bool ok = true ;
    for (const auto &part : parts)
    {
        if (mz_zip_writer_add_mem(&zip, part.first, part.second.data(), part.second.size(),
                                  MZ_DEFAULT_LEVEL) == MZ_FALSE)
        {
            ok = false ;
            break ;
        }
    }

    void *buffer = nullptr ;
    size_t size = 0 ;
    if (ok)
    {
        ok = mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size) == MZ_TRUE ;
    }
    if (mz_zip_writer_end(&zip) == MZ_FALSE)
    {
        ok = false ;
    }

    std::string bytes ;
    if (ok && (buffer != nullptr))
    {
        bytes.assign(static_cast<const char *>(buffer), size) ;
    }
    mz_free(buffer) ;
    if (ok == false)
    {
        return false ;
    }

    // the read-back check runs on the temporary file before it replaces the target
    return safefile::Write(filename, bytes, [&](const std::string &tempPath)
    {
        return DocxHasParts(tempPath, parts) ;
    }) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] path of the written .docx
/// @param  parts    [in] name and content of each part written
///
/// @return true if the file opens as a zip archive with exactly these
///         parts, each with this content
///
/////////////////////////////////////////////////////////////////////////////
bool cDOCXFile::DocxHasParts(const std::string &filename,
                             const std::vector<std::pair<const char *, std::string>> &parts)
{
    zip_t *zip = zip_open(filename.c_str(), 0, 'r') ;
    if (zip == nullptr)
    {
        return false ;
    }

    bool ok = zip_entries_total(zip) == static_cast<ssize_t>(parts.size()) ;
    for (const auto &part : parts)
    {
        if ((ok == false) || (zip_entry_open(zip, part.first) != 0))
        {
            ok = false ;
            break ;
        }
        void *buffer = nullptr ;
        size_t size = 0 ;
        ssize_t read = zip_entry_read(zip, &buffer, &size) ;
        ok = (read >= 0) && (size == part.second.size()) &&
             ((size == 0) || (std::memcmp(buffer, part.second.data(), size) == 0)) ;
        free(buffer) ;
        zip_entry_close(zip) ;
    }

    zip_close(zip) ;
    return ok ;
}


/// @}


