#ifndef CEDITORFILE_H
#define CEDITORFILE_H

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

#include <string>
#include <utility>
#include <vector>


#include "src/core/editor/editorbase.h"
#include "src/core/document/document.h"


/// @ingroup File
/// @{

class cFile
{
public:
//    cFile(cDocument *document);
    cFile(cEditorBase *editor = nullptr) ;
    virtual ~cFile(void) = default;

    cDocument *mDocument;

    virtual bool CheckType(std::string filename) = 0 ;
    virtual bool LoadFile(std::string filename) = 0 ;
    virtual bool SaveFile(std::string filename, POSITION_T size) = 0 ;
    virtual bool CanLoad(void) = 0 ;
    virtual bool CanSave(void) = 0 ;
    virtual std::string GetExtensions(void) = 0 ;

    // When true, SaveFile() must not pop up interactive warning dialogs
    // (e.g. lossy-character-on-save prompts) -- used for automatic backup
    // writes and other saves the user didn't directly initiate, where a
    // blocking dialog would otherwise reappear on every autosave tick.
    void SetSilent(bool silent) { mSilent = silent ; }

    // What this format cannot hold of the document, one line per kind,
    // checked before SaveFile(); empty when nothing is lost
    virtual void CheckSave(std::vector<std::string> &losses) ;

    // What the last LoadFile() could not load, one line per kind
    std::vector<std::string> GetImportLosses(void) const ;
    void NoteImportLoss(const std::string &what, size_t count = 1) ;

    // Why the last LoadFile() failed, empty when the reader gives no reason
    const std::string& GetLoadError(void) const { return mLoadError ; }

//protected:
    void UpdateProgress(int percent) ;

    cEditorBase *mEditor ;
    bool mSilent = false ;

protected:
    // Markers and characters of the document that some format leaves out
    struct sContentCount
    {
        size_t formatting = 0 ;         // bold, italics, underline, strikethrough, super-, subscript
        size_t fonts = 0 ;
        size_t colours = 0 ;
        size_t notes = 0 ;              // footnotes and endnotes
        size_t comments = 0 ;           // comment and annotation notes
        size_t index = 0 ;              // index marks
        size_t lineCodes = 0 ;          // line feed and non-breaking space codes
        size_t controlBytes = 0 ;       // raw control bytes from a text file
        size_t sequences = 0 ;          // paragraph numbers and index entries kept as read
        size_t styles = 0 ;             // paragraph styles kept from a WordStar file
        size_t styleLibrary = 0 ;       // 1 with a style library
        size_t variables = 0 ;          // all variables
        size_t otherVariables = 0 ;     // variables other than date, time, page number and file name
        size_t wideCharacters = 0 ;     // characters above U+FFFF
    } ;
    void CountContent(sContentCount &count) ;

    static constexpr const char *TOO_LARGE_OR_DAMAGED = "The file is too large or damaged." ;
    std::string mLoadError ;

    static void AddLoss(std::vector<std::string> &losses, const std::string &what, size_t count) ;

private:
    std::vector<std::pair<std::string, size_t>> mImportLosses ;
};

/// @}

#endif // CEDITORFILE_H
