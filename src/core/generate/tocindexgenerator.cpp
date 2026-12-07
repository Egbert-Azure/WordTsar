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

#include "tocindexgenerator.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>
#include <utility>

#include "unicodelib.h"
#include "unicodelib_encodings.h"

#include "src/core/include/config.h"
#include "src/core/codepage/cp1252.h"
#include "src/core/codepage/cp437.h"
#include "src/core/codepage/cp737.h"
#include "src/core/codepage/cp850.h"
#include "src/core/document/document.h"
#include "src/core/editor/editorbase.h"
#include "src/core/layout/layoutbase.h"
#include "src/core/layout/layoutstructs.h"
#include "src/files/wordstar/wordstarfile.h"


namespace {

/////////////////////////////////////////////////////////////////////////////
// One grapheme of entry text. A marker carries its kind and data as
// captured from the source document.
/////////////////////////////////////////////////////////////////////////////
struct sEntryChar
{
    std::string text ;
    bool marker ;
    sUndoCharInfo info ;
};

typedef std::vector<sEntryChar> tEntryText ;


/////////////////////////////////////////////////////////////////////////////
// Paragraph graphemes without the terminator and without kept sequence
// markers; other markers are kept with their data.
/////////////////////////////////////////////////////////////////////////////
tEntryText EntryParagraphChars(cDocument *doc, PARAGRAPH_T paragraph)
{
    POSITION_T start = 0 ;
    POSITION_T end = 0 ;
    doc->GetParagraphStartandEnd(paragraph, start, end) ;

    std::vector<std::string> graphemes ;
    std::vector<POSITION_T> offsets ;
    doc->GetParagraphGraphemes(paragraph, graphemes, offsets) ;

    tEntryText chars ;
    for (size_t loop = 0 ; loop < graphemes.size() ; loop++)
    {
        sEntryChar c ;
        c.text = graphemes[loop] ;
        c.marker = graphemes[loop].size() == 1 && graphemes[loop][0] == static_cast<char>(MARKER_CHAR) ;
        if (c.marker == true)
        {
            POSITION_T position = start + static_cast<POSITION_T>(loop) ;
            sRawSequence sequence ;
            if (doc->GetRawSequence(position, sequence) == true)
            {
                continue ;
            }
            std::vector<sUndoCharInfo> info = doc->CaptureCharacters(position, 1) ;
            if (info.size() != 1)
            {
                continue ;
            }
            c.info = info[0] ;
        }
        chars.push_back(c) ;
    }

    while (chars.empty() == false && chars.back().marker == false &&
           chars.back().text.find_first_not_of("\r\n") == std::string::npos)
    {
        chars.pop_back() ;
    }
    return chars ;
}


/////////////////////////////////////////////////////////////////////////////
// Entry text as one string, a marker as the MARKER_CHAR byte.
/////////////////////////////////////////////////////////////////////////////
std::string PlainText(const tEntryText &chars)
{
    std::string text ;
    for (const sEntryChar &c : chars)
    {
        text += c.text ;
    }
    return text ;
}


/////////////////////////////////////////////////////////////////////////////
// Entry text of plain characters, one per byte.
/////////////////////////////////////////////////////////////////////////////
tEntryText FromPlain(const std::string &text)
{
    tEntryText chars ;
    for (char byte : text)
    {
        sEntryChar c ;
        c.text = std::string(1, byte) ;
        c.marker = false ;
        chars.push_back(c) ;
    }
    return chars ;
}


/////////////////////////////////////////////////////////////////////////////
// Entry characters from `bytes` bytes into the plain text onward.
/////////////////////////////////////////////////////////////////////////////
tEntryText TailFrom(const tEntryText &chars, size_t bytes)
{
    size_t count = 0 ;
    size_t index = 0 ;
    while (index < chars.size() && count < bytes)
    {
        count += chars[index].text.size() ;
        index++ ;
    }
    return tEntryText(chars.begin() + static_cast<std::ptrdiff_t>(index), chars.end()) ;
}


bool IsChar(const tEntryText &chars, size_t index, const char *text)
{
    return index < chars.size() && chars[index].marker == false && chars[index].text == text ;
}


/////////////////////////////////////////////////////////////////////////////
// Inserts entry text at the document position, markers rebuilt with their
// data.
/////////////////////////////////////////////////////////////////////////////
void InsertEntry(cDocument *doc, const tEntryText &chars)
{
    std::string run ;
    for (const sEntryChar &c : chars)
    {
        if (c.marker == false)
        {
            run += c.text ;
            continue ;
        }
        if (run.empty() == false)
        {
            doc->Insert(run) ;
            run.clear() ;
        }
        doc->ReinsertCharacters(doc->GetPosition(), { c.info }) ;
    }
    if (run.empty() == false)
    {
        doc->Insert(run) ;
    }
}


bool StartsWithNoCase(const std::string &text, const std::string &prefix)
{
    if (text.size() < prefix.size())
    {
        return false ;
    }
    for (size_t loop = 0 ; loop < prefix.size() ; loop++)
    {
        if (std::tolower(static_cast<unsigned char>(text[loop])) != std::tolower(static_cast<unsigned char>(prefix[loop])))
        {
            return false ;
        }
    }
    return true ;
}

std::string ToLowerCopy(const std::string &text)
{
    std::string result = text ;
    for (char &c : result)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))) ;
    }
    return result ;
}

/////////////////////////////////////////////////////////////////////////////
// Replace an unescaped '#' with the page number, and '\#' with a literal
// '#' -- "Type the # symbol where you want the page number to be printed.
// If you want the # symbol to appear in the entry, precede it with a
// backslash."
/////////////////////////////////////////////////////////////////////////////
tEntryText SubstitutePageNumber(const tEntryText &raw, PAGE_T pageNumber)
{
    tEntryText result ;
    for (size_t pos = 0 ; pos < raw.size() ; pos++)
    {
        if (IsChar(raw, pos, "\\") && IsChar(raw, pos + 1, "#"))
        {
            result.push_back(raw[pos + 1]) ;
            pos++ ;
            continue ;
        }
        if (IsChar(raw, pos, "#"))
        {
            tEntryText number = FromPlain(std::to_string(pageNumber)) ;
            result.insert(result.end(), number.begin(), number.end()) ;
            continue ;
        }
        result.push_back(raw[pos]) ;
    }
    return result ;
}

struct sTOCEntry
{
    tEntryText text ;
};

struct sIndexEntry
{
    tEntryText main ;
    tEntryText sub ;
    bool bold ;
    bool crossref ;
    PAGE_T page ;
};

/////////////////////////////////////////////////////////////////////////////
// Parse a .ix entry's argument text: a leading '+' or '-' flags bold or
// cross-reference (mutually exclusive), an unescaped comma splits
// main/subreference, and \+ \- \, \\ escape their literal characters.
// A cross-reference's remaining text is kept whole rather than split on
// comma -- the manual's own example, "-Naming files, see Files", uses a
// comma as ordinary English, not a subreference marker.
/////////////////////////////////////////////////////////////////////////////
sIndexEntry ParseIndexEntry(const tEntryText &raw)
{
    sIndexEntry entry ;
    entry.bold = false ;
    entry.crossref = false ;
    entry.page = 0 ;

    size_t pos = 0 ;
    if (IsChar(raw, pos, "+"))
    {
        entry.bold = true ;
        pos++ ;
    }
    else if (IsChar(raw, pos, "-"))
    {
        entry.crossref = true ;
        pos++ ;
    }

    tEntryText *target = &entry.main ;
    for ( ; pos < raw.size() ; pos++)
    {
        if (IsChar(raw, pos, "\\") && pos + 1 < raw.size())
        {
            pos++ ;
            target->push_back(raw[pos]) ;
            continue ;
        }
        if (IsChar(raw, pos, ",") && entry.crossref == false && target == &entry.main)
        {
            target = &entry.sub ;
            continue ;
        }
        target->push_back(raw[pos]) ;
    }
    return entry ;
}


/////////////////////////////////////////////////////////////////////////////
// Page of a .tc or .ix paragraph: the page of the next printed line after
// it. A page break made by a dot command between them, such as .pa or a
// breaking .cp, leaves the entry on its page before that break. Without a
// printed line after it, the entry keeps its own page.
/////////////////////////////////////////////////////////////////////////////
PAGE_T EntryPage(cLayoutBase *layout, PARAGRAPH_T paragraph, PARAGRAPH_T count)
{
    const sParagraphLayout *own = layout->GetParagraphLayout(paragraph) ;
    if (own == nullptr)
    {
        return 1 ;
    }

    PAGE_T page = own->endPage + (own->endNewPagePending ? 1 : 0) ;
    for (PARAGRAPH_T next = paragraph + 1 ; next < count ; next++)
    {
        const sParagraphLayout *para = layout->GetParagraphLayout(next) ;
        if (para == nullptr)
        {
            continue ;
        }
        if (para->isCommand || para->isComment)
        {
            if (para->endPage + (para->endNewPagePending ? 1 : 0) != page)
            {
                return page ;
            }
            continue ;
        }
        for (const sLineLayout &line : para->lines)
        {
            if (line.isPrintable)
            {
                return line.pagenumber ;
            }
        }
    }
    return own->endPage ;
}


/////////////////////////////////////////////////////////////////////////////
// Page of the line holding paragraph-relative grapheme index `index`.
/////////////////////////////////////////////////////////////////////////////
PAGE_T PageOfIndex(const sParagraphLayout *paraLayout, POSITION_T index)
{
    if (paraLayout == nullptr || paraLayout->lines.empty())
    {
        return 1 ;
    }
    PAGE_T page = paraLayout->lines.front().pagenumber ;
    for (const sLineLayout &line : paraLayout->lines)
    {
        if (line.linestart > index)
        {
            break ;
        }
        page = line.pagenumber ;
    }
    return page ;
}


/////////////////////////////////////////////////////////////////////////////
// A kept index item body in UTF-8, bytes from 0x80 read through the code
// page. False for a body that is empty, holds a control byte or a byte
// the code page does not map.
/////////////////////////////////////////////////////////////////////////////
bool DecodeIndexItemBody(const std::string &body, eCodePage codepage, std::string &text)
{
    text.clear() ;
    if (body.empty())
    {
        return false ;
    }

    cCodePage437 cp437 ;
    cCodePage737 cp737 ;
    cCodePage850 cp850 ;
    cCodePageWin1252 cp1252 ;
    for (char c : body)
    {
        unsigned char byte = static_cast<unsigned char>(c) ;
        if (byte < 0x20 || byte == 0x7F)
        {
            return false ;
        }

        unsigned long cp = byte ;
        if (byte >= 0x80)
        {
            switch (codepage)
            {
                case CP437 :  cp = cp437.toUTF8(byte) ;  break ;
                case CP737 :  cp = cp737.toUTF8(byte) ;  break ;
                case CP850 :  cp = cp850.toUTF8(byte) ;  break ;
                case CP1252 : cp = cp1252.toUTF8(byte) ; break ;
            }
            if (cp == UINT32_MAX)
            {
                return false ;
            }
        }
        unicode::utf8::encode_codepoint(static_cast<char32_t>(cp), text) ;
    }
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
// `text` without spaces, opening brackets and quotes at the start and
// without spaces, closing punctuation and quotes at the end.
/////////////////////////////////////////////////////////////////////////////
std::string TrimIndexMarkText(std::string text)
{
    static const char *const leading[] = { " ", "(", "[", "{", "\"", "'", "\xE2\x80\x9C", "\xE2\x80\x98" } ;
    static const char *const trailing[] = { " ", ".", ",", ";", ":", "!", "?", ")", "]", "}", "\"", "'",
                                            "\xE2\x80\x9D", "\xE2\x80\x99" } ;
    bool trimmed = true ;
    while (trimmed == true)
    {
        trimmed = false ;
        for (const char *cut : leading)
        {
            std::string piece(cut) ;
            if (text.compare(0, piece.size(), piece) == 0)
            {
                text.erase(0, piece.size()) ;
                trimmed = true ;
            }
        }
        for (const char *cut : trailing)
        {
            std::string piece(cut) ;
            if (text.size() >= piece.size() && text.compare(text.size() - piece.size(), piece.size(), piece) == 0)
            {
                text.erase(text.size() - piece.size()) ;
                trimmed = true ;
            }
        }
    }
    return text ;
}


/////////////////////////////////////////////////////////////////////////////
// Index entries from one paragraph: ^K index mark pairs and kept 0Eh index
// items. Marks pair up in order; a mark left without a partner is ignored.
// The text between a pair, without markers, without spaces at either end,
// without closing punctuation and quotes at the end and opening brackets
// and quotes at the start, is the entry as it stands. A pair holding no
// other text gives no entry. An index item's body is read as a .ix entry. The page is the page of the line holding the first
// mark or the index item.
/////////////////////////////////////////////////////////////////////////////
void CollectIndexMarks(cDocument *doc, const sParagraphLayout *paraLayout, PARAGRAPH_T paragraph,
                       eCodePage codepage, std::vector<sIndexEntry> &entries)
{
    std::string raw = doc->GetParagraphText(paragraph) ;
    if (raw.find(static_cast<char>(MARKER_CHAR)) == std::string::npos)
    {
        return ;
    }

    POSITION_T start = 0 ;
    POSITION_T end = 0 ;
    doc->GetParagraphStartandEnd(paragraph, start, end) ;

    std::vector<std::string> graphemes ;
    std::vector<POSITION_T> offsets ;
    doc->GetParagraphGraphemes(paragraph, graphemes, offsets) ;

    bool open = false ;
    POSITION_T openIndex = 0 ;
    std::string text ;
    for (size_t loop = 0 ; loop < graphemes.size() ; loop++)
    {
        POSITION_T index = static_cast<POSITION_T>(loop) ;
        bool isMarker = graphemes[loop].size() == 1 && graphemes[loop][0] == static_cast<char>(MARKER_CHAR) ;
        if (isMarker == true)
        {
            sRawSequence sequence ;
            if (doc->GetRawSequence(start + index, sequence) == true && sequence.type == 0x0E)
            {
                std::string body ;
                if (DecodeIndexItemBody(sequence.body, codepage, body) == true)
                {
                    sIndexEntry entry = ParseIndexEntry(FromPlain(body)) ;
                    if (entry.main.empty() == false)
                    {
                        if (entry.crossref == false)
                        {
                            entry.page = PageOfIndex(paraLayout, index) ;
                        }
                        entries.push_back(entry) ;
                    }
                }
                continue ;
            }
            if (doc->GetControlChar(start + index) != STYLE_INDEX)
            {
                continue ;
            }
            if (open == false)
            {
                open = true ;
                openIndex = index ;
                text.clear() ;
                continue ;
            }

            open = false ;
            std::string trimmed = TrimIndexMarkText(text) ;
            bool visible = std::any_of(trimmed.begin(), trimmed.end(), [](char c)
            {
                return std::isspace(static_cast<unsigned char>(c)) == 0 ;
            }) ;
            if (visible == true)
            {
                sIndexEntry entry ;
                entry.main = FromPlain(trimmed) ;
                entry.bold = false ;
                entry.crossref = false ;
                entry.page = PageOfIndex(paraLayout, openIndex) ;
                entries.push_back(entry) ;
            }
            continue ;
        }

        if (open == true && graphemes[loop] != "\r" && graphemes[loop] != "\n")
        {
            text += graphemes[loop] ;
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
// Lays the document out as print does: dot commands and markers hidden,
// no active paragraph, footnotes taking their space. Restore() puts the layout's own settings back and
// lays the document out again; the destructor restores if still needed.
/////////////////////////////////////////////////////////////////////////////
class cPrintLayout
{
public:
    explicit cPrintLayout(cEditorBase *editor) : mEditor(editor), mLayout(editor->GetLayout())
    {
        mShowControl = mLayout->GetShowControl() ;
        mActiveParagraph = mLayout->GetActiveParagraph() ;
        mMarkersVisible = mLayout->GetMarkersVisible() ;
        mPrint = mLayout->GetPrintLayout() ;

        mLayout->SetShowControl(SHOW_NONE) ;
        mLayout->SetActiveParagraph(-1) ;
        mLayout->SetMarkersVisible(false) ;
        mLayout->SetPrintLayout(true) ;
        mEditor->LayoutWholeDocument() ;
    }

    ~cPrintLayout()
    {
        Restore() ;
    }

    cPrintLayout(const cPrintLayout &) = delete ;
    cPrintLayout &operator=(const cPrintLayout &) = delete ;

    void Restore(void)
    {
        if (mRestored == true)
        {
            return ;
        }
        mRestored = true ;
        mLayout->SetShowControl(mShowControl) ;
        mLayout->SetActiveParagraph(mActiveParagraph) ;
        mLayout->SetMarkersVisible(mMarkersVisible) ;
        mLayout->SetPrintLayout(mPrint) ;
        mEditor->LayoutWholeDocument() ;
    }

private:
    cEditorBase *mEditor ;
    cLayoutBase *mLayout ;
    eShowControl mShowControl ;
    PARAGRAPH_T mActiveParagraph ;
    bool mMarkersVisible ;
    bool mPrint ;
    bool mRestored = false ;
};

} // namespace


/////////////////////////////////////////////////////////////////////////////
bool cTOCIndexGenerator::GenerateTOC(cEditorBase *editor, const std::string &sourcePath, std::vector<std::string> &outputFiles,
                                     std::vector<std::string> *failedFiles)
{
    outputFiles.clear() ;
    if (failedFiles != nullptr)
    {
        failedFiles->clear() ;
    }

    cDocument *sourceDoc = editor->GetDocument() ;
    cLayoutBase *layout = editor->GetLayout() ;
    cPrintLayout printLayout(editor) ;

    std::vector<sTOCEntry> tables[10] ;    // [0] = plain .tc, [1-9] = .tc1-.tc9

    PARAGRAPH_T count = sourceDoc->GetNumberofParagraphs() ;
    for (PARAGRAPH_T loop = 0 ; loop < count ; loop++)
    {
        tEntryText chars = EntryParagraphChars(sourceDoc, loop) ;
        std::string text = PlainText(chars) ;
        if (StartsWithNoCase(text, ".tc") == false)
        {
            continue ;
        }

        size_t prefixLen = 3 ;
        int table = 0 ;
        if (prefixLen < text.size() && std::isdigit(static_cast<unsigned char>(text[prefixLen])))
        {
            table = text[prefixLen] - '0' ;
            prefixLen++ ;
        }

        // the one mandatory separator space between the command and the
        // entry text does not itself count as indentation
        if (prefixLen < text.size() && text[prefixLen] == ' ')
        {
            prefixLen++ ;
        }
        if (prefixLen >= text.size())
        {
            continue ;    // bare .tc/.tcN with no entry text -- nothing to add
        }

        PAGE_T page = EntryPage(layout, loop, count) ;

        // an entry starting with '.' is a dot command for the generated
        // file and is written unchanged
        sTOCEntry entry ;
        entry.text = TailFrom(chars, prefixLen) ;
        if (IsChar(entry.text, 0, ".") == false)
        {
            entry.text = SubstitutePageNumber(entry.text, page) ;
        }
        tables[table].push_back(entry) ;
    }
    printLayout.Restore() ;

    std::filesystem::path source(sourcePath) ;
    std::filesystem::path stem = source.parent_path() / source.stem() ;

    bool wroteAny = false ;
    for (int table = 0 ; table <= 9 ; table++)
    {
        if (tables[table].empty())
        {
            continue ;
        }

        sourceDoc->Clear() ;
        for (const sTOCEntry &entry : tables[table])
        {
            InsertEntry(sourceDoc, entry.text) ;
            sourceDoc->Insert(HARD_RETURN) ;
        }

        char extbuf[8] ;
        if (table == 0)
        {
            snprintf(extbuf, sizeof(extbuf), ".TOC") ;
        }
        else
        {
            snprintf(extbuf, sizeof(extbuf), ".TO%d", table) ;
        }
        std::string outputPath = stem.string() + extbuf ;

        cWordstarFile writer(editor) ;
        if (writer.SaveFile(outputPath, sourceDoc->GetTextSize()) == true)
        {
            outputFiles.push_back(outputPath) ;
            wroteAny = true ;
        }
        else if (failedFiles != nullptr)
        {
            failedFiles->push_back(outputPath) ;
        }
    }

    return wroteAny ;
}


/////////////////////////////////////////////////////////////////////////////
bool cTOCIndexGenerator::GenerateIndex(cEditorBase *editor, const std::string &sourcePath, std::string &outputFile,
                                       std::string *failedFile)
{
    outputFile.clear() ;
    if (failedFile != nullptr)
    {
        failedFile->clear() ;
    }

    cDocument *sourceDoc = editor->GetDocument() ;
    cLayoutBase *layout = editor->GetLayout() ;
    cPrintLayout printLayout(editor) ;

    std::vector<sIndexEntry> entries ;
    std::vector<tEntryText> dotCommands ;

    PARAGRAPH_T count = sourceDoc->GetNumberofParagraphs() ;
    for (PARAGRAPH_T loop = 0 ; loop < count ; loop++)
    {
        tEntryText chars = EntryParagraphChars(sourceDoc, loop) ;
        std::string text = PlainText(chars) ;
        if (StartsWithNoCase(text, ".ix") == false)
        {
            // dot command and comment lines hold no index marks
            const sParagraphLayout *paraLayout = layout->GetParagraphLayout(loop) ;
            bool dotLine = (text.empty() == false && text[0] == '.') ||
                           (paraLayout != nullptr && (paraLayout->isCommand || paraLayout->isComment)) ;
            if (dotLine == false)
            {
                CollectIndexMarks(sourceDoc, paraLayout, loop, editor->GetCodePage(), entries) ;
            }
            continue ;
        }

        size_t prefixLen = 3 ;
        if (prefixLen < text.size() && text[prefixLen] == ' ')
        {
            prefixLen++ ;
        }
        if (prefixLen > text.size())
        {
            continue ;
        }

        // an entry starting with '.' is a dot command for the generated
        // file: kept unchanged, in document order, ahead of the entries
        if (prefixLen < text.size() && text[prefixLen] == '.')
        {
            dotCommands.push_back(TailFrom(chars, prefixLen)) ;
            continue ;
        }

        sIndexEntry entry = ParseIndexEntry(TailFrom(chars, prefixLen)) ;
        if (entry.main.empty())
        {
            continue ;
        }

        if (entry.crossref == false)
        {
            entry.page = EntryPage(layout, loop, count) ;
        }

        entries.push_back(entry) ;
    }
    printLayout.Restore() ;

    if (entries.empty() && dotCommands.empty())
    {
        return false ;
    }

    // Group by (lowercased main, lowercased sub, crossref) -- duplicate
    // entries combine into one merged, sorted page list; the same page
    // marked both bold and non-bold keeps only the bold form.
    struct sGroup
    {
        tEntryText mainDisplay ;
        tEntryText subDisplay ;
        bool crossref ;
        std::set<PAGE_T> normalPages ;
        std::set<PAGE_T> boldPages ;
    };

    std::map<std::string, sGroup> groups ;

    for (const sIndexEntry &entry : entries)
    {
        std::string key = ToLowerCopy(PlainText(entry.main)) + "\x01" + ToLowerCopy(PlainText(entry.sub)) + "\x01" +
                          (entry.crossref ? "1" : "0") ;

        auto it = groups.find(key) ;
        if (it == groups.end())
        {
            sGroup group ;
            group.mainDisplay = entry.main ;
            group.subDisplay = entry.sub ;
            group.crossref = entry.crossref ;
            it = groups.emplace(key, group).first ;
        }

        if (entry.crossref == false)
        {
            if (entry.bold == true)
            {
                it->second.boldPages.insert(entry.page) ;
                it->second.normalPages.erase(entry.page) ;
            }
            else if (it->second.boldPages.count(entry.page) == 0)
            {
                it->second.normalPages.insert(entry.page) ;
            }
        }
    }

    std::vector<sGroup> sorted ;
    for (auto &pair : groups)
    {
        sorted.push_back(pair.second) ;
    }
    std::sort(sorted.begin(), sorted.end(), [](const sGroup &a, const sGroup &b)
    {
        std::string am = ToLowerCopy(PlainText(a.mainDisplay)) ;
        std::string bm = ToLowerCopy(PlainText(b.mainDisplay)) ;
        if (am != bm)
        {
            return am < bm ;
        }
        return ToLowerCopy(PlainText(a.subDisplay)) < ToLowerCopy(PlainText(b.subDisplay)) ;
    }) ;

    sourceDoc->Clear() ;
    for (const tEntryText &command : dotCommands)
    {
        InsertEntry(sourceDoc, command) ;
        sourceDoc->Insert(HARD_RETURN) ;
    }
    for (const sGroup &group : sorted)
    {
        // A subreference is displayed indented two spaces under its main
        // entry -- real usage nearly always marks the main entry on its own
        // too, so it gets its own line above; a bare subreference with no
        // plain-main sibling just shows indented on its own, which is a
        // reasonable degradation of a case the manual doesn't spell out.
        if (group.subDisplay.empty() == true)
        {
            InsertEntry(sourceDoc, group.mainDisplay) ;
        }
        else
        {
            sourceDoc->Insert("  ") ;
            InsertEntry(sourceDoc, group.subDisplay) ;
        }

        if (group.crossref == false)
        {
            std::vector<std::pair<PAGE_T, bool>> combined ;
            for (PAGE_T page : group.normalPages)
            {
                combined.push_back(std::make_pair(page, false)) ;
            }
            for (PAGE_T page : group.boldPages)
            {
                combined.push_back(std::make_pair(page, true)) ;
            }
            std::sort(combined.begin(), combined.end()) ;

            if (combined.empty() == false)
            {
                for (const auto &page : combined)
                {
                    sourceDoc->Insert(", ") ;
                    if (page.second == true)
                    {
                        sourceDoc->BeginBold() ;
                    }
                    sourceDoc->Insert(std::to_string(page.first)) ;
                    if (page.second == true)
                    {
                        sourceDoc->BeginBold() ;
                    }
                }
            }
        }

        sourceDoc->Insert(HARD_RETURN) ;
    }

    std::filesystem::path source(sourcePath) ;
    std::filesystem::path stem = source.parent_path() / source.stem() ;
    outputFile = stem.string() + ".IDX" ;

    cWordstarFile writer(editor) ;
    bool written = writer.SaveFile(outputFile, sourceDoc->GetTextSize()) ;
    if (written == false && failedFile != nullptr)
    {
        *failedFile = outputFile ;
    }
    return written ;
}


/////////////////////////////////////////////////////////////////////////////
bool cTOCIndexGenerator::IsOutputName(const std::string &path)
{
    std::string ext = ToLowerCopy(std::filesystem::path(path).extension().string()) ;
    if ((ext == ".toc") || (ext == ".idx"))
    {
        return true ;
    }
    return (ext.size() == 4) && (ext.compare(0, 3, ".to") == 0) && (ext[3] >= '1') && (ext[3] <= '9') ;
}


/////////////////////////////////////////////////////////////////////////////
std::string cTOCIndexGenerator::OutputNameMessage(const std::string &path)
{
    return "Cannot generate from a contents or index file:\n" + path ;
}


/////////////////////////////////////////////////////////////////////////////
std::string cTOCIndexGenerator::WrittenStatus(const std::vector<std::string> &paths)
{
    std::string text = "Wrote " ;
    for (size_t loop = 0 ; loop < paths.size() ; loop++)
    {
        text += (loop > 0 ? ", " : "") + std::filesystem::path(paths[loop]).filename().string() ;
    }
    return text ;
}
