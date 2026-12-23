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

#ifndef EDITORBASE_H
#define EDITORBASE_H

#include "src/core/layout/layoutstructs.h"
#include "src/core/layout/layoutbase.h"
#include "src/core/document/document.h"
#include "src/core/document/documentlistener.h"
#include "src/core/recovery/recoveryfile.h"
#include <atomic>
#include <functional>
#include <thread>
#include <vector>

class IInputHandler;
class cMacroEngine;
class IMacroKeySink;
class cWordstarFile;
struct sKeyStroke;

/////////////////////////////////////////////////////////////////////////////
///
/// @struct sStatus
///
/// @brief
/// Editor state snapshot for the status bar display.
/// Contains cursor position, page/word/char counts, formatting state,
/// and current font/file information. Updated periodically by the editor.
///
/////////////////////////////////////////////////////////////////////////////
struct sStatus
{
    long column;
    long line;
    long page;
    long pagecount;
    long wordcount;
    long charcount;
    bool showcontrol;
    bool saving;
    bool mode;
    bool attrib;
    bool bold;
    bool italic;
    bool underline;
    eJustification just;
    eHelpDisplay help;
    std::string style;
    std::string font;
    std::string filename;
    double vPosition;               // Vertical position in user measurement units
    double hPosition;               // Horizontal position in user measurement units
    std::string measureSuffix;      // Measurement suffix: "\"", " cm", " mm"
    bool blockSet;                  // Whether a block selection is active
    bool columnMode;                // Column blocks on (^KN)
    bool columnReplace;             // Column replace on (^KI)
    bool backgroundBusy;            // Whether background layout is in progress
    std::string markers;            // Active place markers (e.g. "150" if markers 1, 5, 0 are set)
    std::string macroState;         // "Recording", "Type, then press Enter" (macro pause) or empty
};

/////////////////////////////////////////////////////////////////////////////
///
/// @struct sFindRequest
///
/// @brief
/// Answer to a Find or Find and Replace prompt. The options are the WS7
/// option letters: B backward, G entire file, R rest of file (Replace),
/// N replace without asking, U ignore case, M maintain case (Replace),
/// W whole words, ? wildcard.
///
/////////////////////////////////////////////////////////////////////////////
struct sFindRequest
{
    std::string text;               // Text to find
    std::string replace;            // Replacement text (Replace only)
    bool backward = false;          // B
    bool ignoreCase = false;        // U
    bool maintainCase = false;      // M (Replace only)
    bool wholeWord = false;         // W
    bool wildcard = false;          // ?
    bool dontAsk = false;           // N
    int scope = 0;                  // 0 next occurrence, 1 entire file (G), 2 rest of file (R)
};

/////////////////////////////////////////////////////////////////////////////
///
/// @struct sColumnRow
///
/// @brief
/// One layout line of a column block (^KN): the line's text and the part
/// of it inside the rectangle. In a line with tabs, from..to holds whole
/// cells plus one separator tab; contentFrom..contentTo the cells alone.
///
/////////////////////////////////////////////////////////////////////////////
struct sColumnRow
{
    PARAGRAPH_T paragraph = 0;      // Paragraph of the line
    POSITION_T lineStart = 0;       // First position of the line
    POSITION_T lineEnd = 0;         // End of the line's text (a hard return is not part of it)
    POSITION_T from = 0;            // First position in the rectangle
    POSITION_T to = 0;              // End of the part in the rectangle
    POSITION_T contentFrom = 0;     // from..to without the separator tab
    POSITION_T contentTo = 0;
    bool tabbed = false;            // The line has tabs: its cells are separated by tabs
};

std::string FindOptionLetters(const sFindRequest& request);                  // Option letters of a request
void ApplyFindOptionLetters(const std::string& letters, sFindRequest& request);   // Set the options from letters

/////////////////////////////////////////////////////////////////////////////
///
/// @class cEditorBase
///
/// @brief
/// Non-Qt base class for editor functionality.
/// Contains all business logic for document navigation, caret positioning,
/// scrolling, and viewport management without any UI dependencies.
///
/// This class uses the Template Method pattern: derived classes must
/// implement platform-specific operations (Repaint, GetViewportHeight, etc.)
/// while the base class provides all the business logic.
///
/// Coordinates are stored in TWIPS (platform-independent). Derived classes
/// convert to their own coordinate systems during rendering.
///
/// Design for subclass reuse:
/// - All state is platform-independent
/// - Pure virtual methods for platform-specific operations
/// - No Qt dependencies (no QWidget, QPainter, QRect, etc.)
/// - Caret position is simple COORD_T values, not rectangle objects
///
/////////////////////////////////////////////////////////////////////////////
class cEditorBase : public cDocumentListener
{
    // =================================================================
    //  METHODS
    // =================================================================

public:
    // Construction / Destruction
    cEditorBase(void);
    virtual ~cEditorBase(void);

    // Default starting directory for file dialogs (user's Documents folder,
    // falling back to "./" if it can't be determined) when no explicit
    // "Default Directory" preference has been set.
    static std::string DefaultFileDir(void);

    // Document Listener Implementation
    void OnDocumentChanged(PARAGRAPH_T fromParagraph) override ;
    void OnDocumentCleared(void) override ;

    // Pure Virtual - Platform Rendering
    virtual void Repaint(void) = 0;                           // Trigger platform-specific repaint
    virtual COORD_T GetViewportHeight(void) const = 0;        // Get viewport height in twips
    virtual void StartCaretTimer(long delay) = 0;             // Start platform-specific blink timer
    virtual void StopCaretTimer(void) = 0;                    // Stop platform-specific blink timer
    virtual void PerformVisualUpdate(void) = 0;               // Caret + scroll + repaint (platform-specific)
    virtual void UpdateHorizontalScroll(void) {}              // Keep the caret in view horizontally (GUI; default none)
    virtual PARAGRAPH_T GetLastVisibleParagraph(void) = 0;    // Find last visible paragraph from layout data

    // Pure Virtual - Platform UI Dialogs
    virtual void NotImplemented(const std::string& command) = 0;  // Show "not implemented" message
    virtual void InvalidCommand(const std::string& command) = 0;  // Show "invalid command" message
    virtual void SetTitle(const std::string& title) = 0;          // Set window title
    virtual void ShowError(const std::string& title, const std::string& message) = 0;    // Show error dialog
    virtual void ShowMessage(const std::string& title, const std::string& message) = 0;  // Show info message dialog
    virtual bool AskYesNo(const std::string& title, const std::string& question) = 0;    // Show yes/no dialog, return true if yes
    virtual void About(void) = 0;                             // Show about dialog
    virtual void Quit(void) = 0;                              // Quit the application
    virtual void SetEnabled(bool enabled) = 0;                // Enable/disable editor input

    // Pure Virtual - Clipboard and Search
    virtual void ClipboardCopy(void) = 0;                     // Copy block to system clipboard
    virtual void ClipboardPaste(void) = 0;                    // Paste from system clipboard
    void Find(void);                                          // Ask for the search, then find (^QF)
    virtual void FindAgain(void) = 0;                         // Repeat last find
    virtual bool ReplaceAgain(bool noquery = false) = 0;      // Repeat last replace
    void Replace(void);                                       // Ask for the search and replacement, then replace (^QA)
    virtual bool PromptFind(sFindRequest& request) = 0;       // Find dialog; request holds the current values; false on cancel
    virtual bool PromptReplace(sFindRequest& request) = 0;    // Find and Replace dialog; as PromptFind
    virtual void GotoCharacter(void) = 0;                     // Show goto character dialog
    virtual void GotoCharacterBackward(void) = 0;             // Show goto character backward dialog
    virtual void GotoPage(void) = 0;                          // Show goto page dialog
    virtual void DeleteToChar(void) = 0;                      // Show delete to character dialog
    virtual void ChangeHelpLevel(void) = 0;                   // Prompt for and apply a new WS4 help level (0-3)

    // Pure Virtual - Formatting and Layout Dialogs
    virtual void SelectFont(void) = 0;                        // Show font selection dialog
    virtual void SelectColor(void) = 0;                       // Show color selection dialog
    virtual void PageLayout(void) = 0;                        // Show page layout dialog
    virtual void PrintPreview(void) = 0;                      // Show print preview
    virtual void Print(void) = 0;                             // Print the document (^KP)
    virtual void SpellCheckDocument(void) = 0;                // Spell check from the cursor to the end (^QL)
    virtual void SpellCheckWord(void) = 0;                    // Spell check word at cursor
    virtual void SpellCheckEnterWord(void) = 0;               // Spell check user-entered word
    virtual void WordCountBlock(void) = 0;                    // Count words in block, display result
    virtual void ToggleShowControl(void) = 0;                 // Toggle control code display mode
    virtual void Thesaurus(void) = 0;                         // Look up synonyms for the word at cursor (^QJ)

    // Pure Virtual - Write Block to File overwrite/append prompt (^KW's own
    // O/A/Esc choice, styled per frontend); WriteBlockToFile() below is the
    // shared, non-UI part.
    enum class eFileExistsChoice { Overwrite, Append, Cancel };
    virtual eFileExistsChoice ConfirmOverwriteOrAppend(const std::string& filename) = 0;

    // Pure Virtual - ^KW file prompt with the Copy in ASCII Format box.
    // asciiFormat [in,out] is the box state; with asciiLocked the box shows
    // ticked and cannot be changed. Returns the file name, empty on cancel.
    virtual std::string PromptForWriteBlockFile(bool& asciiFormat, bool asciiLocked) = 0;

    // Shared (concrete) -- implemented once in editorbase.cpp since they only
    // need cEditorBase's own document/layout access, no frontend-specific UI.
    void SortBlock(bool ascending);                           // Sort marked block's paragraphs (^KZ,A/D)
    void CenterTextVertically(void);                          // Center cursor-to-page-break text on the page (^OV)
    void TemporaryIndent(void);                                // Indent current paragraph one more tab stop, reverting after it (^OG)
    void WriteBlockToFile(void);                               // Write marked block to another file (^KW)
    std::string GetClipboardText(void);                        // Marked block as clipboard copy writes it
    std::string GetAsciiBlockText(POSITION_T start, POSITION_T end);   // ^KW Copy in ASCII Format text of a range
    enum class eWriteBlockResult { Written, Declined, Failed };
    eWriteBlockResult WriteBlock(POSITION_T start, POSITION_T end, const std::string& filename,
                                 bool asciiFormat, eFileExistsChoice choice);   // ^KW write of a range to a file

    // Undo/Redo (the frontend refreshes its display in UpdateAfterUndoRedo)
    bool Undo(void);                                          // Undo last action; false if nothing to undo
    bool Redo(void);                                          // Redo last undone action; false if nothing to redo
    virtual void UpdateAfterUndoRedo(void) {}                 // Re-layout and repaint after an undo or redo

    // Pure Virtual - File Operations
    virtual void LayoutDocument(bool force) = 0;              // Layout document (platform-specific refresh)
    virtual bool LoadFile(const std::string& filename) = 0;   // Load file with platform progress display, replacing the current document
    virtual bool InsertFileAtCursor(const std::string& filename) = 0; // Insert a file's parsed content at the cursor, real WS7 ^KR/Insert>File
    virtual bool SaveFile(const std::string& filename) = 0;   // Save file
    virtual void EmergencySaveFile(char *text) = 0;           // Emergency save on fatal error (e.g., bad_alloc)
    virtual std::string PromptForLoadFile(void) = 0;          // Show file open dialog
    std::string RequestLoadFile(void);                        // File name from the playing macro, otherwise PromptForLoadFile
    virtual std::string PromptForSaveFile(void) = 0;          // Show file save dialog
    std::string CurrentSavePath(void) const;                  // File a plain save writes; empty when Save As must name it first
    static bool IsExportName(const std::string& path);        // True for a .rtf or .docx name: a save there writes a copy
    static std::string SaveFailedMessage(const std::string& path);    // The error after a failed save of path
    std::string SaveAsSuggestion(void) const;                 // NAME.ws for a Word or RTF original, NAME-recovered.ws for a damaged file, otherwise empty
    std::string DamagedLoadMessage(void) const;               // The message after a damaged WordStar file loads
    void NoteLoadedFile(const std::string& path, bool damaged);   // After a successful load: protect a damaged file's copies from backups
    void NoteSkippedRecords(bool skipped);                    // After a successful load: say on the status line that a damaged record is missing
    std::string BackupTarget(void) const;                     // The file a backup writes: mBackupFileName unless a damaged load protects it
    static std::string BackupNameFor(const std::string& path);    // NAME-bak.ws for NAME.ws or NAME, NAME-EXT-bak.ws for NAME.EXT
    std::string KeepNewerBackup(const std::string& path);     // Rename a newer, different backup of path; returns the new name or empty
    void SetCheckNewerBackup(bool check);                     // false: KeepNewerBackup() renames nothing (hidden generator editors)
    std::string KeptBackupMessage(const std::string& kept) const; // The message after KeepNewerBackup() renamed the backup
    void ResetBackupName(void);                               // Untitled backup name in the temp folder
    bool BackupNeeded(void) const;                            // The document changed since the last save, load or backup
    void NoteBackupWritten(void);                             // The document as it is now is in the backup

    // Crash recovery: the document's recovery file (recoveryfile)
    bool WriteRecoveryFile(void);                             // Write the document's recovery file
    bool AutoSaveRecovery(void);                              // On autosave: write the recovery file of a document changed since the last one
    bool EmergencyRecoverySave(void);                         // Out of memory or termination: write it and keep it after the editor ends
    void RemoveRecoveryFile(void);                            // After a clean save, close or quit
    const std::string& GetRecoveryPath(void) const;           // The recovery file written; empty when there is none
    bool RecoveryModified(void);                              // The document is modified, or closing its open note would change it
    int OpenNoteChange(sNote& note);                          // What CloseNote() would write for the open note (cWordstarFile::eNoteChange)
    int AddOpenNote(cWordstarFile& writer);                   // Write the open note as closing it would; returns the change
    bool StartupRecovery(void);                               // Offer the recovery files left behind; true when one was opened
    bool RecoverFromFile(recoveryfile::sEntry& entry);        // Open a recovery file as the document; it becomes the document's recovery file
    virtual recoveryfile::eAction AskRecovery(std::vector<recoveryfile::sEntry>& entries, size_t& index);   // Recover, Discard or Later
    bool PlainSaveNeeded(void) const;                         // Modified, or still named after a Word or RTF original
    void ResetAfterFailedLoad(void);                          // Empty untitled document after a failed load
    virtual bool CloseEvent(void) = 0;                        // Handle close (confirm save)
    virtual void FileIOProgress(int /*percent*/) {}           // Report file I/O progress (default no-op)
    virtual void Preferences(void) {}                         // Show preferences dialog (default no-op)
    virtual void SystemPreferences(void) {}                   // Show system preferences dialog (default no-op)
    virtual void ToggleFullscreen(void) {}                    // Toggle fullscreen mode (default no-op)
    virtual void AbandonFile(void);                           // Abandon current file (^KQ)
    virtual void OnSaveAndClose(void) {}                      // After ^KD has saved and cleared the document (default no-op)

    // Post-Command Update
    void PerformPostCommandUpdate(void);

    // Before drawing the text: lay out again from the first paragraph on
    // screen whose layout is older than the text; true if any was laid out
    bool LayoutOutdatedParagraphsOnScreen(void);

    // Full layout of the document; clears mLayoutInt and mLayoutRest
    void LayoutWholeDocument(std::function<void(int)> progressCallback = nullptr);

    // Keyboard input: every typed key goes through FeedKey, which runs
    // BeforeKey, DispatchKey and, if the key was handled, AfterKey.
    virtual IInputHandler* GetInput(void) const = 0;          // Active input handler
    bool FeedKey(const sKeyStroke& key);
    virtual void BeforeKey(const sKeyStroke& /*key*/) {}      // Front-end work before a key (default none)
    virtual void AfterKey(const sKeyStroke& /*key*/) {}       // Front-end update after a handled key (default none)

    // Macros: ^MR record, ^MP play, Alt+- pause, Alt+= end recording,
    // ^MD edit, ^ME rename, ^MO copy, ^MY delete
    void MacroRecord(void);
    void MacroPlay(void);
    void MacroEdit(void);
    void MacroRename(void);
    void MacroCopy(void);
    void MacroDelete(void);
    void MacroPause(void);
    void MacroEndRecording(void);
    bool IsMacroRecording(void) const;
    bool IsMacroPlaying(void) const;
    std::string MacroStateText(void) const;                   // sStatus::macroState
    void SetMacroKeySink(IMacroKeySink* sink);                // Receiver of played keys; nullptr for FeedKey
    bool MacroInterceptKey(const sKeyStroke& key);            // Enter/Esc at a playback pause outside FeedKey
    bool MacroAcknowledges(void);                             // Message while a played key runs: true if the macro's IfException answers it (no dialog)
    bool MacroAnswersQuestion(bool& yes);                     // Yes/no question while a played key runs: as MacroAcknowledges, yes the answer
    void BeginMacroUndo(void);                                // Open the undo step of a playback
    void EndMacroUndo(bool sameDocument);                     // Close it; sameDocument false after the document was cleared
    virtual void AfterMacroKey(void) {}                       // Front-end update after each played key (default none)
    virtual bool MacroStopRequested(void) { return false; }   // True when a played key quits or closes the document
    virtual std::string PromptText(const std::string& title, const std::string& label) = 0;   // Text prompt; empty on cancel
    virtual std::string ChooseFromList(const std::string& title,
                                       const std::vector<std::string>& items) = 0;          // List choice; empty on cancel
    virtual bool OpenDocument(const std::string& path);       // Replace the document with a file after SaveBeforeReplace
    enum class eSaveChoice { Save, DontSave, Cancel };
    virtual eSaveChoice AskSaveChanges(const std::string& name);   // "Save changes to NAME first?": Save default, Esc Cancel; Cancel here
    bool SaveBeforeReplace(void);                             // Before a modified document is replaced: false when it stays
    bool AskReplaceFile(const std::string& title, const std::string& question);   // AskYesNo before an existing file is replaced; ws focuses No
    bool MayWriteSaveAsTarget(const std::string& path);      // Save As target is new or the document's own file, or AskReplaceFile said Yes
    virtual bool AskSaveLosses(const std::string& filename, const std::vector<std::string>& losses);   // "Saving as NAME leaves out: ... Save anyway?"; No focused in ws
    virtual void ShowOpenLosses(const std::string& filename, const std::vector<std::string>& losses);  // "Opening NAME left out: ..."
    static std::string SaveLossesMessage(const std::string& filename, const std::vector<std::string>& losses);
    static std::string OpenFailedMessage(const std::string& filename, const std::string& reason);
    static std::string InsertFailedMessage(const std::string& filename, const std::string& reason, bool partial);
    static std::string OpenLossesMessage(const std::string& filename, const std::vector<std::string>& losses);

    // Notes (^ONF, ^ONE): the note text is edited by a second editor on a
    // document of its own, shown by the front end below this editor. Keys
    // fed to either editor, and macros, act on the note. This editor's
    // document does not change until the note closes; closing writes the
    // note in one undo step.
    bool OpenNewNote(eNoteKind kind);                         // New footnote or endnote at the cursor; false if no note opened
    bool OpenNoteAtCursor(void);                              // ^OND: the footnote or endnote at the cursor; false if none opened
    bool GotoNextNote(void);                                  // ^ONG: cursor to the next note marker; false if there is none
    void CloseNote(bool keep, bool quiet = false);            // keep: ^KD ^KS ^KX; otherwise ^KQ, which asks if the note changed; quiet: no dialog
    bool IsNoteOpen(void) const;                              // A note of this editor's document is open
    bool IsNoteEditor(void) const;                            // This editor edits a note
    cEditorBase* GetNoteEditor(void) const;                   // Editor of the open note, nullptr if none
    std::string GetNoteTitle(void) const;                     // "Footnote n" or "Endnote n" of the open note

    // Dirty State
    void ResetDocumentDirty(void) ;
    bool IsDocumentDirty(void) const ;

    // Display Mode
    void SetDisplayMode(eDisplayMode mode);
    eDisplayMode GetDisplayMode(void) const;
    void ToggleDisplayMode(void);
    bool IsPageModeSupported(void) const;

    // TUI-only: center the editing pane horizontally in the terminal instead
    // of pinning it to the left edge (the character-grid equivalent of the
    // GUI's pixel-based page centering). No-op where not overridden (GUI uses
    // ToggleDisplayMode/page mode for its own centering instead).
    virtual void ToggleCenterView(void) {}

    // Document/Layout Accessors
    cDocument* GetDocument(void) const;
    cLayoutBase* GetLayout(void) const;

    // Sibling Editor (Reveal Codes)
    void SetSiblingEditor(cEditorBase* sibling) ;

    // Scroll Management
    virtual void SetScrollOffset(COORD_T offset);
    COORD_T GetScrollOffset(void) const;
    COORD_T CalculateTotalDocumentHeight(void) const;

    // Viewport Management
    void CalculateViewport(void);
    const sViewport& GetViewport(void) const;

    // Caret Movement
    void CalculateCaretPosition(void);
    void MoveCaretOffHiddenContent(void);                     // forward to the next visible text if the caret is on hidden content
    virtual void ScrollIntoView(void);
    void MoveCaretLeft(void);
    void MoveCaretRight(void);
    void MoveCaretWordLeft(void);
    void MoveCaretWordRight(void);
    void MoveCaretLine(int delta);
    void MoveCaretPage(int delta);
    void MoveCaretToDocStart(void);
    void MoveCaretToDocEnd(void);

    // Navigation (high-level, includes visual update)
    virtual void ScrollUp(void);
    virtual void ScrollDown(void);
    void MoveCursorTopLeft(void);
    void MoveCursorBottomRight(void);
    void MoveCursorTopofFile(void);
    void MoveCursorEndofFile(void);
    void MoveCursorStartBlock(void);
    void MoveCursorEndBlock(void);
    void MoveCursorStartLine(void);
    void MoveCursorEndLine(void);
    void InsertDotCommandEntry(const std::string &dotPrefix, const std::string &text);
    void IndexEntry(void);                                    // Prompt for an index entry, insert .ix (^ONI)
    void KeepLinesTogetherPage(void);                         // Prompt for a line count, insert .cp n
    void GotoPreviousPosition(void);
    void GotoLastFindandReplace(void);
    void GotoFontTag(void);

    // Text Editing
    void InsertText(const std::string& text, bool rawBytes = false);
    void InsertPastedText(const std::string& text);              // Plain-text clipboard paste
    void Delete(POSITION_T pos, POSITION_T length);
    void MarkDocumentSaved(void) ;                            // mark the document saved (closes the typing group, sets the save point)
    void DeleteChar(void);
    void ToggleInsertOverwrite(void);
    void DeleteWordRight(void);
    void DeleteWordLeft(void);
    void LineBreak(void);
    void Backspace(void);
    void DeleteKey(void);
    void Tab(void);
    void InsertWordStarString(const std::string& text);
    void InsertCenterTab(void);
    void InsertRightTab(void);
    void InsertSoftHyphen(void);                               // Insert optional/soft hyphen at cursor (^OE)

    // Delete Line Operations
    void DeleteLine(void);
    void DeleteLineLeft(void);
    void DeleteLineRight(void);

    // Undo Grouping
    void CloseTypingGroup(void) ;

    // Block Operations
    void SetPreviousBlock(void);
    void CopyBlock(void);
    void MoveBlock(void);
    void DeleteBlock(void);
    void SetBeginBlock(void);
    void SetEndBlock(void);
    void UnSetBlock(void);
    bool RefuseHiddenBlock(void);   // true and a message if the block is hidden (not at help level 0)
    void ToggleHideBlock(void);
    void UpperCaseBlock(void);
    void LowerCaseBlock(void);
    void SentenceCaseBlock(void);

    // Column blocks (^KN) and column replace (^KI): one setting for every
    // editor of the session, off at start, not saved (columnblock.cpp)
    static void SetColumnMode(bool on);
    static bool GetColumnMode(void);
    static void SetColumnReplace(bool on);
    static bool GetColumnReplace(void);
    void ToggleColumnMode(void);
    void ToggleColumnReplace(void);
    bool IsColumnBlock(void) const;                              // Column mode on and a block marked
    std::vector<sColumnRow> GetColumnRows(void);                 // Rows of the marked column block, from the current layout
    bool GetColumnLineRange(const sLineLayout& line, POSITION_T& from, POSITION_T& to);   // Part of a laid out line in the column block; false if none

    // Batch Update
    void BeginBatchUpdate(void);
    void EndBatchUpdate(void);

    // Position Save/Restore
    void SavePosition(int offset);
    void GotoSavePosition(int offset);

    // Formatting
    void ToggleJustification(void);
    void ToggleWordWrap(void);
    void ToggleHyphenation(void);
    void SetAlignment(eJustification align) ;
    void SetParagraphAlignment(eJustification align) ;

    // Font and Display Settings
    void SetFont(const std::string& font);
    std::string GetFont(void) const;
    void SetShowControls(eShowControl show);
    eShowControl TagsOffShowControl(void) const;   // display mode with command tags (^OD) off
    bool SetCommandTags(bool on);                   // returns true if the display mode changed
    eShowControl GetShowControls(void) const;
    bool SoftSpaceDotsShown(void) const;
    void SetShowDot(bool show);
    bool GetShowDot(void) const;
    void SetMeasurement(const std::string& measure);
    void SetPaperSize(COORD_T width, COORD_T height);
    void SetPageSetup(const sPageSetup& setup);
    std::string GetMeasurement(void) const;

    // Codepage
    void SetCodePage(eCodePage page);
    eCodePage GetCodePage(void);

    // Spell check dot commands
    bool GetSpellCheckDotCommands(void) const;
    void SetSpellCheckDotCommands(bool val);

    // Line Lookup
    LINE_T LineFromY(COORD_T yTwips);

    // Caret Position Accessors
    COORD_T GetCaretX(void) const;
    COORD_T GetCaretY(void) const;
    COORD_T GetCaretWidth(void) const;
    COORD_T GetCaretHeight(void) const;

    // Caret Visibility
    bool GetDrawnCaret(void) const;
    bool GetDoDrawCaret(void) const;
    void SetDrawnCaret(bool drawn);
    void SetDoDrawCaret(bool doDraw);

    // Document Position Accessors
    POSITION_T GetCaretDocumentPosition(void) const;
    LINE_T GetCaretLine(void) const;
    PARAGRAPH_T GetCaretParagraph(void) const;
    COORD_T GetCaretStickyX(void) const;
    PAGE_T GetCaretPageNumber(void) const;
    COORD_T GetCaretPageY(void) const;
    POSITION_T GetCaretLineDocPosition(void) const;

    // Display Settings Accessor
    const sDisplaySettings& GetDisplaySettings(void) const;

    // Debug Overlays
    void SetShowViewportDebug(bool show);
    void SetShowBoxStats(bool show);
    void SetShowBoxOutlines(bool show);
    bool GetShowViewportDebug(void) const;
    bool GetShowBoxStats(void) const;
    bool GetShowBoxOutlines(void) const;

    // Status Bar
    void GetStatus(sStatus& status);
    void SetStatusMessage(const std::string& msg, bool busy = false, int durationFrames = 60, bool error = false);
    std::string GetStatusMessage(void) const;
    bool IsStatusBusy(void) const;
    bool IsStatusError(void) const;
    void TickStatusMessage(void);

protected:
    // Find and Replace prompt: request holds the current values on entry
    bool RequestFind(sFindRequest& request, bool replace);

    // Replacement for the length characters at the cursor, in their case when Maintain Case is on
    std::string ReplacementText(POSITION_T length);

    // Start position for the next FindNext/FindPrev call; clears mSearchFromCursor
    POSITION_T NextSearchStart(void);
    POSITION_T FindPrevToReplace(void);

    // Caret Coordinate Helpers
    void AdjustCaretYForPageMode(const sLineLayout* line);
    COORD_T ScreenYToViewportY(const sLineLayout* line) const;

    // Sibling Caret Sync
    void SyncSiblingCaret(void) ;

    // Caret Segment Hook
    virtual void OnCaretSegmentResolved(const sLineLayout& line,
                                        size_t segmentIndex,
                                        const sSegmentLayout& segment,
                                        size_t graphemeIndex,
                                        bool atEndOfLine);

    // Hidden Content Skipping
    POSITION_T SkipOverHiddenContent(POSITION_T pos, int direction);

    // File State Persistence
    void LoadFileState(const std::string& filepath);
    void SaveFileState(const std::string& filepath);

    // Recent Files list
    void RecordRecentFile(const std::string& filepath);

    // Note pane (front end): ShowNotePane returns an editor on note, shown
    // with title, or nullptr if the front end has none. HideNotePane removes
    // the pane; the pane editor runs the key that closed it, so it must be
    // destroyed later, not during the call. The pane editor deletes note.
    virtual cEditorBase* ShowNotePane(cDocument* /*note*/, const std::string& /*title*/) { return nullptr; }
    virtual void HideNotePane(cEditorBase* /*pane*/) {}

private:
    /////////////////////////////////////////////////////////////////////////
    ///
    /// @struct sCaretCalcState
    ///
    /// @brief
    /// Carries shared state between the CalculateCaretPosition helper
    /// methods. Populated incrementally as each phase resolves its part
    /// of the document-position-to-screen-coordinate mapping.
    ///
    /////////////////////////////////////////////////////////////////////////
    struct sCaretCalcState
    {
        POSITION_T caretPos ;                    // document grapheme position
        PARAGRAPH_T para ;                       // paragraph containing caret
        const sParagraphLayout* paraLayout ;     // layout for that paragraph
        const sLineLayout* caretLine ;           // line containing caret
        POSITION_T paraStart ;                   // paragraph start in document
        POSITION_T offsetInPara ;                // caret offset within paragraph
        COORD_T caretX ;                         // resolved display X (layout X plus reveal decorations)
        COORD_T caretLayoutX ;                   // resolved layout (print) X
        COORD_T caretSegmentHeight ;             // text height (not line height)
        COORD_T caretGlyphWidth ;                // glyph width (for overwrite mode)
    } ;

    // Block Case Conversion
    void ConvertBlockCase(std::string (cDocument::*convert)(const std::string &)) ;

    // Column blocks (columnblock.cpp)
    struct sColumnLine ;
    struct sColumnBounds ;
    bool BuildColumnLine(PARAGRAPH_T para, size_t lineIndex, sColumnLine& line) ;
    bool ColumnLineAt(POSITION_T position, sColumnLine& line, size_t& lineIndex) ;
    bool GetColumnBounds(sColumnBounds& bounds) ;
    void LayoutForColumns(PARAGRAPH_T lastPara) ;
    static void ColumnRowOfLine(const sColumnLine& line, COORD_T left, COORD_T right, sColumnRow& row) ;
    bool CollectColumnRows(std::vector<sColumnRow>& rows, bool layoutFirst, bool* badShape = nullptr) ;
    void ColumnCopyOrMove(bool move) ;
    void ColumnDelete(void) ;
    void ColumnSort(bool ascending) ;
    std::string ColumnClipboardText(void) ;

    // Key of the note pane, without the macro hooks of FeedKey
    bool DispatchNoteKey(const sKeyStroke& key);
    // Opens a note editor on note at position (shared by ^ONF ^ONE ^OND)
    bool OpenNoteEditor(const sNote& note, eNoteKind kind, POSITION_T position, bool isNew);

    // Caret Calc Helpers
    bool LookupCaretParagraph(sCaretCalcState& state) ;
    void RelayoutFromParagraph(PARAGRAPH_T fromPara, PARAGRAPH_T caretPara) ;   // re-layout following paragraphs after a line count change
    bool HandleHiddenParagraph(sCaretCalcState& state) ;
    bool FindCaretLine(sCaretCalcState& state) ;
    void ResolveCaretGlyph(sCaretCalcState& state) ;
    void CalculatePrintX(const sCaretCalcState& state) ;

    // Helper Methods
    POSITION_T FindPositionAtX(const sLineLayout* line, COORD_T targetX);
    POSITION_T FindWordEnd(POSITION_T startPos);
    void ParseFontDescriptor(const std::string& fontDescriptor, const sLineLayout& line);

    // Text Helpers
    void CheckAndReplaceVariable(void);
    bool IsCJKPunctuation(const std::string& text);

    // Alignment Helpers (for SetParagraphAlignment)
    bool IsOjDotCommand(PARAGRAPH_T para);
    eJustification GetAlignmentFromEndState(PARAGRAPH_T para);
    eJustification FindNextTextParagraphAlignment(PARAGRAPH_T currentPara);
    std::string AlignmentToDotCommand(eJustification align);

    // Helpers for TemporaryIndent (^OG) and CenterTextVertically (^OV)
    bool IsLmDotCommand(PARAGRAPH_T para);
    COORD_T GetLmMarginValue(PARAGRAPH_T para);
    std::string FormatLmDotCommand(COORD_T twips);
    bool IsPageBreakDotCommand(PARAGRAPH_T para);

    // Hidden Content Skipping
    POSITION_T SkipHiddenParagraphs(POSITION_T pos, int direction);
    POSITION_T SkipHiddenControlCodes(POSITION_T pos, int direction);

    // Display Mode Hooks
    virtual void OnBeforeDisplayModeChange(eDisplayMode newMode) ;
    virtual void OnAfterDisplayModeChange(eDisplayMode newMode) ;

    // Idle Layout Hook
    virtual void TriggerIdleLayout(void) ;
    virtual bool IsIdleLayoutRunning(void) const ;                       // Idle layout has work scheduled
    virtual void GetParagraphsOnScreen(PARAGRAPH_T& first, PARAGRAPH_T& last) ; // First and last paragraph drawn

    // =================================================================
    //  MEMBER VARIABLES
    // =================================================================

public:
    // Editor State
    std::string mFileName;              // Current filename
    std::string mBackupFileName;        // Backup filename (derived from mFileName)
    std::string mBackupUuid;            // Unique ID for untitled document temp backups
    bool mCheckNewerBackup = true;      // KeepNewerBackup() looks at the backup
    uint64_t mBackupChangeCount = 0;    // Document change count at the last save, load or backup
    std::string mRecoveryPath;          // The recovery file written; empty when there is none
    cFileLock mRecoveryLock;            // Held while mRecoveryPath is set
    uint64_t mRecoveryChangeCount = 0;  // Document change count in the recovery file
    bool mRecoveryKeep = false;         // The destructor leaves the recovery file
    const cEditorBase* mRecoveryNoteEditor = nullptr;   // The note editor open at the last recovery write
    uint64_t mRecoveryNoteChangeCount = 0;  // Its document's change count then
    recoveryfile::eAction mRecoveryAnswer = recoveryfile::ACTION_LATER;   // AskRecovery() without a dialog
    size_t mRecoveryAnswerIndex = 0;    // The entry mRecoveryAnswer is for
    bool mInsertMode;                   // Insert vs overwrite mode
    std::string mShortName;             // User's short name (config [user])
    std::string mLongName;              // User's long name (config [user])
    bool mAlwaysDot;                    // Preference: always show dot commands
    int mSoftSpaceDots;                 // Preference: eSoftSpaceDots
    eHelpDisplay mHelpDisplay;          // Current help mode display
    int mHelpLevel;                     // WS4 help level 0-3; gates Edit Menu/submenu visibility (see ChangeHelpLevel)
    bool mRevealCodesVisible;           // true if the reveal codes pane should be open for this document

    // Search/Replace State
    std::string mSearchText;            // Last search text
    std::string mReplaceText;           // Last replacement text
    bool mCaseCmp;                      // Case-sensitive search
    bool mSearchBackwards;              // Search direction (forward/backward)
    bool mWildCard;                     // Use wildcard matching
    bool mMaintainCase = false;         // Replace in the found text's case
    bool mWholeWord;                    // Match whole words only
    bool mWholeFile;                    // Search entire file
    bool mSearchFromCursor;             // Next search includes a match at the cursor
    POSITION_T mLastFindandReplace;     // Position before search started
    POSITION_T mStartSearchBlock;       // Start of search highlight
    POSITION_T mEndSearchBlock;         // End of search highlight
    bool mSearchBlockSet;               // Search highlight active?
    POSITION_T mReplaceSize;            // Size of text to replace
    bool mReplaceAsk;                   // Ask before each replacement?
    int mReplaceScope;                  // Replace scope: 0=next, 1=entire, 2=rest

    // Navigation/File State
    bool mLastKeyUpOrDown;              // Track if last key was up/down for sticky X
    std::string mFileDir;               // Current file directory
    bool mFileSet;                      // Has filename been set?
    bool mNeedsWordStarName;            // Loaded by the DOCX or RTF reader or from a damaged WordStar file, not saved since in a non-export format
    bool mLoadedDamaged = false;        // With mNeedsWordStarName: the load found the WordStar file damaged
    std::vector<std::string> mBackupProtected;   // Since a damaged load: the damaged file and its existing -bak.ws
    std::string mSafeBackupFileName;    // Since a damaged load: a backup name in the temp folder that did not exist

    // Configurable Settings
    int mCaretBlinkRate;                // Cursor blink speed in milliseconds
    static constexpr int RECOVERY_INTERVAL_SEC = 60;  // Seconds between checks for a recovery file to write
    int mAutoSaveIntervalSec;           // Seconds between backups to NAME-bak.ws (0 = none)
    std::string mDefaultFormat;         // Default file format ("ws" or "rtf")
    std::string mSpellCheckLanguage;    // Spell check dictionary language
    bool mSpellCheckDotCommands;        // Spell check text content of dot command lines

protected:
    // Layout and Document
    cLayoutBase* mLayout;
    cDocument* mDocument;

    bool mAskingReplaceFile = false;      // AskYesNo runs for AskReplaceFile

    // Listener State
    bool mOwnsDocument;                   // true if this editor created the document
    bool mDocumentDirty;                  // set by listener, cleared after relayout
    PARAGRAPH_T mDirtyFromParagraph;      // earliest paragraph affected by change
    bool mChangedSinceUpdate;             // document changed since the last post-command update
    int mBatchUpdateCount;                // > 0 suppresses listener visual updates
    bool mListenerHandledUpdate;          // set by OnDocumentChanged, checked by keyPressEvent
    cEditorBase* mSiblingEditor;          // sibling editor for reveal codes caret sync (nullptr when no reveal codes)
    bool mSyncingCaret;                   // recursion guard for bidirectional caret sync

    // Display Settings
    sDisplaySettings mDisplaySettings;
    eShowControl mSavedShowControl;

    // Scroll State
    COORD_T mScrollOffset;
    COORD_T mCaretLinePageX;             // pagex of the caret's line (set by CalculateCaretPosition)

    // Viewport State
    sViewport mViewport;
    sDisplayList mDisplayList;

    // Debug Overlays
    bool mShowViewportDebug;
    bool mShowBoxStats;
    bool mShowBoxOutlines;

    // Caret Position (in TWIPS - platform independent)
    COORD_T mCaretX;
    COORD_T mCaretPrintX;               // Caret X excluding non-printing control code widths (for status bar H)
    COORD_T mCaretY;
    COORD_T mCaretWidth;
    COORD_T mCaretHeight;

    // Document Position Tracking
    POSITION_T mCaretDocumentPosition;
    LINE_T mCaretLine;
    PARAGRAPH_T mCaretParagraph;
    COORD_T mCaretStickyX;
    PAGE_T mCaretPageNumber;              // Page number (cached by CalculateCaretPosition)
    COORD_T mCaretPageY;                  // Page-relative Y in twips (cached by CalculateCaretPosition)
    POSITION_T mCaretLineDocPosition;     // Document position where caret's line starts (for column calc)
    bool mCaretOnPrintableLine;           // false when caret is on a dot command or comment
    COORD_T mLastPrintablePageY;          // last V position from a printable line (persists across dot commands)
    LINE_T mCaretPageLineNumber;          // Line number on current page (resets each page, excludes dot commands)

    // Caret Visibility
    bool mDrawnCaret;
    bool mDoDrawCaret;

    // Undo Grouping
    bool mTypingGroupActive;              // tracks whether we're accumulating typed characters

    // Column blocks: shared by every editor
    static bool mColumnMode;              // ^KN
    static bool mColumnReplace;           // ^KI
    PARAGRAPH_T mColumnLaidOut = -1;      // last paragraph LayoutForColumns has laid out in this command

    // Macros
    cMacroEngine* mMacro;                 // macro recorder and player (owned)

    // Notes
    cEditorBase* mNoteEditor = nullptr;   // editor of the open note (owned by the front end)
    cEditorBase* mNoteOwner = nullptr;    // in a note editor: the editor whose note it edits
    eNoteKind mNoteKind = NOTE_KIND_FOOTNOTE;
    POSITION_T mNotePosition = 0;         // marker position of the open note
    bool mNoteIsNew = false;              // the open note has no marker yet
    sNote mNoteOriginal;                  // the open note as it was opened
    std::string mNoteTitle;               // "Footnote n" or "Endnote n"

    // Background Layout State
    bool mLayoutInt;                          // Layout interrupted by user input?
    bool mLayoutRest;                         // Force complete layout (to end of document)?
    PARAGRAPH_T mLayoutParagraph;             // Current background layout position
    std::vector<PARAGRAPH_T> mInterruptStack; // Stack of saved background layout positions
    PARAGRAPH_T mVisibleStart;                // First visible paragraph
    PARAGRAPH_T mVisibleEnd;                  // Last visible paragraph

    // Visible Line Tracking (populated during paint)
    LINE_T mPageFirstVisibleLine;             // First visible line number on this page
    LINE_T mPageLastVisibleLine;              // Last visible line number on this page
    COORD_T mPageFirstVisibleLineScrollY;     // Scroll-space Y of first visible line
    COORD_T mPageLastVisibleLineScrollY;      // Scroll-space Y of last visible line

    // Font and Display Settings
    std::string mBaseFont;              // Base font name/specification
    bool mShowDot;                      // Show dot commands (hidden/visible)
    bool mPageModeSupported;            // Whether page view mode is available
    std::string mMeasurement;           // Measurement string (for ruler)
    eMeasurement mMeasure;              // Measurement system (inches/cm/mm)

    // Codepage
    eCodePage mCodePage;

    // Status Bar Cache
    std::string mStatusFont;                // Formatted font string (e.g., "Times New Roman 8.5")
    bool mStatusBold;                       // Bold state at caret
    bool mStatusItalic;                     // Italic state at caret
    bool mStatusUnderline;                  // Underline state at caret
    eJustification mStatusJust;             // Justification at caret

    // Status Message
    std::string mStatusMessage;             // Current status message text
    int mStatusMessageTimer;                // Countdown frames to clear message
    bool mStatusBusy;                       // True when busy indicator should be shown
    bool mStatusError;                      // True when the status message reports an error
};

/////////////////////////////////////////////////////////////////////////////
///
/// @class cHiddenBlockShown
///
/// @brief
/// Marks a hidden block (^KH) for as long as a block command runs at help
/// level 0, and hides what is left of it afterwards.
///
/////////////////////////////////////////////////////////////////////////////
class cHiddenBlockShown
{
public:
    explicit cHiddenBlockShown(cDocument* document);
    ~cHiddenBlockShown(void);
    cHiddenBlockShown(const cHiddenBlockShown&) = delete;
    cHiddenBlockShown& operator=(const cHiddenBlockShown&) = delete;

private:
    cDocument* mDocument;           // nullptr when the block was not hidden
};

#endif // EDITORBASE_H
