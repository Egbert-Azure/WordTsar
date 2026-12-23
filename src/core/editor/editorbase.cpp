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

/**
 * @class cEditorBase
 *
 * @brief Platform-independent base editor providing caret, navigation, and text manipulation.
 *
 * Implements the cEditorBase class, which is the shared foundation for both the
 * GUI (Qt) and TUI editor controls. Manages caret positioning and
 * movement (character, word, line, page, document start/end), scroll offset
 * tracking, viewport calculation for both continuous and page display modes,
 * text insertion with variable replacement and CJK punctuation handling,
 * deletion (character, word, line, block), block selection operations (copy,
 * move, delete, case transforms), find/replace state, undo grouping for typing
 * sequences, display mode toggling, sibling editor synchronization for reveal
 * codes, status bar updates, file state persistence, and INI-based configuration
 * loading. Communicates with cDocument for data and cLayoutBase for positioning.
 *
 * @section editorbase_navigation Caret and Navigation
 * - Character-level: left, right, with grapheme-aware skipping of hidden codes
 * - Word-level: forward/backward word boundaries with Unicode-aware word break
 * - Line-level: up, down, beginning/end of line, with column memory
 * - Page-level: page up/down with viewport-relative scrolling
 * - Document-level: beginning/end of document, goto position/page
 *
 * @section editorbase_editing Text Editing
 * - Insertion: single characters and strings with auto-wrap, variable replacement
 *   for date/time/page tokens, CJK punctuation width handling
 * - Deletion: character (forward/backspace), word, line, to end-of-line
 * - Block operations: copy, move, delete, uppercase, lowercase, word count
 * - Undo grouping: typing sequences coalesced into single undo groups,
 *   explicit group boundaries for compound operations
 *
 * @section editorbase_display Display and Viewport
 * - Display modes: continuous scrolling and page-view with stacked pages
 * - Scroll offset tracking with page-mode coordinate conversion
 * - Control code visibility: SHOW_NONE, SHOW_DOT, SHOW_ALL modes
 * - Sibling editor synchronization for reveal codes split view
 *
 * @section editorbase_state State Management
 * - Find/replace: search text, replacement text, direction, whole-word, wildcard
 * - File state: filename, dirty flag, auto-save, backup file management
 * - Configuration: INI-based loading of preferences (caret blink rate,
 *   auto-save interval, default format, spell check language)
 * - Status bar: line, column, page, insert/overwrite, formatting indicators
 *
 * @section editorbase_virtuals Pure Virtual Interface
 * Derived classes (GUI cEditorCtrl, TUI cEditorCtrl) must implement:
 * ShowError(), ShowMessage(), AskYesNo(), Quit(), SetEnabled(),
 * PerformVisualUpdate(), and other platform-specific operations.
 *
 * @author Gerald Brandt
 * @copyright GNU Affero General Public License v3.0
 *
 * @see cDocumentListener Document change notification interface
 * @see cDocument Document model for text storage
 * @see cLayoutBase Layout engine for position/coordinate mapping
 * @see sStatus Status bar data structure
 */

#include "editorbase.h"
#include "src/files/wordstar/wordstarfile.h"
#include "src/input/keydispatch.h"
#include "src/input/macroengine.h"
#include "SimpleIni.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include "src/core/utils/config.h"
#include "src/core/utils/safefile.h"
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <sys/stat.h>
#include <ctime>

/////////////////////////////////////////////////////////////////////////////
///
/// @return the user's Documents folder if it can be determined, else "./"
///
/// @brief
/// Default starting directory for file dialogs when no explicit
/// "Default Directory" preference has been set. Without this, mFileDir
/// stays a relative "./" and silently resolves against whatever cwd the
/// OS happened to launch the process with -- on macOS that's the user's
/// home directory, not a place anyone expects to see file dialogs open to.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::DefaultFileDir(void)
{
    const char* home = std::getenv("HOME");
    if (home != nullptr && home[0] != '\0')
    {
        return std::string(home) + "/Documents";
    }

    return "./";
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Constructor. Initializes editor base with defaults.
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase::cEditorBase(void)
    : mFileName("Unknown.ws")
    , mInsertMode(true)
    , mShortName("")
    , mLongName("")
    , mAlwaysDot(true)
    , mSoftSpaceDots(SOFT_DOTS_OFF)
    , mHelpDisplay(HELP_NONE)
    , mHelpLevel(3)                  // WS4 default: all menus and prompts displayed
    , mRevealCodesVisible(false)
    , mSearchText("")
    , mReplaceText("")
    , mCaseCmp(false)
    , mSearchBackwards(false)
    , mWildCard(false)
    , mWholeWord(false)
    , mWholeFile(false)
    , mSearchFromCursor(false)
    , mLastFindandReplace(0)
    , mStartSearchBlock(0)
    , mEndSearchBlock(0)
    , mSearchBlockSet(false)
    , mReplaceSize(0)
    , mReplaceAsk(true)
    , mReplaceScope(0)
    , mLastKeyUpOrDown(false)
    , mFileDir(cEditorBase::DefaultFileDir())
    , mFileSet(false)
    , mNeedsWordStarName(false)
    , mCaretBlinkRate(500)
    , mAutoSaveIntervalSec(60)
    , mDefaultFormat("ws")
    , mSpellCheckLanguage("en_US")
    , mSpellCheckDotCommands(false)
    , mLayout(nullptr)
    , mDocument(nullptr)
    , mOwnsDocument(true)
    , mDocumentDirty(false)
    , mDirtyFromParagraph(0)
    , mChangedSinceUpdate(false)
    , mBatchUpdateCount(0)
    , mListenerHandledUpdate(false)
    , mSiblingEditor(nullptr)
    , mSyncingCaret(false)
    , mSavedShowControl(SHOW_DOT)
    , mScrollOffset(0)
    , mCaretLinePageX(0)
    , mShowViewportDebug(false)
    , mShowBoxStats(false)
    , mShowBoxOutlines(false)
    , mCaretX(0)
    , mCaretPrintX(0)
    , mCaretY(0)
    , mCaretWidth(30)
    , mCaretHeight(300)
    , mCaretDocumentPosition(0)
    , mCaretLine(0)
    , mCaretParagraph(0)
    , mCaretStickyX(-1)
    , mCaretPageNumber(1)
    , mCaretPageY(0)
    , mCaretLineDocPosition(0)
    , mCaretOnPrintableLine(true)
    , mLastPrintablePageY(0)
    , mCaretPageLineNumber(0)
    , mDrawnCaret(false)
    , mDoDrawCaret(false)
    , mTypingGroupActive(false)
    , mMacro(nullptr)
    , mLayoutInt(false)
    , mLayoutRest(false)
    , mLayoutParagraph(0)
    , mVisibleStart(0)
    , mVisibleEnd(0)
    , mPageFirstVisibleLine(0)
    , mPageLastVisibleLine(0)
    , mPageFirstVisibleLineScrollY(0)
    , mPageLastVisibleLineScrollY(0)
    , mBaseFont("")
    , mShowDot(false)
    , mPageModeSupported(true)
    , mMeasurement("0i")
    , mMeasure(MSR_INCHES)
    , mCodePage(CP437)
    , mStatusFont("")
    , mStatusBold(false)
    , mStatusItalic(false)
    , mStatusUnderline(false)
    , mStatusJust(JUST_LEFT)
    , mStatusMessage("")
    , mStatusMessageTimer(0)
    , mStatusBusy(false)
    , mStatusError(false)
{
    mMacro = new cMacroEngine(*this);

    // sDisplaySettings constructor already sets defaults:
    // - mode = DISPLAY_CONTINUOUS
    // - showControl = SHOW_DOT
    // - pageGap = 360 twips
    // - showPageShadows = true
    // - backgroundColor = gray (128,128,128)

    // Generate unique ID for temp-dir backup of untitled documents.
    // When LoadFile/SaveFile runs, mBackupFileName is overwritten with
    // the real file's -bak.ws path, so this only affects new unsaved docs.
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<uint32_t> dis(0, 0xFFFFFFFF);
    uint32_t r1 = dis(gen);
    uint32_t r2 = dis(gen);
    char hex[17];
    snprintf(hex, sizeof(hex), "%08x%08x", r1, r2);
    mBackupUuid = hex;

    std::filesystem::path tempPath = std::filesystem::temp_directory_path() /
        ("WordTsar-" + mBackupUuid + "-bak.ws");
    mBackupFileName = tempPath.string();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Destructor. cEditorBase does not own
/// layout or document; subclasses may own additional resources and must
/// clean up in their own destructors.
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase::~cEditorBase(void)
{
    if (mRecoveryKeep == false)
    {
        RemoveRecoveryFile();
    }
    delete mMacro;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  PARAGRAPH_T fromParagraph [in] first paragraph affected
///
/// @return nothing
///
/// @brief
/// Called by cDocument when content changes. Sets dirty flag so the
/// idle layout timer picks up the change on the next tick.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::OnDocumentChanged(PARAGRAPH_T fromParagraph)
{
    mChangedSinceUpdate = true ;
    if (mDocumentDirty)
    {
        // already dirty -- track earliest affected paragraph
        if (fromParagraph < mDirtyFromParagraph)
        {
            mDirtyFromParagraph = fromParagraph ;
        }
    }
    else
    {
        mDocumentDirty = true ;
        mDirtyFromParagraph = fromParagraph ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Called by cDocument when Clear() is called. Sets dirty flag so the
/// idle layout timer does a full relayout.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::OnDocumentCleared(void)
{
    if (mMacro != nullptr)
    {
        mMacro->OnDocumentCleared() ;
    }
    mDocumentDirty = true ;
    mDirtyFromParagraph = 0 ;
    mChangedSinceUpdate = true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Mark the document saved (after a save or load): closes the typing group
/// so typing after the save starts a new undo step, then
/// cDocument::MarkSaved().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MarkDocumentSaved(void)
{
    if (!mDocument)
    {
        return ;
    }

    CloseTypingGroup() ;
    mDocument->MarkSaved() ;
    NoteBackupWritten() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if a step was undone, false if there was nothing to undo
///
/// @brief
/// Undo the last step. Closes the typing group first, so undo right after
/// typing removes the typed text (not an older step) and typing afterwards
/// starts a new step.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::Undo(void)
{
    if (!mDocument)
    {
        return false ;
    }

    CloseTypingGroup() ;
    if (!mDocument->Undo())
    {
        return false ;
    }

    UpdateAfterUndoRedo() ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if a step was redone, false if there was nothing to redo
///
/// @brief
/// Redo the last undone step (closing the typing group first, like Undo()).
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::Redo(void)
{
    if (!mDocument)
    {
        return false ;
    }

    CloseTypingGroup() ;
    if (!mDocument->Redo())
    {
        return false ;
    }

    UpdateAfterUndoRedo() ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Abandon the current file (^KQ). Prompts to save if the document has
/// unsaved changes. Clears the document and resets the filename to
/// "Unknown.ws". Subclasses can override to change behavior (e.g. TUI
/// returns to the opening menu instead of staying in the editor).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::AbandonFile(void)
{
    if (mDocument && mDocument->IsModified())
    {
        if (!AskYesNo("Quit", "Quit without Saving?"))
        {
            return;
        }
    }

    if (mDocument)
    {
        mDocument->Clear();
        LayoutDocument(true);
        MarkDocumentSaved();
    }

    mFileDir = DefaultFileDir();
    mFileName = "Unknown.ws";
    mFileSet = false;
    mNeedsWordStarName = false;
    ResetBackupName();
    SetTitle(mFileName);

    if (GetLayout())
    {
        GetLayout()->SetFilename(mFileName);
        GetLayout()->SetFileDir(mFileDir);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Post-command update shared by keyboard handlers and menu handlers.
/// Performs incremental layout of the visible paragraph range, invalidates
/// checkpoints, restarts idle layout after the visible range (a pending
/// re-layout of the rest, mLayoutRest, stays), then calls PerformVisualUpdate()
/// for platform-specific caret/scroll/paint.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::PerformPostCommandUpdate(void)
{
    if (!mLayout || !mDocument)
    {
        return ;
    }

    // Incremental layout of visible range
    PARAGRAPH_T totalParas = mDocument->GetNumberofParagraphs() ;
    PARAGRAPH_T startPara = (mVisibleStart > 0) ? mVisibleStart - 1 : 0 ;
    PARAGRAPH_T endPara = GetLastVisibleParagraph() + 1 ;
    if (endPara >= totalParas)
    {
        endPara = totalParas - 1 ;
    }

    if (mChangedSinceUpdate)
    {
        // Lay out from the first changed paragraph through the visible range
        // and on until a paragraph starts below the window bottom after
        // scrolling to the caret
        PARAGRAPH_T visibleEnd = endPara ;
        startPara = std::max(std::min(startPara, mDirtyFromParagraph), PARAGRAPH_T(0)) ;
        PARAGRAPH_T caretPara = mDocument->GetParagraphFromPosition(mDocument->GetPosition()) ;
        COORD_T viewportHeight = GetViewportHeight() ;
        if (mDisplaySettings.mode == DISPLAY_PAGE)
        {
            viewportHeight -= mDisplaySettings.pageBorder ;
        }
        COORD_T viewportTop = mScrollOffset ;
        COORD_T viewportBottom = mScrollOffset + viewportHeight ;
        COORD_T stopY = 0 ;
        bool haveStopY = false ;

        endPara = startPara ;
        for (PARAGRAPH_T para = startPara ; para < totalParas ; ++para)
        {
            mLayout->LayoutParagraph(para) ;
            endPara = para ;

            const sParagraphLayout* paraLayout = mLayout->GetParagraphLayout(para) ;
            if (!haveStopY && para >= caretPara)
            {
                // Caret line: the line holding the caret, or the first line
                // of the next visible paragraph when the caret's is hidden
                const sLineLayout* caretLine = nullptr ;
                const sParagraphLayout* caretLayout = mLayout->GetParagraphLayout(caretPara) ;
                if (caretLayout && !caretLayout->lines.empty())
                {
                    POSITION_T paraStart = 0 ;
                    POSITION_T paraEnd = 0 ;
                    mDocument->GetParagraphStartandEnd(caretPara, paraStart, paraEnd) ;
                    POSITION_T offset = mDocument->GetPosition() - paraStart ;
                    caretLine = &caretLayout->lines.back() ;
                    for (const sLineLayout& line : caretLayout->lines)
                    {
                        POSITION_T count = 0 ;
                        for (const auto& segment : line.segments)
                        {
                            count += segment.GetGraphemeCount() ;
                        }
                        if (offset >= line.linestart && offset < line.linestart + count)
                        {
                            caretLine = &line ;
                            break ;
                        }
                    }
                }
                else if (paraLayout && !paraLayout->lines.empty())
                {
                    caretLine = &paraLayout->lines.front() ;
                }

                if (caretLine)
                {
                    COORD_T caretTop = ScreenYToViewportY(caretLine) + mScrollOffset ;
                    COORD_T caretBottom = caretTop + caretLine->lineheight ;
                    if (caretBottom > viewportBottom)
                    {
                        stopY = caretBottom ;
                    }
                    else if (caretTop < viewportTop)
                    {
                        stopY = caretTop + viewportHeight ;
                    }
                    else
                    {
                        stopY = viewportBottom ;
                    }
                    haveStopY = true ;
                }
            }

            if (para >= visibleEnd && haveStopY && paraLayout && !paraLayout->lines.empty()
                && ScreenYToViewportY(&paraLayout->lines.front()) + mScrollOffset > stopY)
            {
                break ;
            }
        }
    }
    else
    {
        for (PARAGRAPH_T para = startPara ; para <= endPara ; ++para)
        {
            mLayout->LayoutParagraph(para) ;
        }
    }

    mChangedSinceUpdate = false ;

    // Invalidate checkpoints from edit point forward
    mLayout->InvalidateCheckpointsFrom(startPara) ;

    // Advance dirty tracking past visible range we just processed.
    // Without this, idle layout rewinds to mDirtyFromParagraph (within the
    // visible range), finds the layout already matches (because we just
    // updated it), and stops early -- never processing paragraphs beyond
    // the visible range.
    if (mDocumentDirty && mDirtyFromParagraph <= endPara)
    {
        mDirtyFromParagraph = endPara + 1 ;
    }

    // Start idle layout from after visible range; a forced re-layout of the
    // rest (RelayoutFromParagraph) stays pending, from where it starts
    if (mLayoutRest)
    {
        mLayoutParagraph = std::min(mLayoutParagraph, endPara + 1) ;
    }
    else
    {
        mLayoutParagraph = endPara + 1 ;
    }
    mLayoutInt = false ;

    // Caret, scroll, paint (platform-specific)
    PerformVisualUpdate() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if paragraphs were laid out
///
/// @brief
/// Called before the text is drawn. If a paragraph on screen, or the one
/// just above or below it, has a layout made before the last change to the
/// text, lays out from the first such paragraph through the paragraph below
/// the window bottom, then recalculates the caret. Idle layout then runs to
/// the end of the document without stopping early, from its own position or
/// from after that range, whichever comes first; it is started if it has
/// stopped. Does nothing during a full layout or loading, or when every
/// paragraph on screen is current.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::LayoutOutdatedParagraphsOnScreen(void)
{
    if (!mLayout || !mDocument || mLayout->InFullLayout() || mDocument->GetLoading())
    {
        return false ;
    }

    PARAGRAPH_T totalParas = mDocument->GetNumberofParagraphs() ;
    if (totalParas <= 0)
    {
        return false ;
    }

    uint64_t changeCount = mDocument->GetChangeCount() ;
    PARAGRAPH_T first = 0 ;
    PARAGRAPH_T last = 0 ;
    GetParagraphsOnScreen(first, last) ;
    PARAGRAPH_T from = std::max(first - 1, PARAGRAPH_T(0)) ;
    PARAGRAPH_T to = std::min(last + 1, totalParas - 1) ;

    PARAGRAPH_T outdated = -1 ;
    for (PARAGRAPH_T para = from ; para <= to ; ++para)
    {
        const sParagraphLayout* paraLayout = mLayout->GetParagraphLayout(para) ;
        if (!paraLayout || paraLayout->changeCount < changeCount)
        {
            outdated = para ;
            break ;
        }
    }
    if (outdated < 0)
    {
        return false ;
    }

    // Lay out to the paragraph below the window bottom; the window can
    // take more paragraphs once the new layout is in
    PARAGRAPH_T laidOut = outdated - 1 ;
    while (laidOut < to)
    {
        for (PARAGRAPH_T para = laidOut + 1 ; para <= to ; ++para)
        {
            mLayout->LayoutParagraph(para) ;
        }
        laidOut = to ;
        GetParagraphsOnScreen(first, last) ;
        to = std::min(last + 1, totalParas - 1) ;
    }

    // Idle layout goes on to the end of the document without stopping
    // early, from where it is or from after this range if that comes first;
    // with nothing left to lay out nothing is forced
    mLayoutParagraph = std::min(mLayoutParagraph, laidOut + 1) ;
    mLayoutInt = false ;
    mLayoutRest = mLayoutParagraph < totalParas || mDocumentDirty ;
    if (!IsIdleLayoutRunning())
    {
        TriggerIdleLayout() ;
    }

    CalculateCaretPosition() ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  progressCallback [in] layout progress in tenths, or nullptr
///
/// @return nothing
///
/// @brief
/// Lays out the whole document. The layout reaches the end of the document,
/// so idle layout is neither interrupted nor forced to the end. A pending
/// edit (mDocumentDirty) is left for idle layout.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::LayoutWholeDocument(std::function<void(int)> progressCallback)
{
    mLayout->LayoutDocument(mDocument, progressCallback) ;
    mLayoutInt = false ;
    mLayoutRest = false ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if idle layout has work scheduled; the base class has none
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsIdleLayoutRunning(void) const
{
    return false ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  first [out] first paragraph on screen
/// @param  last  [out] last paragraph on screen
///
/// @return nothing
///
/// @brief
/// The paragraphs in the window at the scroll offset, from the existing
/// layout (GetLastVisibleParagraph()).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::GetParagraphsOnScreen(PARAGRAPH_T& first, PARAGRAPH_T& last)
{
    last = GetLastVisibleParagraph() ;
    first = std::max(std::min(mVisibleStart, last), PARAGRAPH_T(0)) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  key [in] key stroke
///
/// @return true if the key was handled
///
/// @brief
/// Single entry point for keys typed in either front end. Runs the front
/// end's BeforeKey, the shared DispatchKey, and the front end's AfterKey
/// when the key was handled. While a note is open, keys fed to the note
/// editor go through the editor whose note it is, so its macro records and
/// plays them, and that editor sends them to the note editor.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::FeedKey(const sKeyStroke& key)
{
    if (mNoteOwner != nullptr)
    {
        return mNoteOwner->FeedKey(key) ;
    }

    if (mMacro->InterceptKey(key) == true)
    {
        AfterKey(key) ;
        return true ;
    }

    if (mNoteEditor != nullptr)
    {
        mMacro->BeginKey(key) ;
        bool handled = mNoteEditor->DispatchNoteKey(key) ;
        mMacro->EndKey(handled) ;
        return handled ;
    }

    IInputHandler* input = mMacro->PlaybackInput() ;
    if (input == nullptr)
    {
        input = GetInput() ;
    }
    if (input == nullptr)
    {
        return false ;
    }

    BeforeKey(key) ;
    mMacro->BeginKey(key) ;
    bool handled = DispatchKey(*this, *input, key) ;
    mMacro->EndKey(handled) ;
    if (handled == true)
    {
        AfterKey(key) ;
    }
    return handled ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  key [in] key stroke
///
/// @return true if the key was handled
///
/// @brief
/// A key of the note editor: BeforeKey, DispatchKey with this editor's
/// input handler, and AfterKey if the key was handled.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::DispatchNoteKey(const sKeyStroke& key)
{
    IInputHandler* input = GetInput() ;
    if (input == nullptr)
    {
        return false ;
    }

    BeforeKey(key) ;
    bool handled = DispatchKey(*this, *input, key) ;
    if (handled == true)
    {
        AfterKey(key) ;
    }
    return handled ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  kind [in] NOTE_KIND_FOOTNOTE or NOTE_KIND_ENDNOTE
///
/// @return true if the note editor opened
///
/// @brief
/// ^ONF, ^ONE: opens a new note at the cursor. The note text starts as
/// cWordstarFile::NewNote() writes it: the number sequence, a tab and a
/// hard return.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::OpenNewNote(eNoteKind kind)
{
    if ((mNoteOwner != nullptr) || (mNoteEditor != nullptr) || (mDocument == nullptr))
    {
        return false ;
    }
    if ((kind != NOTE_KIND_FOOTNOTE) && (kind != NOTE_KIND_ENDNOTE))
    {
        return false ;
    }

    CloseTypingGroup() ;
    sNote note = cWordstarFile::NewNote(kind, this) ;
    return OpenNoteEditor(note, kind, mDocument->GetPosition(), true) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if the note editor opened
///
/// @brief
/// ^OND: opens the footnote or endnote whose marker is at the cursor.
/// Closing it with ^KD writes the edited note in place of the old one;
/// closing it without text deletes the note.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::OpenNoteAtCursor(void)
{
    if ((mNoteOwner != nullptr) || (mNoteEditor != nullptr) || (mDocument == nullptr))
    {
        return false ;
    }

    POSITION_T position = mDocument->GetPosition() ;
    sNote note ;
    if (mDocument->GetNote(position, note) == false)
    {
        return false ;
    }
    if ((note.kind != NOTE_KIND_FOOTNOTE) && (note.kind != NOTE_KIND_ENDNOTE))
    {
        return false ;
    }

    CloseTypingGroup() ;
    return OpenNoteEditor(note, note.kind, position, false) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if the cursor moved
///
/// @brief
/// ^ONG: moves the cursor to the next footnote or endnote marker after the
/// cursor. Without one the cursor stays and the status line says
/// "No more notes".
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::GotoNextNote(void)
{
    if (mDocument == nullptr)
    {
        return false ;
    }

    POSITION_T size = mDocument->GetTextSize() ;
    for (POSITION_T pos = mDocument->GetPosition() + 1; pos < size; pos++)
    {
        sNote note ;
        if ((mDocument->GetNote(pos, note) == true) &&
            ((note.kind == NOTE_KIND_FOOTNOTE) || (note.kind == NOTE_KIND_ENDNOTE)))
        {
            CloseTypingGroup() ;
            mDocument->SetPosition(pos) ;
            ScrollIntoView() ;
            CalculateCaretPosition() ;
            Repaint() ;
            return true ;
        }
    }

    SetStatusMessage("No more notes") ;
    return false ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  note     [in] the note to edit
/// @param  kind     [in] NOTE_KIND_FOOTNOTE or NOTE_KIND_ENDNOTE
/// @param  position [in] marker position
/// @param  isNew    [in] the note has no marker yet
///
/// @return true if the note editor opened
///
/// @brief
/// Decodes note into a document of its own and asks the front end for an
/// editor on it. The note editor's cursor is after the first raw sequence
/// and the tab that follows it, else at the start. The title holds the
/// note's reference label from the layout's numbering. Nothing opens
/// without a front end pane.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::OpenNoteEditor(const sNote& note, eNoteKind kind, POSITION_T position, bool isNew)
{
    cDocument* content = new cDocument() ;
    if (cWordstarFile::DecodeNote(note, *content, this) == false)
    {
        delete content ;
        return false ;
    }

    POSITION_T start = 0 ;
    POSITION_T contentSize = content->GetTextSize() ;
    for (POSITION_T pos = 0; pos < contentSize; pos++)
    {
        if (content->GetControlChar(pos) == STYLE_RAW_SEQUENCE)
        {
            start = pos + 1 ;
            if ((start < contentSize) && (content->GetControlChar(start) == STYLE_TAB))
            {
                start++ ;
            }
            break ;
        }
    }
    content->SetPosition(std::min(start, contentSize)) ;

    std::string label = "1" ;
    std::vector<sNoteNumber> numbers = (mLayout != nullptr) ?
        mLayout->GetNoteNumbers(isNew ? position : -1, kind) :
        cLayoutBase::NumberNotes(mDocument, nullptr, isNew ? position : -1, kind) ;
    for (const sNoteNumber& number : numbers)
    {
        if ((number.position == position) && (number.kind == kind))
        {
            label = number.label ;
            break ;
        }
    }
    std::string title = ((kind == NOTE_KIND_ENDNOTE) ? "Endnote " : "Footnote ") + label ;

    cEditorBase* pane = ShowNotePane(content, title) ;
    if (pane == nullptr)
    {
        delete content ;
        return false ;
    }

    pane->mOwnsDocument = true ;
    pane->mNoteOwner = this ;
    mNoteEditor = pane ;
    if (mLayout != nullptr)
    {
        pane->SetPageSetup(mLayout->GetPageSetup()) ;
    }
    mNoteKind = kind ;
    mNotePosition = position ;
    mNoteIsNew = isNew ;
    mNoteOriginal = note ;
    mNoteTitle = title ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  keep  [in] true to write the note (^KD ^KS ^KX), false to abandon
///                    it (^KQ)
/// @param  quiet [in] true to show no dialog: a note that cannot be written
///                    stays open, an abandoned note is not asked about
///
/// @brief
/// Closes the open note. ^KQ asks first if the note changed. Writing a
/// changed note runs one undo group: an edited note's marker is deleted,
/// then the note is inserted at the marker position. A note without text
/// is not inserted, so a new note closed empty leaves the document as it
/// was. If the marker of an edited note is no longer at the recorded
/// position, or the recorded position of a new note lies past the text,
/// nothing is written and the note stays open. Before a changed note is
/// written, the code page warning of a WordStar save
/// (cWordstarFile::ConfirmCodePage) is given unless quiet; declining it
/// keeps the note open. In the note editor, closes the note it edits.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::CloseNote(bool keep, bool quiet)
{
    if (mNoteOwner != nullptr)
    {
        mNoteOwner->CloseNote(keep, quiet) ;
        return ;
    }
    if (mNoteEditor == nullptr)
    {
        return ;
    }

    cEditorBase* pane = mNoteEditor ;
    pane->CloseTypingGroup() ;

    sNote note = mNoteOriginal ;
    bool encoded = cWordstarFile::EncodeNote(*pane->GetDocument(), note, this) ;
    bool changed = (encoded == false) || (note.raw != mNoteOriginal.raw) ;

    if (keep == true && encoded == false)
    {
        if (quiet == false)
        {
            pane->ShowError("Note", "The note cannot be written") ;
        }
        return ;
    }
    if (keep == false && changed == true && quiet == false)
    {
        if (pane->AskYesNo("Abandon Note", "Abandon changes to this note?") == false)
        {
            return ;
        }
    }

    bool empty = std::all_of(note.text.begin(), note.text.end(),
                             [](char ch) { return static_cast<unsigned char>(ch) <= ' ' ; }) ;

    bool write = (keep == true) && (changed == true) && ((mNoteIsNew == false) || (empty == false)) ;
    if (write == true)
    {
        sNote marker ;
        bool markerHere = (mNoteIsNew == true) ?
            (mNotePosition <= mDocument->GetTextSize()) :
            ((mDocument->GetNote(mNotePosition, marker) == true) &&
             (marker.kind == mNoteOriginal.kind) && (marker.raw == mNoteOriginal.raw)) ;
        if (markerHere == false)
        {
            if (quiet == false)
            {
                pane->ShowMessage("Note", "The note's marker is no longer where the note was opened, so the note was not written. The note stays open.") ;
            }
            return ;
        }

        cWordstarFile checker(this) ;
        checker.mDocument = pane->GetDocument() ;
        checker.SetSilent(quiet) ;
        if (checker.ConfirmCodePage(0, pane->GetDocument()->GetTextSize()) == false)
        {
            return ;
        }
    }

    mNoteEditor = nullptr ;
    pane->mNoteOwner = nullptr ;
    HideNotePane(pane) ;

    if (write == true)
    {
        CloseTypingGroup() ;
        mDocument->BeginUndoGroup() ;
        mDocument->SetPosition(mNotePosition) ;
        if (mNoteIsNew == false)
        {
            mDocument->Delete(mNotePosition, 1) ;
        }
        if (empty == false)
        {
            if (mNoteKind == NOTE_KIND_ENDNOTE)
            {
                mDocument->InsertEndnote(note) ;
            }
            else
            {
                mDocument->InsertFootnote(note) ;
            }
        }
        mDocument->EndUndoGroup() ;
    }
    else
    {
        mDocument->SetPosition(mNotePosition) ;
    }

    PerformPostCommandUpdate() ;
}


bool cEditorBase::IsNoteOpen(void) const
{
    return mNoteEditor != nullptr ;
}


bool cEditorBase::IsNoteEditor(void) const
{
    return mNoteOwner != nullptr ;
}


cEditorBase* cEditorBase::GetNoteEditor(void) const
{
    return mNoteEditor ;
}


std::string cEditorBase::GetNoteTitle(void) const
{
    if (mNoteOwner != nullptr)
    {
        return mNoteOwner->GetNoteTitle() ;
    }
    return (mNoteEditor != nullptr) ? mNoteTitle : std::string() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// ^MR: starts recording, or stops it and saves the macro.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MacroRecord(void)
{
    if (mNoteOwner != nullptr)
    {
        mNoteOwner->MacroRecord() ;
        return ;
    }
    mMacro->RecordCommand() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// ^MP: chooses a macro and plays it.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MacroPlay(void)
{
    if (mNoteOwner != nullptr)
    {
        mNoteOwner->MacroPlay() ;
        return ;
    }
    mMacro->PlayCommand() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Alt+-: writes a pause into the macro being recorded.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MacroPause(void)
{
    if (mNoteOwner != nullptr)
    {
        mNoteOwner->MacroPause() ;
        return ;
    }
    mMacro->PauseCommand() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Alt+=: stops recording and saves the macro.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MacroEndRecording(void)
{
    if (mNoteOwner != nullptr)
    {
        mNoteOwner->MacroEndRecording() ;
        return ;
    }
    mMacro->EndRecordingCommand() ;
}


void cEditorBase::MacroEdit(void)
{
    mMacro->EditCommand() ;
}


void cEditorBase::MacroRename(void)
{
    mMacro->RenameCommand() ;
}


void cEditorBase::MacroCopy(void)
{
    mMacro->CopyCommand() ;
}


void cEditorBase::MacroDelete(void)
{
    mMacro->DeleteCommand() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] file to open
///
/// @return true if the file was loaded
///
/// @brief
/// Replaces the document with a file. A modified document is first saved
/// or not as SaveBeforeReplace() asks; when it stays, nothing is loaded.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::OpenDocument(const std::string& path)
{
    if (SaveBeforeReplace() == false)
    {
        return false ;
    }
    return LoadFile(path) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  name [in] name of the modified document
///
/// @return the answer to "Save changes to NAME first?"; Cancel here
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase::eSaveChoice cEditorBase::AskSaveChanges(const std::string& /*name*/)
{
    return eSaveChoice::Cancel ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true when the document may be replaced: unmodified, Don't Save,
///         or saved; false on Cancel, a cancelled Save As, a failed save
///         or an export to .rtf or .docx
///
/// @brief
/// Asks AskSaveChanges() before a modified document is replaced. Save
/// writes CurrentSavePath(), or the file Save As names when it is empty;
/// SaveFile() reports a failed save. A note editor's document is never
/// replaced.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::SaveBeforeReplace(void)
{
    if (mNoteOwner != nullptr)
    {
        return false ;
    }
    if ((mDocument == nullptr) || (mDocument->IsModified() == false))
    {
        return true ;
    }

    eSaveChoice answer = AskSaveChanges(mFileName) ;
    if (answer == eSaveChoice::Cancel)
    {
        return false ;
    }
    if (answer == eSaveChoice::DontSave)
    {
        return true ;
    }

    std::string path = CurrentSavePath() ;
    if (path.empty() == true)
    {
        path = PromptForSaveFile() ;
        if (path.empty() == true)
        {
            return false ;
        }
    }

    if (SaveFile(path) == false)
    {
        return false ;
    }
    if (IsExportName(path) == true)
    {
        return false ;
    }
    MarkDocumentSaved() ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title    [in] dialog title
/// @param  question [in] question naming the existing file
///
/// @return true to replace the file
///
/// @brief
/// AskYesNo() with mAskingReplaceFile set, so a front end can make No the
/// default.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::AskReplaceFile(const std::string& title, const std::string& question)
{
    mAskingReplaceFile = true ;
    bool yes = AskYesNo(title, question) ;
    mAskingReplaceFile = false ;
    return yes ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file about to be saved
/// @param  losses   [in] what its format leaves out (cFile::CheckSave)
///
/// @return the question naming the file and listing the losses
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::SaveLossesMessage(const std::string& filename, const std::vector<std::string>& losses)
{
    std::string message = "Saving as " + std::filesystem::path(filename).filename().string() + " leaves out:\n" ;
    for (const std::string& loss : losses)
    {
        message += "  " + loss + "\n" ;
    }
    return message + "Save anyway?" ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file that could not be opened
/// @param  reason   [in] cFile::GetLoadError(), may be empty
///
/// @return the error message
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::OpenFailedMessage(const std::string& filename, const std::string& reason)
{
    std::string message = "Cannot open " + filename ;
    if (reason.empty() == false)
    {
        message += "\n" + reason ;
    }
    return message ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file that could not be inserted
/// @param  reason   [in] cFile::GetLoadError(), may be empty
/// @param  partial  [in] true when some of its text was inserted
///
/// @return the error message
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::InsertFailedMessage(const std::string& filename, const std::string& reason, bool partial)
{
    std::string message = (partial ? "Only part of the file was inserted: " : "Cannot insert ") + filename ;
    if (reason.empty() == false)
    {
        message += "\n" + reason ;
    }
    return message ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file just opened
/// @param  losses   [in] what its reader left out (cFile::GetImportLosses)
///
/// @return the message naming the file and listing the losses
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::OpenLossesMessage(const std::string& filename, const std::vector<std::string>& losses)
{
    std::string message = "Opening " + std::filesystem::path(filename).filename().string() + " left out:" ;
    for (const std::string& loss : losses)
    {
        message += "\n  " + loss ;
    }
    return message ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file about to be saved
/// @param  losses   [in] what its format leaves out, not empty
///
/// @return true to save, false to cancel the save
///
/// @brief
/// AskYesNo() with SaveLossesMessage(), asked like AskReplaceFile() so a
/// front end can make No the default.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::AskSaveLosses(const std::string& filename, const std::vector<std::string>& losses)
{
    mAskingReplaceFile = true ;
    bool yes = AskYesNo("Save", SaveLossesMessage(filename, losses)) ;
    mAskingReplaceFile = false ;
    return yes ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file just opened
/// @param  losses   [in] what its reader left out, not empty
///
/// @brief
/// ShowMessage() with OpenLossesMessage().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ShowOpenLosses(const std::string& filename, const std::vector<std::string>& losses)
{
    ShowMessage("Open", OpenLossesMessage(filename, losses)) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] file Save As writes
///
/// @return true when Save As may write path
///
/// @brief
/// True when path does not exist or is the same file on disk as
/// CurrentSavePath(); otherwise AskReplaceFile() decides.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::MayWriteSaveAsTarget(const std::string& path)
{
    std::error_code ec ;
    if (std::filesystem::exists(path, ec) == false)
    {
        return true ;
    }

    std::string own = CurrentSavePath() ;
    if ((own.empty() == false) && (std::filesystem::equivalent(own, path, ec) == true))
    {
        return true ;
    }

    std::string name = std::filesystem::path(path).filename().string() ;
    return AskReplaceFile("Save File", name + " exists. Replace it?") ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the file a plain save writes, empty when Save As must name it
///
/// @brief
/// Empty for an untitled document and for one loaded from a Word or RTF
/// file or a damaged WordStar file that has not been saved in a
/// non-export format since.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::CurrentSavePath(void) const
{
    if ((mFileSet == false) || (mNeedsWordStarName == true))
    {
        return "" ;
    }
    return (std::filesystem::path(mFileDir) / mFileName).string() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] file a save failed to write
///
/// @return the folder message when safefile::FolderFailed(), otherwise
///         "File save failed."
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::SaveFailedMessage(const std::string& path)
{
    if (safefile::FolderFailed())
    {
        std::error_code ec ;
        std::filesystem::path folder = std::filesystem::absolute(path, ec).parent_path() ;
        return "Cannot write in the folder " + folder.string() + ". Use Save As to save the file in another folder." ;
    }
    return "File save failed." ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] file a save writes
///
/// @return true when path ends in .rtf or .docx, in any case
///
/// @brief
/// A save to such a name exports a copy: the document keeps its file
/// name, folder, backup name and unsaved changes.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsExportName(const std::string& path)
{
    std::string ext = std::filesystem::path(path).extension().string() ;
    std::transform(ext.begin(), ext.end(), ext.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); }) ;
    return (ext == ".rtf") || (ext == ".docx") ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return NAME.ws in the folder of the current file, or empty
///
/// @brief
/// The name Save As offers for a document loaded from a Word or RTF file,
/// NAME-recovered.ws for one loaded from a damaged WordStar file; empty
/// for any other document.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::SaveAsSuggestion(void) const
{
    if (mNeedsWordStarName == false)
    {
        return "" ;
    }
    std::string stem = std::filesystem::path(mFileName).stem().string() ;
    if (mLoadedDamaged == true)
    {
        stem = stem + "-recovered" ;
    }
    return (std::filesystem::path(mFileDir) / (stem + ".ws")).string() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path    [in] the file just loaded
/// @param  damaged [in] the load found it damaged
///
/// @return nothing
///
/// @brief
/// Removes the recovery file of the document the load replaced. For a
/// damaged file, protects the file and its -bak.ws, if that exists, from
/// every later backup, and picks a backup name in the temp folder
/// that does not exist yet. Any other load protects nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::NoteLoadedFile(const std::string& path, bool damaged)
{
    RemoveRecoveryFile() ;
    mBackupProtected.clear() ;
    mSafeBackupFileName.clear() ;
    if (damaged == false)
    {
        return ;
    }

    std::filesystem::path file = std::filesystem::absolute(path) ;
    mBackupProtected.push_back(file.string()) ;
    std::filesystem::path backup = BackupNameFor(file.string()) ;
    std::error_code ec ;
    if (std::filesystem::exists(backup, ec) == true)
    {
        mBackupProtected.push_back(backup.string()) ;
    }

    for (int number = 1; ; number++)
    {
        std::filesystem::path safe = std::filesystem::temp_directory_path() /
            ("WordTsar-" + mBackupUuid + "-recovery-" + std::to_string(number) + "-bak.ws") ;
        if (std::filesystem::exists(safe, ec) == false)
        {
            mSafeBackupFileName = safe.string() ;
            break ;
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  skipped [in] the load skipped a color, font or tab record
///
/// @return nothing
///
/// @brief
/// Names the skipped record on the status line. Any other load removes that
/// message if it still shows.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::NoteSkippedRecords(bool skipped)
{
    const std::string message = "A damaged color, font or tab record was skipped. A save drops it." ;
    if (skipped == true)
    {
        SetStatusMessage(message, false, 300) ;
    }
    else if (GetStatusMessage() == message)
    {
        SetStatusMessage("", false, 0) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the file a backup writes
///
/// @brief
/// mSafeBackupFileName while the document is marked as loaded from a
/// damaged file, or when mBackupFileName is the same file on disk as one
/// in mBackupProtected; otherwise mBackupFileName.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::BackupTarget(void) const
{
    if (mSafeBackupFileName.empty() == true)
    {
        return mBackupFileName ;
    }
    if ((mNeedsWordStarName == true) && (mLoadedDamaged == true))
    {
        return mSafeBackupFileName ;
    }
    for (const std::string& kept : mBackupProtected)
    {
        std::error_code ec ;
        if (std::filesystem::equivalent(kept, mBackupFileName, ec) == true)
        {
            return mSafeBackupFileName ;
        }
    }
    return mBackupFileName ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] file the backup is of
///
/// @return the backup file in the folder of path
///
/// @brief
/// NAME-bak.ws for NAME.ws (.ws in any case) or NAME without an
/// extension; NAME-EXT-bak.ws for any other extension, as in
/// NAME-docx-bak.ws.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::BackupNameFor(const std::string& path)
{
    std::filesystem::path file(path) ;
    std::string ext = file.extension().string() ;
    std::string lower = ext ;
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); }) ;

    std::string name = file.stem().string() ;
    if ((lower.empty() == false) && (lower != ".ws"))
    {
        name = name + "-" + ext.substr(1) ;
    }
    return (file.parent_path() / (name + "-bak.ws")).string() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] the file being opened; mBackupFileName is its backup
///
/// @return the backup's new name, empty when it was not renamed
///
/// @brief
/// When the backup's modification time is later than path's and its bytes
/// differ from path's and from the loaded document written as a WordStar
/// file, renames it to NAME-bak-YYYYMMDD-HHMM.ws from the backup's own
/// local modification time, with -2, -3 ... added when that name exists.
/// Does nothing after SetCheckNewerBackup(false).
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::KeepNewerBackup(const std::string& path)
{
    if (mCheckNewerBackup == false)
    {
        return "" ;
    }

    std::error_code ec ;
    std::filesystem::path backup(mBackupFileName) ;
    if ((std::filesystem::is_regular_file(backup, ec) == false) ||
        (std::filesystem::is_regular_file(path, ec) == false))
    {
        return "" ;
    }

    auto fileTime = std::filesystem::last_write_time(path, ec) ;
    if (ec)
    {
        return "" ;
    }
    auto backupTime = std::filesystem::last_write_time(backup, ec) ;
    if (ec || (backupTime <= fileTime))
    {
        return "" ;
    }

    std::ifstream fileStream(path, std::ios::binary) ;
    std::ifstream backupStream(backup, std::ios::binary) ;
    std::string fileBytes((std::istreambuf_iterator<char>(fileStream)), std::istreambuf_iterator<char>()) ;
    std::string backupBytes((std::istreambuf_iterator<char>(backupStream)), std::istreambuf_iterator<char>()) ;
    if (fileBytes == backupBytes)
    {
        return "" ;
    }

    // A backup that holds the document as loaded is the one its save wrote
    if (mDocument != nullptr)
    {
        std::filesystem::path loaded = std::filesystem::temp_directory_path() /
            ("WordTsar-" + mBackupUuid + "-loaded.ws") ;
        cWordstarFile writer(this) ;
        writer.SetSilent(true) ;
        bool written = writer.SaveFile(loaded.string(), mDocument->GetTextSize()) ;
        std::string loadedBytes ;
        if (written == true)
        {
            std::ifstream loadedStream(loaded, std::ios::binary) ;
            loadedBytes.assign((std::istreambuf_iterator<char>(loadedStream)), std::istreambuf_iterator<char>()) ;
        }
        std::filesystem::remove(loaded, ec) ;
        if ((written == true) && (loadedBytes == backupBytes))
        {
            return "" ;
        }
    }

    struct stat backupStat ;
    if (stat(backup.c_str(), &backupStat) != 0)
    {
        return "" ;
    }
    struct tm local ;
    localtime_r(&backupStat.st_mtime, &local) ;
    char stamp[32] ;
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M", &local) ;

    std::string base = backup.stem().string() + "-" + stamp ;
    std::filesystem::path kept = backup.parent_path() / (base + ".ws") ;
    for (int number = 2; std::filesystem::exists(kept, ec) == true; number++)
    {
        kept = backup.parent_path() / (base + "-" + std::to_string(number) + ".ws") ;
    }

    std::filesystem::rename(backup, kept, ec) ;
    if (ec)
    {
        return "" ;
    }
    return kept.string() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  check [in] false: KeepNewerBackup() renames nothing
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetCheckNewerBackup(bool check)
{
    mCheckNewerBackup = check ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  kept [in] the name KeepNewerBackup() returned
///
/// @return the message naming the kept backup
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::KeptBackupMessage(const std::string& kept) const
{
    std::string backup = std::filesystem::path(mBackupFileName).filename().string() ;
    std::string name = std::filesystem::path(kept).filename().string() ;
    return backup + " was newer than " + mFileName + " and is kept as " + name + "." ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Sets mBackupFileName to the untitled document's backup in the temp
/// folder and removes the recovery file of the document that was closed.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ResetBackupName(void)
{
    RemoveRecoveryFile() ;
    mBackupFileName = (std::filesystem::temp_directory_path() /
        ("WordTsar-" + mBackupUuid + "-bak.ws")).string() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true when the document's change count differs from the one at
///         the last save, load or backup
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::BackupNeeded(void) const
{
    return (mDocument != nullptr) && (mDocument->GetChangeCount() != mBackupChangeCount) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Records the document's change count as the one in the backup.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::NoteBackupWritten(void)
{
    if (mDocument != nullptr)
    {
        mBackupChangeCount = mDocument->GetChangeCount() ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if the recovery file now holds the document
///
/// @brief
/// Writes the document as a WordStar file with the trailer fields: the
/// document's file, code page, text file state, line ending, Word or RTF
/// name, cursor, place markers and block. An open note is written with
/// its current text as closing it would write it (AddOpenNote()); the
/// note stays open and neither document changes. The first write takes
/// the lock of recoveryfile::PathFor(mBackupUuid). Shows no dialog. Note
/// editors and editors that share another editor's document write nothing.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::WriteRecoveryFile(void)
{
    if ((mDocument == nullptr) || (mOwnsDocument == false) || (mNoteOwner != nullptr))
    {
        return false ;
    }

    if (mRecoveryLock.IsHeld() == false)
    {
        std::string path = recoveryfile::PathFor(mBackupUuid) ;
        std::error_code ec ;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec) ;
        if (mRecoveryLock.Acquire(recoveryfile::LockPathFor(path)) == false)
        {
            return false ;
        }
        mRecoveryPath = path ;
    }

    cWordstarFile writer(this) ;
    writer.SetSilent(true) ;
    int noteChange = AddOpenNote(writer) ;
    std::string bytes ;
    if (writer.BuildRange(0, mDocument->GetTextSize(), bytes) == false)
    {
        return false ;
    }

    recoveryfile::tFields fields ;
    if (mFileSet == true)
    {
        std::error_code ec ;
        fields["original"] = std::filesystem::absolute(std::filesystem::path(mFileDir) / mFileName, ec).string() ;
    }
    fields["codepage"] = std::to_string(static_cast<int>(mCodePage)) ;
    fields["textfile"] = mDocument->IsTextFile() ? "1" : "0" ;
    fields["lineending"] = mDocument->GetLineEnding() ;
    fields["wordstarname"] = mNeedsWordStarName ? "1" : "0" ;
    // Positions in the file: the open note's marker added or taken away moves the text after it
    auto position = [this, noteChange](POSITION_T pos)
    {
        if ((noteChange == cWordstarFile::NOTE_CHANGE_INSERT) && (pos >= mNotePosition))
        {
            return std::to_string(pos + 1) ;
        }
        if ((noteChange == cWordstarFile::NOTE_CHANGE_REMOVE) && (pos > mNotePosition))
        {
            return std::to_string(pos - 1) ;
        }
        return std::to_string(pos) ;
    } ;
    fields["cursor"] = position(mDocument->GetPosition()) ;
    for (int loop = 0; loop < 10; loop++)
    {
        fields["save" + std::to_string(loop + 1)] = position(mDocument->mSavePosition[loop]) ;
    }
    fields["blockstart"] = position(mDocument->mStartBlock) ;
    fields["blockend"] = position(mDocument->mEndBlock) ;
    fields["blockactive"] = mDocument->mBlockSet ? "1" : "0" ;
    fields["blockhidden"] = mDocument->mBlockHidden ? "1" : "0" ;

    if (recoveryfile::Write(mRecoveryPath, bytes, fields) == false)
    {
        return false ;
    }
    mRecoveryChangeCount = mDocument->GetChangeCount() ;
    mRecoveryNoteEditor = mNoteEditor ;
    mRecoveryNoteChangeCount = (mNoteEditor != nullptr) ? mNoteEditor->GetDocument()->GetChangeCount() : 0 ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  writer [in,out] the recovery file's writer
///
/// @return the change set (cWordstarFile::eNoteChange)
///
/// @brief
/// Sets the open note on writer (cWordstarFile::SetNoteChange()) as
/// CloseNote() would write it (OpenNoteChange()).
///
/////////////////////////////////////////////////////////////////////////////
int cEditorBase::AddOpenNote(cWordstarFile& writer)
{
    sNote note ;
    int change = OpenNoteChange(note) ;
    if (change != cWordstarFile::NOTE_CHANGE_NONE)
    {
        writer.SetNoteChange(static_cast<cWordstarFile::eNoteChange>(change), mNotePosition, note,
                             mNoteKind == NOTE_KIND_ENDNOTE) ;
    }
    return change ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  note [out] the open note as CloseNote() would write it
///
/// @return what CloseNote() would write for the open note: the note in
///         place of its marker, the marker removed, a new note inserted,
///         or nothing
///
/// @brief
/// CloseNote()'s rule: a note whose text cannot be encoded or did not
/// change writes nothing, nor does a new note without text, nor a note
/// whose marker is no longer where it was opened. Changes no document.
///
/////////////////////////////////////////////////////////////////////////////
int cEditorBase::OpenNoteChange(sNote& note)
{
    if ((mNoteEditor == nullptr) || (mNoteEditor->GetDocument() == nullptr) || (mDocument == nullptr))
    {
        return cWordstarFile::NOTE_CHANGE_NONE ;
    }

    note = mNoteOriginal ;
    if ((cWordstarFile::EncodeNote(*mNoteEditor->GetDocument(), note, this) == false) ||
        (note.raw == mNoteOriginal.raw))
    {
        return cWordstarFile::NOTE_CHANGE_NONE ;
    }
    bool empty = std::all_of(note.text.begin(), note.text.end(),
                             [](char ch) { return static_cast<unsigned char>(ch) <= ' ' ; }) ;

    if (mNoteIsNew == true)
    {
        return ((empty == false) && (mNotePosition <= mDocument->GetTextSize())) ?
            cWordstarFile::NOTE_CHANGE_INSERT : cWordstarFile::NOTE_CHANGE_NONE ;
    }

    sNote marker ;
    if ((mDocument->GetNote(mNotePosition, marker) == false) ||
        (marker.kind != mNoteOriginal.kind) || (marker.raw != mNoteOriginal.raw))
    {
        return cWordstarFile::NOTE_CHANGE_NONE ;
    }
    return empty ? cWordstarFile::NOTE_CHANGE_REMOVE : cWordstarFile::NOTE_CHANGE_REPLACE ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true when the document differs from its saved state, or closing
///         its open note would change it (OpenNoteChange())
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::RecoveryModified(void)
{
    if (mDocument == nullptr)
    {
        return false ;
    }
    sNote note ;
    return (mDocument->IsModified() == true) || (OpenNoteChange(note) != cWordstarFile::NOTE_CHANGE_NONE) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if the recovery file was written
///
/// @brief
/// The autosave part of crash recovery: writes the recovery file of a
/// modified document, or one with a modified open note, that changed
/// since the last one, and removes it once neither is modified.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::AutoSaveRecovery(void)
{
    if ((mDocument == nullptr) || (mOwnsDocument == false) || (mNoteOwner != nullptr))
    {
        return false ;
    }
    if (RecoveryModified() == false)
    {
        RemoveRecoveryFile() ;
        return false ;
    }
    uint64_t noteCount = (mNoteEditor != nullptr) ? mNoteEditor->GetDocument()->GetChangeCount() : 0 ;
    if ((mRecoveryPath.empty() == false) && (mDocument->GetChangeCount() == mRecoveryChangeCount) &&
        (mNoteEditor == mRecoveryNoteEditor) && (noteCount == mRecoveryNoteChangeCount))
    {
        return false ;
    }
    return WriteRecoveryFile() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if the recovery file was written
///
/// @brief
/// The out-of-memory and termination save: writes the recovery file of a
/// modified document; the destructor then leaves it for the next start.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::EmergencyRecoverySave(void)
{
    if (RecoveryModified() == false)
    {
        return false ;
    }
    if (WriteRecoveryFile() == false)
    {
        return false ;
    }
    mRecoveryKeep = true ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Deletes the recovery file and its lock file and releases the lock.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::RemoveRecoveryFile(void)
{
    if (mRecoveryLock.IsHeld() == true)
    {
        mRecoveryLock.DeleteWith({ mRecoveryPath }) ;
    }
    mRecoveryLock.Release() ;
    mRecoveryPath.clear() ;
    mRecoveryKeep = false ;
}


const std::string& cEditorBase::GetRecoveryPath(void) const
{
    return mRecoveryPath ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  entries [in] the recovery files, newest first
/// @param  index   [out] the entry the answer is for
///
/// @return without a dialog (the front ends override this): mRecoveryAnswer
///         for entry mRecoveryAnswerIndex
///
/////////////////////////////////////////////////////////////////////////////
recoveryfile::eAction cEditorBase::AskRecovery(std::vector<recoveryfile::sEntry>& entries, size_t& index)
{
    (void)entries ;
    index = mRecoveryAnswerIndex ;
    return mRecoveryAnswer ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if a document was recovered
///
/// @brief
/// Offers the recovery files no running instance holds (AskRecovery()).
/// Discard deletes one and offers the rest; Recover opens one; Later keeps
/// them all.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::StartupRecovery(void)
{
    while (true)
    {
        std::vector<recoveryfile::sEntry> entries = recoveryfile::List() ;
        if (entries.empty() == true)
        {
            return false ;
        }

        size_t index = 0 ;
        recoveryfile::eAction action = AskRecovery(entries, index) ;
        if ((action == recoveryfile::ACTION_LATER) || (index >= entries.size()))
        {
            return false ;
        }

        if (action == recoveryfile::ACTION_DISCARD)
        {
            if (recoveryfile::Discard(entries[index]) == false)
            {
                ShowError("Recovery", "The recovery file " + entries[index].path + " could not be deleted.") ;
                return false ;
            }
            continue ;
        }

        return RecoverFromFile(entries[index]) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  entry [in,out] an entry of recoveryfile::List(); on success its
///               file and lock become the document's recovery file
///
/// @return true if the document was recovered
///
/// @brief
/// Loads the recovery file as a WordStar file and restores its trailer:
/// the document's file name and folder, code page, text file state, line
/// ending, Word or RTF name, cursor, place markers and block. The document
/// stays modified with an empty undo history; nothing is written until it
/// is saved. A file that cannot be read leaves an empty untitled document
/// and the file in place.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::RecoverFromFile(recoveryfile::sEntry& entry)
{
    if (mDocument == nullptr)
    {
        return false ;
    }

    recoveryfile::tFields fields ;
    recoveryfile::ReadFields(entry.path, fields) ;
    auto number = [&fields](const std::string& key, long long fallback)
    {
        auto found = fields.find(key) ;
        if ((found == fields.end()) || (found->second.empty() == true))
        {
            return fallback ;
        }
        char* end = nullptr ;
        long long value = std::strtoll(found->second.c_str(), &end, 10) ;
        return ((end != nullptr) && (*end == '\0')) ? value : fallback ;
    } ;

    long long codepage = number("codepage", -1) ;
    if ((codepage == CP437) || (codepage == CP737) || (codepage == CP850) || (codepage == CP1252))
    {
        SetCodePage(static_cast<eCodePage>(codepage)) ;
    }

    mDocument->Clear() ;
    mDocument->SetLoading(true) ;
    cWordstarFile reader(this) ;
    reader.SetSilent(true) ;
    bool success = reader.LoadFile(entry.path) ;
    mDocument->SetLoading(false) ;
    if (success == false)
    {
        ResetAfterFailedLoad() ;
        Repaint() ;
        ShowError("Recovery", "Cannot open the recovery file " + entry.path) ;
        return false ;
    }

    mDocument->SetStyleLibrary(recoveryfile::StripTrailer(mDocument->GetStyleLibrary())) ;

    SetScrollOffset(0) ;
    mDocument->ClearUndoHistory() ;
    mDocument->SetTextFile(fields["textfile"] == "1") ;
    if (fields.count("lineending") > 0)
    {
        mDocument->SetLineEnding(fields["lineending"]) ;
    }

    POSITION_T lastPos = mDocument->GetTextSize() - 1 ;
    auto position = [&number, lastPos](const std::string& key)
    {
        POSITION_T value = static_cast<POSITION_T>(number(key, NOT_SET)) ;
        return ((value < 0) || (value > lastPos)) ? static_cast<POSITION_T>(NOT_SET) : value ;
    } ;
    mDocument->ClearMarkers() ;
    for (int loop = 0; loop < 10; loop++)
    {
        mDocument->mSavePosition[loop] = position("save" + std::to_string(loop + 1)) ;
    }
    mDocument->mStartBlock = position("blockstart") ;
    mDocument->mEndBlock = position("blockend") ;
    mDocument->mBlockSet = (fields["blockactive"] == "1") ;
    mDocument->mBlockHidden = (fields["blockhidden"] == "1") ;
    if ((mDocument->mStartBlock == NOT_SET) || (mDocument->mEndBlock <= mDocument->mStartBlock))
    {
        mDocument->mBlockSet = false ;
        mDocument->mBlockHidden = false ;
    }
    POSITION_T cursor = position("cursor") ;
    mDocument->SetPosition((cursor == NOT_SET) ? 0 : cursor) ;

    std::string original = fields["original"] ;
    if (original.empty() == false)
    {
        std::filesystem::path path(original) ;
        mFileName = path.filename().string() ;
        mFileDir = path.parent_path().string() ;
        mFileSet = true ;
        mBackupFileName = BackupNameFor(original) ;
    }
    else
    {
        mFileName = "Unknown.ws" ;
        mFileDir = DefaultFileDir() ;
        mFileSet = false ;
        ResetBackupName() ;
    }
    mNeedsWordStarName = (fields["wordstarname"] == "1") ;
    mLoadedDamaged = false ;
    mBackupProtected.clear() ;
    mSafeBackupFileName.clear() ;
    if (GetLayout() != nullptr)
    {
        GetLayout()->SetFilename(mFileName) ;
        GetLayout()->SetFileDir(mFileDir) ;
    }
    SetTitle(mFileName) ;

    LayoutDocument(true) ;
    CalculateCaretPosition() ;
    ScrollIntoView() ;
    CalculateCaretPosition() ;
    Repaint() ;

    RemoveRecoveryFile() ;
    mRecoveryLock = std::move(entry.lock) ;
    mRecoveryPath = entry.path ;
    mRecoveryChangeCount = mDocument->GetChangeCount() ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the message shown after a damaged WordStar file loads
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::DamagedLoadMessage(void) const
{
    std::string suggestion = std::filesystem::path(SaveAsSuggestion()).filename().string() ;
    return mFileName + " is damaged and may have loaded only in part.\n"
           "Saving asks for a new name, " + suggestion + " by default." ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true when ^KS has something to do
///
/// @brief
/// True for a modified document and for one loaded from a Word or RTF file
/// or a damaged WordStar file that has not been saved in a non-export
/// format since.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::PlainSaveNeeded(void) const
{
    if (mNeedsWordStarName == true)
    {
        return true ;
    }
    return (mDocument != nullptr) && (mDocument->IsModified() == true) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// After a failed load: the document is emptied and untitled, with the
/// default folder and the untitled backup name, so no save writes to the
/// failed file or to the file loaded before it without a new name.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ResetAfterFailedLoad(void)
{
    if (mDocument != nullptr)
    {
        mDocument->Clear() ;
        LayoutDocument(true) ;
        MarkDocumentSaved() ;
    }

    mFileDir = DefaultFileDir() ;
    mFileName = "Unknown.ws" ;
    mFileSet = false ;
    mNeedsWordStarName = false ;
    ResetBackupName() ;
    SetTitle(mFileName) ;

    if (GetLayout() != nullptr)
    {
        GetLayout()->SetFilename(mFileName) ;
        GetLayout()->SetFileDir(mFileDir) ;
    }
}


bool cEditorBase::IsMacroRecording(void) const
{
    if (mNoteOwner != nullptr)
    {
        return mNoteOwner->IsMacroRecording() ;
    }
    return mMacro->IsRecording() ;
}


bool cEditorBase::IsMacroPlaying(void) const
{
    if (mNoteOwner != nullptr)
    {
        return mNoteOwner->IsMacroPlaying() ;
    }
    return mMacro->IsPlaying() ;
}


std::string cEditorBase::MacroStateText(void) const
{
    if (mNoteOwner != nullptr)
    {
        return mNoteOwner->MacroStateText() ;
    }
    return mMacro->StateText() ;
}


void cEditorBase::SetMacroKeySink(IMacroKeySink* sink)
{
    mMacro->SetKeySink(sink) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  key [in] key typed on a screen whose keys do not go through FeedKey
///
/// @return true if the key continued or cancelled a paused playback
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::MacroInterceptKey(const sKeyStroke& key)
{
    return mMacro->InterceptKey(key) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if a played key raised the message and the IfException
///         after its Key statement has an ACK or DEF clause; the caller
///         shows no dialog
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::MacroAcknowledges(void)
{
    if (mNoteOwner != nullptr)
    {
        return mNoteOwner->MacroAcknowledges() ;
    }
    return mMacro->AnswerException(MACRO_EXCEPTION_ACK) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  yes [out] the answer: the clause's first key is Enter or Y
///
/// @return true if a played key raised the question and the IfException
///         after its Key statement has a QRY or DEF clause; the caller
///         shows no dialog
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::MacroAnswersQuestion(bool& yes)
{
    if (mNoteOwner != nullptr)
    {
        return mNoteOwner->MacroAnswersQuestion(yes) ;
    }
    return mMacro->AnswerException(MACRO_EXCEPTION_QRY, &yes) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Closes the typing group and opens the undo group of a playback.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::BeginMacroUndo(void)
{
    if (mDocument == nullptr)
    {
        return ;
    }
    CloseTypingGroup() ;
    mDocument->BeginUndoGroup() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  sameDocument [in] false if the document was cleared during playback
///
/// @brief
/// Closes the typing group and the undo group of a playback.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::EndMacroUndo(bool sameDocument)
{
    if (mDocument == nullptr)
    {
        return ;
    }
    CloseTypingGroup() ;
    if (sameDocument == true)
    {
        mDocument->EndUndoGroup() ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Clears the document dirty flag. Used after explicit LayoutDocument()
/// calls and in tests that set up document state before testing IdleLayout.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ResetDocumentDirty(void)
{
    mDocumentDirty = false ;
    mDirtyFromParagraph = 0 ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if document dirty flag is set
///
/// @brief
/// Returns whether the document has been modified since last layout.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsDocumentDirty(void) const
{
    return mDocumentDirty ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  mode [in] display mode to set
///
/// @return nothing
///
/// @brief
/// Sets the display mode (CONTINUOUS or PAGE) and triggers repaint.
///
/// Page mode always uses SHOW_NONE (like printing). When entering page mode,
/// saves current show control state, sets to SHOW_NONE, and relayouts.
/// When leaving page mode, restores saved state and relayouts.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetDisplayMode(eDisplayMode mode)
{
    if (mDisplaySettings.mode != mode)
    {
        // Virtual hook: allows GUI to auto-hide reveal codes pane when leaving page mode
        OnBeforeDisplayModeChange(mode) ;

        mDisplaySettings.mode = mode;

        // Page mode always uses SHOW_NONE (like print)
        if (mode == DISPLAY_PAGE)
        {
            // Entering page mode - save state and hide dot commands
            if (mLayout)
            {
                mSavedShowControl = mLayout->GetShowControl();
                mLayout->SetShowControl(SHOW_NONE);
                mLayout->SetActiveParagraph(-1);  // Clear so all dot commands are hidden
                if (mDocument)
                {
                    LayoutWholeDocument();

                    // Move caret off dot command if needed
                    POSITION_T currentPos = mDocument->GetPosition();
                    POSITION_T safePos = SkipOverHiddenContent(currentPos, +1);
                    if (safePos != currentPos)
                    {
                        mDocument->SetPosition(safePos);
                    }
                }
            }
        }
        else
        {
            // Leaving page mode - restore saved state
            if (mLayout)
            {
                mLayout->SetShowControl(mSavedShowControl);
                if (mDocument)
                {
                    LayoutWholeDocument();

                    // Move caret off dot command if needed (mirrors entering-page-mode logic)
                    POSITION_T currentPos = mDocument->GetPosition();
                    POSITION_T safePos = SkipOverHiddenContent(currentPos, +1);
                    if (safePos != currentPos)
                    {
                        mDocument->SetPosition(safePos);
                    }
                }
            }
        }

        // Virtual hook: allows GUI to update menu labels after mode change
        OnAfterDisplayModeChange(mode) ;

        Repaint();  // Platform-specific repaint
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return current display mode
///
/// @brief
/// Returns the current display mode.
///
/////////////////////////////////////////////////////////////////////////////
eDisplayMode cEditorBase::GetDisplayMode(void) const
{
    return mDisplaySettings.mode;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Toggles between CONTINUOUS and PAGE modes.
/// Uses SetDisplayMode to ensure proper show control handling.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ToggleDisplayMode(void)
{
    if (mDisplaySettings.mode == DISPLAY_CONTINUOUS)
    {
        SetDisplayMode(DISPLAY_PAGE);
    }
    else
    {
        SetDisplayMode(DISPLAY_CONTINUOUS);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if page mode is supported
///
/// @brief
/// Check whether this editor supports page view mode.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsPageModeSupported(void) const
{
    return mPageModeSupported;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return document pointer
///
/// @brief
/// Returns the document pointer (editor owns the document).
///
/////////////////////////////////////////////////////////////////////////////
cDocument* cEditorBase::GetDocument(void) const
{
    return mDocument;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return layout engine pointer
///
/// @brief
/// Returns the layout engine pointer (editor owns the layout).
///
/////////////////////////////////////////////////////////////////////////////
cLayoutBase* cEditorBase::GetLayout(void) const
{
    return mLayout;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  cEditorBase* sibling [in] sibling editor for reveal codes sync
///
/// @return nothing
///
/// @brief
/// Sets the sibling editor pointer for bidirectional caret sync.
/// Pass nullptr to disconnect the sibling.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetSiblingEditor(cEditorBase* sibling)
{
    mSiblingEditor = sibling ;
    if (sibling != nullptr && mLayout != nullptr)
    {
        sibling->SetPageSetup(mLayout->GetPageSetup()) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  offset [in] scroll offset in twips
///
/// @return nothing
///
/// @brief
/// Sets the scroll offset with clamping to valid document range.
/// Triggers platform-specific repaint.
///
/// Clamps offset to [0, maxScroll] where maxScroll = docHeight - viewportHeight.
/// This ensures scrolling stays within document bounds.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetScrollOffset(COORD_T offset)
{
    // Clamp offset to valid range
    COORD_T clampedOffset = offset;

    // Minimum is always 0
    if (clampedOffset < 0)
    {
        clampedOffset = 0;
    }

    // Maximum depends on document height and viewport height
    // Only clamp if layout has been performed (has boxes)
    // This allows scroll offset to be set before layout, which is needed for tests
    // and for restoring scroll position when loading files
    if (mLayout && mLayout->GetBoxCount() > 0)
    {
        COORD_T totalHeight = CalculateTotalDocumentHeight();
        COORD_T viewportHeight = GetViewportHeight();

        // In page mode, pageBorder consumes viewport space (painter.translate
        // offsets content by pageBorder). Match what ScrollIntoView does so
        // the max scroll allows reaching the true document bottom.
        if (mDisplaySettings.mode == DISPLAY_PAGE)
        {
            viewportHeight -= mDisplaySettings.pageBorder;
        }

        COORD_T maxScroll = totalHeight - viewportHeight;

        if (maxScroll < 0)
        {
            maxScroll = 0;  // Document fits in viewport
        }

        if (clampedOffset > maxScroll)
        {
            clampedOffset = maxScroll;
        }
    }

    // Only update if value changed
    if (mScrollOffset != clampedOffset)
    {
        mScrollOffset = clampedOffset;
        Repaint();  // Platform-specific repaint
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return scroll offset in twips
///
/// @brief
/// Returns the current scroll offset.
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::GetScrollOffset(void) const
{
    return mScrollOffset;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return total document height in twips
///
/// @brief
/// Calculates total document height including display mode adjustments.
///
/// In CONTINUOUS mode: Uses raw layout height from screeny coordinates.
/// No gaps exist between pages - continuous vertical flow.
///
/// In PAGE mode: Calculates height including visual gaps between pages.
/// Formula: (pageCount x paperHeight) + ((pageCount - 1) x pageGap)
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::CalculateTotalDocumentHeight(void) const
{
    // Guard: need layout to calculate height
    if (!mLayout)
    {
        return 0;
    }

    if (mDisplaySettings.mode == DISPLAY_CONTINUOUS)
    {
        // CONTINUOUS MODE: Use raw layout height (screeny coordinates)
        return mLayout->GetTotalDocumentHeight();
    }
    else  // DISPLAY_PAGE
    {
        // PAGE MODE: Calculate height including page gaps
        PAGE_T pageCount = mLayout->GetNumberOfPages();
        if (pageCount == 0)
        {
            return 0;
        }

        COORD_T paperHeight = mLayout->GetPaperHeight();

        // Total height = pageCount pages + (pageCount-1) gaps + top and bottom borders
        return (pageCount * paperHeight) + ((pageCount - 1) * mDisplaySettings.pageGap) + 2 * mDisplaySettings.pageBorder;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Calculates which boxes are visible in the current viewport.
/// This is the CORE of box-based viewport management.
///
/// Uses Y-coordinate intersection to support multi-column layouts.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::CalculateViewport(void)
{
    // Guard: If no layout engine, nothing to calculate
    if (!mLayout)
    {
        return;
    }

    // Clear previous visible boxes
    mViewport.visibleBoxes.clear();

    // Calculate viewport height in twips
    mViewport.viewportHeight = GetViewportHeight();

    // Calculate viewport Y range in document screeny coordinates
    mViewport.scrollOffset = mScrollOffset;
    mViewport.topY = mScrollOffset;
    mViewport.bottomY = mScrollOffset + mViewport.viewportHeight;

    // Get all boxes from layout engine
    const std::vector<sBoxes>& allBoxes = mLayout->GetGlobalBoxList();

    // Binary search for the first box whose bottom edge reaches the viewport top.
    // Boxes are Y-sorted (pages laid out sequentially, stacked boxes ascending).
    // Non-decreasing order is sufficient -- duplicate Y values (future columns) are handled
    // correctly because hi = mid converges to the first matching element.
    size_t lo = 0 ;
    size_t hi = allBoxes.size() ;
    while (lo < hi)
    {
        size_t mid = lo + (hi - lo) / 2 ;
        COORD_T midBottom = allBoxes[mid].pageStartY + allBoxes[mid].bottom ;
        if (midBottom < mViewport.topY)
        {
            lo = mid + 1 ;
        }
        else
        {
            hi = mid ;
        }
    }

    // Linear scan from first candidate, stop when box top passes viewport bottom
    for (size_t i = lo ; i < allBoxes.size() ; ++i)
    {
        COORD_T boxContinuousTop = allBoxes[i].pageStartY + allBoxes[i].top ;
        if (boxContinuousTop > mViewport.bottomY)
        {
            break ;
        }
        mViewport.visibleBoxes.push_back(const_cast<sBoxes*>(&allBoxes[i])) ;
    }

    // Sort visible boxes for correct rendering order
    // Use page number and box.top for reliable sorting (screenYTop may be 0 for empty boxes)
    std::sort(mViewport.visibleBoxes.begin(), mViewport.visibleBoxes.end(),
              [](const sBoxes* a, const sBoxes* b)
              {
                  // Sort by page first, then by Y position on page, then X for multi-column layouts
                  if (a->pageNumber != b->pageNumber)
                  {
                      return a->pageNumber < b->pageNumber;
                  }
                  if (std::abs(a->top - b->top) < 1.0)
                  {
                      return a->left < b->left;
                  }
                  return a->top < b->top;
              });

}


/////////////////////////////////////////////////////////////////////////////
///
/// @return const sViewport& - Current viewport
///
/// @brief
/// Returns the current viewport for reading by other components.
///
/////////////////////////////////////////////////////////////////////////////
const sViewport& cEditorBase::GetViewport(void) const
{
    return mViewport;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Maps the document's current grapheme position to screen coordinates for
/// the caret (blinking cursor). This is the central method that bridges the
/// document model (grapheme positions) and the visual display (pixel/twip
/// coordinates). Called after every cursor movement, edit, and scroll.
///
/// The method proceeds through these phases:
///
/// Phase 1 -- Guards and setup
///   Reads mDocument->GetPosition() into mCaretDocumentPosition.
///   Returns early with safe defaults if layout is empty.
///
/// Phase 2 -- Paragraph lookup and dot command tracking
///   Finds the paragraph containing the caret. When the caret moves to a
///   new paragraph, calls SetActiveParagraph() and re-layouts the old
///   paragraph if it was a dot command (so it collapses back to hidden).
///
/// Phase 3 -- Hidden paragraph fallback
///   If the caret's paragraph has no visible lines (hidden dot command or
///   comment), searches forward then backward for the nearest visible
///   paragraph and uses its first/last line for caret coordinates.
///
/// Phase 4 -- Line search within paragraph
///   Calculates the grapheme offset within the paragraph and walks the
///   paragraph's lines to find which line contains the caret. Falls back
///   to the last line if the offset exceeds all line ranges.
///
/// Phase 5 -- Glyph walk for X position
///   If the line has segments, walks through each segment's graphemes
///   comparing document positions (segment.startPosition + i) against the
///   caret's offset. When found, reads the glyph's X from
///   segment.position[i] (base-0, relative to line) and adds line.pagex
///   to get absolute X. Also calculates glyph width for overwrite mode,
///   parses the font descriptor for the status bar, and fires
///   OnCaretSegmentResolved(). If the caret is past all glyphs, positions
///   at the end of the last segment.
///
/// Phase 6 -- Set caret member variables
///   Populates mCaretX, mCaretY, mCaretWidth, mCaretHeight, mCaretLine,
///   mCaretPageNumber, mCaretPageY, mCaretLineDocPosition,
///   mCaretOnPrintableLine, mCaretPageLineNumber. mCaretY is computed as
///   line.screeny - mScrollOffset (continuous coordinates).
///
/// Phase 7 -- Print X calculation
///   mCaretPrintX is the caret's layout X: reveal decorations (control code
///   badges, block / place markers) are display only. This gives the "real"
///   X position for printing/export.
///
/// Phase 8 -- Page mode and sibling sync
///   AdjustCaretYForPageMode() converts mCaretY from continuous screeny to
///   page-relative stacked coordinates. SyncSiblingCaret() updates the
///   reveal codes editor if active.
///
/// @note Coordinate systems:
///   - Document positions: grapheme count from document start (POSITION_T)
///   - Segment positions: base-0, relative to line.pagex (COORD_T)
///   - Screen Y: line.screeny is continuous; mCaretY subtracts mScrollOffset
///   - Page mode: AdjustCaretYForPageMode converts to stacked-page coords
///
/// @note Member variables set by this method:
///   mCaretDocumentPosition, mCaretX, mCaretY, mCaretWidth, mCaretHeight,
///   mCaretLine, mCaretParagraph, mCaretPageNumber, mCaretPageY,
///   mCaretLineDocPosition, mCaretOnPrintableLine, mCaretPageLineNumber,
///   mCaretPrintX, mCaretLinePageX
///
/// @see AdjustCaretYForPageMode() page mode coordinate conversion
/// @see SyncSiblingCaret() reveal codes editor synchronization
/// @see OnCaretSegmentResolved() subclass hook for segment/glyph data
/// @see ParseFontDescriptor() extracts font info for status bar display
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::CalculateCaretPosition(void)
{
    // === Phase 1: Guards and setup ===
    if (!mDocument || !mLayout)
    {
        return ;
    }

    sCaretCalcState state {} ;
    state.caretPos = mDocument->GetPosition() ;
    mCaretDocumentPosition = state.caretPos ;

    if (mLayout->GetNumberOfParagraphs() == 0)
    {
        // No content -- place caret at origin
        mCaretX = 0 ;
        mCaretY = 0 ;
        mCaretWidth = DEFAULT_CARET_WIDTH ;
        mCaretHeight = DEFAULT_CARET_HEIGHT ;
        return ;
    }

    // === Phase 2: Paragraph lookup and dot command tracking ===
    if (LookupCaretParagraph(state))
    {
        return ;
    }

    // === Phase 3: Hidden paragraph fallback ===
    if (HandleHiddenParagraph(state))
    {
        return ;
    }

    // === Phase 4: Line search within paragraph ===
    if (FindCaretLine(state))
    {
        return ;
    }

    // === Phase 5: Glyph walk for X position ===
    ResolveCaretGlyph(state) ;

    // === Phase 6: Set caret member variables ===
    mCaretX = state.caretX ;
    mCaretLinePageX = state.caretLine->pagex ;
    mCaretY = state.caretLine->screeny - mScrollOffset ;
    // In overwrite mode, caret covers the character; in insert mode, thin caret
    if (mInsertMode)
    {
        mCaretWidth = DEFAULT_CARET_WIDTH ;
    }
    else
    {
        mCaretWidth = state.caretGlyphWidth ;
    }
    // Use segment height (text height) instead of line height (which includes line spacing)
    if (state.caretSegmentHeight > 0)
    {
        mCaretHeight = state.caretSegmentHeight ;
    }
    else
    {
        mCaretHeight = mLayout->GetLineHeight() ;
    }
    // No taller than its line (small .lh)
    if (state.caretLine->lineheight > 0)
    {
        mCaretHeight = std::min(mCaretHeight, state.caretLine->lineheight) ;
    }

    // Remember line number and page data for status bar
    mCaretLine = state.caretLine->contentLineNumber ;
    mCaretPageNumber = state.caretLine->pagenumber ;
    mCaretPageY = state.caretLine->pagey ;
    mCaretLineDocPosition = state.caretLine->documentPosition ;
    mCaretOnPrintableLine = state.caretLine->isPrintable ;
    mCaretPageLineNumber = state.caretLine->pageLineNumber ;

    // === Phase 7: Print X calculation ===
    CalculatePrintX(state) ;

    // === Phase 8: Page mode and sibling sync ===
    AdjustCaretYForPageMode(state.caretLine) ;
    SyncSiblingCaret() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Scrolls viewport to ensure caret is visible on screen.
/// Auto-scrolls up or down when caret moves outside viewport bounds.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ScrollIntoView(void)
{
    if (!mLayout)
    {
        return;
    }

    // Convert caret SCREEN Y coordinates to DOCUMENT Y coordinates
    COORD_T caretDocY = mCaretY + mScrollOffset;
    COORD_T caretDocBottom = caretDocY + mCaretHeight;

    // Calculate viewport bounds in DOCUMENT coordinates
    COORD_T viewportHeight = GetViewportHeight();

    // In page mode, painter.translate(pageBorder, pageBorder) consumes
    // viewport space for the top border, reducing effective visible area
    if (mDisplaySettings.mode == DISPLAY_PAGE)
    {
        viewportHeight -= mDisplaySettings.pageBorder;
    }

    COORD_T viewportTop = mScrollOffset;
    COORD_T viewportBottom = mScrollOffset + viewportHeight;

    // Check if caret is above viewport, scroll up
    if (caretDocY < viewportTop)
    {
        SetScrollOffset(caretDocY);
    }
    // Check if caret is below viewport, scroll down
    else if (caretDocBottom > viewportBottom)
    {
        COORD_T newOffset = caretDocBottom - viewportHeight;
        SetScrollOffset(newOffset);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Moves caret left by one grapheme (horizontal movement).
/// Resets sticky X since this is horizontal navigation.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCaretLeft(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Get current position
    POSITION_T currentPos = mDocument->GetPosition();
    if (currentPos == 0)
    {
        return;  // Already at start
    }

    // Move one grapheme left, skip over hidden content
    POSITION_T newPos = SkipOverHiddenContent(currentPos - 1, -1);

    // Reset sticky X (horizontal movement)
    mCaretStickyX = -1;

    // Set new position
    mDocument->SetPosition(newPos);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Moves caret right by one grapheme (horizontal movement).
/// Resets sticky X since this is horizontal navigation.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCaretRight(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Get current position and document size
    POSITION_T currentPos = mDocument->GetPosition();
    if (currentPos >= mDocument->GetTextSize())
    {
        return;  // Already at end
    }

    // Move one grapheme right, skip over hidden content
    POSITION_T newPos = SkipOverHiddenContent(currentPos + 1, +1);

    // Reset sticky X (horizontal movement)
    mCaretStickyX = -1;

    // Set new position
    mDocument->SetPosition(newPos);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Moves caret to the start of the previous word.
/// Uses document's GetPrevWordPosition() to find word boundaries.
/// Resets sticky X since this is horizontal navigation.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCaretWordLeft(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Get current position
    POSITION_T currentPos = mDocument->GetPosition();
    if (currentPos == 0)
    {
        return;  // Already at start
    }

    // Get previous word position
    POSITION_T newPos = mDocument->GetPrevWordPosition(currentPos);

    // Skip over hidden control codes and hidden paragraphs (SHOW_DOT/SHOW_NONE)
    newPos = SkipOverHiddenContent(newPos, -1);

    // Reset sticky X (horizontal movement)
    mCaretStickyX = -1;

    // Set new position
    mDocument->SetPosition(newPos);

    // Visual updates removed - caller responsible for CalculateCaretPosition() + ScrollIntoView()
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Moves caret to the start of the next word.
/// Uses document's GetNextWordPosition() to find word boundaries.
/// Resets sticky X since this is horizontal navigation.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCaretWordRight(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Get current position and document size
    POSITION_T currentPos = mDocument->GetPosition();
    POSITION_T textSize = mDocument->GetTextSize();
    if (currentPos >= textSize)
    {
        return;  // Already at end
    }

    // Get next word position
    POSITION_T newPos = mDocument->GetNextWordPosition(currentPos);

    // Skip over hidden control codes and hidden paragraphs (SHOW_DOT/SHOW_NONE)
    newPos = SkipOverHiddenContent(newPos, +1);

    // Reset sticky X (horizontal movement)
    mCaretStickyX = -1;

    // Set new position
    mDocument->SetPosition(newPos);

    // Visual updates removed - caller responsible for CalculateCaretPosition() + ScrollIntoView()
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  delta [in] number of lines to move (+ = down, - = up)
///
/// @return nothing
///
/// @brief
/// Moves caret up or down by delta lines.
/// Maintains horizontal position (sticky X) across vertical movements.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCaretLine(int delta)
{
    // Guard: Need document and layout
    if (!mDocument || !mLayout)
    {
        return;
    }

    CloseTypingGroup() ;

    // Guard: No movement needed
    if (delta == 0)
    {
        return;
    }

    // Get current document position
    POSITION_T pos = mDocument->GetPosition();

    // Find which line contains the current position
    LINE_T currentLine = mLayout->GetLineFromPosition(pos);

    // Calculate target line number
    LINE_T targetLine = currentLine + delta;

    // Clamp to valid line range
    LINE_T maxLine = mLayout->GetNumberOfLines();
    if (maxLine == 0)
    {
        return;  // No lines in document
    }

    if (targetLine < 0)
    {
        targetLine = 0;
    }
    if (targetLine >= maxLine)
    {
        targetLine = maxLine - 1;
    }

    // No movement if already at target
    if (targetLine == currentLine)
    {
        return;
    }

    // Get target line structure
    const sLineLayout* line = mLayout->GetLineByRawLineNumber(targetLine);
    if (!line)
    {
        return;  // Invalid line
    }

    // Save sticky X on first vertical movement
    if (mCaretStickyX < 0)
    {
        mCaretStickyX = mCaretX;
    }

    // Find position in target line closest to sticky X
    POSITION_T targetPos = FindPositionAtX(line, mCaretStickyX);

    // Skip over hidden content (dot commands/comments in SHOW_NONE mode)
    targetPos = SkipOverHiddenContent(targetPos, (delta > 0) ? +1 : -1);

    // Set document position
    mDocument->SetPosition(targetPos);

    // Visual updates removed - caller responsible for CalculateCaretPosition() + ScrollIntoView()
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  delta [in] number of pages to move (+ = down, - = up)
///
/// @return nothing
///
/// @brief
/// Moves caret up or down by delta pages.
/// Page = viewport height / average line height (minus 2 for readability).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCaretPage(int delta)
{
    // Guard: need layout
    if (!mLayout)
    {
        return;
    }

    CloseTypingGroup() ;

    // Visible line tracking is populated during paint. If no paint has happened
    // yet (e.g., tests, or first keypress before first paint), fall back to
    // line-count estimate so we still move.
    bool hasTracking = (mPageFirstVisibleLine != 0 || mPageLastVisibleLine != 0
                        || mPageFirstVisibleLineScrollY != 0
                        || mPageLastVisibleLineScrollY != 0) ;

    if (!hasTracking)
    {
        // Fallback: estimate lines per page from viewport / average line height
        COORD_T viewportHeight = GetViewportHeight() ;
        COORD_T avgLineHeight = mLayout->GetAverageLineHeight() ;
        if (avgLineHeight <= 0)
        {
            return ;
        }
        int linesPerPage = static_cast<int>(viewportHeight / avgLineHeight) - 2 ;
        if (linesPerPage < 1)
        {
            linesPerPage = 1 ;
        }
        MoveCaretLine(delta * linesPerPage) ;
        return ;
    }

    // Calculate effective viewport height
    COORD_T viewportHeight = GetViewportHeight() ;
    if (mDisplaySettings.mode == DISPLAY_PAGE)
    {
        // pageBorder translation consumes viewport space
        viewportHeight -= mDisplaySettings.pageBorder ;
    }

    // Visible line count from last paint (for symmetric caret movement)
    LINE_T visibleLines = mPageLastVisibleLine - mPageFirstVisibleLine ;
    if (visibleLines < 1)
    {
        visibleLines = 1 ;
    }

    // Scroll anchor: caret's current scroll-space Y
    // Old caret line stays visible after the page movement
    COORD_T caretScrollY = mCaretY + mScrollOffset ;

    if (delta > 0)  // Page Down
    {
        // Old caret line becomes top of new view
        SetScrollOffset(caretScrollY) ;
    }
    else  // Page Up
    {
        // Old caret line becomes bottom of new view
        COORD_T newOffset = caretScrollY - viewportHeight ;
        if (newOffset < 0)
        {
            newOffset = 0 ;
        }
        SetScrollOffset(newOffset) ;
    }

    // Move caret by visible line count (symmetric in both directions)
    MoveCaretLine(delta * static_cast<int>(visibleLines)) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Moves caret to start of document (position 0).
/// Resets sticky X since this is an explicit jump.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCaretToDocStart(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Reset sticky X (explicit jump)
    mCaretStickyX = -1;

    // Move to position 0, skipping hidden paragraphs at document start
    POSITION_T newPos = SkipOverHiddenContent(0, +1);
    mDocument->SetPosition(newPos);

    // Visual updates removed - caller responsible for CalculateCaretPosition() + ScrollIntoView()
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Moves caret to end of document (last position).
/// Resets sticky X since this is an explicit jump.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCaretToDocEnd(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Reset sticky X (explicit jump)
    mCaretStickyX = -1;

    // Move to last position, skipping hidden paragraphs at document end
    POSITION_T lastPos = mDocument->GetTextSize();
    lastPos = SkipOverHiddenContent(lastPos, -1);
    mDocument->SetPosition(lastPos);

    // Visual updates removed - caller responsible for CalculateCaretPosition() + ScrollIntoView()
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Scrolls the viewport up by one line height 
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ScrollUp(void)
{
    if (!mLayout)
    {
        return;
    }

    // Get current viewport
    const sViewport& viewport = GetViewport();

    // Already at top of document -- check scroll offset, not line number
    if (mScrollOffset <= 0)
    {
        return;
    }

    // Find the first visible line in viewport to get typical line height
    // Use viewport.topY to find line at top of screen
    LINE_T topLine = LineFromY(static_cast<COORD_T>(viewport.topY));

    // Get height of line to scroll by
    COORD_T scrollAmount = 0;
    if (topLine != NOT_SET && topLine >= 0 && topLine < mLayout->GetNumberOfLines())
    {
        scrollAmount = mLayout->GetLineHeight(topLine);
    }

    if (scrollAmount <= 0)
    {
        // Use default line height if calculation failed
        scrollAmount = 240;  // 12pt at 20 twips/point = 240 twips
    }

    // Decrease scroll offset by one line height
    COORD_T newOffset = mScrollOffset - scrollAmount;

    // SetScrollOffset clamps to valid range [0, maxScroll]
    SetScrollOffset(newOffset);

    // Recalculate viewport with new scroll position
    CalculateViewport();

    // Trigger repaint to show new viewport
    Repaint();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Scrolls the viewport down by one line height
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ScrollDown(void)
{
    if (!mLayout)
    {
        return;
    }

    // Get current viewport
    const sViewport& viewport = GetViewport();

    // Find the first visible line in viewport to get typical line height
    LINE_T topLine = LineFromY(static_cast<COORD_T>(viewport.topY));

    if (topLine == NOT_SET)
    {
        // Can't find visible line, use default height
        topLine = 0;
    }

    // Get height of line to scroll by
    COORD_T scrollAmount = 0;

    if (topLine >= 0 && topLine < mLayout->GetNumberOfLines())
    {
        scrollAmount = mLayout->GetLineHeight(topLine);
    }

    if (scrollAmount <= 0)
    {
        // Use default line height if calculation failed
        scrollAmount = 240;  // 12pt at 20 twips/point = 240 twips
    }

    // Increase scroll offset by one line height
    COORD_T newOffset = mScrollOffset + scrollAmount;

    // SetScrollOffset clamps to valid range [0, maxScroll]
    SetScrollOffset(newOffset);

    // Recalculate viewport with new scroll position
    CalculateViewport();

    // Trigger repaint to show new viewport
    Repaint();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Move caret to start of first visible line in viewport (top-left of screen).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCursorTopLeft(void)
{
    if (!mLayout || !mDocument)
    {
        return;
    }

    CloseTypingGroup();
    // Get current viewport
    const sViewport& viewport = GetViewport();

    // Find the first visible line at top of viewport
    LINE_T topLine = LineFromY(static_cast<COORD_T>(viewport.topY));

    if (topLine == NOT_SET)
    {
        // Can't find line at viewport top, move to document start
        topLine = 0;
    }

    // Get absolute document position at start of this line
    POSITION_T position = mLayout->GetLineStartDocumentPosition(topLine);

    // Move caret to this position
    mCaretDocumentPosition = position;
    mDocument->SetPosition(position);

    // Update caret display
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Move caret to end of last visible line in viewport (bottom-right of screen).
/// 
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCursorBottomRight(void)
{
    if (!mLayout || !mDocument)
    {
        return;
    }

    CloseTypingGroup();
    // Get current viewport
    const sViewport& viewport = GetViewport();

    // Find the last visible line at bottom of viewport
    // Subtract a small amount to ensure we're inside the viewport
    LINE_T bottomLine = LineFromY(static_cast<COORD_T>(viewport.bottomY - 1));

    if (bottomLine == NOT_SET)
    {
        // Can't find line at viewport bottom, use last line in document
        bottomLine = mLayout->GetNumberOfLines() - 1;

        if (bottomLine < 0)
        {
            bottomLine = 0;
        }
    }

    // Get absolute document position at end of this line
    POSITION_T position = 0;

    // Get line end position (relative to paragraph)
    POSITION_T lineEndOffset = mLayout->GetLineEndPosition(bottomLine);

    // Get paragraph containing this line
    PARAGRAPH_T para = mLayout->GetParagraphFromLine(bottomLine);

    if (para != NOT_SET)
    {
        // Get paragraph start
        POSITION_T paraStart = 0;
        POSITION_T paraEnd = 0;
        mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd);

        // Calculate absolute position
        position = paraStart + lineEndOffset;
    }

    // Move caret to this position
    mCaretDocumentPosition = position;
    mDocument->SetPosition(position);

    // Update caret display
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Moves the caret to the beginning of the document, then updates
/// the caret position, scrolls into view, and repaints.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCursorTopofFile(void)
{
    // Wrapper for base class method
    MoveCaretToDocStart();
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Moves the caret to the end of the document, then updates
/// the caret position, scrolls into view, and repaints.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCursorEndofFile(void)
{
    // Wrapper for base class method
    MoveCaretToDocEnd();
    CalculateCaretPosition();
    ScrollIntoView();
    CalculateCaretPosition();  // Recalculate after scroll adjusts mScrollOffset
    Repaint();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Move caret to the start of the current block (^QK in WordStar).
/// If no block is set, does nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCursorStartBlock(void)
{
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup();
    // Check if block is set
    if (mDocument->mBlockSet)
    {
        // Get block boundaries (absolute document positions)
        POSITION_T blockStart = 0;
        POSITION_T blockEnd = 0;
        mDocument->GetBlock(blockStart, blockEnd);

        // Move caret to block start, skipping hidden content
        POSITION_T position = SkipOverHiddenContent(blockStart, +1);
        mCaretDocumentPosition = position;
        mDocument->SetPosition(position);

        // Reset sticky X (explicit jump)
        mCaretStickyX = -1;

        // Update display
        CalculateCaretPosition();
        ScrollIntoView();
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Move caret to the end of the current block (^QX in WordStar).
/// If no block is set, does nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCursorEndBlock(void)
{
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup();
    // Check if block is set
    if (mDocument->mBlockSet)
    {
        // Get block boundaries (absolute document positions)
        POSITION_T blockStart = 0;
        POSITION_T blockEnd = 0;
        mDocument->GetBlock(blockStart, blockEnd);

        // Move caret to block end, skipping hidden content
        POSITION_T position = SkipOverHiddenContent(blockEnd, -1);
        mCaretDocumentPosition = position;
        mDocument->SetPosition(position);

        // Reset sticky X (explicit jump)
        mCaretStickyX = -1;

        // Update display
        CalculateCaretPosition();
        ScrollIntoView();
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Move caret to the start of the current line (Home key in WordStar).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCursorStartLine(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::MoveCursorStartLine() (lines 3460-3464) ***

    if (!mDocument || !mLayout)
    {
        return;
    }

    CloseTypingGroup();
    // Get current line from caret position (BLACK BOX API)
    LINE_T line = mLayout->GetLineFromPosition(mDocument->GetPosition());

    // Get absolute document position at start of line (BLACK BOX API)
    POSITION_T position = mLayout->GetLineStartDocumentPosition(line);

    // Move caret to line start
    mCaretDocumentPosition = position;
    mDocument->SetPosition(position);

    // Reset sticky X (explicit jump)
    mCaretStickyX = -1;

    // Update display
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  dotPrefix [in] the dot command itself, e.g. ".tc" or ".ix" --
///                    no trailing space or digit suffix
/// @param  text [in] the entry text collected from the caller's own dialog
///
/// @return nothing
///
/// @brief
/// Shared implementation behind the GUI's and TUI's Insert -> Index/TOC
/// Entry commands (TOC Entry / Index Entry): inserts "<dotPrefix> <text>"
/// as its own line right before the current one, matching the WS7 manual's
/// "WordStar inserts the .tc dot command followed by the text." A dot
/// command must be its own line to parse, so any embedded line break in
/// the typed text is stripped first rather than being allowed to split it
/// into two lines and corrupt the command. Text that's empty (or becomes
/// empty once line breaks are stripped) inserts nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::InsertDotCommandEntry(const std::string &dotPrefix, const std::string &text)
{
    std::string clean = text;
    clean.erase(std::remove(clean.begin(), clean.end(), '\r'), clean.end());
    clean.erase(std::remove(clean.begin(), clean.end(), '\n'), clean.end());

    if (clean.empty())
    {
        return;
    }

    MoveCursorStartLine();
    GetDocument()->MaybeInsertHardReturn();
    GetDocument()->Insert(dotPrefix + " " + clean + "\n");
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Prompts for the word or phrase to appear in the index and inserts
/// ".ix <text>" as its own line (^ONI). Cancel or empty text inserts
/// nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::IndexEntry(void)
{
    InsertDotCommandEntry(".ix", PromptText("Index Entry", "Word or phrase to appear in the index:"));
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Prompts for the number of lines to keep together on a page and inserts
/// ".cp <n>" as its own line. Cancel, or anything but a positive whole
/// number, inserts nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::KeepLinesTogetherPage(void)
{
    std::string count = PromptText("Keep Lines Together on Page", "Number of lines to keep together:");
    if ((count.empty() == true) || (count.find_first_not_of("0123456789") != std::string::npos) ||
        (count.find_first_not_of('0') == std::string::npos))
    {
        return;
    }
    InsertDotCommandEntry(".cp", count);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Move caret to the end of the current line (End key in WordStar).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCursorEndLine(void)
{
    if (!mDocument || !mLayout)
    {
        return;
    }

    CloseTypingGroup();
    // Get current line from caret position (BLACK BOX API)
    LINE_T line = mLayout->GetLineFromPosition(mDocument->GetPosition());

    // Get line end position (paragraph-relative) (BLACK BOX API)
    POSITION_T lineEndOffset = mLayout->GetLineEndPosition(line);

    // Get paragraph containing this line (BLACK BOX API)
    PARAGRAPH_T para = mLayout->GetParagraphFromLine(line);

    POSITION_T position = 0;

    if (para != NOT_SET)
    {
        // Get paragraph start position (absolute)
        POSITION_T paraStart = 0;
        POSITION_T paraEnd = 0;
        mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd);

        // Calculate absolute document position
        // Old system: GetLineEndPosition returned absolute
        // New system: must convert paragraph-relative to absolute
        position = paraStart + lineEndOffset;
    }
    else
    {
        // Fallback: stay at current position
        position = mDocument->GetPosition();
    }

    // Move caret to line end
    mCaretDocumentPosition = position;
    mDocument->SetPosition(position);

    // Reset sticky X (explicit jump)
    mCaretStickyX = -1;

    // Update display
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Jump to previous cursor position in position history stack.
/// [REFACTORED from editorctrl.cpp::GotoPreviousPosition()]
///
/// @note
/// cDocument maintains a stack of previous positions. This method pops
/// the most recent position from the stack and moves the caret there.
/// Useful for returning to where you were before a jump (e.g., after search).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::GotoPreviousPosition(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::GotoPreviousPosition() ***
    // API CHANGE: mDocument. becomes mDocument->
    // NO OTHER CHANGES: Exact copy of old implementation

    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Call document's position history management
    mDocument->GotoPreviousPosition();

    // Update caret to new position
    mCaretDocumentPosition = mDocument->GetPosition();

    // Update display
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Returns caret to the position saved before the last Find/Replace operation.
/// Uses mLastFindandReplace which is set by Find() and Replace().
///
/// *** PATTERN FROM OLD SYSTEM ***
/// Similar to other navigation methods - SetPosition, CalculateCaretPosition,
/// ScrollIntoView, Repaint
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::GotoLastFindandReplace(void)
{
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup();
    // Set document position to saved position
    // Skip hidden content (dot commands/comments in SHOW_NONE mode)
    POSITION_T safePos = SkipOverHiddenContent(mLastFindandReplace, +1);
    mDocument->SetPosition(safePos);

    // Update visual state
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  request [in] Find or Replace answer
///
/// @return the option letters in the order B G R N U M W ?
///
/////////////////////////////////////////////////////////////////////////////
std::string FindOptionLetters(const sFindRequest& request)
{
    std::string letters;
    if (request.backward == true)
    {
        letters += 'B';
    }
    if (request.scope == 1)
    {
        letters += 'G';
    }
    if (request.scope == 2)
    {
        letters += 'R';
    }
    if (request.dontAsk == true)
    {
        letters += 'N';
    }
    if (request.ignoreCase == true)
    {
        letters += 'U';
    }
    if (request.maintainCase == true)
    {
        letters += 'M';
    }
    if (request.wholeWord == true)
    {
        letters += 'W';
    }
    if (request.wildcard == true)
    {
        letters += '?';
    }
    return letters;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  letters [in]  option letters, any order and case; others ignored
/// @param  request [out] options set from the letters (all cleared first)
///
/////////////////////////////////////////////////////////////////////////////
void ApplyFindOptionLetters(const std::string& letters, sFindRequest& request)
{
    request.backward = false;
    request.ignoreCase = false;
    request.maintainCase = false;
    request.wholeWord = false;
    request.wildcard = false;
    request.dontAsk = false;
    request.scope = 0;

    for (char c : letters)
    {
        switch (toupper(static_cast<unsigned char>(c)))
        {
            case 'B': request.backward = true;   break;
            case 'G': request.scope = 1;         break;
            case 'R': request.scope = 2;         break;
            case 'N': request.dontAsk = true;    break;
            case 'U': request.ignoreCase = true; break;
            case 'M': request.maintainCase = true; break;
            case 'W': request.wholeWord = true;  break;
            case '?': request.wildcard = true;   break;
            default:                             break;
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  request [in,out] current values on entry, the answer on return
/// @param  replace [in]     true for Find and Replace
///
/// @return false if the prompt was cancelled
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::RequestFind(sFindRequest& request, bool replace)
{
    if (mMacro->AnswersPrompt() == true)
    {
        return mMacro->ReadPrompt(request, replace);
    }

    bool ok = (replace == true) ? PromptReplace(request) : PromptFind(request);
    mMacro->RecordPrompt(request, replace, ok);
    return ok;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the file name; empty if cancelled
///
/// @brief
/// While a played key runs, the macro types the name; otherwise the file
/// dialog asks for it.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::RequestLoadFile(void)
{
    if (mMacro->AnswersPrompt() == true)
    {
        std::string name;
        if (mMacro->ReadFileName(name) == false)
        {
            return std::string();
        }
        return name;
    }
    return PromptForLoadFile();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// ^QF: asks for the search text and options, stores them and searches.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::Find(void)
{
    if (mDocument == nullptr)
    {
        return;
    }

    mLastFindandReplace = mDocument->GetPosition();

    sFindRequest request;
    request.text = mSearchText;
    request.replace = mReplaceText;
    request.backward = mSearchBackwards;
    request.ignoreCase = mCaseCmp;
    request.wholeWord = mWholeWord;
    request.wildcard = mWildCard;
    request.dontAsk = (mReplaceAsk == false);
    request.scope = (mWholeFile == true) ? 1 : 0;

    if ((RequestFind(request, false) == false) || (request.text.empty() == true))
    {
        return;
    }

    mSearchText = request.text;
    mSearchBackwards = request.backward;
    mCaseCmp = request.ignoreCase;
    mWholeWord = request.wholeWord;
    mWildCard = request.wildcard;
    mWholeFile = (request.scope == 1);

    mSearchFromCursor = true;
    FindAgain();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the start position to pass to FindNext (forward) or FindPrev
///         (backward)
///
/// @brief
/// A repeated search starts one past the cursor, so it does not find the
/// same match again; FindPrev leaves a match at its start position out. A search started from the Find or Replace prompt
/// (mSearchFromCursor) includes a match at the cursor; with G (mWholeFile)
/// it covers the whole document. Clears mSearchFromCursor.
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorBase::NextSearchStart(void)
{
    bool fromCursor = mSearchFromCursor;
    mSearchFromCursor = false;

    POSITION_T pos = mDocument->GetPosition();
    POSITION_T size = mDocument->GetTextSize();

    if (mSearchBackwards == false)
    {
        if (fromCursor == false)
        {
            return pos + 1;
        }
        return (mWholeFile == true) ? 0 : pos;
    }

    if (fromCursor == false)
    {
        return pos;
    }
    if ((mWholeFile == true) || (pos + 1 > size))
    {
        return size;
    }
    return pos + 1;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return position of the next match for a backward replacement, NOT_SET
///         if there is none
///
/// @brief
/// The first search of a Replace, and one of the whole file, starts at
/// NextSearchStart(). After that the cursor is at the start of the last
/// replacement, and only a match that ends there or before it counts.
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorBase::FindPrevToReplace(void)
{
    if ((mSearchFromCursor == true) || (mWholeFile == true))
    {
        return mDocument->FindPrev(mSearchText, NextSearchStart(), mWildCard, mCaseCmp, mWholeWord);
    }

    std::vector<POSITION_T> offsets;
    POSITION_T length = static_cast<POSITION_T>(mDocument->GraphemeCount(mSearchText, offsets));
    POSITION_T pos = mDocument->GetPosition();
    if (pos < length)
    {
        return NOT_SET;
    }
    return mDocument->FindPrev(mSearchText, pos - length + 1, mWildCard, mCaseCmp, mWholeWord);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  length [in] the found text's length, from the cursor
///
/// @return the text that replaces the found text; in its case when Maintain
///         Case is on (cDocument::MatchCase())
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::ReplacementText(POSITION_T length)
{
    if ((mMaintainCase == false) || (mDocument == nullptr))
    {
        return mReplaceText;
    }
    POSITION_T pos = mDocument->GetPosition();
    return mDocument->MatchCase(mDocument->GetPlainText(pos, pos + length, "\n"), mReplaceText);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// ^QA: asks for the search and replacement text and options, then replaces
/// the next occurrence, or every occurrence in the entire file (G) or the
/// rest of the file (R) as one undo step.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::Replace(void)
{
    if (mDocument == nullptr)
    {
        return;
    }

    mLastFindandReplace = mDocument->GetPosition();

    sFindRequest request;
    request.text = mSearchText;
    request.replace = mReplaceText;
    request.backward = mSearchBackwards;
    request.ignoreCase = mCaseCmp;
    request.wholeWord = mWholeWord;
    request.wildcard = mWildCard;
    request.dontAsk = (mReplaceAsk == false);
    request.maintainCase = mMaintainCase;
    request.scope = 0;

    if ((RequestFind(request, true) == false) || (request.text.empty() == true))
    {
        return;
    }

    mSearchText = request.text;
    mReplaceText = request.replace;
    mSearchBackwards = request.backward;
    mCaseCmp = request.ignoreCase;
    mWholeWord = request.wholeWord;
    mWildCard = request.wildcard;
    mReplaceAsk = (request.dontAsk == false);
    mMaintainCase = request.maintainCase;
    mReplaceScope = request.scope;
    mWholeFile = false;
    mReplaceSize = static_cast<POSITION_T>(mSearchText.length());

    if (mReplaceScope == 0)
    {
        mSearchFromCursor = true;
        ReplaceAgain();
        return;
    }

    if (mReplaceScope == 1)
    {
        if (mSearchBackwards == true)
        {
            mDocument->SetPosition(mDocument->GetTextSize() - 1);
        }
        else
        {
            mDocument->SetPosition(0);
        }
    }

    CloseTypingGroup();
    mDocument->BeginUndoGroup();
    BeginBatchUpdate();
    bool done = false;
    long count = -1;
    mSearchFromCursor = true;
    while (done == false)
    {
        count++;
        done = ReplaceAgain(true);

        // forward, a match can start right behind the replacement
        mSearchFromCursor = (mSearchBackwards == false);
    }
    mSearchFromCursor = false;
    EndBatchUpdate();
    mDocument->EndUndoGroup();

    ShowMessage("Replace", "Replaced " + std::to_string(count) + " items");
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Jump to next font tag (formatting change) in document.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::GotoFontTag(void)
{
    CloseTypingGroup();
    POSITION_T pos = mDocument->GetNextFontTagPosition();
    mDocument->SetPosition(pos);

    ScrollIntoView();
    CalculateCaretPosition();
    Repaint();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text     [in] text to insert at caret position
/// @param  rawBytes [in] insert IsRawTextByte() bytes as raw bytes
///                       (cDocument::InsertRaw) instead of control codes
///
/// @return nothing
///
/// @brief
/// Inserts text at the current caret position.
/// Handles both plain text and text with WordStar control codes.
///
/// @note
/// In WordStar, inserting text does NOT delete or affect blocks.
/// Block operations only happen via explicit block commands.
/// cDocument automatically adjusts block positions/sizes via IncrementAttributes().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::InsertText(const std::string& text, bool rawBytes)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    // Guard: empty text
    if (text.empty())
    {
        return;
    }

    // open a typing group if not already active
    if (!mTypingGroupActive)
    {
        mDocument->BeginUndoGroup() ;
        mTypingGroupActive = true ;
    }

    // In overwrite mode, delete characters before inserting
    if (!mInsertMode)
    {
        // Count graphemes to overwrite via cDocument (BLACK BOX: never parse UTF-8
        // here). Counting code points over-deletes for combining marks (e + U+0301)
        // and ZWJ emoji families, which are multiple code points but one grapheme.
        std::vector<POSITION_T> insertOffsets;
        // Only the text up to the first line break lands on the current line.
        size_t graphemesToInsert = mDocument->GraphemeCount(text.substr(0, text.find_first_of("\r\n")), insertOffsets);

        // Overwrite real graphemes, applying per-type rules to control markers:
        //   - format/tab/variable markers: delete (Delete() cleans up the tables)
        //   - font/color markers: stop and insert in front (preserve the marker)
        //   - footnote/endnote anchors: jump over (preserve)
        //   - line end / document end: stop
        POSITION_T pos = mDocument->GetPosition();
        size_t remaining = graphemesToInsert;
        while (remaining > 0)
        {
            std::string ch = mDocument->GetCharNoAdvance(pos);
            if (ch.empty() || ch[0] == HARD_RETURN || ch[0] == STYLE_EOF)
            {
                break;  // line end or document end
            }
            if (ch[0] == MARKER_CHAR)
            {
                eModifiers code = mDocument->GetControlChar(pos);
                if (code == STYLE_FONT1 || code == STYLE_INTERNAL_COLOR)
                {
                    break;  // insert in front of a font/color change
                }
                if (code == STYLE_FOOTNOTE || code == STYLE_ENDNOTE)
                {
                    pos++;  // jump over a note anchor
                    continue;
                }
                // format/tab/variable: overwrite consumes the marker
                mDocument->Delete(pos, 1);
                remaining--;
                continue;
            }
            mDocument->Delete(pos, 1);  // normal visible grapheme
            remaining--;
        }

        // Insertion happens at pos: after any jumped-over markers, or in front of
        // a font/color marker we stopped on.
        mDocument->SetPosition(pos);
    }

    // Get position before insert
    POSITION_T posBeforeInsert = mDocument->GetPosition();
    UNUSED_ARGUMENT(posBeforeInsert);  // Reserved for future undo/redo tracking

    // Insert text at current caret position (BLACK BOX: document handles grapheme counting)
    if (rawBytes)
    {
        mDocument->InsertRaw(text);
    }
    else
    {
        mDocument->Insert(text);
    }

    // Check if just-typed character completes a &X& variable pattern
    CheckAndReplaceVariable();

    // Close typing group on space (word boundary for Western languages)
    // AFTER insert so space is in the group
    if (text == " ")
    {
        CloseTypingGroup() ;
    }

    // Close typing group on CJK punctuation (sentence/clause boundary for CJK languages)
    // This handles direct keyboard input without IME (hiragana-only, Thai, etc.)
    // IME-based input (Japanese kanji, Chinese) is handled separately in inputMethodEvent()
    if (IsCJKPunctuation(text))
    {
        CloseTypingGroup() ;
    }

    // Get position after insert to calculate grapheme count
    POSITION_T posAfterInsert = mDocument->GetPosition();

    // Document auto-advances position, but we need to ensure we're at the right place
    // The Insert method should have moved position forward by the grapheme count
    // Just verify we're at the expected position
    (void)posAfterInsert;  // Position is already correct after insert

    // Note: Document's Insert() automatically advances position by grapheme count
    // So we don't need to manually calculate or set position

    // Reset sticky X (horizontal caret movement)
    mCaretStickyX = -1;

    // Visual updates removed - caller responsible for CalculateCaretPosition() + ScrollIntoView()
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] plain text from the system clipboard
///
/// @return nothing
///
/// @brief
/// InsertText() for a plain-text paste: into a text document, control
/// bytes are inserted as raw bytes (cDocument::InsertRaw).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::InsertPastedText(const std::string& text)
{
    if (!mDocument)
    {
        return;
    }

    InsertText(text, mDocument->IsTextFile());
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  pos [in] position to start deletion
/// @param  length [in] number of graphemes to delete
///
/// @return nothing
///
/// @brief
/// Deletes a range of text from the document.
/// Adjusts caret position if it was in or after the deleted range.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::Delete(POSITION_T pos, POSITION_T length)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Guard: nothing to delete
    if (length == 0)
    {
        return;
    }

    // Guard: position is valid. The last grapheme is the permanent EOF
    // marker, which is never deleted.
    POSITION_T eofPosition = mDocument->GetTextSize() - 1;
    if (pos >= eofPosition)
    {
        return;  // Nothing to delete
    }

    // Clamp length so the range ends before the EOF marker
    length = std::min(length, eofPosition - pos);
    if (length <= 0)
    {
        return;
    }

    // Save current position BEFORE delete (document's Delete may change it)
    POSITION_T currentPos = mDocument->GetPosition();

    // Delete from document (BLACK BOX: document handles deletion)
    mDocument->Delete(pos, length);

    // Adjust caret based on where it was BEFORE delete. Set the caret
    // explicitly in every case rather than relying on the position
    // cDocument::Delete leaves behind.
    if (currentPos <= pos)
    {
        // Caret was at or before deleted range - keep original position
        mDocument->SetPosition(currentPos);
    }
    else if (currentPos < pos + length)
    {
        // Caret was inside deleted range - move to start
        mDocument->SetPosition(pos);
    }
    else
    {
        // Caret was after deleted range - shift left by deleted length
        mDocument->SetPosition(currentPos - length);
    }

    // Reset sticky X (horizontal caret movement)
    mCaretStickyX = -1;

    // Visual updates removed - caller responsible for CalculateCaretPosition() + ScrollIntoView()
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Deletes character before caret position (Backspace behavior).
/// Does nothing if caret is at start of document.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::DeleteChar(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    // Get current position
    POSITION_T currentPos = mDocument->GetPosition();

    // Guard: at start of document
    if (currentPos == 0)
    {
        return;  // Nothing to delete
    }

    // Delete previous character (deletes 1 grapheme before caret)
    Delete(currentPos - 1, 1);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Flip between insert and overwrite caret modes and refresh the caret
/// position so the visible caret width reflects the new mode.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ToggleInsertOverwrite(void)
{
    mInsertMode = !mInsertMode;
    CalculateCaretPosition();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Deletes from caret to end of current word (Ctrl+T in WordStar).
/// Handles word boundaries using document's word navigation.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::DeleteWordRight(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    POSITION_T startPos = mDocument->GetPosition();

    // Find end of current word
    POSITION_T endPos = FindWordEnd(startPos);

    // Calculate length to delete
    POSITION_T length = endPos - startPos;

    // Delete from start to end
    if (length > 0)
    {
        Delete(startPos, length);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Delete from caret position backward to start of previous word
/// (Ctrl+Backspace behavior). Mirrors DeleteWordRight but deletes
/// backward using GetPrevWordPosition.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::DeleteWordLeft(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    POSITION_T currentPos = mDocument->GetPosition();
    if (currentPos == 0)
    {
        return;  // Already at start
    }

    // Find start of previous word
    POSITION_T wordStart = mDocument->GetPrevWordPosition(currentPos);

    // Calculate length to delete
    POSITION_T length = currentPos - wordStart;

    // Delete from word start to current position
    if (length > 0)
    {
        Delete(wordStart, length);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Inserts line break at caret position (Enter key behavior).
/// Creates new paragraph.
///
/// @note
/// In WordStar, line breaks do NOT delete or affect blocks.
/// cDocument automatically adjusts block positions/sizes via IncrementAttributes().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::LineBreak(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Insert paragraph break at current position (BLACK BOX: document handles paragraph creation)
    // HARD_RETURN (character 13) creates a new paragraph
    mDocument->Insert(HARD_RETURN);

    // Note: Insert() automatically advances position by 1 (the HARD_RETURN character)
    // So caret is now at start of new paragraph

    // Reset sticky X for vertical movement
    mCaretStickyX = -1;

    // Visual updates removed - caller responsible for CalculateCaretPosition() + ScrollIntoView()
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Handles Backspace key. Deletes character before caret.
///
/// @note
/// In WordStar, backspace does NOT delete blocks.
/// cDocument automatically adjusts block positions/sizes via DecrementAttributes().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::Backspace(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    // Delete character before caret
    DeleteChar();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Handles Delete key. Deletes character at caret position (forward delete).
///
/// @note
/// In WordStar, delete key does NOT delete blocks.
/// cDocument automatically adjusts block positions/sizes via DecrementAttributes().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::DeleteKey(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Delete character at caret (without moving caret)
    POSITION_T deletePos = mDocument->GetPosition();
    POSITION_T textSize = mDocument->GetTextSize();

    // Guard: at end of document
    if (deletePos >= textSize)
    {
        return;  // Nothing to delete
    }

    // Delete character at caret
    mDocument->Delete(deletePos, 1);

    // Visual updates removed - caller responsible for CalculateCaretPosition() + ScrollIntoView()
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Handles Tab key. Inserts a TAB_TAB marker into the document.
/// Uses InsertTab() to create proper metadata (pairs + tab table entries).
///
/// @note
/// Must use InsertTab() rather than InsertText("\t") because
/// SetControlChar() explicitly skips STYLE_TAB -- it expects tabs
/// to be inserted via InsertTab() which creates the required
/// TYPE_TAB pairs entry and sWSTab tab table entry.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::Tab(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    // Create a standard left-aligned tab
    sWSTab tab;
    tab.type = TAB_TAB;
    tab.tabsize = 0;
    tab.abstabsize = 0;
    tab.size = 0;

    // InsertTab() creates MARKER_CHAR in buffer + pairs/tab table entries
    mDocument->InsertTab(tab);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] WordStar string to insert (may contain control codes)
///
/// @return nothing
///
/// @brief
/// Inserts a WordStar-formatted string at the caret position.
/// Used by ^J commands (date, time, filename, etc.)
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::InsertWordStarString(const std::string& text)
{
    // Use base class InsertText which handles all the heavy lifting
    // Visual update driven by listener (InsertText calls NotifyChanged calls OnDocumentChanged)
    InsertText(text);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Insert center tab at current caret position. Center tabs cause the line
/// to be center-aligned from the tab marker onward.
///
/////////////////////////////////////////////////////////////////////////////

void cEditorBase::InsertCenterTab(void)
{
    // Insert TAB_CENTER at the caret position (InsertTab advances position)
    // Visual update driven by listener (InsertTab calls NotifyChanged calls OnDocumentChanged)
    sWSTab tab;
    tab.type = TAB_CENTER;
    mDocument->InsertTab(tab);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Insert right tab at current caret position. Right tabs cause the line
/// to be right-aligned from the tab marker onward.
///
/////////////////////////////////////////////////////////////////////////////

void cEditorBase::InsertRightTab(void)
{
    // Insert TAB_RIGHT at the caret position (InsertTab advances position)
    // Visual update driven by listener (InsertTab calls NotifyChanged calls OnDocumentChanged)
    sWSTab tab;
    tab.type = TAB_RIGHT;
    mDocument->InsertTab(tab);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Insert an optional/soft hyphen (real WordStar 7 ^OE) at the caret
/// position. Stored as a literal U+00AD (SOFT_HYPHEN), the same way RTF's
/// \~ non-breaking space is stored as a literal U+00A0 -- invisible in
/// normal flow, and only rendered as a hyphen if a line actually breaks
/// there (see WordWrapSegmentsIntoLines()).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::InsertSoftHyphen(void)
{
    mDocument->Insert(SOFT_HYPHEN);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Delete the entire layout/screen line containing the caret.
/// Uses layout line APIs to determine line boundaries.
/// If not at EOF, the line break character is included in the deletion.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::DeleteLine(void)
{
    POSITION_T pos = mDocument->GetPosition();
    LINE_T line = mLayout->GetLineFromPosition(pos);

    // Get absolute document positions for line boundaries
    POSITION_T start = mLayout->GetLineStartDocumentPosition(line);
    POSITION_T relativeStart = mLayout->GetLineStartPosition(line);
    POSITION_T relativeEnd = mLayout->GetLineEndPosition(line);
    POSITION_T end = start + (relativeEnd - relativeStart);

    // Move cursor to start of line
    mDocument->SetPosition(start);

    POSITION_T size = mDocument->GetTextSize();

    // Include the line break in deletion, but don't delete ^Z
    if (end != size - 1)
    {
        end++;
    }

    // Delete the line
    // Visual update driven by listener (Delete calls NotifyChanged calls OnDocumentChanged)
    if (end > start)
    {
        Delete(start, end - start);

        // Update caret from document (Delete() adjusted it)
        mCaretDocumentPosition = mDocument->GetPosition();
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Delete from start of layout/screen line to caret position.
/// Uses layout line APIs to determine line start.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::DeleteLineLeft(void)
{
    POSITION_T pos = mDocument->GetPosition();

    // Guard: at start of document
    if (pos == 0)
    {
        return;
    }

    LINE_T line = mLayout->GetLineFromPosition(pos);
    POSITION_T start = mLayout->GetLineStartDocumentPosition(line);

    // Delete from line start to current position
    // Visual update driven by listener (Delete calls NotifyChanged calls OnDocumentChanged)
    if (pos > start)
    {
        Delete(start, pos - start);

        // Update caret from document (Delete() adjusted it)
        mCaretDocumentPosition = mDocument->GetPosition();
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Delete from caret position to end of layout/screen line.
/// Uses layout line APIs to determine line end.
/// If not at EOF, the line break character is included in the deletion.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::DeleteLineRight(void)
{
    POSITION_T pos = mDocument->GetPosition();
    POSITION_T size = mDocument->GetTextSize();

    // Guard: at or past end of document
    if (pos >= size)
    {
        return;
    }

    LINE_T line = mLayout->GetLineFromPosition(pos);

    // Compute absolute end position from layout line
    POSITION_T start = mLayout->GetLineStartDocumentPosition(line);
    POSITION_T relativeStart = mLayout->GetLineStartPosition(line);
    POSITION_T relativeEnd = mLayout->GetLineEndPosition(line);
    POSITION_T end = start + (relativeEnd - relativeStart);

    // Include the line break in deletion, but don't delete ^Z
    if (end != size - 1)
    {
        end++;
    }

    // Delete from current position to end of line
    // Visual update driven by listener (Delete calls NotifyChanged calls OnDocumentChanged)
    if (end > pos)
    {
        Delete(pos, end - pos);

        // Update caret from document (Delete() adjusted it)
        mCaretDocumentPosition = mDocument->GetPosition();
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Close the current typing group. If a typing group is active, ends the
/// document-level undo group so the accumulated typed characters become
/// one undo step. Called on word boundaries (space), cursor movement,
/// delete operations, formatting changes, and block operations.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::CloseTypingGroup(void)
{
    if (mTypingGroupActive && mDocument)
    {
        mDocument->EndUndoGroup() ;
        mTypingGroupActive = false ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Restores the previous block selection. Swaps current and saved blocks.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetPreviousBlock(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    // *** COPIED FROM OLD SYSTEM - editorbase.cpp::SetPreviousBlock() ***
    // API CHANGE: Old used mDocument.SetPreviousBlock() (member)
    // New uses mDocument->SetPreviousBlock() (pointer)
    mDocument->SetPreviousBlock();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Copy block to caret position (Ctrl+KC in WordStar).
/// Block remains set after copy.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::CopyBlock(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    if (RefuseHiddenBlock() == true)
    {
        return ;
    }
    cHiddenBlockShown shown(mDocument) ;

    if (IsColumnBlock())
    {
        ColumnCopyOrMove(false) ;
        return ;
    }

    CloseTypingGroup() ;

    // wrap in undo group so the copy undoes as one step
    mDocument->BeginUndoGroup() ;
    mDocument->CopyBlock() ;
    mDocument->EndUndoGroup() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Move block to caret position (Ctrl+KV in WordStar).
/// The moved text stays marked.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveBlock(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    if (RefuseHiddenBlock() == true)
    {
        return ;
    }
    cHiddenBlockShown shown(mDocument) ;

    if (IsColumnBlock())
    {
        ColumnCopyOrMove(true) ;
        return ;
    }

    CloseTypingGroup() ;

    // wrap in undo group so the move undoes as one step
    mDocument->BeginUndoGroup() ;
    mDocument->MoveBlock() ;
    mDocument->EndUndoGroup() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Delete marked block (Ctrl+KY in WordStar).
/// Block is unset after deletion.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::DeleteBlock(void)
{
    // Guard: need document
    if (!mDocument)
    {
        return;
    }

    if (RefuseHiddenBlock() == true)
    {
        return ;
    }
    cHiddenBlockShown shown(mDocument) ;

    if (IsColumnBlock())
    {
        ColumnDelete() ;
        return ;
    }

    CloseTypingGroup() ;

    // wrap in undo group so the delete undoes as one step
    mDocument->BeginUndoGroup() ;
    mDocument->DeleteBlock() ;
    mDocument->EndUndoGroup() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Marks the beginning of a block selection at the current document
/// position. Wraps the operation in a batch update.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetBeginBlock(void)
{
    if (mDocument)
    {
        BeginBatchUpdate() ;
        mDocument->SetBeginBlock() ;
        EndBatchUpdate() ;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Marks the end of a block selection at the current document position.
/// Wraps the operation in a batch update.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetEndBlock(void)
{
    if (mDocument)
    {
        BeginBatchUpdate() ;
        mDocument->SetEndBlock() ;
        EndBatchUpdate() ;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Clears the current block selection.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::UnSetBlock(void)
{
    if (mDocument)
    {
        mDocument->UnsetBlock();
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return true if the block is hidden (the command must do nothing)
///
/// @brief
/// Shows "Hidden block. Press ^KH and try again." when the block is hidden
/// with ^KH. At help level 0 block commands work on a hidden block
/// (cHiddenBlockShown), as in WordStar 7.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::RefuseHiddenBlock(void)
{
    if (!mDocument || (mDocument->mBlockHidden == false) || (mHelpLevel == 0))
    {
        return false ;
    }

    ShowMessage("Hidden block", "Hidden block. Press ^KH and try again.") ;
    return true ;
}


cHiddenBlockShown::cHiddenBlockShown(cDocument* document)
    : mDocument(nullptr)
{
    if ((document != nullptr) && (document->mBlockHidden == true))
    {
        document->ToggleHideBlock() ;
        mDocument = document ;
    }
}


cHiddenBlockShown::~cHiddenBlockShown(void)
{
    if ((mDocument != nullptr) && (mDocument->mBlockSet == true))
    {
        mDocument->ToggleHideBlock() ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Toggle block visibility (hide/show block without clearing it).
/// If block is visible (mBlockSet = true), hide it.
/// If block is hidden (mBlockSet = false) but positions are set, show it.
/// [REFACTORED from editorctrl.cpp::ToggleHideBlock()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ToggleHideBlock(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::ToggleHideBlock() ***

    if (!mDocument)
    {
        return;
    }

    // Hides a highlighted block (and its markers) or shows a hidden one
    mDocument->ToggleHideBlock();

    // Repaint to update block highlighting
    Repaint();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Convert all characters in block to uppercase.
/// Uses Unicode-aware case conversion to handle international characters.
/// Block remains selected after conversion.
/// [REFACTORED from editorctrl.cpp::UpperCaseBlock()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::UpperCaseBlock(void)
{
    ConvertBlockCase(&cDocument::UpperCase) ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Convert all characters in block to lowercase.
/// Uses Unicode-aware case conversion to handle international characters.
/// Block remains selected after conversion.
/// [REFACTORED from editorctrl.cpp::LowerCaseBlock()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::LowerCaseBlock(void)
{
    ConvertBlockCase(&cDocument::LowerCase) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Convert all characters in block to real WordStar 7 Sentence Case (see
/// cDocument::SentenceCase). Block remains selected after conversion.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SentenceCaseBlock(void)
{
    ConvertBlockCase(&cDocument::SentenceCase) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  convert [in] - cDocument case function applied to the block text
///
/// @return nothing
///
/// @brief
/// Applies a case conversion to the marked block in place. The block's
/// plain text (tabs and raw bytes as their characters, other markers
/// left out) is converted as a whole, so sentence boundaries see the
/// full text. Only the characters whose text changes are replaced;
/// markers, tabs, raw bytes and hard returns stay where they are. The
/// block stays marked, its end moved by any change in length. One undo
/// group; its undo and redo unmark the block.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ConvertBlockCase(std::string (cDocument::*convert)(const std::string &))
{
    if (RefuseHiddenBlock() == true)
    {
        return ;
    }
    cHiddenBlockShown shown(mDocument) ;

    if (!mDocument || mDocument->mBlockSet == false)
    {
        return ;
    }

    CloseTypingGroup() ;
    mDocument->BeginUndoGroup() ;

    POSITION_T start = 0 ;
    POSITION_T end = 0 ;
    mDocument->GetBlock(start, end) ;

    // plain characters of the block, their positions, and whether each
    // may be replaced
    std::vector<std::string> graphemes ;
    std::vector<POSITION_T> positions ;
    std::vector<bool> replaceable ;
    std::string plain ;
    for (POSITION_T pos = start ; pos < end ; pos++)
    {
        std::string grapheme = mDocument->GetCharNoAdvance(pos) ;
        if (grapheme.empty())
        {
            continue ;
        }

        bool text = true ;
        if (grapheme.size() == 1 && static_cast<unsigned char>(grapheme[0]) == MARKER_CHAR)
        {
            eModifiers control = mDocument->GetControlChar(pos) ;
            if (control == STYLE_TAB)
            {
                grapheme = "\t" ;
            }
            else if (control == STYLE_RAW_BYTE)
            {
                grapheme = std::string(1, static_cast<char>(mDocument->GetRawByte(pos))) ;
            }
            else
            {
                continue ;
            }
            text = false ;
        }
        else if (grapheme.size() == 1 && grapheme[0] == HARD_RETURN)
        {
            text = false ;
        }

        graphemes.push_back(grapheme) ;
        positions.push_back(pos) ;
        replaceable.push_back(text) ;
        plain += grapheme ;
    }

    // converted text per character: from the whole converted text when it
    // splits into the same number of characters, or else has the same
    // number of code points, or else when each character's text, lower,
    // upper or title case matches it in order; otherwise character by
    // character
    std::vector<std::string> converted ;
    std::string whole = (mDocument->*convert)(plain) ;
    std::vector<POSITION_T> plainOffsets ;
    std::vector<POSITION_T> wholeOffsets ;
    std::u32string plain32 ;
    std::u32string whole32 ;
    mDocument->GetCodePoints(plain, plain32) ;
    mDocument->GetCodePoints(whole, whole32) ;
    if (mDocument->GraphemeCount(plain, plainOffsets) == graphemes.size()
        && mDocument->GraphemeCount(whole, wholeOffsets) == graphemes.size())
    {
        for (size_t i = 0 ; i < graphemes.size() ; i++)
        {
            size_t from = static_cast<size_t>(wholeOffsets[i]) ;
            size_t to = (i + 1 < wholeOffsets.size()) ? static_cast<size_t>(wholeOffsets[i + 1]) : whole.size() ;
            converted.push_back(whole.substr(from, to - from)) ;
        }
    }
    else if (plain32.size() == whole32.size())
    {
        size_t at = 0 ;
        for (const std::string &grapheme : graphemes)
        {
            std::u32string grapheme32 ;
            mDocument->GetCodePoints(grapheme, grapheme32) ;
            converted.push_back(mDocument->NormalizeToUTF8(whole32.substr(at, grapheme32.size()))) ;
            at += grapheme32.size() ;
        }
    }
    else
    {
        size_t at = 0 ;
        for (size_t i = 0 ; i < graphemes.size() ; i++)
        {
            std::vector<std::string> forms = { graphemes[i] } ;
            if (replaceable[i])
            {
                forms.push_back(mDocument->LowerCase(graphemes[i])) ;
                forms.push_back(mDocument->UpperCase(graphemes[i])) ;
                forms.push_back(mDocument->TitleCase(graphemes[i])) ;
            }

            bool found = false ;
            for (const std::string &form : forms)
            {
                if (!form.empty() && whole.compare(at, form.size(), form) == 0)
                {
                    converted.push_back(form) ;
                    at += form.size() ;
                    found = true ;
                    break ;
                }
            }
            if (!found)
            {
                break ;
            }
        }

        if (converted.size() != graphemes.size() || at != whole.size())
        {
            converted.clear() ;
        }
    }

    if (converted.empty() && !graphemes.empty())
    {
        for (const std::string &grapheme : graphemes)
        {
            converted.push_back((mDocument->*convert)(grapheme)) ;
        }
    }

    BeginBatchUpdate() ;

    // replace runs of adjacent changed characters, last run first so the
    // positions of earlier runs stay valid; a paragraph style starts a run
    POSITION_T delta = 0 ;
    size_t index = graphemes.size() ;
    while (index > 0)
    {
        size_t last = index - 1 ;
        if (!replaceable[last] || converted[last] == graphemes[last])
        {
            index-- ;
            continue ;
        }

        size_t first = last ;
        while (first > 0 && replaceable[first - 1] && converted[first - 1] != graphemes[first - 1]
               && positions[first - 1] + 1 == positions[first]
               && mDocument->GetStyleTags(positions[first]).empty())
        {
            first-- ;
        }

        std::string text ;
        for (size_t i = first ; i <= last ; i++)
        {
            text += converted[i] ;
        }

        POSITION_T runStart = positions[first] ;
        POSITION_T runLength = static_cast<POSITION_T>(last - first + 1) ;

        // insert before the old characters, then delete them
        mDocument->SetPosition(runStart) ;
        mDocument->Insert(text) ;
        POSITION_T inserted = mDocument->GetPosition() - runStart ;
        mDocument->Delete(runStart + inserted, runLength) ;

        delta += inserted - runLength ;
        index = first ;
    }

    mDocument->mStartBlock = start ;
    mDocument->mEndBlock = end + delta ;
    mDocument->mBlockSet = true ;
    mDocument->SetPosition(end + delta) ;
    mDocument->UnmarkBlockOnUndo() ;

    EndBatchUpdate() ;

    mDocument->EndUndoGroup() ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Begin a batch update. Suppresses visual updates from
/// OnDocumentChanged until EndBatchUpdate is called. Use for
/// multi-mutation operations (Replace, MoveBlock, case transforms).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::BeginBatchUpdate(void)
{
    mBatchUpdateCount++ ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// End a batch update. When the count drops to zero, marks that a
/// mutation occurred. Visual update is deferred to keyPressEvent's
/// post-layout block which has current layout data.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::EndBatchUpdate(void)
{
    mBatchUpdateCount-- ;
    if (mBatchUpdateCount == 0)
    {
        mListenerHandledUpdate = true ;

        // Update sibling editor (reveal codes) -- it has no keyPressEvent running
        if (mSiblingEditor != nullptr)
        {
            mSiblingEditor->PerformPostCommandUpdate() ;
            mSiblingEditor->TriggerIdleLayout() ;
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  int offset [in] - Position slot (0-9) to save current caret position
///
/// @return nothing
///
/// @brief
/// Save current caret position to one of 10 position markers (0-9).
/// Position markers allow quick navigation back to saved locations.
/// If called twice on same slot, toggles the marker off.
/// [REFACTORED from editorctrl.cpp::SavePosition()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SavePosition(int offset)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::SavePosition() ***

    if (!mDocument)
    {
        return;
    }

    // SetSavePosition handles the toggle logic
    mDocument->SetSavePosition(offset);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int offset [in] - Position slot (0-9) to jump to
///
/// @return nothing
///
/// @brief
/// Jump to a previously saved position marker (0-9).
/// If position slot is not set (NOT_SET), does nothing.
/// Scrolls the caret into view after jumping.
/// [REFACTORED from editorctrl.cpp::GotoSavePosition()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::GotoSavePosition(int offset)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::GotoSavePosition() ***

    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup() ;

    if (mDocument->mSavePosition[offset] != NOT_SET)
    {
        // Skip hidden content (dot commands/comments in SHOW_NONE mode)
        mCaretDocumentPosition = SkipOverHiddenContent(mDocument->mSavePosition[offset], +1);
        mDocument->SetPosition(mCaretDocumentPosition);

        CalculateCaretPosition();
        ScrollIntoView();
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  ascending [in] - true for A-Z order, false for Z-A
///
/// @return nothing
///
/// @brief
/// Real WordStar 7 ^KZ,A/^KZ,D: sorts the marked block's paragraphs as
/// whole lines, keyed by their full text. With a column block the whole
/// lines are keyed by their part in the rectangle (ColumnSort). Block
/// remains selected after sorting.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SortBlock(bool ascending)
{
    if (RefuseHiddenBlock() == true)
    {
        return ;
    }
    cHiddenBlockShown shown(mDocument) ;

    if (!mDocument || mDocument->mBlockSet == false)
    {
        return ;
    }

    if (IsColumnBlock())
    {
        ColumnSort(ascending) ;
        return ;
    }

    CloseTypingGroup() ;
    mDocument->BeginUndoGroup() ;

    POSITION_T start = 0, end = 0 ;
    mDocument->GetBlock(start, end) ;

    // the block's lines: start and length of each, without its hard return.
    // A partial first or last line is a line of its own; a block ending
    // after a hard return has no line after it.
    std::vector<POSITION_T> lineStarts ;
    std::vector<POSITION_T> lineLengths ;
    POSITION_T lineStart = start ;
    for (POSITION_T pos = start ; pos < end ; pos++)
    {
        std::string grapheme = mDocument->GetCharNoAdvance(pos) ;
        if (grapheme.size() == 1 && grapheme[0] == HARD_RETURN)
        {
            lineStarts.push_back(lineStart) ;
            lineLengths.push_back(pos - lineStart) ;
            lineStart = pos + 1 ;
        }
    }
    if (lineStart < end || lineStarts.empty())
    {
        lineStarts.push_back(lineStart) ;
        lineLengths.push_back(end - lineStart) ;
    }

    // lines are compared by their plain text
    std::vector<std::string> keys ;
    std::vector<std::vector<sUndoCharInfo>> lines ;
    for (size_t i = 0 ; i < lineStarts.size() ; i++)
    {
        keys.push_back(mDocument->GetPlainText(lineStarts[i], lineStarts[i] + lineLengths[i], "")) ;
        lines.push_back(mDocument->CaptureCharacters(lineStarts[i], lineLengths[i], true)) ;
    }

    std::vector<size_t> order(lineStarts.size()) ;
    for (size_t i = 0 ; i < order.size() ; i++)
    {
        order[i] = i ;
    }
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b)
    {
        return ascending ? keys[a] < keys[b] : keys[a] > keys[b] ;
    }) ;

    BeginBatchUpdate() ;

    // replace the text of each line that moves, last line first so the
    // positions of earlier lines stay valid; hard returns are not touched
    for (size_t i = order.size() ; i > 0 ; i--)
    {
        size_t slot = i - 1 ;
        if (order[slot] == slot)
        {
            continue ;
        }

        if (lineLengths[slot] > 0)
        {
            mDocument->Delete(lineStarts[slot], lineLengths[slot], DELETED_STYLES_DROP) ;
        }
        mDocument->ReinsertCharacters(lineStarts[slot], lines[order[slot]]) ;
    }

    mDocument->mStartBlock = start ;
    mDocument->mEndBlock = end ;
    mDocument->mBlockSet = true ;
    mDocument->SetPosition(end) ;
    mDocument->UnmarkBlockOnUndo() ;

    EndBatchUpdate() ;
    mDocument->EndUndoGroup() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Toggle full justification for the current paragraph by inserting a
/// .oj on or .oj off dot command on a new line before the paragraph.
/// Preserves caret position (stays at same place in text).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ToggleJustification(void)
{
    if (!mDocument || !mLayout)
    {
        return;
    }

    // Get current paragraph and caret position
    POSITION_T savedPos = mDocument->GetPosition();
    PARAGRAPH_T para = mDocument->GetParagraphFromPosition(savedPos);

    // Determine current justification state from previous paragraph's endState
    // For paragraph 0: default is left-aligned (justify=false)
    bool isJustified = false;
    if (para > 0)
    {
        const sParagraphLayout* prevPara = mLayout->GetParagraphLayout(para - 1);
        if (prevPara)
        {
            isJustified = prevPara->endState.justify;
        }
    }

    // Build the dot command string
    std::string dotCmd = isJustified ? ".oj off\r" : ".oj on\r";

    // Move to start of current paragraph
    POSITION_T paraStart, paraEnd;
    mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd);
    mDocument->SetPosition(paraStart);

    // Insert dot command (the \r creates a new paragraph)
    mDocument->Insert(dotCmd);

    // Restore caret position (shifted by inserted graphemes)
    // All ASCII, so byte count = grapheme count
    POSITION_T offset = static_cast<POSITION_T>(dotCmd.size());
    mDocument->SetPosition(savedPos + offset);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Toggle word wrap (real WordStar 7's ^OW) by inserting a .aw on or
/// .aw off dot command on a new line before the current paragraph.
/// Preserves caret position (stays at same place in text).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ToggleWordWrap(void)
{
    if (!mDocument || !mLayout)
    {
        return;
    }

    // Get current paragraph and caret position
    POSITION_T savedPos = mDocument->GetPosition();
    PARAGRAPH_T para = mDocument->GetParagraphFromPosition(savedPos);

    // Determine current word wrap state from previous paragraph's endState
    // For paragraph 0: default is on (wordWrap=true)
    bool isWrapped = true;
    if (para > 0)
    {
        const sParagraphLayout* prevPara = mLayout->GetParagraphLayout(para - 1);
        if (prevPara)
        {
            isWrapped = prevPara->endState.wordWrap;
        }
    }

    // Build the dot command string
    std::string dotCmd = isWrapped ? ".aw off\r" : ".aw on\r";

    // Move to start of current paragraph
    POSITION_T paraStart, paraEnd;
    mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd);
    mDocument->SetPosition(paraStart);

    // Insert dot command (the \r creates a new paragraph)
    mDocument->Insert(dotCmd);

    // Restore caret position (shifted by inserted graphemes)
    // All ASCII, so byte count = grapheme count
    POSITION_T offset = static_cast<POSITION_T>(dotCmd.size());
    mDocument->SetPosition(savedPos + offset);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Toggle auto-hyphenation (real WordStar 7's ^OH) by inserting a .hy on or
/// .hy off dot command on a new line before the current paragraph.
/// Preserves caret position (stays at same place in text). Mirrors
/// ToggleWordWrap() exactly, except hyphenation defaults to on (real WS7's
/// own default).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ToggleHyphenation(void)
{
    if (!mDocument || !mLayout)
    {
        return;
    }

    // Get current paragraph and caret position
    POSITION_T savedPos = mDocument->GetPosition();
    PARAGRAPH_T para = mDocument->GetParagraphFromPosition(savedPos);

    // Determine current hyphenation state from previous paragraph's endState
    // For paragraph 0: default is on (hyphenation=true)
    bool isHyphenated = true;
    if (para > 0)
    {
        const sParagraphLayout* prevPara = mLayout->GetParagraphLayout(para - 1);
        if (prevPara)
        {
            isHyphenated = prevPara->endState.hyphenation;
        }
    }

    // Build the dot command string
    std::string dotCmd = isHyphenated ? ".hy off\r" : ".hy on\r";

    // Move to start of current paragraph
    POSITION_T paraStart, paraEnd;
    mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd);
    mDocument->SetPosition(paraStart);

    // Insert dot command (the \r creates a new paragraph)
    mDocument->Insert(dotCmd);

    // Restore caret position (shifted by inserted graphemes)
    // All ASCII, so byte count = grapheme count
    POSITION_T offset = static_cast<POSITION_T>(dotCmd.size());
    mDocument->SetPosition(savedPos + offset);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  align [in] requested alignment (JUST_LEFT, JUST_CENTER, JUST_RIGHT, JUST_JUST)
///
/// @return nothing
///
/// @brief
/// Set paragraph alignment by inserting a .oj dot command on a new line
/// above the current paragraph. Does nothing if already in the requested
/// alignment. Preserves caret position (stays at same place in text).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetAlignment(eJustification align)
{
    if (!mDocument || !mLayout)
    {
        return ;
    }

    // Get current paragraph and caret position
    POSITION_T savedPos = mDocument->GetPosition() ;
    PARAGRAPH_T para = mDocument->GetParagraphFromPosition(savedPos) ;

    // Determine current alignment from previous paragraph's endState
    // For paragraph 0: default is left-aligned
    eJustification currentJust = JUST_LEFT ;
    if (para > 0)
    {
        const sParagraphLayout* prevPara = mLayout->GetParagraphLayout(para - 1) ;
        if (prevPara)
        {
            if (prevPara->endState.justify)
            {
                currentJust = JUST_JUST ;
            }
            else if (prevPara->endState.center)
            {
                currentJust = JUST_CENTER ;
            }
            else if (prevPara->endState.right)
            {
                currentJust = JUST_RIGHT ;
            }
            else
            {
                currentJust = JUST_LEFT ;
            }
        }
    }

    // Already in requested alignment, nothing to do
    if (currentJust == align)
    {
        return ;
    }

    // Build the dot command string
    std::string dotCmd ;
    switch (align)
    {
        case JUST_LEFT:
        {
            dotCmd = ".oj off\r" ;
            break ;
        }
        case JUST_CENTER:
        {
            dotCmd = ".oj c\r" ;
            break ;
        }
        case JUST_RIGHT:
        {
            dotCmd = ".oj r\r" ;
            break ;
        }
        case JUST_JUST:
        {
            dotCmd = ".oj on\r" ;
            break ;
        }
    }

    // Move to start of current paragraph
    POSITION_T paraStart, paraEnd ;
    mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd) ;
    mDocument->SetPosition(paraStart) ;

    // Insert dot command (the \r creates a new paragraph)
    mDocument->Insert(dotCmd) ;

    // Restore caret position (shifted by inserted graphemes)
    // All ASCII, so byte count = grapheme count
    POSITION_T offset = static_cast<POSITION_T>(dotCmd.size()) ;
    mDocument->SetPosition(savedPos + offset) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  para [in] paragraph number to check
///
/// @return true if the paragraph is a .oj dot command
///
/// @brief
/// Check if a paragraph is a .oj (justify) dot command by examining
/// its raw text. Case-insensitive check for ".oj" prefix.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsOjDotCommand(PARAGRAPH_T para)
{
    if (para < 0 || para >= mDocument->GetNumberofParagraphs())
    {
        return false ;
    }

    std::string text = mDocument->GetParagraphText(para) ;
    if (text.length() < 3)
    {
        return false ;
    }

    // Case-insensitive check for ".oj" prefix
    if (text[0] == '.' &&
        (text[1] == 'o' || text[1] == 'O') &&
        (text[2] == 'j' || text[2] == 'J'))
    {
        return true ;
    }

    return false ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  para [in] paragraph number to check
///
/// @return true if the paragraph is a .lm (left margin) dot command
///
/// @brief
/// Case-insensitive check for a ".lm" prefix, same pattern as
/// IsOjDotCommand(). Used by TemporaryIndent() to detect an existing
/// bracket left by a previous ^OG press on the same paragraph.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsLmDotCommand(PARAGRAPH_T para)
{
    if (para < 0 || para >= mDocument->GetNumberofParagraphs())
    {
        return false ;
    }

    std::string text = mDocument->GetParagraphText(para) ;
    if (text.length() < 3)
    {
        return false ;
    }

    if (text[0] == '.' &&
        (text[1] == 'l' || text[1] == 'L') &&
        (text[2] == 'm' || text[2] == 'M'))
    {
        return true ;
    }

    return false ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  para [in] paragraph number holding a ".lm <value>i" dot command
///
/// @return the margin value in twips, or 0 if it can't be parsed
///
/// @brief
/// Reads back the twips value from a ".lm" dot command this same class
/// wrote (FormatLmDotCommand()). Only needs to understand its own output
/// format, not general .lm syntax (that's cDotCommandParser's job).
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::GetLmMarginValue(PARAGRAPH_T para)
{
    std::string text = mDocument->GetParagraphText(para) ;
    // Skip ".lm" and any spaces
    size_t pos = 3 ;
    while (pos < text.length() && text[pos] == ' ')
    {
        pos++ ;
    }

    try
    {
        double inches = std::stod(text.substr(pos)) ;
        return static_cast<COORD_T>(inches * TWIPSPERINCH) ;
    }
    catch (...)
    {
        return 0 ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  twips [in] margin value in twips
///
/// @return the ".lm <value>i\r" dot command string
///
/// @brief
/// Formats a left-margin dot command with enough decimal precision
/// (4 places) that reading it back via GetLmMarginValue() reconstructs
/// the same twips value -- 1/1440 inch is below any visible threshold.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::FormatLmDotCommand(COORD_T twips)
{
    char buffer[32] ;
    snprintf(buffer, sizeof(buffer), ".lm %.4fi\r", twips / TWIPSPERINCH) ;
    return std::string(buffer) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Real WordStar 7 ^OG: indents the current paragraph one more tab stop
/// than its current left margin, reverting to the original margin after
/// the paragraph ends -- matching classic WordStar's "press it again to
/// move one more tab stop to the right" behavior when pressed again while
/// its own bracket still immediately precedes the paragraph.
///
/// Implemented as a .lm bracket around just this paragraph (same shape as
/// SetParagraphAlignment()'s .oj brackets), rather than tracking a live
/// "temporary margin" mode -- WordTsar reflows continuously and has no
/// manual ^B-style "align" step to end that mode against, so the bracket
/// reverting at the paragraph's own natural end is the direct equivalent.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::TemporaryIndent(void)
{
    if (!mDocument || !mLayout)
    {
        return ;
    }

    POSITION_T savedPos = mDocument->GetPosition() ;
    PARAGRAPH_T para = mDocument->GetParagraphFromPosition(savedPos) ;

    COORD_T baseMargin = mLayout->GetLeftMargin() ;
    COORD_T currentMargin = baseMargin ;
    bool hasBracket = (para > 0) && IsLmDotCommand(para - 1) ;

    if (hasBracket)
    {
        currentMargin = GetLmMarginValue(para - 1) ;
    }

    sTabStop next = mLayout->GetNextTabStop(currentMargin) ;
    COORD_T newMargin = next.position ;

    CloseTypingGroup() ;
    mDocument->BeginUndoGroup() ;
    BeginBatchUpdate() ;

    if (hasBracket)
    {
        // Replace just the preceding bracket paragraph's value in place --
        // the restoring .lm after this paragraph (if any) is untouched.
        POSITION_T precedStart, precedEnd ;
        mDocument->GetParagraphStartandEnd(para - 1, precedStart, precedEnd) ;
        POSITION_T precedLen = precedEnd - precedStart + 1 ;
        mDocument->Delete(precedStart, precedLen) ;
        savedPos -= precedLen ;

        std::string beforeCmd = FormatLmDotCommand(newMargin) ;
        mDocument->SetPosition(precedStart) ;
        mDocument->Insert(beforeCmd) ;
        savedPos += static_cast<POSITION_T>(beforeCmd.size()) ;
    }
    else
    {
        // Fresh bracket: .lm <new> before this paragraph, .lm <base> after
        // it (restoring), around just this one paragraph.
        POSITION_T paraStart, paraEnd ;
        mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd) ;

        std::string beforeCmd = FormatLmDotCommand(newMargin) ;
        mDocument->SetPosition(paraStart) ;
        mDocument->Insert(beforeCmd) ;
        savedPos += static_cast<POSITION_T>(beforeCmd.size()) ;

        PARAGRAPH_T textPara = mDocument->GetParagraphFromPosition(savedPos) ;
        POSITION_T textStart, textEnd ;
        mDocument->GetParagraphStartandEnd(textPara, textStart, textEnd) ;

        std::string afterCmd = FormatLmDotCommand(baseMargin) ;
        mDocument->SetPosition(textEnd + 1) ;
        mDocument->Insert(afterCmd) ;
    }

    mDocument->SetPosition(savedPos) ;
    EndBatchUpdate() ;
    mDocument->EndUndoGroup() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  para [in] paragraph number to check
///
/// @return true if the paragraph is a .pa (page break) dot command
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsPageBreakDotCommand(PARAGRAPH_T para)
{
    if (para < 0 || para >= mDocument->GetNumberofParagraphs())
    {
        return false ;
    }

    std::string text = mDocument->GetParagraphText(para) ;
    if (text.length() < 3)
    {
        return false ;
    }

    return (text[0] == '.' &&
            (text[1] == 'p' || text[1] == 'P') &&
            (text[2] == 'a' || text[2] == 'A')) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Real WordStar 7 ^KW: writes the marked block to another file. Prompts
/// for a file name and the Copy in ASCII Format box, which starts unticked;
/// a text document shows it ticked and locked. If the file exists, prompts
/// to Overwrite, Append, or Cancel. WriteBlock() writes the block, from
/// the lower to the higher of its begin and end. A declined code page
/// warning shows no error.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::WriteBlockToFile(void)
{
    if (RefuseHiddenBlock() == true)
    {
        return ;
    }
    cHiddenBlockShown shown(mDocument) ;

    if (!mDocument || mDocument->mBlockSet == false)
    {
        ShowError("Write Block", "No block is marked.") ;
        return ;
    }

    bool asciiLocked = mDocument->IsTextFile() ;
    bool asciiFormat = asciiLocked ;
    std::string filename = PromptForWriteBlockFile(asciiFormat, asciiLocked) ;
    if (filename.empty())
    {
        return ;
    }

    eFileExistsChoice choice = eFileExistsChoice::Overwrite ;
    std::error_code ec ;
    bool exists = std::filesystem::exists(filename, ec) ;
    if (ec)
    {
        ShowError("Write Block", "Could not write to \"" + filename + "\".") ;
        return ;
    }
    if (exists)
    {
        choice = ConfirmOverwriteOrAppend(filename) ;
        if (choice == eFileExistsChoice::Cancel)
        {
            return ;
        }
    }

    POSITION_T start = 0, end = 0 ;
    mDocument->GetBlock(start, end) ;
    if (start > end)
    {
        std::swap(start, end) ;
    }

    if (WriteBlock(start, end, filename, asciiFormat, choice) == eWriteBlockResult::Failed)
    {
        ShowError("Write Block", "Could not write to \"" + filename + "\".") ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  layout [in] - laid-out document, may be null
/// @param  pos    [in] - position of the tab
/// @param  column [in] - characters written since the start of the laid-out line
///
/// @return number of spaces that replace the tab, at least one
///
/// @brief
/// A tab expands to the column where the layout puts the character after
/// it, in 1/10 inch columns from the start of the laid-out line. Without a
/// layout for pos, the tab expands to the next multiple of 5 columns.
///
/////////////////////////////////////////////////////////////////////////////
static size_t AsciiTabSpaces(cLayoutBase* layout, POSITION_T pos, size_t column)
{
    const double twipsPerColumn = TWIPSPERINCH / 10.0 ;
    size_t stop = (column / 5 + 1) * 5 ;

    LINE_T line = (layout != nullptr) ? layout->GetLineFromPosition(pos) : -1 ;
    if (line >= 0)
    {
        COORD_T left = layout->FindLayoutCoordInLine(layout->GetLineStartDocumentPosition(line), line) ;
        COORD_T after = layout->FindLayoutCoordInLine(pos + 1, line) ;
        double columns = std::round(static_cast<double>(after - left) / twipsPerColumn) ;
        stop = (columns > 0.0) ? static_cast<size_t>(columns) : 0 ;
    }

    return (stop > column) ? stop - column : 1 ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  start [in] - first position
/// @param  end   [in] - position after the last one
///
/// @return the range as ^KW writes it with Copy in ASCII Format
///
/// @brief
/// GetPlainText() of the range with LF line endings, without dot command
/// and comment paragraphs, and with each tab replaced by the spaces
/// AsciiTabSpaces() gives. A paragraph stays one line.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::GetAsciiBlockText(POSITION_T start, POSITION_T end)
{
    std::string ret ;
    if (mDocument == nullptr)
    {
        return ret ;
    }

    cLayoutBase* layout = GetLayout() ;
    LINE_T currentLine = -1 ;
    size_t column = 0 ;

    for (POSITION_T pos = start; pos < end; pos++)
    {
        if (layout != nullptr)
        {
            PARAGRAPH_T para = mDocument->GetParagraphFromPosition(pos) ;
            if (layout->ParagraphIsCommand(para) || layout->ParagraphIsComment(para))
            {
                continue ;
            }

            LINE_T line = layout->GetLineFromPosition(pos) ;
            if (line != currentLine)
            {
                currentLine = line ;
                column = 0 ;
            }
        }

        std::string ch = mDocument->GetChar(pos) ;
        if (ch.length() == 1 && static_cast<unsigned char>(ch[0]) == MARKER_CHAR &&
            mDocument->GetControlChar(pos) == STYLE_TAB)
        {
            size_t spaces = AsciiTabSpaces(layout, pos, column) ;
            ret.append(spaces, ' ') ;
            column += spaces ;
        }
        else
        {
            std::string text = mDocument->GetPlainText(pos, pos + 1, "\n") ;
            ret += text ;
            column += text.empty() ? 0 : 1 ;
            if (text == "\n")
            {
                column = 0 ;
            }
        }
    }

    return ret ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  start       [in] - first position of the block
/// @param  end         [in] - position after the last one
/// @param  filename    [in] - file to write
/// @param  asciiFormat [in] - Copy in ASCII Format box
/// @param  choice      [in] - Overwrite or Append, used when the file exists
///                            and is not empty
///
/// @return Written, Declined when the user declined the code page warning,
///         Failed otherwise
///
/// @brief
/// ^KW write of a range. A text document always writes its text as it is
/// (cDocument::GetPlainText). A WordStar document writes a WordStar 7 file
/// (cWordstarFile::SaveRange) unless asciiFormat is set; then it writes
/// GetAsciiBlockText() through safefile::Write(). New files use LF. A missing or empty file is
/// written as new; with Append, a file whose status cannot be read fails.
/// Append to a WordStar file (by content) inserts the block
/// at its text end (cWordstarFile::InsertAtTextEnd). Into a file with a
/// WordStar 5+ header, a WordStar document without asciiFormat writes
/// WordStar bytes (cWordstarFile::EncodeRange), with the paragraph styles
/// only if the file has the document's style library. Otherwise it writes the
/// text with CR LF, each character encoded as EncodeRange encodes it
/// (cWordstarFile::EncodeText). Append to any other file adds the text,
/// with CRLF if the file contains CRLF, else LF. Before the block, an
/// append writes cWordstarFile::LineEndBeforeAppend(). An append replaces the
/// file through cWordstarFile::ReplaceFileContent. Every write in WordStar
/// format and every write of text into a WordStar file first gives the
/// code page warning (cWordstarFile::ConfirmCodePage).
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase::eWriteBlockResult cEditorBase::WriteBlock(POSITION_T start, POSITION_T end, const std::string& filename,
                                                       bool asciiFormat, eFileExistsChoice choice)
{
    if (mDocument == nullptr || choice == eFileExistsChoice::Cancel)
    {
        return eWriteBlockResult::Failed ;
    }

    if (mDocument->IsTextFile())
    {
        asciiFormat = true ;
    }

    std::error_code ec ;
    bool append = false ;
    if (choice == eFileExistsChoice::Append && std::filesystem::exists(filename, ec))
    {
        append = (std::filesystem::file_size(filename, ec) > 0) ;
    }
    if (ec && choice == eFileExistsChoice::Append)
    {
        return eWriteBlockResult::Failed ;
    }

    cWordstarFile writer(this) ;
    writer.mDocument = mDocument ;

    auto result = [](bool written)
    {
        return written ? eWriteBlockResult::Written : eWriteBlockResult::Failed ;
    } ;

    auto blockText = [&](void)
    {
        if (mDocument->IsTextFile())
        {
            return mDocument->GetPlainText(start, end, "\n") ;
        }
        return GetAsciiBlockText(start, end) ;
    } ;

    if (append == false)
    {
        if (asciiFormat == false)
        {
            if (writer.ConfirmCodePage(start, end) == false)
            {
                return eWriteBlockResult::Declined ;
            }
            writer.SetSilent(true) ;
            return result(writer.SaveRange(filename, start, end)) ;
        }

        return result(safefile::Write(filename, blockText())) ;
    }

    std::string existing ;
    {
        std::ifstream in(filename, std::ios::binary) ;
        if (!in.is_open())
        {
            return eWriteBlockResult::Failed ;
        }
        existing.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) ;
    }

    bool wordstarTarget = cWordstarFile::IsWordStarData(filename) ;
    bool header = wordstarTarget && cWordstarFile::HasHeader(filename) ;

    std::string bytes ;
    if (header && asciiFormat == false)
    {
        if (writer.ConfirmCodePage(start, end) == false)
        {
            return eWriteBlockResult::Declined ;
        }
        writer.SetWriteStyles(cWordstarFile::StyleLibrary(filename) == mDocument->GetStyleLibrary()) ;
        uint32_t counted = 0 ;
        bytes = writer.EncodeRange(start, end, counted) ;
    }
    else
    {
        bytes = blockText() ;
        if (wordstarTarget)
        {
            if (writer.ConfirmCodePage(bytes) == false)
            {
                return eWriteBlockResult::Declined ;
            }
        }
        if (wordstarTarget || existing.find("\r\n") != std::string::npos)
        {
            std::string crlf ;
            for (char c : bytes)
            {
                if (c == '\n')
                {
                    crlf += '\r' ;
                }
                crlf += c ;
            }
            bytes = crlf ;
        }
        if (wordstarTarget)
        {
            bytes = writer.EncodeText(bytes) ;
        }
    }

    if (wordstarTarget)
    {
        return result(cWordstarFile::InsertAtTextEnd(filename, bytes)) ;
    }

    std::string lineEnd = (existing.find("\r\n") != std::string::npos) ? "\r\n" : "\n" ;
    return result(cWordstarFile::ReplaceFileContent(filename,
                  existing + cWordstarFile::LineEndBeforeAppend(existing, lineEnd) + bytes)) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the marked block as ClipboardCopy() writes it, empty if no block
///
/// @brief
/// Plain text (cDocument::GetPlainText) with LF line endings. A column
/// block gives one line per row.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::GetClipboardText(void)
{
    POSITION_T start = 0, end = 0 ;
    if (!mDocument || !mDocument->GetBlock(start, end))
    {
        return std::string() ;
    }

    if (IsColumnBlock())
    {
        return ColumnClipboardText() ;
    }

    return mDocument->GetPlainText(start, end, "\n") ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Real WordStar 7 ^OV: centers the text from the cursor to the next page
/// break vertically in the remaining space on the page. Trailing blank
/// lines are ignored (per the manual); carriage returns are added above
/// the text to center it; a page break is inserted at the end of the text
/// if one isn't already there.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::CenterTextVertically(void)
{
    if (!mDocument || !mLayout)
    {
        return ;
    }

    POSITION_T savedPos = mDocument->GetPosition() ;
    PARAGRAPH_T startPara = mDocument->GetParagraphFromPosition(savedPos) ;
    PARAGRAPH_T numParas = mDocument->GetNumberofParagraphs() ;

    const sParagraphLayout* startLayout = mLayout->GetParagraphLayout(startPara) ;
    if (!startLayout || startLayout->lines.empty())
    {
        return ;
    }
    PAGE_T currentPage = startLayout->lines.front().pagenumber ;

    // Walk forward, counting printable lines per paragraph, stopping at an
    // explicit .pa, a page-number change (content already overflowed), or
    // end of document. Track the last non-blank paragraph so trailing
    // blank lines can be excluded from both the line count and where the
    // inserted page break goes.
    PARAGRAPH_T lastNonBlankPara = NOT_SET ;
    int contentLines = 0 ;
    int linesSinceLastNonBlank = 0 ;
    bool hitPageBreakCmd = false ;

    for (PARAGRAPH_T p = startPara ; p < numParas ; p++)
    {
        if (IsPageBreakDotCommand(p))
        {
            hitPageBreakCmd = true ;
            break ;
        }

        const sParagraphLayout* pl = mLayout->GetParagraphLayout(p) ;
        if (!pl)
        {
            break ;
        }

        int linesThisPara = 0 ;
        bool overflowed = false ;
        for (auto& line : pl->lines)
        {
            if (!line.isPrintable)
            {
                continue ;
            }
            if (line.pagenumber != currentPage)
            {
                overflowed = true ;
                break ;
            }
            linesThisPara++ ;
        }
        if (overflowed)
        {
            break ;
        }
        if (linesThisPara == 0)
        {
            linesThisPara = 1 ;  // blank paragraph still occupies one line
        }

        if (mDocument->GetParagraphText(p).empty())
        {
            linesSinceLastNonBlank += linesThisPara ;
        }
        else
        {
            contentLines += linesSinceLastNonBlank + linesThisPara ;
            linesSinceLastNonBlank = 0 ;
            lastNonBlankPara = p ;
        }
    }

    if (lastNonBlankPara == NOT_SET || contentLines <= 0)
    {
        return ;  // nothing but blank lines between here and the page break
    }

    sPageInfo pageInfo = mLayout->GetPageInfo(currentPage) ;
    COORD_T availableHeight = pageInfo.paperheight - pageInfo.topmargin - pageInfo.bottommargin ;
    COORD_T lineHeight = mLayout->GetLineHeight() ;
    if (lineHeight <= 0)
    {
        return ;
    }

    int totalLines = static_cast<int>(availableHeight / lineHeight) ;
    int blankLinesAbove = (totalLines - contentLines) / 2 ;
    if (blankLinesAbove <= 0)
    {
        return ;  // already fills the page, nothing to center
    }

    CloseTypingGroup() ;
    mDocument->BeginUndoGroup() ;
    BeginBatchUpdate() ;

    // Insert the page break after the content FIRST (only shifts positions
    // after it, leaving paraStart below untouched), then the blank lines
    // above the content.
    if (!hitPageBreakCmd)
    {
        POSITION_T lastStart, lastEnd ;
        mDocument->GetParagraphStartandEnd(lastNonBlankPara, lastStart, lastEnd) ;
        mDocument->SetPosition(lastEnd + 1) ;
        mDocument->Insert(".pa\r") ;
    }

    POSITION_T paraStart, paraEnd ;
    mDocument->GetParagraphStartandEnd(startPara, paraStart, paraEnd) ;
    mDocument->SetPosition(paraStart) ;
    mDocument->Insert(std::string(static_cast<size_t>(blankLinesAbove), '\r')) ;

    if (savedPos >= paraStart)
    {
        savedPos += blankLinesAbove ;
    }
    mDocument->SetPosition(savedPos) ;

    EndBatchUpdate() ;
    mDocument->EndUndoGroup() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  para [in] paragraph number to read endState from
///
/// @return eJustification - alignment at end of the paragraph
///
/// @brief
/// Extract alignment from a paragraph's layout endState.
/// Returns JUST_LEFT for invalid or missing paragraphs.
///
/////////////////////////////////////////////////////////////////////////////
eJustification cEditorBase::GetAlignmentFromEndState(PARAGRAPH_T para)
{
    if (para < 0)
    {
        return JUST_LEFT ;
    }

    const sParagraphLayout* paraLayout = mLayout->GetParagraphLayout(para) ;
    if (!paraLayout)
    {
        return JUST_LEFT ;
    }

    if (paraLayout->endState.justify)
    {
        return JUST_JUST ;
    }
    if (paraLayout->endState.center)
    {
        return JUST_CENTER ;
    }
    if (paraLayout->endState.right)
    {
        return JUST_RIGHT ;
    }

    return JUST_LEFT ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  currentPara [in] paragraph to search forward from
///
/// @return eJustification - alignment of the next text paragraph
///
/// @brief
/// Scan forward from currentPara+1, skipping dot command and comment
/// paragraphs. When the next text paragraph M is found, return the
/// alignment in effect at its start (from endState of M-1).
/// Returns JUST_LEFT if no next text paragraph exists.
///
/////////////////////////////////////////////////////////////////////////////
eJustification cEditorBase::FindNextTextParagraphAlignment(PARAGRAPH_T currentPara)
{
    PARAGRAPH_T numParas = mDocument->GetNumberofParagraphs() ;
    PARAGRAPH_T layoutParas = mLayout->GetNumberOfParagraphs() ;

    for (PARAGRAPH_T m = currentPara + 1 ; m < numParas && m < layoutParas ; m++)
    {
        const sParagraphLayout* pl = mLayout->GetParagraphLayout(m) ;
        if (pl && !pl->isCommand && !pl->isComment)
        {
            // Found the next text paragraph at m
            // Its alignment comes from endState of m-1
            return GetAlignmentFromEndState(m - 1) ;
        }
    }

    // No next text paragraph found, default to left
    return JUST_LEFT ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  align [in] justification type
///
/// @return std::string - the .oj dot command string with trailing \r
///
/// @brief
/// Convert an eJustification value to the corresponding .oj dot
/// command string for document insertion.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::AlignmentToDotCommand(eJustification align)
{
    switch (align)
    {
        case JUST_LEFT:
        {
            return ".oj off\r" ;
        }
        case JUST_CENTER:
        {
            return ".oj c\r" ;
        }
        case JUST_RIGHT:
        {
            return ".oj r\r" ;
        }
        case JUST_JUST:
        {
            return ".oj on\r" ;
        }
    }

    return ".oj off\r" ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  align [in] requested alignment (JUST_LEFT, JUST_CENTER, JUST_RIGHT, JUST_JUST)
///
/// @return nothing
///
/// @brief
/// CUA paragraph alignment. Brackets the current paragraph with .oj dot
/// commands: a "before" command sets the desired alignment and an "after"
/// command restores the alignment of the next text paragraph.
///
/// If the paragraph already has the requested alignment and is bracketed,
/// both bracket commands are removed (toggle off). If the paragraph has
/// the requested alignment via inheritance (not bracketed), a .oj off
/// before and restoration after are inserted to override just this paragraph.
///
/// Preserves caret position. All mutations in one undo group.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetParagraphAlignment(eJustification align)
{
    if (!mDocument || !mLayout)
    {
        return ;
    }

    // ---- Phase 1: Gather state (read-only, before mutations) ----

    POSITION_T savedPos = mDocument->GetPosition() ;
    PARAGRAPH_T para = mDocument->GetParagraphFromPosition(savedPos) ;

    // Current alignment from preceding paragraph's endState
    eJustification currentJust = GetAlignmentFromEndState(para - 1) ;

    // Check for existing bracket .oj commands around this paragraph
    bool hasPrecedingOj = (para > 0) && IsOjDotCommand(para - 1) ;
    bool hasFollowingOj = IsOjDotCommand(para + 1) ;
    bool isBracketed = hasPrecedingOj && hasFollowingOj ;

    // Alignment of the next text paragraph (for restoration command)
    eJustification nextTextAlign = FindNextTextParagraphAlignment(para) ;

    // Save positions and lengths of bracket paragraphs we may delete
    POSITION_T precedStart = 0, precedEnd = 0, precedLen = 0 ;
    if (hasPrecedingOj)
    {
        mDocument->GetParagraphStartandEnd(para - 1, precedStart, precedEnd) ;
        precedLen = precedEnd - precedStart + 1 ;
    }

    POSITION_T followStart = 0, followEnd = 0, followLen = 0 ;
    if (hasFollowingOj)
    {
        mDocument->GetParagraphStartandEnd(para + 1, followStart, followEnd) ;
        followLen = followEnd - followStart + 1 ;
    }

    // ---- Phase 2: Decide action ----

    // Action codes:
    // 0 = do nothing
    // 1 = remove bracket (toggle off)
    // 2 = insert/replace bracket
    int action = 0 ;

    if (currentJust == align)
    {
        // Same alignment requested
        if (isBracketed)
        {
            // Already bracketed with this alignment: toggle off
            action = 1 ;
        }
        else if (align != JUST_LEFT)
        {
            // Inherited non-left alignment, turn it off for this paragraph
            action = 2 ;
        }
        // else: already left (default), not bracketed: nothing to do
    }
    else
    {
        // Different alignment requested: insert or replace bracket
        action = 2 ;
    }

    if (action == 0)
    {
        return ;
    }

    // ---- Phase 3: Execute mutations ----

    CloseTypingGroup() ;
    mDocument->BeginUndoGroup() ;
    BeginBatchUpdate() ;

    // Delete existing bracket commands (only when fully bracketed)
    if (isBracketed)
    {
        // Delete following .oj FIRST (higher position, no effect on earlier positions)
        mDocument->Delete(followStart, followLen) ;

        // Delete preceding .oj
        mDocument->Delete(precedStart, precedLen) ;
        savedPos -= precedLen ;
    }

    if (action == 2)
    {
        // Determine the "before" command
        std::string beforeCmd ;
        if (currentJust == align)
        {
            // Turning off inherited alignment
            beforeCmd = AlignmentToDotCommand(JUST_LEFT) ;
        }
        else
        {
            beforeCmd = AlignmentToDotCommand(align) ;
        }

        // Insert before command at start of text paragraph
        PARAGRAPH_T newTextPara = mDocument->GetParagraphFromPosition(savedPos) ;
        POSITION_T newParaStart = 0, newParaEnd = 0 ;
        mDocument->GetParagraphStartandEnd(newTextPara, newParaStart, newParaEnd) ;

        mDocument->SetPosition(newParaStart) ;
        mDocument->Insert(beforeCmd) ;
        POSITION_T beforeLen = static_cast<POSITION_T>(beforeCmd.size()) ;
        savedPos += beforeLen ;

        // Insert restoration command after the text paragraph
        // Text paragraph shifted by 1 due to insertion of before command
        PARAGRAPH_T textParaAfterInsert = newTextPara + 1 ;
        POSITION_T textStart = 0, textEnd = 0 ;
        mDocument->GetParagraphStartandEnd(textParaAfterInsert, textStart, textEnd) ;

        std::string afterCmd = AlignmentToDotCommand(nextTextAlign) ;
        mDocument->SetPosition(textEnd + 1) ;
        mDocument->Insert(afterCmd) ;
        // No adjustment to savedPos: insertion is after caret
    }

    mDocument->SetPosition(savedPos) ;

    EndBatchUpdate() ;
    mDocument->EndUndoGroup() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  font [in] font name/specification string
///
/// @return nothing
///
/// @brief
/// Set the base font for the editor.
/// Stores the font specification string, propagates it to the layout,
/// and triggers a full relayout since font changes affect all measurements.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetFont(const std::string& font)
{
    mBaseFont = font;

    // Propagate font to layout and trigger full relayout
    if (mLayout && mDocument)
    {
        mLayout->SetDefaultFont(font);
        LayoutWholeDocument();
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return std::string - Base font specification
///
/// @brief
/// Get the base font specification string.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::GetFont(void) const
{
    return mBaseFont;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  show [in] control display mode (SHOW_ALL, SHOW_DOT, SHOW_NONE)
///
/// @return nothing
///
/// @brief
/// Set control character display mode. Updates both display settings
/// and layout if available. Changes trigger relayout.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetShowControls(eShowControl show)
{
    mDisplaySettings.showControl = show;

    // Sync to document (document's GetChar() uses mShowControl to determine
    // whether to return control codes or skip them)
    if (mDocument)
    {
        mDocument->SetShowControl(show);
    }

    if (mLayout)
    {
        mLayout->SetShowControl(show);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return true if the soft spaces of justified lines show as dots now
///
/// @brief
/// The Soft Space Dots setting; Display with Command Tags follows the
/// command tags.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::SoftSpaceDotsShown(void) const
{
    return (mSoftSpaceDots == SOFT_DOTS_ON) ||
           ((mSoftSpaceDots == SOFT_DOTS_WITH_TAGS) && (GetShowControls() == SHOW_ALL));
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return eShowControl - Current control display mode
///
/// @brief
/// Get the current control character display mode.
///
/////////////////////////////////////////////////////////////////////////////
eShowControl cEditorBase::GetShowControls(void) const
{
    return mDisplaySettings.showControl;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return SHOW_DOT when dot commands are always shown, else SHOW_NONE
///
/// @brief
/// The display mode with command tags (^OD) off.
///
/////////////////////////////////////////////////////////////////////////////
eShowControl cEditorBase::TagsOffShowControl(void) const
{
    return (mAlwaysDot == true) ? SHOW_DOT : SHOW_NONE;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  on [in] true to show command tags
///
/// @return true if the display mode changed and the document needs a layout
///
/// @brief
/// Sets the display mode for command tags on or off. Page view shows none;
/// the mode set here is the one continuous view goes back to.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::SetCommandTags(bool on)
{
    eShowControl show = (on == true) ? SHOW_ALL : TagsOffShowControl();
    if (mDisplaySettings.mode == DISPLAY_PAGE)
    {
        mSavedShowControl = show;
        mDisplaySettings.showControl = show;
        return false;
    }

    bool changed = (GetShowControls() != show);
    SetShowControls(show);
    return changed;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  show [in] true to show dot commands, false to hide
///
/// @return nothing
///
/// @brief
/// Set whether dot commands are visible.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetShowDot(bool show)
{
    mShowDot = show;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if dot commands are visible
///
/// @brief
/// Get the dot command visibility flag.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::GetShowDot(void) const
{
    return mShowDot;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  width  [in] paper width in twips (Preferences paperWidth)
/// @param  height [in] paper height in twips (Preferences paperHeight)
///
/// @return nothing
///
/// @brief
/// Set the paper size every layout of the document starts with and lay the
/// document out again when it changed. The reveal codes editor, the note
/// editor and the note's owner follow. A zero or negative size is ignored.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetPaperSize(COORD_T width, COORD_T height)
{
    if (mLayout == nullptr || !mLayout->SetPaperSize(width, height))
    {
        return;
    }

    if (mDocument != nullptr)
    {
        LayoutDocument(true);
    }

    for (cEditorBase* other : {mSiblingEditor, mNoteEditor, mNoteOwner})
    {
        if (other != nullptr)
        {
            other->SetPaperSize(width, height);
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  setup [in] page setup (the page setup preferences)
///
/// @return nothing
///
/// @brief
/// Set the page setup every layout of the document starts with (paper size,
/// orientation, page offsets, margins) and lay the document out again when
/// it changed. The document's dot commands still override it. The reveal
/// codes editor, the note editor and the note's owner follow.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetPageSetup(const sPageSetup& setup)
{
    if (mLayout == nullptr || !mLayout->SetPageSetup(setup))
    {
        return;
    }

    if (mDocument != nullptr)
    {
        LayoutDocument(true);
    }

    for (cEditorBase* other : {mSiblingEditor, mNoteEditor, mNoteOwner})
    {
        if (other != nullptr)
        {
            other->SetPageSetup(setup);
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  measure [in] measurement string (e.g., "1\"" for inches)
///
/// @return nothing
///
/// @brief
/// Set the measurement setting and its unit (see
/// cConfig::MeasurementUnit).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetMeasurement(const std::string& measure)
{
    mMeasurement = measure;
    mMeasure = cConfig::MeasurementUnit(measure);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return std::string - Measurement string
///
/// @brief
/// Get the measurement string.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::GetMeasurement(void) const
{
    return mMeasurement;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  page [in] - Code page to set
///
/// @return nothing
///
/// @brief
/// Set the code page of the file (WordStar file format only).
/// [REFACTORED from editorbase.cpp::SetCodePage()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetCodePage(eCodePage page)
{
    mCodePage = page;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return eCodePage - Current codepage
///
/// @brief
/// Get the codepage for the file (WordStar file format only).
/// [REFACTORED from editorbase.cpp::GetCodePage()]
///
/////////////////////////////////////////////////////////////////////////////
eCodePage cEditorBase::GetCodePage(void)
{
    return mCodePage;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if dot command text should be spell checked
///
/// @brief
/// Get whether spell check should include text content of dot command
/// and comment lines.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::GetSpellCheckDotCommands(void) const
{
    return mSpellCheckDotCommands;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  bool val [in] true to enable spell checking dot command text
///
/// @return nothing
///
/// @brief
/// Set whether spell check should include text content of dot command
/// and comment lines.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetSpellCheckDotCommands(bool val)
{
    mSpellCheckDotCommands = val;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  COORD_T yTwips [in] Y coordinate in document space (with scroll offset)
///
/// @return LINE_T - raw line number (every laid-out row, includes dot commands) at that Y, or NOT_SET if no layout
///
/// @brief
/// Find which line is at the given Y coordinate.
/// Y coordinate should be in document space (including scroll offset).
///
/// This method uses BLACK BOX API (GetParagraphLayout, paragraph line data).
///
/////////////////////////////////////////////////////////////////////////////
LINE_T cEditorBase::LineFromY(COORD_T yTwips)
{
    if (!mLayout)
    {
        return NOT_SET;
    }

    // Linear search through all lines in layout
    // We iterate through actual line objects in paragraph layout, not by line number,
    // because GetLineByRawLineNumber() may return NULL for lines not yet laid out.
    LINE_T bestLine = NOT_SET;
    COORD_T bestDistance = std::numeric_limits<COORD_T>::max();
    LINE_T currentLineNumber = 0;

    // In page mode, docY is in pagey + currentPageYOffset space,
    // so we must compare against pagey + pageOffset instead of screeny
    bool pageMode = (mDisplaySettings.mode == DISPLAY_PAGE);
    COORD_T paperHeight = 0;
    COORD_T pageGap = 0;
    if (pageMode)
    {
        paperHeight = mLayout->GetPaperHeight();
        pageGap = mDisplaySettings.pageGap;
    }

    // Iterate through all paragraphs and their lines
    for (PARAGRAPH_T para = 0; para < mLayout->GetNumberOfParagraphs(); para++)
    {
        const sParagraphLayout* paraLayout = mLayout->GetParagraphLayout(para);
        if (!paraLayout)
        {
            continue;
        }

        for (const auto& line : paraLayout->lines)
        {
            COORD_T lineTop;
            if (pageMode)
            {
                // Convert pagey to document-absolute Y in page mode coordinate space
                COORD_T pageOffset = (line.pagenumber - 1) * (paperHeight + pageGap);
                lineTop = line.pagey + pageOffset;
            }
            else
            {
                lineTop = line.screeny;
            }
            COORD_T lineBottom = lineTop + line.lineheight;

            // Check if Y is within this line
            if (yTwips >= lineTop && yTwips < lineBottom)
            {
                return currentLineNumber;
            }

            // Track closest line in case we don't find exact match
            COORD_T distance = std::min(std::abs(yTwips - lineTop), std::abs(yTwips - lineBottom));
            if (distance < bestDistance)
            {
                bestDistance = distance;
                bestLine = currentLineNumber;
            }

            currentLineNumber++;
        }
    }

    // Return closest line if we didn't find exact match
    return bestLine;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - Caret X coordinate in twips
///
/// @brief
/// Returns the caret X coordinate (platform-independent).
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::GetCaretX(void) const
{
    return mCaretX;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - Caret Y coordinate in twips
///
/// @brief
/// Returns the caret Y coordinate (platform-independent).
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::GetCaretY(void) const
{
    return mCaretY;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - Caret width in twips
///
/// @brief
/// Returns the caret width (platform-independent).
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::GetCaretWidth(void) const
{
    return mCaretWidth;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - Caret height in twips
///
/// @brief
/// Returns the caret height (platform-independent).
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::GetCaretHeight(void) const
{
    return mCaretHeight;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if caret is currently drawn
///
/// @brief
/// Returns whether the caret is currently visible (drawn state).
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::GetDrawnCaret(void) const
{
    return mDrawnCaret;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if caret should be drawn
///
/// @brief
/// Returns whether the caret should be drawn (one-shot flag for timer).
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::GetDoDrawCaret(void) const
{
    return mDoDrawCaret;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  drawn [in] true if caret is currently drawn
///
/// @return nothing
///
/// @brief
/// Sets whether the caret is currently visible (drawn state).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetDrawnCaret(bool drawn)
{
    mDrawnCaret = drawn;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  doDraw [in] true if caret should be drawn
///
/// @return nothing
///
/// @brief
/// Sets whether the caret should be drawn (one-shot flag for timer).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetDoDrawCaret(bool doDraw)
{
    mDoDrawCaret = doDraw;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return POSITION_T - Current document position
///
/// @brief
/// Returns the caret's current document position (grapheme index).
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorBase::GetCaretDocumentPosition(void) const
{
    return mCaretDocumentPosition;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return LINE_T - Current line number
///
/// @brief
/// Returns the caret's current line number.
///
/////////////////////////////////////////////////////////////////////////////
LINE_T cEditorBase::GetCaretLine(void) const
{
    return mCaretLine;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return PARAGRAPH_T - Current paragraph number
///
/// @brief
/// Returns the caret's current paragraph number.
///
/////////////////////////////////////////////////////////////////////////////
PARAGRAPH_T cEditorBase::GetCaretParagraph(void) const
{
    return mCaretParagraph;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - Sticky X coordinate
///
/// @brief
/// Returns the sticky X coordinate (for vertical movement).
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::GetCaretStickyX(void) const
{
    return mCaretStickyX;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return PAGE_T - Page number the caret is on
///
/// @brief
/// Returns the page number cached by CalculateCaretPosition.
///
/////////////////////////////////////////////////////////////////////////////
PAGE_T cEditorBase::GetCaretPageNumber(void) const
{
    return mCaretPageNumber;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - Page-relative Y position in twips
///
/// @brief
/// Returns the caret line's pagey value cached by CalculateCaretPosition.
/// Measured from top of paper (includes top margin).
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::GetCaretPageY(void) const
{
    return mCaretPageY;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return POSITION_T - Document position where the caret's line starts
///
/// @brief
/// Returns the line start position cached by CalculateCaretPosition.
/// Used to compute column number (caret position minus line start).
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorBase::GetCaretLineDocPosition(void) const
{
    return mCaretLineDocPosition;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return const sDisplaySettings& - Display settings
///
/// @brief
/// Returns the current display settings.
///
/////////////////////////////////////////////////////////////////////////////
const sDisplaySettings& cEditorBase::GetDisplaySettings(void) const
{
    return mDisplaySettings;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  show [in] true to show viewport debug overlay
///
/// @return nothing
///
/// @brief
/// Enables/disables viewport debug overlay and triggers repaint.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetShowViewportDebug(bool show)
{
    if (mShowViewportDebug != show)
    {
        mShowViewportDebug = show;
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  show [in] true to show box statistics overlay
///
/// @return nothing
///
/// @brief
/// Enables/disables box statistics overlay and triggers repaint.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetShowBoxStats(bool show)
{
    if (mShowBoxStats != show)
    {
        mShowBoxStats = show;
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  show [in] true to show box outlines overlay
///
/// @return nothing
///
/// @brief
/// Enables/disables box outlines overlay and triggers repaint.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetShowBoxOutlines(bool show)
{
    if (mShowBoxOutlines != show)
    {
        mShowBoxOutlines = show;
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if viewport debug overlay is enabled
///
/// @brief
/// Returns whether viewport debug overlay is enabled.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::GetShowViewportDebug(void) const
{
    return mShowViewportDebug;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if box statistics overlay is enabled
///
/// @brief
/// Returns whether box statistics overlay is enabled.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::GetShowBoxStats(void) const
{
    return mShowBoxStats;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if box outlines overlay is enabled
///
/// @brief
/// Returns whether box outlines overlay is enabled.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::GetShowBoxOutlines(void) const
{
    return mShowBoxOutlines;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  sStatus& status [out] - Status structure to populate
///
/// @return nothing
///
/// @brief
/// Populate status structure with current editor state.
/// Used by UI status bar to display editor information.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::GetStatus(sStatus& status)
{
    // File information
    status.filename = mFileName;
    status.macroState = mMacro->StateText();

    // Column -- count visible graphemes only (control codes excluded, tabs counted)
    long visualCol = 1;
    if (mDocument)
    {
        for (POSITION_T pos = mCaretLineDocPosition; pos < mCaretDocumentPosition; ++pos)
        {
            eModifiers ctrl = mDocument->GetControlChar(pos);
            if (ctrl == STYLE_END_OF_STYLES || ctrl == STYLE_TAB || ctrl == STYLE_RAW_BYTE)
            {
                visualCol++;
            }
        }
    }
    status.column = visualCol;
    status.line = mCaretPageLineNumber + 1;  // Per-page line number (resets at each page break)

    // Page information (cached by CalculateCaretPosition from line->pagenumber)
    status.page = mCaretPageNumber;
    if (mLayout)
    {
        status.pagecount = mLayout->GetNumberOfPages();
    }
    else
    {
        status.pagecount = 0;
    }

    // Editor mode
    status.mode = mInsertMode;
    status.columnMode = mColumnMode;
    status.columnReplace = mColumnReplace;
    // Command-tags/show-control indicator: on when formatting marks are fully
    // revealed (^OD -> SHOW_ALL). Drives the GUI and wstui top-status "*".
    status.showcontrol = (mLayout != nullptr) && (mLayout->GetShowControl() == SHOW_ALL);
    status.saving = false;

    // Document statistics
    if (mDocument)
    {
        status.charcount = mDocument->GetTextSize();
        status.wordcount = mDocument->GetWordCount();
    }
    else
    {
        status.charcount = 0;
        status.wordcount = 0;
    }

    // Help display mode
    status.help = mHelpDisplay;

    // Text attributes - return cached values from ParseFontDescriptor()
    status.attrib = false;
    status.bold = mStatusBold;
    status.italic = mStatusItalic;
    status.underline = mStatusUnderline;

    // Justification - return cached value from ParseFontDescriptor()
    status.just = mStatusJust;

    // Style and font - return cached values from ParseFontDescriptor()
    status.style = "";  // TODO: Style support in future phase
    status.font = mStatusFont;

    // V position -- page-relative (from top of paper, includes top margin).
    // On printable lines, update the cached V; on dot command/comment lines,
    // retain the last known V from the nearest printable line.
    // H position -- horizontal caret offset from left edge (0 on non-printable lines).
    if (mCaretOnPrintableLine)
    {
        mLastPrintablePageY = mCaretPageY;
    }
    COORD_T vTwips = mLastPrintablePageY;
    COORD_T hTwips = mCaretOnPrintableLine ? mCaretPrintX : 0;

    switch (mMeasure)
    {
        case MSR_INCHES:
        {
            status.vPosition = static_cast<double>(vTwips) / TWIPSPERINCH;
            status.hPosition = static_cast<double>(hTwips) / TWIPSPERINCH;
            break;
        }
        case MSR_CENTIMETERS:
        {
            status.vPosition = static_cast<double>(vTwips) / TWIPSPERCM;
            status.hPosition = static_cast<double>(hTwips) / TWIPSPERCM;
            break;
        }
        case MSR_MILLIMETERS:
        {
            status.vPosition = static_cast<double>(vTwips) / TWIPSPERMM;
            status.hPosition = static_cast<double>(hTwips) / TWIPSPERMM;
            break;
        }
        default:
        {
            status.vPosition = static_cast<double>(vTwips) / TWIPSPERINCH;
            status.hPosition = static_cast<double>(hTwips) / TWIPSPERINCH;
            break;
        }
    }

    // Measurement suffix (always set regardless of printable state)
    switch (mMeasure)
    {
        case MSR_INCHES:
        {
            status.measureSuffix = "\"";
            break;
        }
        case MSR_CENTIMETERS:
        {
            status.measureSuffix = " cm";
            break;
        }
        case MSR_MILLIMETERS:
        {
            status.measureSuffix = " mm";
            break;
        }
        default:
        {
            status.measureSuffix = "\"";
            break;
        }
    }

    // Block selection state
    status.blockSet = false;
    if (mDocument)
    {
        POSITION_T blockStart = 0;
        POSITION_T blockEnd = 0;
        status.blockSet = mDocument->GetBlock(blockStart, blockEnd);
    }

    // Background layout busy state
    status.backgroundBusy = mLayoutInt || mLayoutRest;

    // Place markers -- show digits of active markers (1-9 then 0)
    status.markers.clear();
    if (mDocument)
    {
        for (int i = 1; i <= 9; ++i)
        {
            if (mDocument->mSavePosition[i] != NOT_SET)
            {
                status.markers += std::to_string(i);
            }
        }
        if (mDocument->mSavePosition[0] != NOT_SET)
        {
            status.markers += '0';
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  msg [in] - Message text to display
/// @param  busy [in] - Show the busy indicator
/// @param  durationFrames [in] - Number of TickStatusMessage() calls before auto-clear (default 60)
/// @param  error [in] - The message reports an error
///
/// @return nothing
///
/// @brief
/// Set a temporary status message displayed in the status bar.
/// The message auto-clears after durationFrames ticks.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SetStatusMessage(const std::string& msg, bool busy, int durationFrames, bool error)
{
    mStatusMessage = msg;
    mStatusBusy = busy;
    mStatusMessageTimer = durationFrames;
    mStatusError = error;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return std::string the current status message (empty if none)
///
/// @brief
/// Get the current temporary status message text.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorBase::GetStatusMessage(void) const
{
    return mStatusMessage;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if the status bar busy indicator should be shown
///
/// @brief
/// Check if the status bar busy indicator should be displayed.
/// Set by SetStatusMessage() with busy=true, cleared when the
/// status message timer expires or explicitly cleared.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsStatusBusy(void) const
{
    return mStatusBusy;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if the current status message reports an error
///
/// @brief
/// Set by SetStatusMessage() with error=true, cleared by the next
/// SetStatusMessage() or when the status message timer expires.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsStatusError(void) const
{
    return mStatusError;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Decrement the status message timer. When it reaches zero,
/// clear the message text and busy flag. Called once per frame/tick by the UI.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::TickStatusMessage(void)
{
    if (mStatusMessageTimer > 0)
    {
        mStatusMessageTimer--;
        if (mStatusMessageTimer == 0)
        {
            mStatusMessage.clear();
            mStatusBusy = false;
            mStatusError = false;
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  line [in] line layout data for the caret's line
///
/// @return nothing
///
/// @brief
/// In page mode, converts caret Y from continuous (screeny) coordinates
/// to page-relative (pagey + page offset) coordinates. This is needed
/// because page mode renders text at pagey + currentPageYOffset, not at
/// screeny. No effect in continuous mode.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::AdjustCaretYForPageMode(const sLineLayout* line)
{
    if (mDisplaySettings.mode != DISPLAY_PAGE || !line || !mLayout)
    {
        return;
    }

    COORD_T paperHeight = mLayout->GetPaperHeight();
    COORD_T pageGap = mDisplaySettings.pageGap;
    COORD_T currentPageYOffset = (line->pagenumber - 1) * (paperHeight + pageGap);
    mCaretY = line->pagey + currentPageYOffset - mScrollOffset;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  line [in] line layout data
///
/// @return viewport-relative Y coordinate for the line
///
/// @brief
/// Converts a line's Y position to viewport-relative coordinates.
/// In continuous mode, uses screeny. In page mode, uses pagey + page offset.
/// This is the single source of truth for line-to-viewport Y conversion.
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorBase::ScreenYToViewportY(const sLineLayout* line) const
{
    if (mDisplaySettings.mode == DISPLAY_PAGE && line && mLayout)
    {
        COORD_T paperHeight = mLayout->GetPaperHeight();
        COORD_T pageGap = mDisplaySettings.pageGap;
        COORD_T currentPageYOffset = (line->pagenumber - 1) * (paperHeight + pageGap);
        return line->pagey + currentPageYOffset - mScrollOffset;
    }

    if (line)
    {
        return line->screeny - mScrollOffset;
    }

    return 0;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Sync sibling editor's caret position after CalculateCaretPosition().
/// Used for reveal codes feature -- keeps both editors' carets in sync.
/// Does NOT modify the shared document position.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SyncSiblingCaret(void)
{
    if (mSiblingEditor != nullptr && !mSyncingCaret)
    {
        mSiblingEditor->mSyncingCaret = true ;
        mSiblingEditor->mInsertMode = mInsertMode ;      // sync insert/overwrite mode
        mSiblingEditor->CalculateCaretPosition() ;  // find caret location (for ScrollIntoView)
        mSiblingEditor->ScrollIntoView() ;           // may change mScrollOffset
        mSiblingEditor->CalculateCaretPosition() ;  // recompute mCaretY with new scroll offset
        mSiblingEditor->UpdateHorizontalScroll() ;   // keep the caret in view horizontally
        mSiblingEditor->Repaint() ;
        mSiblingEditor->StartCaretTimer(1) ;         // trigger caret draw promptly
        mSiblingEditor->mSyncingCaret = false ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  segment [in] the resolved segment containing the caret
/// @param  graphemeIndex [in] grapheme index within the segment (or count for end-of-line)
/// @param  atEndOfLine [in] true if caret is at/past end of line
///
/// @return nothing
///
/// @brief
/// Virtual hook called from CalculateCaretPosition when the caret's
/// segment position is resolved. Subclasses may override to act on
/// the resolved position (e.g. compute column). Base class does nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::OnCaretSegmentResolved(const sLineLayout& /*line*/,
                                         size_t /*segmentIndex*/,
                                         const sSegmentLayout& /*segment*/,
                                         size_t /*graphemeIndex*/,
                                         bool /*atEndOfLine*/)
{
    // Default: nothing. Subclasses may override.
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  pos [in] document position to check
/// @param  direction [in] direction of movement (-1 = left, +1 = right)
///
/// @return adjusted position that skips over all hidden content
///
/// @brief
/// Adjusts caret position to skip over hidden content (SHOW_DOT/SHOW_NONE).
/// Handles both hidden paragraphs (dot commands/comments) and hidden
/// inline control codes (bold, italic, font, etc.).
///
/// In SHOW_ALL mode, nothing is hidden so this returns pos unchanged.
/// In SHOW_DOT mode, comments are hidden paragraphs and control codes are hidden.
/// In SHOW_NONE mode, all dot commands/comments are hidden and control codes are hidden.
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorBase::SkipOverHiddenContent(POSITION_T pos, int direction)
{
    // Guard: need layout and document
    if (!mLayout || !mDocument)
    {
        return pos;
    }

    // When SHOW_ALL is active, all content is visible -- no skipping needed
    // Use the layout's show control (the active state), not the editor's cached
    // user preference -- page mode overrides show control to SHOW_NONE in the layout
    if (mLayout->GetShowControl() == SHOW_ALL)
    {
        return pos;
    }

    // Skip hidden paragraphs first, then hidden control codes at the result
    pos = SkipHiddenParagraphs(pos, direction);
    pos = SkipHiddenControlCodes(pos, direction);

    return pos;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Moves the caret forward to the next visible text if it is on a hidden
/// dot command line or a hidden control code.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::MoveCaretOffHiddenContent(void)
{
    if (mDocument == nullptr)
    {
        return;
    }
    POSITION_T currentPos = mDocument->GetPosition();
    POSITION_T safePos = SkipOverHiddenContent(currentPos, +1);
    if (safePos != currentPos)
    {
        mDocument->SetPosition(safePos);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::string filepath [in] - full path to the document file
///
/// @return nothing
///
/// @brief
/// Load per-file editor state from a companion .ws-<filename> INI file.
/// Restores cursor position, 10 saved positions, block selection,
/// display mode (page vs continuous), and reveal codes pane visibility.
/// Silently does nothing if the companion file doesn't exist.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::LoadFileState(const std::string& filepath)
{
    if (filepath.empty() || !mDocument)
    {
        return;
    }

    // The loaded document starts without markers
    mDocument->ClearMarkers();

    // Build companion file path: dir/.ws-filename
    std::filesystem::path path(filepath);
    std::filesystem::path companion = path.parent_path() / (".ws-" + path.filename().string());

    CSimpleIniA ini;
    if (ini.LoadFile(companion.string().c_str()) < 0)
    {
        // Companion file doesn't exist or can't be read
        return;
    }

    // Restore cursor position
    POSITION_T pos = ini.GetLongValue("internal", "cursor", 0);
    mDocument->SetPosition(pos);

    // Restore 10 saved positions
    for (int loop = 0; loop < 10; loop++)
    {
        std::string key = "save" + std::to_string(loop + 1);
        mDocument->mSavePosition[loop] = ini.GetLongValue("internal", key.c_str(), NOT_SET);
    }

    // Restore block selection state
    mDocument->mStartBlock = ini.GetLongValue("internal", "blockstart", NOT_SET);
    mDocument->mEndBlock = ini.GetLongValue("internal", "blockend", NOT_SET);
    mDocument->mBlockSet = ini.GetBoolValue("internal", "blockactive", false);
    mDocument->mBlockHidden = ini.GetBoolValue("internal", "blockhidden", false);

    // Old format (no markerformat key): 0 meant "not set"
    if (ini.GetLongValue("internal", "markerformat", 1) < 2)
    {
        std::replace(std::begin(mDocument->mSavePosition), std::end(mDocument->mSavePosition),
                     static_cast<POSITION_T>(0), static_cast<POSITION_T>(NOT_SET));
        if (mDocument->mBlockSet == false)
        {
            if (mDocument->mStartBlock == 0)
            {
                mDocument->mStartBlock = NOT_SET;
            }
            if (mDocument->mEndBlock == 0)
            {
                mDocument->mEndBlock = NOT_SET;
            }
        }
    }

    // Drop positions outside the document (the EOF position is the last valid one)
    POSITION_T lastPos = mDocument->GetTextSize() - 1;
    auto validate = [lastPos](POSITION_T &marker)
    {
        if (marker < 0 || marker > lastPos)
        {
            marker = NOT_SET;
        }
    };
    std::for_each(std::begin(mDocument->mSavePosition), std::end(mDocument->mSavePosition), validate);
    validate(mDocument->mStartBlock);
    validate(mDocument->mEndBlock);
    if (mDocument->mStartBlock == NOT_SET || mDocument->mEndBlock <= mDocument->mStartBlock)
    {
        mDocument->mBlockSet = false;
        mDocument->mBlockHidden = false;
    }

    // Restore display mode (0 = continuous, 1 = page)
    int displayMode = static_cast<int>(ini.GetLongValue("internal", "displayMode", static_cast<int>(DISPLAY_CONTINUOUS)));
    SetDisplayMode(static_cast<eDisplayMode>(displayMode));

    // Restore reveal codes pane visibility flag
    // (the caller is responsible for actually opening/closing the pane)
    mRevealCodesVisible = ini.GetBoolValue("internal", "revealCodes", false);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::string filepath [in] - full path to the document file
///
/// @return nothing
///
/// @brief
/// Save per-file editor state to a companion .ws-<filename> INI file.
/// Saves cursor position, 10 saved positions, block selection,
/// display mode (page vs continuous), and reveal codes pane visibility.
/// Writes through safefile::Write(); silently does nothing if the
/// companion file can't be written.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::RecordRecentFile(const std::string& filepath)
{
    if (filepath.empty())
    {
        return;
    }

    cConfig config;
    config.Load();
    config.AddRecentFile(std::filesystem::absolute(filepath).string());
    config.Save();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filepath [in] - path of the document file
///
/// @return nothing
///
/// @brief
/// Save per-file editor state (see below).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::SaveFileState(const std::string& filepath)
{
    if (filepath.empty() || !mDocument)
    {
        return;
    }

    // Build companion file path: dir/.ws-filename
    std::filesystem::path path(filepath);
    std::filesystem::path companion = path.parent_path() / (".ws-" + path.filename().string());

    CSimpleIniA ini;

    // Load existing companion file (preserves any other sections)
    ini.LoadFile(companion.string().c_str());

    // Save cursor position
    POSITION_T pos = mDocument->GetPosition();
    ini.SetLongValue("internal", "cursor", pos);

    // Save 10 saved positions
    for (int loop = 0; loop < 10; loop++)
    {
        std::string key = "save" + std::to_string(loop + 1);
        ini.SetLongValue("internal", key.c_str(), mDocument->mSavePosition[loop]);
    }

    // Save block selection state
    ini.SetLongValue("internal", "blockstart", mDocument->mStartBlock);
    ini.SetLongValue("internal", "blockend", mDocument->mEndBlock);
    ini.SetBoolValue("internal", "blockactive", mDocument->mBlockSet);
    ini.SetBoolValue("internal", "blockhidden", mDocument->mBlockHidden);

    // Marker positions are text positions (no marker characters in the text)
    ini.SetLongValue("internal", "markerformat", 2);

    // Save display mode (0 = continuous, 1 = page)
    ini.SetLongValue("internal", "displayMode", static_cast<int>(GetDisplayMode()));

    // Save reveal codes pane visibility
    ini.SetBoolValue("internal", "revealCodes", mRevealCodesVisible);

    // Write companion file
    std::string text;
    if (ini.Save(text, true) >= 0)
    {
        safefile::Write(companion.string(), text);
    }

#ifdef _WIN32
    // On Windows, set companion file as hidden
    std::string compStr = companion.string();
    size_t csize = compStr.length() + 1;
    wchar_t* fileLPCWSTR = new wchar_t[csize];
    mbstowcs(fileLPCWSTR, compStr.c_str(), csize);

    int attr = GetFileAttributes(fileLPCWSTR);
    if ((attr & FILE_ATTRIBUTE_HIDDEN) == 0)
    {
        SetFileAttributes(fileLPCWSTR, attr | FILE_ATTRIBUTE_HIDDEN);
    }

    delete[] fileLPCWSTR;
#endif
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  state [in/out] caret calculation state
///
/// @return true if caret position is fully resolved (caller should return)
///
/// @brief
/// Finds the paragraph containing the caret and tracks dot command
/// visibility. When the caret moves to a new paragraph, re-layouts the
/// old paragraph if it was a dot command (so it collapses back to hidden).
/// Returns true on invalid paragraph (sets safe defaults).
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::LookupCaretParagraph(sCaretCalcState& state)
{
    state.para = mDocument->GetParagraphFromPosition(state.caretPos) ;

    // Validate paragraph number
    if (state.para < 0 || state.para >= mLayout->GetNumberOfParagraphs())
    {
        // Invalid paragraph -- use safe default (first line)
        LINE_T firstLine = mLayout->GetFirstLineOfParagraph(0) ;
        if (firstLine >= 0)
        {
            mCaretX = mLayout->GetLineBaseX(firstLine) ;
            mCaretY = mLayout->GetLineScreenY(firstLine) - mScrollOffset ;
            mCaretWidth = DEFAULT_CARET_WIDTH ;
            mCaretHeight = mLayout->GetLineHeight(firstLine) ;
            AdjustCaretYForPageMode(mLayout->GetLineByRawLineNumber(firstLine)) ;
        }
        SyncSiblingCaret() ;
        return true ;
    }

    // Track active paragraph changes for dot command visibility
    // When caret leaves a dot command paragraph, re-layout it to hide it
    if (state.para != mCaretParagraph)
    {
        PARAGRAPH_T oldPara = mCaretParagraph ;

        // Update active paragraph in layout before re-layout
        mLayout->SetActiveParagraph(state.para) ;

        // If old paragraph was a dot command, re-layout to hide it
        // Guard: oldPara may be invalid during shutdown or after document changes
        const sParagraphLayout* oldLayout = nullptr ;
        if (oldPara >= 0 && oldPara < mLayout->GetNumberOfParagraphs() &&
            oldPara < mDocument->GetNumberofParagraphs())
        {
            oldLayout = mLayout->GetParagraphLayout(oldPara) ;
        }
        if (oldLayout && (oldLayout->isCommand || oldLayout->isComment))
        {
            size_t oldLineCount = oldLayout->lines.size() ;
            mLayout->LayoutParagraph(oldPara) ;

            // Line count changed (dot command hidden): shift the following lines
            const sParagraphLayout* newLayout = mLayout->GetParagraphLayout(oldPara) ;
            if (newLayout && newLayout->lines.size() != oldLineCount)
            {
                RelayoutFromParagraph(oldPara + 1, state.para) ;
            }
        }
    }
    else if (mLayout->GetActiveParagraph() < 0)
    {
        // First call -- initialize the active paragraph
        mLayout->SetActiveParagraph(state.para) ;
    }
    mCaretParagraph = state.para ;

    return false ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  fromPara [in] first paragraph to lay out
/// @param  caretPara [in] paragraph containing the caret
///
/// @return nothing
///
/// @brief
/// Re-layouts from fromPara onward so line numbers and screen Y follow a
/// change at or before fromPara. Lays out synchronously through the caret's
/// paragraph and one viewport height below it, so caret position and
/// scrolling use current line data. The rest of the document is left to
/// idle layout, which is forced to run to the end (mLayoutRest).
///
/// @see LookupCaretParagraph() calls this when a dot command is hidden
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::RelayoutFromParagraph(PARAGRAPH_T fromPara, PARAGRAPH_T caretPara)
{
    PARAGRAPH_T totalParas = mDocument->GetNumberofParagraphs() ;
    COORD_T viewportHeight = GetViewportHeight() ;
    COORD_T stopY = 0 ;
    bool haveStopY = false ;

    PARAGRAPH_T nextPara = std::max(fromPara, PARAGRAPH_T(0)) ;
    while (nextPara < totalParas)
    {
        PARAGRAPH_T para = nextPara ;
        mLayout->LayoutParagraph(para) ;
        nextPara++ ;

        // Stop one viewport height below the last line of the first visible
        // paragraph at or after the caret
        const sParagraphLayout* paraLayout = mLayout->GetParagraphLayout(para) ;
        if (para >= caretPara && paraLayout && !paraLayout->lines.empty())
        {
            if (!haveStopY)
            {
                stopY = paraLayout->lines.back().screeny + viewportHeight ;
                haveStopY = true ;
            }
            else if (paraLayout->lines.front().screeny > stopY)
            {
                break ;
            }
        }
    }

    // Idle layout continues after the synchronous range
    if (mLayoutParagraph >= fromPara)
    {
        mLayoutParagraph = nextPara ;
    }
    if (nextPara < totalParas)
    {
        mLayoutRest = true ;
        TriggerIdleLayout() ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  state [in/out] caret calculation state
///
/// @return true if caret position is fully resolved (caller should return)
///
/// @brief
/// If the caret's paragraph has no visible lines (hidden dot command or
/// comment), searches forward then backward for the nearest visible
/// paragraph and uses its first/last line for caret coordinates.
/// Sets state.paraLayout on success.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::HandleHiddenParagraph(sCaretCalcState& state)
{
    state.paraLayout = mLayout->GetParagraphLayout(state.para) ;

    if (state.paraLayout && !state.paraLayout->lines.empty())
    {
        // Paragraph has visible lines -- not hidden
        return false ;
    }

    // Paragraph has no visible lines (hidden dot command/comment)
    // Search forward for nearest visible paragraph
    for (PARAGRAPH_T s = state.para + 1 ; s < mLayout->GetNumberOfParagraphs() ; s++)
    {
        const sParagraphLayout* sp = mLayout->GetParagraphLayout(s) ;
        if (sp && !sp->lines.empty())
        {
            const sLineLayout& fallbackLine = sp->lines.front() ;
            mCaretX = fallbackLine.pagex ;
            mCaretPrintX = fallbackLine.pagex ;
            mCaretY = fallbackLine.screeny - mScrollOffset ;
            mCaretWidth = DEFAULT_CARET_WIDTH ;
            mCaretHeight = fallbackLine.lineheight ;
            mCaretLine = fallbackLine.contentLineNumber ;
            mCaretPageNumber = fallbackLine.pagenumber ;
            mCaretPageY = fallbackLine.pagey ;
            mCaretLineDocPosition = fallbackLine.documentPosition ;
            mCaretOnPrintableLine = fallbackLine.isPrintable ;
            mCaretPageLineNumber = fallbackLine.pageLineNumber ;
            AdjustCaretYForPageMode(&fallbackLine) ;
            SyncSiblingCaret() ;
            return true ;
        }
    }

    // Search backward for nearest visible paragraph
    for (PARAGRAPH_T s = state.para - 1 ; s >= 0 ; s--)
    {
        const sParagraphLayout* sp = mLayout->GetParagraphLayout(s) ;
        if (sp && !sp->lines.empty())
        {
            const sLineLayout& fallbackLine = sp->lines.back() ;
            mCaretX = fallbackLine.pagex ;
            mCaretPrintX = fallbackLine.pagex ;
            mCaretY = fallbackLine.screeny - mScrollOffset ;
            mCaretWidth = DEFAULT_CARET_WIDTH ;
            mCaretHeight = fallbackLine.lineheight ;
            mCaretLine = fallbackLine.contentLineNumber ;
            mCaretPageNumber = fallbackLine.pagenumber ;
            mCaretPageY = fallbackLine.pagey ;
            mCaretLineDocPosition = fallbackLine.documentPosition ;
            mCaretOnPrintableLine = fallbackLine.isPrintable ;
            mCaretPageLineNumber = fallbackLine.pageLineNumber ;
            AdjustCaretYForPageMode(&fallbackLine) ;
            SyncSiblingCaret() ;
            return true ;
        }
    }

    // No visible paragraphs at all
    mCaretX = 0 ;
    mCaretPrintX = 0 ;
    mCaretY = 0 ;
    mCaretWidth = DEFAULT_CARET_WIDTH ;
    mCaretHeight = DEFAULT_CARET_HEIGHT ;
    mCaretPageNumber = 1 ;
    mCaretPageY = 0 ;
    mCaretLineDocPosition = 0 ;
    mCaretOnPrintableLine = true ;
    mCaretPageLineNumber = 0 ;
    SyncSiblingCaret() ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  state [in/out] caret calculation state
///
/// @return true if caret position is fully resolved (caller should return)
///
/// @brief
/// Calculates the grapheme offset within the paragraph and walks the
/// paragraph's lines to find which line contains the caret. Falls back
/// to the last line if the offset exceeds all line ranges. Returns true
/// if the line has no segments (empty line -- caret set to line start).
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::FindCaretLine(sCaretCalcState& state)
{
    // Get paragraph start position in document (graphemes)
    POSITION_T paraEnd = 0 ;
    mDocument->GetParagraphStartandEnd(state.para, state.paraStart, paraEnd) ;

    // Calculate offset within paragraph (graphemes)
    state.offsetInPara = state.caretPos - state.paraStart ;

    // Find which line contains this offset
    state.caretLine = nullptr ;
    for (const auto& line : state.paraLayout->lines)
    {
        // Calculate line's grapheme range
        POSITION_T lineGraphemeCount = 0 ;
        for (const auto& segment : line.segments)
        {
            lineGraphemeCount += segment.GetGraphemeCount() ;
        }

        POSITION_T lineStartInPara = line.linestart ;
        POSITION_T lineEndInPara = lineStartInPara + lineGraphemeCount ;

        // Check if caret falls within this line's range
        if (state.offsetInPara >= lineStartInPara && state.offsetInPara < lineEndInPara)
        {
            state.caretLine = &line ;
            break ;
        }
    }

    // If we didn't find the line, use last line in paragraph
    if (!state.caretLine)
    {
        state.caretLine = &state.paraLayout->lines.back() ;
    }

    // Handle empty line (no segments)
    if (state.caretLine->segments.empty())
    {
        // Empty line -- place caret at line start (no control codes to adjust)
        mCaretX = state.caretLine->pagex ;
        mCaretPrintX = state.caretLine->pagex ;
        mCaretLinePageX = state.caretLine->pagex ;
        mCaretY = state.caretLine->screeny - mScrollOffset ;
        mCaretWidth = DEFAULT_CARET_WIDTH ;
        mCaretHeight = mLayout->GetLineHeight() ;
        mCaretLine = state.caretLine->contentLineNumber ;
        mCaretPageNumber = state.caretLine->pagenumber ;
        mCaretPageY = state.caretLine->pagey ;
        mCaretLineDocPosition = state.caretLine->documentPosition ;
        mCaretOnPrintableLine = state.caretLine->isPrintable ;
        mCaretPageLineNumber = state.caretLine->pageLineNumber ;

        // Parse font descriptor for status bar (clears font info on empty line)
        // Skip on command/comment lines so the status bar retains the last text font
        static const sSegmentLayout emptySegment ;
        if (!state.paraLayout->isCommand && !state.paraLayout->isComment)
        {
            ParseFontDescriptor(emptySegment.font, *state.caretLine) ;
        }

        // Notify subclass hook about empty line caret (no segment data)
        OnCaretSegmentResolved(*state.caretLine, 0, emptySegment, 0, true) ;

        AdjustCaretYForPageMode(state.caretLine) ;
        SyncSiblingCaret() ;
        return true ;
    }

    return false ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  state [in/out] caret calculation state
///
/// @return nothing
///
/// @brief
/// Walks through segments and glyphs on the caret's line to find the
/// X position of the caret. Uses segment.startPosition + i to compare
/// against the caret's paragraph offset (handles hidden control codes
/// correctly). Also calculates glyph width for overwrite mode, parses
/// the font descriptor for the status bar, and fires
/// OnCaretSegmentResolved().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ResolveCaretGlyph(sCaretCalcState& state)
{
    state.caretX = state.caretLine->pagex ;  // Default to line start
    state.caretLayoutX = state.caretX ;
    state.caretSegmentHeight = 0 ;
    state.caretGlyphWidth = DEFAULT_CARET_WIDTH ;
    bool foundCaretPos = false ;

    for (size_t segIdx = 0; segIdx < state.caretLine->segments.size(); ++segIdx)
    {
        const auto& segment = state.caretLine->segments[segIdx];
        size_t graphemeCount = segment.GetGraphemeCount() ;
        for (size_t i = 0 ; i < graphemeCount ; ++i)
        {
            // Use segment's actual document position (paragraph-relative) instead
            // of a running counter -- correctly handles hidden control codes that
            // exist in the document but not in layout segments (SHOW_NONE mode)
            POSITION_T graphemeDocPos = segment.startPosition + static_cast<POSITION_T>(i) ;

            // Check if we've reached or passed the caret position
            if (graphemeDocPos >= state.offsetInPara)
            {
                // Found it! Use this glyph's X position and segment height
                // Display X: layout X plus the inline markers drawn before it
                state.caretLayoutX = state.caretLine->pagex + segment.position[i] ;
                state.caretX = state.caretLayoutX + state.caretLine->DecorationOffset(segIdx, i) ;
                state.caretSegmentHeight = segment.segmentheight ;

                // Calculate glyph width for overwrite mode (a tag: its badge)
                COORD_T tagWidth = segment.GetTagWidth(i) ;
                if (tagWidth > 0)
                {
                    state.caretGlyphWidth = tagWidth ;
                }
                else if (i + 1 < graphemeCount)
                {
                    state.caretGlyphWidth = segment.position[i + 1] - segment.position[i] ;
                }
                else
                {
                    // Last glyph in segment -- estimate from total width
                    state.caretGlyphWidth = segment.totalWidth - segment.position[i] ;
                }
                if (state.caretGlyphWidth <= 0)
                {
                    state.caretGlyphWidth = DEFAULT_CARET_WIDTH ;  // Fallback
                }

                // Parse font descriptor for status bar
                // Skip on command/comment lines so the status bar retains the last text font
                if (!state.paraLayout->isCommand && !state.paraLayout->isComment)
                {
                    ParseFontDescriptor(segment.font, *state.caretLine) ;
                }

                // Notify subclass hook with resolved segment position
                OnCaretSegmentResolved(*state.caretLine, segIdx, segment, i, false) ;

                foundCaretPos = true ;
                break ;
            }
        }

        if (foundCaretPos)
        {
            break ;
        }
    }

    // If we walked past all glyphs, caret is at end of line
    if (!foundCaretPos)
    {
        size_t lastSegIdx = state.caretLine->segments.size() - 1;
        const auto& lastSegment = state.caretLine->segments[lastSegIdx] ;
        // caret is after the line's last grapheme
        state.caretLayoutX = state.caretLine->pagex + state.caretLine->LayoutEndX() ;
        state.caretX = state.caretLayoutX + state.caretLine->DecorationWidth() ;
        state.caretGlyphWidth = DEFAULT_CARET_WIDTH ;
        state.caretSegmentHeight = lastSegment.segmentheight ;

        // Parse font descriptor for status bar
        // Skip on command/comment lines so the status bar retains the last text font
        if (!state.paraLayout->isCommand && !state.paraLayout->isComment)
        {
            ParseFontDescriptor(lastSegment.font, *state.caretLine) ;
        }

        // Notify subclass hook: caret is one past the last grapheme
        OnCaretSegmentResolved(*state.caretLine, lastSegIdx, lastSegment, lastSegment.GetGraphemeCount(), true) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  state [in] caret calculation state
///
/// @return nothing
///
/// @brief
/// Computes mCaretPrintX by subtracting widths of non-printing control
/// code glyphs (formatting markers like bold/italic toggles) that appear
/// before the caret position. Tabs and variables are NOT subtracted
/// because they occupy printed space.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::CalculatePrintX(const sCaretCalcState& state)
{
    mCaretPrintX = state.caretLayoutX ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  line [in] line structure to search
/// @param  targetX [in] target X coordinate in twips
///
/// @return document position (grapheme index) closest to target X
///
/// @brief
/// Finds the document position in a line closest to target X coordinate.
/// Used for sticky X support when moving caret up/down.
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorBase::FindPositionAtX(const sLineLayout* line, COORD_T targetX)
{
    // Guard: need document for position calculations
    if (!mDocument || !line)
    {
        return 0;
    }

    // Handle empty line (no segments)
    if (line->segments.empty())
    {
        return line->documentPosition;
    }

    // Walk through segments to find glyph closest to targetX
    POSITION_T posInLine = 0;
    COORD_T closestX = line->pagex;
    POSITION_T closestPos = 0;
    COORD_T closestDist = std::abs(targetX - closestX);

    for (const auto& segment : line->segments)
    {
        size_t graphemeCount = segment.GetGraphemeCount();
        for (size_t i = 0; i < graphemeCount; ++i)
        {
            COORD_T glyphX = line->pagex + segment.position[i];
            COORD_T dist = std::abs(glyphX - targetX);

            if (dist < closestDist)
            {
                closestX = glyphX;
                closestPos = posInLine;
                closestDist = dist;
            }

            posInLine++;
        }
    }

    // Convert line-relative position to document position
    return line->documentPosition + closestPos;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  startPos [in] starting position to search from
///
/// @return position at end of current word
///
/// @brief
/// Helper function to find the end position of the current word.
/// Used by DeleteWordRight().
///
/// @see cEditorBase::DeleteWordRight
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorBase::FindWordEnd(POSITION_T startPos)
{
    // Guard: need document
    if (!mDocument)
    {
        return startPos;
    }

    // Get text size
    POSITION_T textSize = mDocument->GetTextSize();
    if (startPos >= textSize)
    {
        return startPos;
    }

    // Use document's word end position to find end of current token
    // (word or whitespace run) without including trailing whitespace
    POSITION_T wordEnd = mDocument->GetWordEndPosition(startPos);

    return wordEnd;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  fontDescriptor [in] - Font descriptor string (e.g., "Times New Roman,8.5,-1,50,0,0,0,0,0")
/// @param  line [in] - Line containing the segment (for justification)
///
/// @return nothing
///
/// @brief
/// Parses font descriptor string and caches formatting information for status bar.
/// Called during rendering when a segment containing the caret is drawn.
///
/// Font descriptor format: "family,pointSize,styleHint,weight,italic,underline,..."
/// - Field [0] = family name
/// - Field [1] = point size (e.g., "8.5")
/// - Field [3] = weight (50=normal, 75=bold)
/// - Field [4] = italic (0 or 1)
/// - Field [5] = underline (0 or 1)
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::ParseFontDescriptor(const std::string& fontDescriptor, const sLineLayout& line)
{
    // Get justification from line
    if (line.center)
    {
        mStatusJust = JUST_CENTER;
    }
    else if (line.right)
    {
        mStatusJust = JUST_RIGHT;
    }
    else if (line.justify)
    {
        mStatusJust = JUST_JUST;
    }
    else
    {
        mStatusJust = JUST_LEFT;
    }

    // Parse font descriptor (pipe-delimited format)
    // Format: "FontName|Size|Bold|Italic|Underline|Superscript|Subscript"
    // Example: "Times New Roman|8.5|0|0|0|0|0"
    if (fontDescriptor.empty())
    {
        mStatusFont = "";
        mStatusBold = false;
        mStatusItalic = false;
        mStatusUnderline = false;
        return;
    }

    // Split descriptor on pipes
    std::vector<std::string> fields;
    std::string field;
    for (char ch : fontDescriptor)
    {
        if (ch == '|')
        {
            fields.push_back(field);
            field.clear();
        }
        else
        {
            field += ch;
        }
    }
    fields.push_back(field);  // Add last field

    // Need at least 5 fields to extract all information (name, size, bold, italic, underline)
    if (fields.size() >= 5)
    {
        // Field [0] = family name
        std::string family = fields[0];

        // Field [1] = point size (e.g., "8.5")
        std::string pointSize = fields[1];

        // Field [2] = bold (0 or 1)
        mStatusBold = (fields[2] == "1");

        // Field [3] = italic (0 or 1)
        mStatusItalic = (fields[3] == "1");

        // Field [4] = underline (0 or 1)
        mStatusUnderline = (fields[4] == "1");

        // Format as "Family PointSize" (e.g., "Times New Roman 8.5")
        mStatusFont = family + " " + pointSize;
    }
    else
    {
        // Not enough fields - use defaults
        mStatusFont = "";
        mStatusBold = false;
        mStatusItalic = false;
        mStatusUnderline = false;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Checks if the last 3 characters typed form an &X& variable pattern
/// (e.g., &@& for date, &#& for page number). If so, deletes the 3
/// characters and inserts a variable MARKER_CHAR in their place.
///
/// Called after each character insertion in InsertText().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::CheckAndReplaceVariable(void)
{
    if (!mDocument)
    {
        return;
    }

    // Need at least 3 characters behind cursor
    POSITION_T pos = mDocument->GetPosition();
    if (pos < 3)
    {
        return;
    }

    // Read the last 3 characters (pos is AFTER the just-inserted char)
    std::string ch3 = mDocument->GetCharNoAdvance(pos - 1);  // closing '&'
    std::string ch2 = mDocument->GetCharNoAdvance(pos - 2);  // variable char
    std::string ch1 = mDocument->GetCharNoAdvance(pos - 3);  // opening '&'

    // Check for &X& pattern
    if (ch1.size() != 1 || ch1[0] != '&')
    {
        return;
    }
    if (ch3.size() != 1 || ch3[0] != '&')
    {
        return;
    }
    if (ch2.size() != 1)
    {
        return;
    }

    eVariableType varType;
    if (!VariableTypeFromChar(ch2[0], varType))
    {
        return;  // Not a valid variable character
    }

    // Variable expansion is its own undo unit.
    CloseTypingGroup();
    mDocument->BeginUndoGroup();
    mDocument->Delete(pos - 3, 3);
    mDocument->SetPosition(pos - 3);
    mDocument->InsertVariable(varType);
    mDocument->EndUndoGroup();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] - the text to check (UTF-8 string, typically 1 grapheme)
///
/// @return true if text is CJK sentence/clause punctuation
///
/// @brief
/// Checks if the given text is CJK punctuation that should close the
/// undo typing group. This provides natural undo boundaries for languages
/// without word-separating spaces (Japanese, Chinese, Korean, Thai).
///
/// Includes: periods, commas, exclamation/question marks, closing quotes,
/// closing brackets - both full-width and ideographic variants.
///
/// This is called from InsertText() to close typing groups on CJK punctuation,
/// complementing the space check for Western languages.
///
/// @see InsertText()
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorBase::IsCJKPunctuation(const std::string& text)
{
    // CJK sentence-ending and clause-ending punctuation
    // These create natural undo boundaries in CJK text
    return text == "。" || text == "．" ||    // Period (ideographic / full-width)
           text == "、" || text == "，" ||    // Comma (ideographic / full-width)
           text == "！" || text == "？" ||    // Exclamation / Question (full-width)
           text == "；" || text == "：" ||    // Semicolon / Colon (full-width)
           text == "」" || text == "』" ||    // Closing quotation marks (CJK)
           text == "）" || text == "】" ||    // Closing brackets (full-width)
           text == "》" || text == "〉" ||    // Closing angle brackets
           text == "\xe2\x80\x99" ||          // Right single quote (U+2019)
           text == "\xe2\x80\x9d";            // Right double quote (U+201D)
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  pos [in] document position to check
/// @param  direction [in] direction of movement (-1 = left, +1 = right)
///
/// @return adjusted position in a visible paragraph
///
/// @brief
/// If the position is inside a hidden paragraph (dot command or comment
/// with no layout lines), scans in the given direction for the nearest
/// visible paragraph. Falls back to the opposite direction if needed.
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorBase::SkipHiddenParagraphs(POSITION_T pos, int direction)
{
    // Save original position in case we need to return it unchanged
    POSITION_T originalPos = pos;

    // Use the minimum of layout and document paragraph counts as safe upper bound
    // During shutdown, layout may have more cached paragraphs than the document
    PARAGRAPH_T maxPara = std::min(mLayout->GetNumberOfParagraphs(),
                                   mDocument->GetNumberofParagraphs());

    // Check if position is inside a hidden paragraph (dot command/comment)
    // Hidden paragraphs have no lines in the layout (lines.empty())
    PARAGRAPH_T para = mDocument->GetParagraphFromPosition(pos);
    if (para < 0 || para >= maxPara)
    {
        return pos;
    }

    const sParagraphLayout* paraLayout = mLayout->GetParagraphLayout(para);
    if (!paraLayout || !paraLayout->lines.empty())
    {
        return pos;  // Paragraph is visible -- no skipping needed
    }

    // Position is in a hidden paragraph -- skip to nearest visible one
    bool found = false;

    if (direction > 0)
    {
        // Scan forward for first visible paragraph
        for (PARAGRAPH_T s = para + 1; s < maxPara; s++)
        {
            const sParagraphLayout* sp = mLayout->GetParagraphLayout(s);
            if (sp && !sp->lines.empty())
            {
                POSITION_T start = 0;
                POSITION_T end = 0;
                mDocument->GetParagraphStartandEnd(s, start, end);
                pos = start;
                found = true;
                break;
            }
        }
    }
    else
    {
        // Scan backward for first visible paragraph
        for (PARAGRAPH_T s = para - 1; s >= 0; s--)
        {
            const sParagraphLayout* sp = mLayout->GetParagraphLayout(s);
            if (sp && !sp->lines.empty())
            {
                // Position at the last content position (before the \r)
                POSITION_T start = 0;
                POSITION_T end = 0;
                mDocument->GetParagraphStartandEnd(s, start, end);
                pos = (end > start) ? end - 1 : start;
                found = true;
                break;
            }
        }
    }

    if (!found)
    {
        // No visible paragraph in this direction -- try the other direction
        if (direction > 0)
        {
            for (PARAGRAPH_T s = para - 1; s >= 0; s--)
            {
                const sParagraphLayout* sp = mLayout->GetParagraphLayout(s);
                if (sp && !sp->lines.empty())
                {
                    POSITION_T start = 0;
                    POSITION_T end = 0;
                    mDocument->GetParagraphStartandEnd(s, start, end);
                    pos = (end > start) ? end - 1 : start;
                    found = true;
                    break;
                }
            }
        }
        else
        {
            for (PARAGRAPH_T s = para + 1; s < maxPara; s++)
            {
                const sParagraphLayout* sp = mLayout->GetParagraphLayout(s);
                if (sp && !sp->lines.empty())
                {
                    POSITION_T start = 0;
                    POSITION_T end = 0;
                    mDocument->GetParagraphStartandEnd(s, start, end);
                    pos = start;
                    found = true;
                    break;
                }
            }
        }
    }

    if (!found)
    {
        // No visible paragraphs at all -- return original position
        return originalPos;
    }

    return pos;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  pos [in] document position to check
/// @param  direction [in] direction of movement (-1 = left, +1 = right)
///
/// @return adjusted position past any hidden control codes
///
/// @brief
/// If the position is on a hidden formatting control code (MARKER_CHAR
/// for bold, italic, font, color, etc.), walks in the given direction
/// until reaching a visible character. HARD_RETURN and BOF/EOF are
/// natural boundaries that stop the walk.
///
/// Functional control codes (TAB, VARIABLE, raw byte, EOF) are not skipped -- the
/// caret can land on them because they have visible effects.
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorBase::SkipHiddenControlCodes(POSITION_T pos, int direction)
{
    POSITION_T textSize = mDocument->GetTextSize();

    // Walk in direction, skipping hidden MARKER_CHAR formatting codes
    while (pos >= 0 && pos < textSize)
    {
        std::string ch = mDocument->GetCharNoAdvance(pos);
        if (ch.empty() || ch[0] != MARKER_CHAR)
        {
            break;  // Normal character or HARD_RETURN -- stop here
        }

        // MARKER_CHAR -- check if this control code is functional
        // TABs, VARIABLEs and raw bytes are visible even in SHOW_NONE mode
        // EOF: caret lands ON the EOF marker (insert goes before it)
        eModifiers ctrl = mDocument->GetControlChar(pos);
        if (ctrl == STYLE_TAB || ctrl == STYLE_VARIABLE || ctrl == STYLE_RAW_BYTE || ctrl == STYLE_EOF)
        {
            break;  // Functional control codes -- caret can land here
        }

        // Hidden formatting code (bold, italic, font, etc.) -- step past it
        pos += direction;
    }

    // Edge case: walked backward to BOF but position 0 is still a hidden code
    // Reverse direction and search forward for first valid position
    if (pos <= 0)
    {
        pos = 0;
        std::string ch = mDocument->GetCharNoAdvance(pos);
        if (!ch.empty() && ch[0] == MARKER_CHAR)
        {
            eModifiers ctrl = mDocument->GetControlChar(pos);
            if (ctrl != STYLE_TAB && ctrl != STYLE_VARIABLE && ctrl != STYLE_RAW_BYTE && ctrl != STYLE_EOF)
            {
                // Position 0 is hidden -- walk forward
                while (pos < textSize)
                {
                    pos++;
                    ch = mDocument->GetCharNoAdvance(pos);
                    if (ch.empty() || ch[0] != MARKER_CHAR)
                    {
                        break;
                    }
                    ctrl = mDocument->GetControlChar(pos);
                    if (ctrl == STYLE_TAB || ctrl == STYLE_VARIABLE || ctrl == STYLE_RAW_BYTE || ctrl == STYLE_EOF)
                    {
                        break;
                    }
                }
            }
        }
    }

    // Edge case: walked past end of document -- clamp to EOF position
    if (pos >= textSize)
    {
        pos = textSize - 1;
        if (pos < 0)
        {
            pos = 0;
        }
    }

    return pos;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  newMode [in] the display mode about to be set
///
/// @return nothing
///
/// @brief
/// Virtual hook called before display mode changes. Base class does nothing.
/// GUI override uses this to auto-hide the reveal codes pane when leaving
/// page mode.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::OnBeforeDisplayModeChange(eDisplayMode /*newMode*/)
{
    // Base class: no-op. GUI override handles reveal codes auto-hide.
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  eDisplayMode newMode [in] the mode that was just set
///
/// @return nothing
///
/// @brief
/// Virtual hook called after display mode changes. Base class does nothing.
/// GUI override uses this to update menu labels (e.g. "Command Tags" vs
/// "Reveal Codes").
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::OnAfterDisplayModeChange(eDisplayMode /*newMode*/)
{
    // Base class: no-op. GUI override updates menu labels.
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Trigger background/idle layout. Base class does nothing.
/// GUI override fires QTimer::singleShot to kick off OnIdle().
/// Called on sibling editors after PerformPostCommandUpdate to ensure
/// paragraphs beyond the visible range get re-laid-out.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorBase::TriggerIdleLayout(void)
{
    // Base class: no-op. GUI override triggers background layout timer.
}


