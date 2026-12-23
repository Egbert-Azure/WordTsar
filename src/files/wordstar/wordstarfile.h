#ifndef CWORDSTARFILE_H
#define CWORDSTARFILE_H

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


#include <vector>
#include <string>

#include "../../core/document/doctstructs.h"
//#include "doctstructs.h"
#include "../file.h"

#include "../../core/document/document.h"
#include "fontclassifier.h"

/// @ingroup File
/// @{

/////////////////////////////////////////////////////////////////////////////
///
/// @enum eSequence
///
/// @brief
/// WordStar internal sequence types.
/// Identifies the type of embedded control sequence encountered
/// during WordStar file parsing.
///
/////////////////////////////////////////////////////////////////////////////
enum eSequence
{
    SEQ_HEADER,                 // file header block (done)
    SEQ_COLOR,                  // foreground/background color change (done)
    SEQ_FONT,                   // font selection by index (done)
    SEQ_FOOTNOTE,               // footnote marker and text (done)
    SEQ_ENDNOTE,                // endnote marker and text (done)
    SEQ_ANNOTATION,             // annotation marker and text (done)
    SEQ_COMMENT,                // embedded comment block (done)
    SEQ_RESERVED1,              // reserved by WordStar
    SEQ_RESERVED2,              // reserved by WordStar
    SEQ_TAB,                    // tab stop definition (partial)
    SEQ_RESERVED3,              // reserved by WordStar
    SEQ_ENDOFPAGE,              // forced page break
    SEQ_PAGEOFFSET,             // page offset override
    SEQ_PARAGRAPHNUMBER,        // auto paragraph numbering
    SEQ_INDEXENTRY,             // index entry marker
    SEQ_PRINTERCONTROL,         // raw printer control codes
    SEQ_GRAPHICS,               // embedded graphics reference
    SEQ_PARAGRAPHSTYLE,         // paragraph style definition
    SEQ_RESERVED4,              // reserved by WordStar
    SEQ_RESERVED5,              // reserved by WordStar
    SEQ_RESERVED6,              // reserved by WordStar
    SEQ_ALTFONT,                // alternate font selection
    SEQ_TRUNCATE,               // truncation marker
    SEQ_JAPANESE,               // Japanese character set sequence

    // Non-standard sequences (WordTsar extensions).
    // WordStar 7.0D ignores unknown sequences gracefully.
    SEQ_RGBCOLOR,               // RGB color triplet (WordTsar extension)
    SEQ_NEWFONT                 // full font specification (WordTsar extension) (done)
} ;


/////////////////////////////////////////////////////////////////////////////
///
/// @struct sOrgFont
///
/// @brief
/// Original font properties from a WordStar file.
/// Stores the font name and classified properties (style, proportional,
/// math, symbol) for mapping WordStar fonts to system fonts.
/// The systemName field holds the modern cross-platform font name
/// used by BuildFontList() for index-based font resolution.
///
/////////////////////////////////////////////////////////////////////////////
struct sOrgFont
{
    std::string name ;
    eFontStyle style ;
    bool proportional ;
    bool math ;
    bool symbol ;
    std::string systemName ;
} ;

class cWordstarFile : public cFile
{
public:
    cWordstarFile(cEditorBase *editor = nullptr);
    ~cWordstarFile(void);

    bool CheckType(std::string filename) ;

    bool LoadFile(std::string filename) ;
    bool HasSkippedRecords(void) const ;        // The last load skipped a color, font or tab record of the wrong size
    const std::string& GetDamage(void) const ;  // Why the last load found the file damaged; empty when intact
    bool SaveFile(std::string filename, POSITION_T size) ;
    bool SaveRange(std::string filename, POSITION_T start, POSITION_T end) ;
    bool BuildRange(POSITION_T start, POSITION_T end, std::string &bytes) ;
    enum eNoteChange { NOTE_CHANGE_NONE, NOTE_CHANGE_REPLACE, NOTE_CHANGE_INSERT, NOTE_CHANGE_REMOVE } ;
    void SetNoteChange(eNoteChange change, POSITION_T position, const sNote &note, bool endnote) ;   // EncodeRange() writes this note at position instead of the document's
    bool ConfirmCodePage(POSITION_T start, POSITION_T end) ;
    bool ConfirmCodePage(const std::string &text) ;
    void SetWriteStyles(bool write) ;       // false: EncodeRange() leaves out the paragraph styles
    std::string EncodeRange(POSITION_T start, POSITION_T end, uint32_t &stylecounter) ;
    std::string EncodeText(const std::string &text) ;

    static bool IsWordStarData(const std::string &filename) ;
    static bool HasHeader(const std::string &filename) ;
    static std::string StyleLibrary(const std::string &filename) ;   // the style library at the end of a WordStar 5+ file
    static bool InsertAtTextEnd(const std::string &filename, const std::string &bytes) ;
    static std::string LineEndBeforeAppend(const std::string &text, const std::string &lineEnd) ;
    static bool ReplaceFileContent(const std::string &filename, const std::string &data) ;

    static sNote NewNote(eNoteKind kind, cEditorBase *editor = nullptr) ;
    static bool DecodeNote(const sNote &note, cDocument &content, cEditorBase *editor = nullptr) ;
    static bool EncodeNote(cDocument &content, sNote &note, cEditorBase *editor = nullptr) ;

    bool CanLoad(void) ;
    bool CanSave(void) ;

    std::string GetExtensions(void) ;

    void HandleChar(unsigned char c, size_t loop) ;

private :
    bool ReadFile(const std::string &filename) ;
    size_t CountUnmappable(const std::string &str) ;
    eCodePage CodePage(void) ;
    bool AskCodePage(size_t unmappableCount) ;
    void EncodeCharacter(const std::string &str, std::string &out, uint32_t &stylecounter) ;

    void FlushVariable(void) ;
    bool SequenceAfterEscape(void) ;
    void HandleSequence(void) ;
    bool ReadBytes(size_t count, std::string &bytes) ;
    void NoteDamage(const std::string &what, long offset) ;
    
    void InsertExtendedChar(unsigned char c) ;
    
    void BuildFontList(void) ;

    void ParseHeader(void) ;
    void ParseColor(void) ;
    void ParseFont(void) ;
    void ParseNewFont(void) ;
    void ParseTab(void) ;

    void ParseNote(std::string sequence, eSequence type) ;
    static bool SplitNote(const std::string &sequence, eNoteSymbol &symbol, std::string &text, size_t &nested) ;

    void InsertFootnote(void) ;

protected:

private:
    FILE *mFile = nullptr ;
    bool mInIndex ;                     ///< true if we are in an index word, else false.
    std::string mIndexWord ;               ///< the word we need to index

    bool mExtendedChar ;                ///< true if we've seen a STYLE_EXTSTART recently
    unsigned char mLastChar ;           ///< HandleChar()'s previous character, per-instance (was a function-local static, leaking across separate LoadFile() calls in the same process)
    size_t mExtStartPosition ;          ///< HandleChar()'s position when the current extended-char sequence started, per-instance (same reason)
    unsigned char mExtStartChar ;       ///< byte that started the current extended-char sequence (ESC or 0x9B)

    // Variable detection state machine (&X& patterns)
    bool mInVariable ;                  ///< true if we've seen the opening '&'
    unsigned char mVariableChar ;       ///< the character between the '&' markers

    uint32_t mStyleOffset ;                           ///< pointer to start of tyles (end of document)

    bool mWriteStyles = true ;          ///< SetWriteStyles()
    bool mKeepStyles = true ;           ///< false while a file is read whose style library is not the document's
    bool mInNote = false ;              ///< true while a note body is read: note sequences in it become raw sequences
    eNoteChange mNoteChange = NOTE_CHANGE_NONE ;   ///< SetNoteChange(): what EncodeRange() does at mNoteChangePosition
    POSITION_T mNoteChangePosition = 0 ;            ///< position of the note marker, or where a new note goes
    sNote mNoteChangeNote ;                         ///< the note written there
    bool mNoteChangeEndnote = false ;               ///< mNoteChangeNote is an endnote
    void AppendNoteSequence(const sNote &note, bool endnote, std::string &out, uint32_t &stylecounter) ;
    bool mSkippedRecord = false ;       ///< a color, font or tab record had the wrong size and was not loaded
    std::string mDamage ;               ///< first structural damage the load found, with its offset; empty when intact
};


/// @}

#endif // CWORDSTARFILE_H
