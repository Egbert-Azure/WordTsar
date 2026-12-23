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
// Parser based off of https://github.com/kschroeer/rtf-html-java (MIT License)
//
//////////////////////////////////////////////////////////////////////////////

/**
 * @class cRTFFile
 *
 * @brief RTF file format handler for loading and saving RTF documents.
 *
 * Implements the cRTFFile class, which provides the top-level interface for
 * RTF file operations. Delegates parsing to cRTFParser and writing to cRTFWriter.
 *
 * @section rtffile_operations Supported Operations
 * - CheckType(): detects RTF files by scanning for the "{\rtf" signature
 * - LoadFile(): opens the file and delegates to cRTFParser for recursive-descent
 *   parsing of the RTF token stream
 * - LoadFromString(): parses RTF content from a string (used for clipboard paste
 *   operations when the clipboard contains RTF-formatted text)
 * - SaveFile(): delegates to cRTFWriter to serialize the document as RTF
 * - BlockRTF(): a block of the document as an RTF string (for the clipboard)
 *
 * @section rtffile_attribution Attribution
 * The RTF parser design is based on the recursive-descent approach from
 * https://github.com/kschroeer/rtf-html-java (MIT License), adapted for
 * C++ and WordTsar's document model.
 *
 * @author Gerald Brandt
 * @copyright GNU Affero General Public License v3.0
 *
 * @see cRTFFile RTF file handler class
 * @see cFile Base file handler class
 * @see cRTFParser Recursive-descent RTF parser
 * @see cRTFWriter RTF output serializer
 * @see cDocument Document model for loaded/saved content
 */

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <fstream>
#include <iostream>
#include <string>

#include "rtffile.h"
#include "../core/document/document.h"

#include "rtf/write/rtfwriter.h"



/// @ingroup Editor
/// @{


extern sSeqRGBColor gBaseWSColors[] ;

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cEditorCtrl *editor [in] the editor control that owns this file handler
///
/// @return nothing
///
/// @brief
/// Constructor. Passes editor to base cFile class.
///
/////////////////////////////////////////////////////////////////////////////
cRTFFile::cRTFFile(cEditorBase *editor)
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
cRTFFile::~cRTFFile(void)
{
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::string filename [in] file path to check
///
/// @return true if the file has an .rtf extension
///
/// @brief
/// Check if a filename has the RTF extension (case-insensitive).
///
/////////////////////////////////////////////////////////////////////////////
bool cRTFFile::CheckType(std::string filename)
{
    std::string ext;

    size_t found = filename.find_last_of(".") ;
    ext = filename.substr(found + 1) ;

    for(size_t loop = 0; loop < ext.size(); loop++)
    {
        ext[loop] = tolower(ext[loop]) ;
    }

    return (ext == "rtf");
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::string input [in] RTF content as a string
///
/// @return true on success, false when reading throws
///
/// @brief
/// Parse RTF content from a string into the document.
///
/////////////////////////////////////////////////////////////////////////////
bool cRTFFile::LoadRTFString(std::string input)
{
    mLoadError.clear() ;
    try
    {
        cRTFParser parser(input, mEditor->GetDocument(), this) ;
    }
    catch (const std::exception &)
    {
        mLoadError = TOO_LARGE_OR_DAMAGED ;
        return false ;
    }

    return true ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::string filename [in] path to the RTF file to load
///
/// @return true if the file was loaded successfully, false otherwise, also
///         when reading throws
///
/// @brief
/// Load and parse an RTF file from disk into the document.
///
/////////////////////////////////////////////////////////////////////////////
bool cRTFFile::LoadFile(std::string filename)
{
    bool retval = false ;
    mLoadError.clear() ;

    FILE *fp;

    fp = fopen(filename.c_str(), "r");
    if (!fp)
    {
        return false;
    }
    else
    {
        // An RTF file starts with {\rtf after any white space
        int ch = fgetc(fp) ;
        while ((ch != EOF) && (isspace(ch) != 0))
        {
            ch = fgetc(fp) ;
        }
        char head[5] = { 0, 0, 0, 0, 0 } ;
        head[0] = static_cast<char>(ch) ;
        bool isRTF = (ch != EOF) && (fread(head + 1, 1, 4, fp) == 4) &&
                     (std::string(head, 5) == "{\\rtf") ;
        if (isRTF == false)
        {
            fclose(fp) ;
            return false ;
        }
        rewind(fp) ;

        try
        {
            cRTFParser parser(fp, mEditor->GetDocument(), this) ;
            retval = true ;
        }
        catch (const std::exception &)
        {
            mLoadError = TOO_LARGE_OR_DAMAGED ;
            retval = false ;
        }

        fclose(fp) ;
    }

    return retval ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::string filename [in] path to save the RTF file
/// @param  POSITION_T length [in] document length (unused)
///
/// @return true if the file was saved successfully
///
/// @brief
/// Save the document as an RTF file using the RTF writer.
///
/////////////////////////////////////////////////////////////////////////////
bool cRTFFile::SaveFile(std::string filename, POSITION_T length)
{
UNUSED_ARGUMENT(length) ;

    bool retval = false ;

    cRTFWriter write(mEditor) ;
    retval = write.Start(filename) ;

    return retval ;

}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  start [in] first position of the block
/// @param  end   [in] position after the block
///
/// @return the block as RTF with the formatting in force at its start;
///         empty for an empty block
///
/// @brief
/// Writes a block of the document as an RTF string for the clipboard.
///
/////////////////////////////////////////////////////////////////////////////
std::string cRTFFile::BlockRTF(POSITION_T start, POSITION_T end)
{
    if (mEditor == nullptr || mEditor->GetDocument() == nullptr)
    {
        return std::string() ;
    }

    cRTFWriter write(mEditor) ;
    return write.BlockRTF(start, end) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  losses [out] what cRTFWriter leaves out of the document:
///                      comments and annotations, variables other than date,
///                      time, page number and file name, index marks, line
///                      feed and non-breaking space codes, control bytes,
///                      paragraph numbers, index entries, paragraph styles
///                      and the style library kept from a WordStar file, and
///                      characters above U+FFFF (\u
///                      holds 16 bits)
///
/////////////////////////////////////////////////////////////////////////////
void cRTFFile::CheckSave(std::vector<std::string> &losses)
{
    sContentCount count ;
    CountContent(count) ;
    AddLoss(losses, "Comments and annotations", count.comments) ;
    AddLoss(losses, "Variables other than date, time, page number and file name", count.otherVariables) ;
    AddLoss(losses, "Index marks", count.index) ;
    AddLoss(losses, "Line feed and non-breaking space codes", count.lineCodes) ;
    AddLoss(losses, "Control characters", count.controlBytes) ;
    AddLoss(losses, "Paragraph numbers and index entries", count.sequences) ;
    AddLoss(losses, "Paragraph styles", count.styles) ;
    AddLoss(losses, "Style library", count.styleLibrary) ;
    AddLoss(losses, "Characters above U+FFFF, such as emoji", count.wideCharacters) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true (RTF files can always be loaded)
///
/// @brief
/// Report that this file handler supports loading.
///
/////////////////////////////////////////////////////////////////////////////
bool cRTFFile::CanLoad(void)
{
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true (RTF files can always be saved)
///
/// @brief
/// Report that this file handler supports saving.
///
/////////////////////////////////////////////////////////////////////////////
bool cRTFFile::CanSave(void)
{
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return file extension filter string for file dialogs
///
/// @brief
/// Return the RTF file extension filter for use in file open/save dialogs.
///
/////////////////////////////////////////////////////////////////////////////
std::string cRTFFile::GetExtensions(void)
{
    return "RTF Files (*.rtf *.RTF)" ;
}




/// @}


