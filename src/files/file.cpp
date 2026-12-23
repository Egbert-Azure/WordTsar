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

/**
 * @class cFile
 *
 * @brief Base file handler implementation for WordTsar file I/O.
 *
 * Implements the cFile base class, the abstract foundation for all file format
 * handlers in WordTsar. Provides the constructor (storing the editor and document
 * pointers) and the UpdateProgress() method that forwards file loading/saving
 * progress percentages to the editor for UI display.
 *
 * @section file_hierarchy File Handler Hierarchy
 * All format-specific file handlers derive from cFile and implement:
 * - CheckType(): detect whether a file matches this format
 * - LoadFile(): parse the file and insert content into cDocument
 * - SaveFile(): serialize document content to the file format
 * - CanLoad() / CanSave(): capability query for format support
 *
 * @section file_formats Supported Formats
 * - cWordstarFile: WordStar 4.0 through 7.0 document files
 * - cRTFFile: Rich Text Format (read and write)
 * - cDOCXFile: Microsoft DOCX (read only, partial)
 * - cTextFile: Plain text with encoding auto-detection (fallback)
 *
 * @author Gerald Brandt
 * @copyright GNU Affero General Public License v3.0
 *
 * @see cEditorBase Editor interface for progress reporting
 * @see cDocument Document model receiving loaded content
 * @see cWordstarFile WordStar format handler
 * @see cRTFFile RTF format handler
 * @see cDOCXFile DOCX format handler
 * @see cTextFile Plain text format handler
 */

#include "file.h"

#ifdef _WIN32
//#define _HAS_STD_BYTE 0  // see https://developercommunity.visualstudio.com/content/problem/93889/error-c2872-byte-ambiguous-symbol.html
#endif

/// @ingroup File
/// @{

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cEditorBase *editor [in] the editor control that owns this file handler
///
/// @return nothing
///
/// @brief
/// Constructor. Stores the editor pointer and caches the document pointer.
///
/////////////////////////////////////////////////////////////////////////////
cFile::cFile(cEditorBase *editor)
{
    mEditor = editor ;
    if (mEditor != nullptr)
    {
        mDocument = mEditor->GetDocument() ;
    }
    else
    {
        mDocument = nullptr ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  int percent [in] progress percentage (0-100)
///
/// @return nothing
///
/// @brief
/// Report file I/O progress to the editor for display in the UI.
///
/////////////////////////////////////////////////////////////////////////////
void cFile::UpdateProgress(int percent)
{
    if(mEditor != nullptr)
    {
        mEditor->FileIOProgress(percent) ;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  losses [out] one line per kind of content this format cannot hold
///
/// @brief
/// Called before SaveFile(). The default adds nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cFile::CheckSave(std::vector<std::string> &losses)
{
    UNUSED_ARGUMENT(losses) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  what  [in] kind of content LoadFile() could not load
/// @param  count [in] how many
///
/////////////////////////////////////////////////////////////////////////////
void cFile::NoteImportLoss(const std::string &what, size_t count)
{
    if (count == 0)
    {
        return ;
    }
    for (std::pair<std::string, size_t> &loss : mImportLosses)
    {
        if (loss.first == what)
        {
            loss.second += count ;
            return ;
        }
    }
    mImportLosses.push_back({ what, count }) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return one line per kind of content the last LoadFile() could not load,
///         "what (count)", in the order first found
///
/////////////////////////////////////////////////////////////////////////////
std::vector<std::string> cFile::GetImportLosses(void) const
{
    std::vector<std::string> lines ;
    for (const std::pair<std::string, size_t> &loss : mImportLosses)
    {
        AddLoss(lines, loss.first, loss.second) ;
    }
    return lines ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  losses [in/out] list to add to
/// @param  what   [in]     kind of content
/// @param  count  [in]     how many; nothing is added for 0
///
/////////////////////////////////////////////////////////////////////////////
void cFile::AddLoss(std::vector<std::string> &losses, const std::string &what, size_t count)
{
    if (count > 0)
    {
        losses.push_back(what + " (" + std::to_string(count) + ")") ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  count [out] the markers and characters of the document
///
/// @brief
/// Counts the markers of the main text by kind, the notes by kind, and the
/// characters above U+FFFF. A style or index code counts when it turns its
/// style on.
///
/////////////////////////////////////////////////////////////////////////////
void cFile::CountContent(sContentCount &count)
{
    count = sContentCount() ;
    if (mDocument == nullptr)
    {
        return ;
    }

    count.styles = mDocument->GetStyleTagCount() ;
    count.styleLibrary = mDocument->GetStyleLibrary().empty() ? 0 : 1 ;

    bool on[STYLE_END_OF_STYLES] = {} ;
    POSITION_T size = mDocument->GetTextSize() ;
    for (POSITION_T pos = 0; pos < size; pos++)
    {
        std::string ch = mDocument->GetCharNoAdvance(pos) ;
        if (ch.length() == 1 && static_cast<unsigned char>(ch[0]) == MARKER_CHAR)
        {
            eModifiers control = mDocument->GetControlChar(pos) ;
            switch (control)
            {
                case STYLE_BOLD :
                case STYLE_ITALICS :
                case STYLE_UNDERLINE :
                case STYLE_STRIKETHROUGH :
                case STYLE_SUPERSCRIPT :
                case STYLE_SUBSCRIPT :
                    on[control] = !on[control] ;
                    if (on[control])
                    {
                        count.formatting++ ;
                    }
                    break ;

                case STYLE_FONT1 :
                    count.fonts++ ;
                    break ;

                case STYLE_INTERNAL_COLOR :
                    count.colours++ ;
                    break ;

                case STYLE_INDEX :
                    on[control] = !on[control] ;
                    if (on[control])
                    {
                        count.index++ ;
                    }
                    break ;

                case STYLE_LINEFEED :
                case STYLE_NOBREAK_SPACE :
                    count.lineCodes++ ;
                    break ;

                case STYLE_RAW_BYTE :
                    count.controlBytes++ ;
                    break ;

                case STYLE_RAW_SEQUENCE :
                    count.sequences++ ;
                    break ;

                case STYLE_VARIABLE :
                {
                    count.variables++ ;
                    eVariableType type = mDocument->GetVariable(pos) ;
                    if (type != VAR_DATE && type != VAR_TIME && type != VAR_PAGE_NUMBER && type != VAR_FILENAME)
                    {
                        count.otherVariables++ ;
                    }
                    break ;
                }

                default :
                    break ;
            }
        }
        else
        {
            for (unsigned char byte : ch)
            {
                if (byte >= 0xF0)
                {
                    count.wideCharacters++ ;
                    break ;
                }
            }
        }
    }

    std::vector<std::pair<POSITION_T, eNoteKind>> notes ;
    mDocument->GetNotePositions(notes) ;
    for (const std::pair<POSITION_T, eNoteKind> &note : notes)
    {
        if (note.second == NOTE_KIND_FOOTNOTE || note.second == NOTE_KIND_ENDNOTE)
        {
            count.notes++ ;
        }
        else
        {
            count.comments++ ;
        }
    }
}


/// @}
