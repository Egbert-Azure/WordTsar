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
 * @class cWSEditorCtrl
 * @brief wordstartui editor control implementation.
 * @author Gerald Brandt
 * @copyright GNU Affero General Public License v3.0
 *
 * Parallel of cTUIEditorCtrl for the wordstartui rendering toolkit. Provides
 * concrete overrides of all cEditorBase pure virtuals: viewport management,
 * scroll/caret handling, background incremental layout, and file I/O with
 * format detection (WordStar / RTF / DOCX / plain text). Colors are stored as
 * wordstartui::sColor. Dialog and message virtuals present real modal dialogs
 * through the iWSDialogHost that the application installs.
 */

#include "editorctrl.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <vector>

// TUI layout
#include "src/tui/layout/layout.h"
#include "src/core/utils/safefile.h"
#include "src/core/layout/layoutstructs.h"

// wordstartui dialogs and dialog host
#include "src/tui/dialogs/dialogs.h"
#include "src/tui/dialogs/dialoghost.h"

// Version info (About dialog)
#include "src/core/include/version.h"
#include "src/core/include/config.h"
#include "src/core/utils/config.h"
#include "src/core/utils/abouttext.h"

// Spell checking
#include "src/core/spellcheck/spellcheck.h"
#include "unicodelib.h"
#include "unicodelib_encodings.h"

// Print preview (PDF via Quartz/Core Text, backend-neutral)
#include "src/tui/print/tuiprintout.h"
#include "src/tui/editor/posix/runprogram.h"

// Input handlers (Strategy Pattern)
#include "src/input/macroengine.h"
#include "src/input/wordtsarinput.h"
#include "src/input/moderninput.h"

// File handlers
#include "src/files/wordstar/wordstarfile.h"
#include "src/files/rtffile.h"
#include "src/files/docxfile.h"
#include "src/files/textfile.h"

using wordstartui::MakeRgb;


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Constructor. Creates the document and layout, initializes the font
/// system, wires the listener, caches font metrics, and installs the
/// default WordStar input handler. Colors are initialized to the same RGB
/// values used by the editor control.
///
/////////////////////////////////////////////////////////////////////////////
cWSEditorCtrl::cWSEditorCtrl(cDocument* document)
    : cEditorBase()
    , mInput(nullptr)
    , mBGroundColour(MakeRgb(245, 245, 245))
    , mTextColour(MakeRgb(0, 0, 0))
    , mScrollbarBg(MakeRgb(122, 122, 122))
    , mScrollbarFg(MakeRgb(245, 245, 245))
    , mFlagBg(MakeRgb(0, 0, 0))
    , mFlagFg(MakeRgb(245, 245, 245))
    , mHighlightColour(MakeRgb(123, 198, 223))
    , mHighlightFgColour(MakeRgb(0, 0, 0))
    , mDotColour(MakeRgb(137, 212, 212))
    , mDotFgColour(MakeRgb(0, 0, 0))
    , mBlockColour(MakeRgb(188, 202, 232))
    , mBlockFgColour(MakeRgb(0, 0, 0))
    , mSearchColour(MakeRgb(50, 100, 200))
    , mSearchFgColour(MakeRgb(0, 0, 0))
    , mCommentColour(MakeRgb(252, 195, 138))
    , mCommentFgColour(MakeRgb(0, 0, 0))
    , mErrorColour(MakeRgb(207, 115, 111))
    , mErrorFgColour(MakeRgb(255, 255, 255))
    , mUnknownColour(MakeRgb(207, 137, 62))
    , mUnknownFgColour(MakeRgb(255, 255, 255))
    , mNotImplementedColour(MakeRgb(215, 206, 63))
    , mNotImplementedFgColour(MakeRgb(0, 0, 0))
    , mBoldColour(MakeRgb(0, 0, 180))
    , mBoldBgColour(MakeRgb(245, 245, 245))
    , mItalicColour(MakeRgb(0, 128, 128))
    , mItalicBgColour(MakeRgb(245, 245, 245))
    , mStrikethroughColour(MakeRgb(180, 0, 0))
    , mStrikethroughBgColour(MakeRgb(245, 245, 245))
    , mUnderlineColour(MakeRgb(128, 0, 128))
    , mUnderlineBgColour(MakeRgb(245, 245, 245))
    , mSuperscriptColour(MakeRgb(100, 100, 0))
    , mSuperscriptBgColour(MakeRgb(245, 245, 245))
    , mSubscriptColour(MakeRgb(0, 100, 100))
    , mSubscriptBgColour(MakeRgb(245, 245, 245))
    , mAlwaysFlag(true)
    , mTitle()
    , mLastMessage()
    , mTerminalRows(24)
    , mTerminalCols(80)
    , mChromeRows(3)
    , mViewFirstLine(0)
    , mViewRows(24)
    , mColumnWidth(0)
    , mLineHeightTwips(240)
    , mQuit(false)
    , mReturnToOpening(false)
    , mTermSupportsBold(true)
    , mTermSupportsItalic(true)
    , mTermSupportsUnderline(true)
    , mTermSupportsStrikethrough(true)
    , mCaretTimerRunning(false)
    , mInputMode(INPUT_WORDSTAR)
    , mRedrawHook(nullptr)
    , mHost(nullptr)
    , mClipboardTool(0)
{
    // wordstartui does not support page view mode (no pixel rendering)
    mPageModeSupported = false;
    mCenterView = false;

    // Create and own document and layout
    mDocument = (document != nullptr) ? document : new cDocument();
    mLayout = new cLayout();

    // Initialize TUI font system
    cLayout* tuiLayout = static_cast<cLayout*>(mLayout);
    tuiLayout->InitializeFontSystem();

    // Concrete monospace font so text mMeasurement is deterministic
    mLayout->SetDefaultFont("Courier New|12.0|0|0|0|0|0");

    // Connect layout to document
    mLayout->SetDocument(mDocument);

    // Register as listener for document change notifications
    mDocument->AddListener(this);

    // Cache the monospace column width
    mColumnWidth = mLayout->GetTextWidth("x");

    // Sync document ShowControl to display settings default
    mDocument->SetShowControl(mDisplaySettings.showControl);

    // Initialize background layout state
    mLayoutParagraph = 0;
    mLayoutInt = false;
    mLayoutRest = false;

    // Create input handler using Strategy Pattern
    SetInputMode(INPUT_WORDSTAR);

    // Initialize caret position
    CalculateCaretPosition();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Destructor. Stops timers and releases owned resources (input handler,
/// layout, document).
///
/////////////////////////////////////////////////////////////////////////////
cWSEditorCtrl::~cWSEditorCtrl(void)
{
    delete mNotePane;
    mNotePane = nullptr;
    delete mClosedNotePane;
    mClosedNotePane = nullptr;

    delete mInput;
    mInput = nullptr;

    if (mDocument)
    {
        mDocument->RemoveListener(this);
    }

    if (mLayout)
    {
        cLayout* tuiLayout = static_cast<cLayout*>(mLayout);
        tuiLayout->ShutdownFontSystem();
    }

    delete mLayout;
    mLayout = nullptr;

    delete mDocument;
    mDocument = nullptr;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  note  [in] document of the note (the pane editor deletes it)
/// @param  title [in] pane title (drawn by the app)
///
/// @return the note editor
///
/// @brief
/// Creates the note editor on note with this editor's font, code page,
/// measurement, control display, input and insert mode, help level, file
/// name, colours, terminal size and dialog host.
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase* cWSEditorCtrl::ShowNotePane(cDocument* note, const std::string& /*title*/)
{
    // The closed pane goes after the new one exists, so the app sees a new
    // address for the new pane
    cWSEditorCtrl* pane = new cWSEditorCtrl(note);
    delete mClosedNotePane;
    mClosedNotePane = nullptr;
    delete mNotePane;
    mNotePane = nullptr;

    pane->SetInputMode(mInputMode);
    pane->mInsertMode = mInsertMode;
    pane->mHelpLevel = mHelpLevel;
    pane->mHelpDisplay = mHelpDisplay;
    pane->mFileName = mFileName;
    pane->mFileDir = mFileDir;
    pane->mFileSet = mFileSet;
    pane->mShortName = mShortName;
    pane->mLongName = mLongName;
    pane->mAlwaysDot = mAlwaysDot;
    pane->mSoftSpaceDots = mSoftSpaceDots;
    pane->mSpellCheckLanguage = mSpellCheckLanguage;
    pane->mSpellCheckDotCommands = mSpellCheckDotCommands;
    pane->mAutoSaveIntervalSec = 0;
    if (pane->GetLayout() != nullptr)
    {
        pane->GetLayout()->SetHyphenationLanguage(mSpellCheckLanguage);
    }
    pane->SetCodePage(GetCodePage());
    pane->SetMeasurement(GetMeasurement());
    pane->SetShowControls(GetShowControls());
    pane->mAlwaysFlag = mAlwaysFlag;
    pane->mCenterView = false;

    pane->mBGroundColour = mBGroundColour;
    pane->mTextColour = mTextColour;
    pane->mScrollbarBg = mScrollbarBg;
    pane->mScrollbarFg = mScrollbarFg;
    pane->mFlagBg = mFlagBg;
    pane->mFlagFg = mFlagFg;
    pane->mHighlightColour = mHighlightColour;
    pane->mHighlightFgColour = mHighlightFgColour;
    pane->mDotColour = mDotColour;
    pane->mDotFgColour = mDotFgColour;
    pane->mBlockColour = mBlockColour;
    pane->mBlockFgColour = mBlockFgColour;
    pane->mSearchColour = mSearchColour;
    pane->mSearchFgColour = mSearchFgColour;
    pane->mCommentColour = mCommentColour;
    pane->mCommentFgColour = mCommentFgColour;
    pane->mErrorColour = mErrorColour;
    pane->mErrorFgColour = mErrorFgColour;
    pane->mUnknownColour = mUnknownColour;
    pane->mUnknownFgColour = mUnknownFgColour;
    pane->mNotImplementedColour = mNotImplementedColour;
    pane->mNotImplementedFgColour = mNotImplementedFgColour;
    pane->mBoldColour = mBoldColour;
    pane->mBoldBgColour = mBoldBgColour;
    pane->mItalicColour = mItalicColour;
    pane->mItalicBgColour = mItalicBgColour;
    pane->mStrikethroughColour = mStrikethroughColour;
    pane->mStrikethroughBgColour = mStrikethroughBgColour;
    pane->mUnderlineColour = mUnderlineColour;
    pane->mUnderlineBgColour = mUnderlineBgColour;
    pane->mSuperscriptColour = mSuperscriptColour;
    pane->mSuperscriptBgColour = mSuperscriptBgColour;
    pane->mSubscriptColour = mSubscriptColour;
    pane->mSubscriptBgColour = mSubscriptBgColour;
    pane->SetTermCapabilities(mTermSupportsBold, mTermSupportsItalic, mTermSupportsUnderline, mTermSupportsStrikethrough);

    pane->mTerminalRows = mTerminalRows;
    pane->mTerminalCols = mTerminalCols;
    pane->mChromeRows = mChromeRows;
    pane->mHost = mHost;
    pane->mPreferencesHook = mPreferencesHook;

    pane->SetFont(GetFont());
    pane->LayoutDocument(true);
    pane->CalculateCaretPosition();

    mNotePane = pane;
    return pane;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  pane [in] the note editor
///
/// @brief
/// Keeps the closed note editor until the next note opens or this editor
/// is destroyed: the key that closed it is still running.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::HideNotePane(cEditorBase* pane)
{
    if ((pane == nullptr) || (pane != mNotePane))
    {
        return;
    }
    delete mClosedNotePane;
    mClosedNotePane = mNotePane;
    mNotePane = nullptr;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  host [in] dialog host used to run modal dialogs (not owned)
///
/// @return nothing
///
/// @brief
/// Install the dialog host. All dialog methods route their modal UI through
/// this host; when it is null they do nothing.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetDialogHost(iWSDialogHost* host)
{
    mHost = host;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Trigger a redraw by invoking the redraw hook if one is installed.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::Repaint(void)
{
    if (mRedrawHook)
    {
        mRedrawHook();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T viewport height in twips
///
/// @brief
/// Convert editor rows to twips for viewport height. One terminal row maps
/// to one mLineHeightTwips unit of document height.
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cWSEditorCtrl::GetViewportHeight(void) const
{
    int editorRows = GetEditorRows();
    return static_cast<COORD_T>(editorRows) * mLineHeightTwips;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  delay [in] delay in milliseconds (unused)
///
/// @return nothing
///
/// @brief
/// No-op caret timer start. The wordstartui build runs a single-threaded
/// loop with no caret blink.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::StartCaretTimer(long /*delay*/)
{
    mCaretTimerRunning = true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// No-op caret timer stop.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::StopCaretTimer(void)
{
    mCaretTimerRunning = false;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Perform a coordinated visual update: caret position, scroll, repaint.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::PerformVisualUpdate(void)
{
    if (!mLayout || !mDocument)
    {
        return;
    }

    CalculateCaretPosition();
    ScrollIntoView();
    CalculateCaretPosition();   // Recalculate after scroll

    Repaint();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return PARAGRAPH_T - last visible paragraph number
///
/// @brief
/// Find the last visible paragraph based on the current scroll position and
/// viewport height. Used for incremental layout range calculation.
///
/////////////////////////////////////////////////////////////////////////////
PARAGRAPH_T cWSEditorCtrl::GetLastVisibleParagraph(void)
{
    if (!mLayout || !mDocument)
    {
        return 0;
    }

    COORD_T viewportTop = mScrollOffset;
    COORD_T viewportHeight = GetViewportHeight();
    COORD_T viewportBottom = viewportTop + viewportHeight;

    PARAGRAPH_T lastVisible = 0;

    // Clamp to minimum of layout and document counts. After cross-paragraph
    // deletes, layout may have stale entries beyond the document count.
    PARAGRAPH_T totalParagraphs = std::min(
        mLayout->GetNumberOfParagraphs(),
        mDocument->GetNumberofParagraphs());
    bool foundFirst = false;

    for (PARAGRAPH_T para = 0; para < totalParagraphs; ++para)
    {
        const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(para);
        if (!paragraph || paragraph->lines.empty())
        {
            continue;
        }

        const sLineLayout& firstLine = paragraph->lines.front();
        const sLineLayout& lastLine = paragraph->lines.back();

        if (lastLine.screeny >= viewportTop && firstLine.screeny <= viewportBottom)
        {
            if (!foundFirst)
            {
                mVisibleStart = para;
                foundFirst = true;
            }
            lastVisible = para;
        }
        else if (firstLine.screeny > viewportBottom)
        {
            break;
        }
    }

    return lastVisible;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  offset [in] new scroll offset in twips
///
/// @return nothing
///
/// @brief
/// Snap the scroll offset to the nearest line boundary at or below the
/// requested offset so the top of the viewport aligns to a document line,
/// then repaint.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetScrollOffset(COORD_T offset)
{
    if (mLayout && offset > 0)
    {
        LINE_T totalLines = mLayout->GetNumberOfLines();
        for (LINE_T i = 0; i < totalLines; ++i)
        {
            const sLineLayout* line = mLayout->GetLineByRawLineNumber(i);
            if (!line)
            {
                continue;
            }
            if (line->screeny == offset)
            {
                break;
            }
            if (line->screeny > offset)
            {
                if (i > 0)
                {
                    const sLineLayout* prev = mLayout->GetLineByRawLineNumber(i - 1);
                    if (prev)
                    {
                        offset = prev->screeny;
                    }
                }
                else
                {
                    offset = 0;
                }
                break;
            }
        }
    }

    cEditorBase::SetScrollOffset(offset);
    Repaint();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Keep the caret visible by adjusting the scroll offset. Scrolls up so the
/// caret line sits at the top when it is above the viewport, or advances the
/// top line downward until the caret line fits when it is below.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ScrollIntoView(void)
{
    if (!mLayout)
    {
        return;
    }

    // mCaretLine is a contentLineNumber; convert the caret's document position
    // to a rawLineNumber for the line lookup.
    LINE_T caretRawLine = mLayout->GetLineFromPosition(mCaretDocumentPosition);
    const sLineLayout* caretLine = mLayout->GetLineByRawLineNumber(caretRawLine);
    if (!caretLine)
    {
        return;
    }

    COORD_T viewportHeight = GetViewportHeight();

    // Caret line above viewport: scroll up so caret line sits at the top.
    if (caretLine->screeny < mScrollOffset)
    {
        cEditorBase::SetScrollOffset(caretLine->screeny);
        return;
    }

    // Caret line below viewport: scroll down by one line height until the
    // caret line's bottom fits within the viewport.
    COORD_T caretBottom = caretLine->screeny + mLineHeightTwips;
    if (caretBottom > mScrollOffset + viewportHeight)
    {
        COORD_T newOffset = caretBottom - viewportHeight;
        if (newOffset < 0)
        {
            newOffset = 0;
        }
        cEditorBase::SetScrollOffset(newOffset);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return cLayoutBase* - the layout engine
///
/// @brief
/// Expose the protected layout pointer for the view/app.
///
/////////////////////////////////////////////////////////////////////////////
cLayoutBase* cWSEditorCtrl::GetLayout(void) const
{
    return mLayout;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return cDocument* - the document model
///
/// @brief
/// Expose the document pointer for the view/app.
///
/////////////////////////////////////////////////////////////////////////////
cDocument* cWSEditorCtrl::GetDocument(void) const
{
    return mDocument;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return IInputHandler* - the active input handler
///
/// @brief
/// Expose the input handler for the view/app to route keystrokes.
///
/////////////////////////////////////////////////////////////////////////////
IInputHandler* cWSEditorCtrl::GetInput(void) const
{
    return mInput;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  mode [in] input mode to switch to
///
/// @return nothing
///
/// @brief
/// Set the keyboard input mode (Strategy Pattern). Builds the new handler
/// before releasing the old one so mInput is never null.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetInputMode(eInputMode mode)
{
    IInputHandler* newInput = nullptr;
    switch (mode)
    {
        case INPUT_WORDSTAR:
        {
            newInput = new cWordStarInput(this);
            break;
        }
        case INPUT_MODERN:
        {
            newInput = new cModernInput(this);
            break;
        }
        default:
        {
            newInput = new cWordStarInput(this);
            mode = INPUT_WORDSTAR;
            break;
        }
    }

    IInputHandler* oldInput = mInput;
    mInput = newInput;
    delete oldInput;

    mInputMode = mode;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return eInputMode - current input mode
///
/// @brief
/// Get the current keyboard input mode.
///
/////////////////////////////////////////////////////////////////////////////
eInputMode cWSEditorCtrl::GetInputMode(void) const
{
    return mInputMode;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Toggle horizontal centering of the editing pane (^O T). The host
/// (cWSWordTsar::DrawEditor/DrawRuler) reads IsCenterViewEnabled() each
/// frame to decide the pane's column offset -- no relayout is needed here,
/// this only affects where the already-laid-out content is drawn.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ToggleCenterView(void)
{
    mCenterView = !mCenterView;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  bool bold [in] terminal renders bold
/// @param  bool italic [in] terminal renders italic
/// @param  bool underline [in] terminal renders underline
/// @param  bool strikethrough [in] terminal renders strikethrough
///
/// @return nothing
///
/// @brief
/// Record which text attributes the terminal can render natively. Attributes
/// the terminal cannot render fall back to substitute colors.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetTermCapabilities(bool bold, bool italic, bool underline, bool strikethrough)
{
    mTermSupportsBold = bold;
    mTermSupportsItalic = italic;
    mTermSupportsUnderline = underline;
    mTermSupportsStrikethrough = strikethrough;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  firstLine [in] first visible line number
/// @param  rows [in] number of visible rows
///
/// @return nothing
///
/// @brief
/// Store the visible line range reported by the view.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetViewport(LINE_T firstLine, int rows)
{
    mViewFirstLine = firstLine;
    mViewRows = rows;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the raw line at the top of the view
///
/////////////////////////////////////////////////////////////////////////////
LINE_T cWSEditorCtrl::GetTopLine(void) const
{
    return mViewFirstLine;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  line [in] raw line to show at the top of the view
///
/// @brief
/// Sets the top line and moves the scroll offset and the visible range to
/// it. The offset is not clamped: page-break and line-spacing rows can need
/// a top line past the maximum in twips.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetTopLine(LINE_T line)
{
    mViewFirstLine = line;
    if ((mLayout != nullptr) && (line >= 0) && (line < mLayout->GetNumberOfLines()))
    {
        mScrollOffset = mLayout->GetLineScreenY(line);
        CalculateViewport();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Scrolls the view up by one line.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ScrollUp(void)
{
    if (mViewFirstLine > 0)
    {
        SetTopLine(mViewFirstLine - 1);
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Scrolls the view down by one line. The view keeps the last screen full.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ScrollDown(void)
{
    if ((mLayout != nullptr) && (mViewFirstLine + 1 < mLayout->GetNumberOfLines()))
    {
        SetTopLine(mViewFirstLine + 1);
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  rows [in] terminal height in rows
/// @param  cols [in] terminal width in columns
///
/// @return nothing
///
/// @brief
/// Update terminal dimensions and recalculate viewport.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetTerminalSize(int rows, int cols)
{
    mTerminalRows = rows;
    mTerminalCols = cols;

    CalculateViewport();
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  rows [in] number of rows used by UI chrome
///
/// @return nothing
///
/// @brief
/// Set the number of terminal rows used by UI chrome and recalculate the
/// viewport if the value changed.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetChromeRows(int rows)
{
    if (rows != mChromeRows)
    {
        mChromeRows = rows;
        CalculateViewport();
        CalculateCaretPosition();
        ScrollIntoView();
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return int - number of editor text rows
///
/// @brief
/// Editor rows are the terminal height minus the chrome rows, at least 1.
///
/////////////////////////////////////////////////////////////////////////////
int cWSEditorCtrl::GetEditorRows(void) const
{
    return std::max(1, mTerminalRows - mChromeRows);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return int - terminal height in rows
///
/// @brief
/// Get the current terminal height.
///
/////////////////////////////////////////////////////////////////////////////
int cWSEditorCtrl::GetTerminalRows(void) const
{
    return mTerminalRows;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return int - terminal width in columns
///
/// @brief
/// Get the current terminal width.
///
/////////////////////////////////////////////////////////////////////////////
int cWSEditorCtrl::GetTerminalCols(void) const
{
    return mTerminalCols;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return int - text area width in columns
///
/// @brief
/// Terminal width minus the indicator column(s). When the indicator column
/// is hidden it is reclaimed for the text area.
///
/////////////////////////////////////////////////////////////////////////////
int cWSEditorCtrl::GetTextAreaCols(void) const
{
    bool showInd = mAlwaysFlag || (GetShowControls() == SHOW_ALL);
    int offset = 1;
    if (showInd)
    {
        offset = 2;
    }
    return std::max(1, mTerminalCols - offset);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - cached column width in twips
///
/// @brief
/// Return the cached monospace column width, falling back to 120 twips if
/// it has not been measured.
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cWSEditorCtrl::GetColumnWidth(void) const
{
    if (mColumnWidth > 0)
    {
        return mColumnWidth;
    }
    return 120;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - twips per terminal column
///
/// @brief
/// One terminal column equals one monospace character, so twips-per-column
/// is the cached column width.
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cWSEditorCtrl::GetTwipsPerColumn(void) const
{
    return GetColumnWidth();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - line height in twips
///
/// @brief
/// Get the fixed line height used by the viewport calculation.
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cWSEditorCtrl::GetLineHeightTwips(void) const
{
    return mLineHeightTwips;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  hook [in] callback invoked by Repaint
///
/// @return nothing
///
/// @brief
/// Install a redraw hook that Repaint invokes to refresh the screen.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetRedrawHook(std::function<void()> hook)
{
    mRedrawHook = hook;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Force a full relayout, clear the dirty flag, and repaint.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::RelayoutAndRedraw(void)
{
    LayoutDocument(true);
    ResetDocumentDirty();
    Repaint();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if more paragraphs remain to lay out
///
/// @brief
/// Lay out a budget of paragraphs during idle time, advancing a running
/// counter. Rewinds to the earliest dirty paragraph when the document has
/// changed. Clears the dirty flag when the pass completes.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::IdleLayout(void)
{
    if (!mLayout || !mDocument)
    {
        return false;
    }

    // Rewind if document changed before the current position
    if (mDocumentDirty)
    {
        if (mDirtyFromParagraph < mLayoutParagraph)
        {
            mLayoutParagraph = mDirtyFromParagraph;
        }
        mDocumentDirty = false;
    }

    PARAGRAPH_T totalParagraphs = mDocument->GetNumberofParagraphs();

    if (mLayoutParagraph >= totalParagraphs)
    {
        ResetDocumentDirty();
        mLayoutRest = false;
        return false;
    }

    // Lay out a fixed budget of paragraphs this pass
    constexpr PARAGRAPH_T LAYOUT_BUDGET = 20;
    PARAGRAPH_T done = 0;
    while (mLayoutParagraph < totalParagraphs && done < LAYOUT_BUDGET)
    {
        mLayout->LayoutParagraph(mLayoutParagraph);
        mLayoutParagraph++;
        done++;
    }

    if (mLayoutParagraph >= totalParagraphs)
    {
        ResetDocumentDirty();
        mLayoutRest = false;
        return false;
    }

    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if background layout has more work
///
/// @brief
/// Report whether background layout has not yet reached the end of the
/// document.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::HasPendingLayout(void) const
{
    if (!mDocument)
    {
        return false;
    }

    // A pending edit (mDocumentDirty) needs re-layout even when the background
    // layout counter has already reached the end.
    if (mDocumentDirty)
    {
        return true;
    }

    return mLayoutParagraph < mDocument->GetNumberofParagraphs();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true while background layout has work (HasPendingLayout())
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::IsIdleLayoutRunning(void) const
{
    return HasPendingLayout();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  first [out] paragraph of the view's first line
/// @param  last  [out] paragraph of the last line the view's rows can hold
///
/// @return nothing
///
/// @brief
/// The paragraphs in the window from the line range the view reported
/// with SetViewport().
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::GetParagraphsOnScreen(PARAGRAPH_T& first, PARAGRAPH_T& last)
{
    first = 0;
    last = 0;
    if (!mLayout)
    {
        return;
    }

    LINE_T total = mLayout->GetNumberOfLines();
    if (total <= 0)
    {
        return;
    }

    LINE_T top = std::min(std::max(mViewFirstLine, LINE_T(0)), total - 1);
    LINE_T bottom = std::min(top + std::max(mViewRows, 1) - 1, total - 1);
    PARAGRAPH_T topPara = mLayout->GetParagraphFromLine(top);
    PARAGRAPH_T bottomPara = mLayout->GetParagraphFromLine(bottom);
    if (topPara >= 0)
    {
        first = topPara;
    }
    last = std::max(bottomPara, first);
}


// =========================================================================
// Undo / Redo
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// ^OD: command tags on (SHOW_ALL) or off (TagsOffShowControl()), and
/// relayout, since showing/hiding control codes changes the layout.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ToggleShowControl(void)
{
    if (!mLayout)
    {
        return;
    }

    SetShowControls((mLayout->GetShowControl() == SHOW_ALL) ? TagsOffShowControl() : SHOW_ALL);
    LayoutWholeDocument();
    Repaint();
}


// =========================================================================
// File operations
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @param  force [in] force complete relayout
///
/// @return nothing
///
/// @brief
/// Lay out the document. When forced, lays out the whole document; otherwise
/// lays out just the first visible range.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::LayoutDocument(bool force)
{
    if (!mLayout || !mDocument)
    {
        return;
    }

    if (force)
    {
        LayoutWholeDocument();
        mLayoutParagraph = mDocument->GetNumberofParagraphs();
        mChangedSinceUpdate = false;
    }
    else
    {
        PARAGRAPH_T totalParas = mDocument->GetNumberofParagraphs();
        for (PARAGRAPH_T para = 0; para < totalParas && para < 10; ++para)
        {
            mLayout->LayoutParagraph(para);
        }
        mLayoutParagraph = std::min(totalParas, static_cast<PARAGRAPH_T>(10));
        if (mLayoutParagraph >= totalParas)
        {
            mLayoutInt = false;
            mLayoutRest = false;
        }
    }

    // Column width is the width of "x" in the default font
    mColumnWidth = mLayout->GetTextWidth("x", mLayout->GetDefaultFont());
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] path to file to load
///
/// @return bool - true if loaded successfully
///
/// @brief
/// Load a file. Detects the file type from content/extension and delegates
/// to the appropriate handler. Loads synchronously (no progress thread).
/// Resets editor state after a successful load. A failed load leaves an
/// empty untitled document and shows an error. A damaged WordStar file
/// shows DamagedLoadMessage() and saves through Save As.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::LoadFile(const std::string& filename)
{
    if (filename.empty() || IsNoteEditor())
    {
        return false;
    }

    std::filesystem::path filepath = std::filesystem::absolute(filename);

    // Detect file type using each handler's CheckType()
    cFile* fileReader = nullptr;
    bool loadedAsText = false;
    bool loadedAsExport = false;

    cWordstarFile wsCheck(this);
    cRTFFile rtfCheck(this);
    cDOCXFile docxCheck(this);

    cWordstarFile* wsReader = nullptr;
    if (wsCheck.CheckType(filename))
    {
        wsReader = new cWordstarFile(this);
        fileReader = wsReader;
    }
    else if (rtfCheck.CheckType(filename))
    {
        fileReader = new cRTFFile(this);
        loadedAsExport = true;
    }
    else if (docxCheck.CheckType(filename))
    {
        fileReader = new cDOCXFile(this);
        loadedAsExport = true;
    }
    else
    {
        fileReader = new cTextFile(this);
        loadedAsText = true;
    }

    // A Word or RTF name is an original whatever reader its content needs
    std::string ext = filepath.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
        [](unsigned char c) { return std::tolower(c); });
    if ((ext == ".docx") || (ext == ".rtf"))
    {
        loadedAsExport = true;
    }

    // Clear the current document before loading new content -- otherwise the
    // new file's content is inserted into whatever the current document
    // already contains (at its current cursor position), "merging" the two
    // documents together instead of replacing one with the other. This must
    // run before the dirty-flag save below so a freshly loaded document
    // always ends up not-dirty, regardless of the previous document's state.
    if (mDocument)
    {
        mDocument->Clear();
    }

    // Block idle layout during file loading
    mDocument->SetLoading(true);

    // Show the load-progress overlay. Only the WordStar reader reports
    // incremental progress; for other formats the box appears at 0% and
    // clears when the (blocking) load returns.
    mLoadingFileName = filepath.filename().string();
    if (mHost != nullptr)
    {
        mHost->HostShowLoadProgress(mLoadingFileName, 0);
    }

    // Load synchronously
    bool success = fileReader->LoadFile(filename);
    bool damaged = (wsReader != nullptr) && (wsReader->GetDamage().empty() == false);
    bool skippedRecords = (wsReader != nullptr) && (wsReader->HasSkippedRecords() == true);

    if (mHost != nullptr)
    {
        mHost->HostHideLoadProgress();
    }

    // Re-enable idle layout
    mDocument->SetLoading(false);

    // A text file saves with the line ending and the tail it was opened with
    if (success && loadedAsText)
    {
        mDocument->SetLineEnding(static_cast<cTextFile*>(fileReader)->GetLineEnding());
        mDocument->SetTextTail(static_cast<cTextFile*>(fileReader)->GetTextTail());
    }

    std::vector<std::string> openLosses = fileReader->GetImportLosses();
    std::string loadError = fileReader->GetLoadError();
    delete fileReader;

    if (success)
    {
        SetScrollOffset(0);

        if (mDocument)
        {
            mDocument->UnsetBlock();
            mDocument->SetPosition(0);
            mDocument->ClearUndoHistory();
            mDocument->SetTextFile(loadedAsText);
            MarkDocumentSaved();
        }

        LoadFileState(filename);

        LayoutDocument(true);

        CalculateCaretPosition();
        ScrollIntoView();
        Repaint();

        mFileName = filepath.filename().string();
        mFileDir = filepath.parent_path().string();
        mFileSet = true;
        mNeedsWordStarName = loadedAsExport || damaged;
        mLoadedDamaged = damaged;

        mLayout->SetFilename(mFileName);
        mLayout->SetFileDir(mFileDir);

        SetTitle(mFileName);

        mBackupFileName = BackupNameFor(filepath.string());
        std::string keptBackup = KeepNewerBackup(filepath.string());

        RecordRecentFile(filepath.string());
        NoteLoadedFile(filepath.string(), damaged);
        NoteSkippedRecords(skippedRecords);

        if (keptBackup.empty() == false)
        {
            ShowMessage("Backup Kept", KeptBackupMessage(keptBackup));
        }

        if (damaged == true)
        {
            ShowMessage("Damaged File", DamagedLoadMessage());
        }

        if (openLosses.empty() == false)
        {
            ShowOpenLosses(filename, openLosses);
        }
    }
    else
    {
        ResetAfterFailedLoad();
        Repaint();
        ShowError("Error", OpenFailedMessage(filepath.string(), loadError));
    }

    return success;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] path to file to insert
///
/// @return bool - true if inserted successfully
///
/// @brief
/// Insert a file's content at the cursor, into the document already open --
/// real WordStar 7's ^KR / Insert > File. Detects file type the same way
/// LoadFile() does, but skips LoadFile()'s Clear() and cursor/state reset:
/// each file reader's own LoadFile() is just a sequence of cDocument::Insert()
/// calls, so run against the document exactly as it is now, it inserts here
/// instead of replacing it.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::InsertFileAtCursor(const std::string& filename)
{
    if (filename.empty())
    {
        return false;
    }

    if (!mDocument)
    {
        return false;
    }

    std::filesystem::path filepath = std::filesystem::absolute(filename);

    cFile* fileReader = nullptr;

    cWordstarFile wsCheck(this);
    cRTFFile rtfCheck(this);
    cDOCXFile docxCheck(this);

    if (wsCheck.CheckType(filename))
    {
        fileReader = new cWordstarFile(this);
    }
    else if (rtfCheck.CheckType(filename))
    {
        fileReader = new cRTFFile(this);
    }
    else if (docxCheck.CheckType(filename))
    {
        fileReader = new cDOCXFile(this);
    }
    else
    {
        cTextFile* textReader = new cTextFile(this);
        textReader->SetRawBytes(mDocument->IsTextFile());
        fileReader = textReader;
    }

    CloseTypingGroup();
    mDocument->BeginFileInsert();

    mLoadingFileName = filepath.filename().string();
    if (mHost != nullptr)
    {
        mHost->HostShowLoadProgress(mLoadingFileName, 0);
    }

    POSITION_T sizeBefore = mDocument->GetTextSize();
    bool success = fileReader->LoadFile(filename);
    bool partial = (success == false) && (mDocument->GetTextSize() != sizeBefore);

    if (mHost != nullptr)
    {
        mHost->HostHideLoadProgress();
    }

    mDocument->EndFileInsert();

    std::string loadError = fileReader->GetLoadError();
    delete fileReader;

    if (success || partial)
    {
        LayoutDocument(true);
        CalculateCaretPosition();
        ScrollIntoView();
        Repaint();
    }
    if (success == false)
    {
        ShowError("Error", InsertFailedMessage(filepath.string(), loadError, partial));
    }

    return success;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  percent [in] load progress 0..100
///
/// @return nothing
///
/// @brief
/// File-load progress callback (invoked by the file readers via
/// cFile::UpdateProgress). Updates the host's load-progress overlay.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::FileIOProgress(int percent)
{
    if (mHost != nullptr)
    {
        mHost->HostShowLoadProgress(mLoadingFileName, percent);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] path to file to save to
///
/// @return bool - true if saved successfully
///
/// @brief
/// Save the document. Detects the format from the extension and delegates to
/// the appropriate handler. An extension with no known format keeps the
/// format of the last load or successful save: text for a document loaded or
/// saved as text, otherwise WordStar 7. Also writes a WordStar backup. A
/// save to .rtf or .docx exports a copy and leaves the document as it was.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::SaveFile(const std::string& filename)
{
    // A note editor writes its note into the document instead
    if (IsNoteEditor())
    {
        CloseNote(true);
        return true;
    }
    return SaveFileImpl(filename, false);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] path to save to
/// @param  silent   [in] suppress interactive warning dialogs (e.g. lossy
///                       character warnings) -- used for crash-path
///                       emergency saves where the terminal may already be
///                       torn down and a blocking dialog would hang
///
/// @return bool - true on success
///
/// @brief
/// Shared implementation behind SaveFile() and EmergencySaveFile(). A
/// failed save shows SaveFailedMessage().
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::SaveFileImpl(const std::string& filename, bool silent)
{
    if (filename.empty() || !mDocument)
    {
        return false;
    }

    std::filesystem::path filepath = std::filesystem::absolute(filename);
    std::string ext = filepath.extension().string();

    std::transform(ext.begin(), ext.end(), ext.begin(),
        [](unsigned char c) { return std::tolower(c); });

    cFile* fileWriter = nullptr;
    bool savesAsText = false;
    bool isExport = false;

    if (ext == ".ws" || ext == ".ws7" || ext == ".ws4")
    {
        fileWriter = new cWordstarFile(this);
    }
    else if (ext == ".rtf")
    {
        fileWriter = new cRTFFile(this);
        isExport = true;
    }
    else if (ext == ".docx")
    {
        fileWriter = new cDOCXFile(this);
        isExport = true;
    }
    else if (ext == ".txt" || mDocument->IsTextFile())
    {
        fileWriter = new cTextFile(this);
        savesAsText = true;
    }
    else
    {
        fileWriter = new cWordstarFile(this);
    }

    fileWriter->SetSilent(silent);

    // A format that leaves out part of the document asks first
    if (silent == false)
    {
        std::vector<std::string> losses;
        fileWriter->CheckSave(losses);
        if (losses.empty() == false && AskSaveLosses(filename, losses) == false)
        {
            delete fileWriter;
            return false;
        }
    }

    POSITION_T docSize = mDocument->GetTextSize();
    safefile::ClearFolderFailure();
    bool success = fileWriter->SaveFile(filename, docSize);

    delete fileWriter;

    if (success)
    {
        // The format written is the format of the next save to an unknown
        // extension; an export format leaves it unchanged
        if (isExport == false)
        {
            mDocument->SetTextFile(savesAsText);
        }

        // A text save or an export keeps the text tail
        if (savesAsText == false && isExport == false)
        {
            mDocument->SetTextTail("");
        }

        // An export is a copy: name, folder, title, recent files and backup stay
        if (isExport == true)
        {
            SetStatusMessage("Exported to " + filepath.filename().string(), false, 60);
            return true;
        }

        mFileName = filepath.filename().string();
        mFileDir = filepath.parent_path().string();
        if (silent == false)
        {
            mFileSet = true;
            mNeedsWordStarName = false;
            RemoveRecoveryFile();
        }
        mLayout->SetFilename(mFileName);
        mLayout->SetFileDir(mFileDir);

        if (silent == false)
        {
            RecordRecentFile(filepath.string());
        }

        SetTitle(mFileName);

        mBackupFileName = BackupNameFor(filepath.string());

        WriteBackup();

        SaveFileState(filename);
    }
    else
    {
        ShowError("Error", SaveFailedMessage(filename));
    }

    return success;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] optional crash message to log to stderr
///
/// @return nothing
///
/// @brief
/// Emergency save on a fatal error or a termination signal: writes the
/// recovery file of a modified document (EmergencyRecoverySave()), offered
/// at the next start. An open note is first written into the document
/// without a dialog (CloseNote quiet). A note editor saves the document it
/// edits a note of.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::EmergencySaveFile(char *text)
{
    if (mNoteOwner != nullptr)
    {
        mNoteOwner->EmergencySaveFile(text);
        return;
    }
    if (IsNoteOpen())
    {
        try
        {
            CloseNote(true, true);
        }
        catch (const std::exception&)
        {
        }
    }

    if (EmergencyRecoverySave() == false)
    {
        return;
    }

    if (text)
    {
        fprintf(stderr, "Emergency save: %s\n", text);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Periodic auto-save. Writes the document to its -bak backup file in
/// WordStar format when it changed since the last save, load or backup.
/// Called from the host's frame loop on the configured interval. Skips
/// documents with no backup name or no change since then.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::AutoSaveBackup(void)
{
    if (mBackupFileName.empty() == true)
    {
        return;
    }

    if (BackupNeeded() == false)
    {
        return;
    }

    SetStatusMessage("Saving backup...", true, 30);

    bool success = WriteBackup();

    mDocument->ShrinkToFit();
    if (mLayout != nullptr)
    {
        mLayout->ShrinkToFit();
    }

    if (success == true)
    {
        SetStatusMessage("Backup saved", false, 30);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if the backup file was written
///
/// @brief
/// Write the document to BackupTarget() in WordStar format. On failure,
/// show "Backup save failed" with the backup path on the status bar.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::WriteBackup(void)
{
    std::string target = BackupTarget();
    cWordstarFile backupWriter(this);
    backupWriter.SetSilent(true);
    bool success = backupWriter.SaveFile(target, mDocument->GetTextSize());

    if (success == true)
    {
        NoteBackupWritten();
    }
    else
    {
        SetStatusMessage("Backup save failed: " + target, false, 300, true);
    }

    return success;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return std::string - empty (no file dialog yet)
///
/// @brief
/// Prompt for a file to open via the file browser dialog; returns the chosen
/// path or empty on cancel.
///
/////////////////////////////////////////////////////////////////////////////
std::string cWSEditorCtrl::PromptForLoadFile(void)
{
    if (mHost == nullptr)
    {
        return "";
    }

    std::string startDir = mFileDir;
    if (startDir.empty() == true)
    {
        startDir = ".";
    }

    std::string result;
    if (wsdialogs::FileBrowser(mHost, "Open File", false, startDir, result) == true)
    {
        return result;
    }

    return "";
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return std::string - empty (no file dialog yet)
///
/// @brief
/// Prompt for a file to save to via the file browser dialog; returns the chosen
/// path or empty on cancel. An existing file other than the document's own
/// is replaced only after MayWriteSaveAsTarget() asks.
///
/////////////////////////////////////////////////////////////////////////////
std::string cWSEditorCtrl::PromptForSaveFile(void)
{
    if (mHost == nullptr)
    {
        return "";
    }

    std::string startDir = mFileDir;
    if (startDir.empty() == true)
    {
        startDir = ".";
    }

    // A Word or RTF original offers NAME.ws
    std::string suggestion = SaveAsSuggestion();
    std::string startName;
    if (suggestion.empty() == false)
    {
        startName = std::filesystem::path(suggestion).filename().string();
    }

    std::string result;
    if (wsdialogs::FileBrowser(mHost, "Save File", true, startDir, result, startName) == false)
    {
        return "";
    }

    if (MayWriteSaveAsTarget(result) == false)
    {
        return "";
    }

    return result;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  asciiFormat [in,out] - Copy in ASCII Format box state
/// @param  asciiLocked [in]     - the box cannot be changed
///
/// @return the chosen file name, empty if cancelled
///
/// @brief
/// ^KW file prompt: the Write Block dialog. A relative name is taken from
/// the document's folder.
///
/////////////////////////////////////////////////////////////////////////////
std::string cWSEditorCtrl::PromptForWriteBlockFile(bool& asciiFormat, bool asciiLocked)
{
    if (mHost == nullptr)
    {
        return "";
    }

    std::string name;
    if (wsdialogs::WriteBlockDialog(mHost, name, asciiFormat, asciiLocked) == false)
    {
        return "";
    }

    std::filesystem::path path(name);
    if ((path.is_relative() == true) && (mFileDir.empty() == false))
    {
        path = std::filesystem::path(mFileDir) / path;
    }
    return path.string();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true when it may close (unmodified, Don't Save, or saved);
///                false on Cancel, a cancelled name prompt or a failed save
///
/// @brief
/// Confirm closing a modified document.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::CloseEvent(void)
{
    if ((mDocument == nullptr) || (mDocument->IsModified() == false))
    {
        return true;
    }

    if (mHost == nullptr)
    {
        return true;
    }

    int choice = wsdialogs::ThreeChoice(mHost, "Close",
                                        "The document has unsaved changes.",
                                        "Save", "Don't Save", "Cancel");

    if (choice == 0)
    {
        std::string filename = CurrentSavePath();
        if (filename.empty() == true)
        {
            filename = PromptForSaveFile();
            if (filename.empty() == true)
            {
                return false;
            }
        }

        bool saved = SaveFile(filename);
        if (saved == false || IsExportName(filename) == true)
        {
            return false;
        }
        MarkDocumentSaved();
        return true;
    }
    else if (choice == 1)
    {
        return true;
    }

    return false;
}


// =========================================================================
// Dialog / message operations
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @param  command [in] name of the unimplemented command
///
/// @return nothing
///
/// @brief
/// Report that a command is not yet implemented.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::NotImplemented(const std::string& command)
{
    ShowMessage("Not Implemented", command + " is not yet implemented");
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  command [in] name of the invalid command
///
/// @return nothing
///
/// @brief
/// Report that an invalid command was entered.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::InvalidCommand(const std::string& command)
{
    ShowMessage("Invalid Command", command);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] window/document title
///
/// @return nothing
///
/// @brief
/// Store the window title for the app to display.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetTitle(const std::string& title)
{
    mTitle = title;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] error dialog title
/// @param  message [in] error message
///
/// @return nothing
///
/// @brief
/// Display an error message as a modal dialog; held for
/// ShowPendingMessages() while the host cannot run one.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ShowError(const std::string& title, const std::string& message)
{
    if (!mHost)
    {
        return;
    }
    if (mHost->HostCanRunModal() == false)
    {
        mPendingMessages.push_back({ "ERROR: " + title, message });
        return;
    }
    wsdialogs::MessageBox(mHost, "ERROR: " + title, message);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] message title
/// @param  message [in] message text
///
/// @return nothing
///
/// @brief
/// Display an informational message as a modal dialog; held for
/// ShowPendingMessages() while the host cannot run one.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ShowMessage(const std::string& title, const std::string& message)
{
    if (MacroAcknowledges() == true)
    {
        return;
    }
    if (!mHost)
    {
        return;
    }
    if (mHost->HostCanRunModal() == false)
    {
        mPendingMessages.push_back({ title, message });
        return;
    }
    wsdialogs::MessageBox(mHost, title, message);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show, in order, the messages ShowError() and ShowMessage() held while
/// the host could not run a dialog.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ShowPendingMessages(void)
{
    if ((mHost == nullptr) || (mHost->HostCanRunModal() == false) || mPendingMessages.empty())
    {
        return;
    }
    std::vector<std::pair<std::string, std::string>> pending;
    pending.swap(mPendingMessages);
    for (const std::pair<std::string, std::string>& message : pending)
    {
        wsdialogs::MessageBox(mHost, message.first, message.second);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  entries [in]  the recovery files, newest first
/// @param  index   [out] the entry the answer is for
///
/// @return the start-up recovery dialog's answer; without a dialog host
///         that can run a modal, the answer of cEditorBase::AskRecovery()
///
/////////////////////////////////////////////////////////////////////////////
recoveryfile::eAction cWSEditorCtrl::AskRecovery(std::vector<recoveryfile::sEntry>& entries, size_t& index)
{
    if ((mHost == nullptr) || (mHost->HostCanRunModal() == false))
    {
        return cEditorBase::AskRecovery(entries, index);
    }
    return wsdialogs::RecoveryDialog(mHost, entries, index);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] dialog title
/// @param  question [in] yes/no question
///
/// @return bool - true for yes, false for no
///
/// @brief
/// Ask the user a yes/no question via a modal dialog. Defaults to no when
/// no dialog host is available. No is focused for AskReplaceFile().
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::AskYesNo(const std::string& title, const std::string& question)
{
    bool yes = false;
    if (MacroAnswersQuestion(yes) == true)
    {
        return yes;
    }
    if (!mHost)
    {
        return false;
    }
    return wsdialogs::YesNo(mHost, title, question, mAskingReplaceFile);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file about to be saved
/// @param  losses   [in] what its format leaves out
///
/// @return true to save; true without a dialog host
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::AskSaveLosses(const std::string& filename, const std::vector<std::string>& losses)
{
    if (!mHost)
    {
        return true;
    }
    return cEditorBase::AskSaveLosses(filename, losses);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  name [in] name of the modified document
///
/// @return the answer: Save, Don't Save or Cancel; Cancel without a dialog
///         host
///
/// @brief
/// "Save changes to NAME first?" with Save focused; Esc is Cancel.
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase::eSaveChoice cWSEditorCtrl::AskSaveChanges(const std::string& name)
{
    if (!mHost)
    {
        return eSaveChoice::Cancel;
    }

    int choice = wsdialogs::ThreeChoice(mHost, "Save File", "Save changes to " + name + " first?",
                                        "Save", "Don't Save", "Cancel");
    if (choice == 0)
    {
        return eSaveChoice::Save;
    }
    if (choice == 1)
    {
        return eSaveChoice::DontSave;
    }
    return eSaveChoice::Cancel;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] dialog title
/// @param  label [in] prompt text
///
/// @return the entered text without spaces and tabs at both ends, empty if
///         cancelled or there is no dialog host
///
/////////////////////////////////////////////////////////////////////////////
std::string cWSEditorCtrl::PromptText(const std::string& title, const std::string& label)
{
    std::string value;
    if ((!mHost) || (wsdialogs::InputBox(mHost, title, label, value) == false))
    {
        return std::string();
    }
    return cMacroStore::TrimName(value);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] dialog title
/// @param  items [in] choices
///
/// @return the chosen item, empty if cancelled or there is no dialog host
///
/////////////////////////////////////////////////////////////////////////////
std::string cWSEditorCtrl::ChooseFromList(const std::string& title, const std::vector<std::string>& items)
{
    std::string selected;
    if ((!mHost) || (wsdialogs::ChooseFromListDialog(mHost, title, items, selected) == false))
    {
        return std::string();
    }
    return selected;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Display the status dialog with version and memory usage statistics.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::About(void)
{
    if (!mHost)
    {
        return;
    }

    auto formatBytes = [](size_t bytes) -> std::string
    {
        if (bytes < 1024)
        {
            return std::to_string(bytes) + " B";
        }
        else if (bytes < 1024 * 1024)
        {
            return std::to_string(bytes / 1024) + "." +
                   std::to_string((bytes % 1024) * 10 / 1024) + " KB";
        }
        else
        {
            return std::to_string(bytes / (1024 * 1024)) + "." +
                   std::to_string((bytes % (1024 * 1024)) * 10 / (1024 * 1024)) + " MB";
        }
    };

    auto formatUsedAlloc = [&](size_t used, size_t alloc) -> std::string
    {
        return formatBytes(used) + " / " + formatBytes(alloc);
    };

    std::string info = std::string("WordTsar ") + FULLVERSION_STRING;

    if (mDocument && mLayout)
    {
        auto docMem = mDocument->GetMemoryUsage();
        auto layMem = mLayout->GetMemoryUsage();

        size_t docTotal = docMem.textBytes + docMem.attributeBytes +
                          docMem.undoBytes + docMem.redoBytes + docMem.copyBufferBytes;
        size_t layTotal = layMem.paragraphBytes + layMem.lineBytes + layMem.segmentBytes +
                          layMem.checkpointBytes + layMem.boxBytes;

        size_t docUsedTotal = docMem.textUsedBytes + docMem.attributeUsedBytes +
                              docMem.undoBytes + docMem.redoBytes + docMem.copyBufferBytes;
        size_t layUsedTotal = layMem.paragraphUsedBytes + layMem.lineUsedBytes +
                              layMem.segmentUsedBytes + layMem.checkpointBytes + layMem.boxBytes;

        info += "\n\nMemory: used / allocated";
        info += "\n\nDocument: " + std::to_string(docMem.paragraphCount) + " paragraphs";
        info += "\n  Text:        " + formatUsedAlloc(docMem.textUsedBytes, docMem.textBytes);
        info += "\n  Attributes:  " + formatUsedAlloc(docMem.attributeUsedBytes, docMem.attributeBytes);
        info += "\n  Undo:        " + formatBytes(docMem.undoBytes) +
                " (" + std::to_string(docMem.undoGroupCount) + " groups)";
        info += "\n  Redo:        " + formatBytes(docMem.redoBytes) +
                " (" + std::to_string(docMem.redoGroupCount) + " groups)";
        info += "\n  Copy buffer: " + formatBytes(docMem.copyBufferBytes);
        info += "\n  Subtotal:    " + formatUsedAlloc(docUsedTotal, docTotal);

        info += "\n\nLayout: " + std::to_string(layMem.paragraphCount) + " para, " +
                std::to_string(layMem.lineCount) + " lines, " +
                std::to_string(layMem.segmentCount) + " segs";
        info += "\n  Paragraphs:  " + formatUsedAlloc(layMem.paragraphUsedBytes, layMem.paragraphBytes);
        info += "\n  Lines:       " + formatUsedAlloc(layMem.lineUsedBytes, layMem.lineBytes);
        info += "\n  Segments:    " + formatUsedAlloc(layMem.segmentUsedBytes, layMem.segmentBytes);
        info += "\n  Checkpoints: " + formatBytes(layMem.checkpointBytes) +
                " (" + std::to_string(layMem.checkpointCount) + ")";
        info += "\n  Pages/Boxes: " + formatBytes(layMem.boxBytes);
        info += "\n  Subtotal:    " + formatUsedAlloc(layUsedTotal, layTotal);

        info += "\n\nTotal:         " + formatUsedAlloc(docUsedTotal + layUsedTotal, docTotal + layTotal);
    }

    wsdialogs::MessageBox(mHost, "WordTsar Status", info);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Request application quit.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::Quit(void)
{
    // ^KX: save and exit -- prompt to save unsaved changes first
    // (only quit when CloseEvent is not cancelled).
    if (CloseEvent() == true)
    {
        mQuit = true;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Abandon the current file (^KQ): the base confirms and clears the document,
/// then, if not cancelled, signal the application to return to the opening
/// menu.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::AbandonFile(void)
{
    cEditorBase::AbandonFile();

    if (mDocument && mDocument->IsModified())
    {
        return;
    }

    mReturnToOpening = true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// ^KD has saved and cleared the document: signal the application to return
/// to the opening menu.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::OnSaveAndClose(void)
{
    mReturnToOpening = true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::function<void()> hook [in] the preferences dialog callback
///
/// @return nothing
///
/// @brief
/// Install the application callback that shows the screen-settings dialog.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetPreferencesHook(std::function<void()> hook)
{
    mPreferencesHook = hook;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  hook [in] after-key update run after each played macro key
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetMacroKeyHook(std::function<void()> hook)
{
    mMacroKeyHook = hook;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// After a played key: one layout pass, as a screen update does between
/// typed keys, then the app's after-key update.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::AfterMacroKey(void)
{
    if (HasPendingLayout() == true)
    {
        IdleLayout();
    }
    if (mMacroKeyHook)
    {
        mMacroKeyHook();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true when a played key asked to quit or to close the document
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::MacroStopRequested(void)
{
    return mQuit || mReturnToOpening;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show the screen-settings preferences dialog (^OB and related ^O keys),
/// delegating to the application which owns the chrome.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::Preferences(void)
{
    if (mPreferencesHook)
    {
        mPreferencesHook();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  enabled [in] enable/disable flag (unused)
///
/// @return nothing
///
/// @brief
/// Enable/disable editor input. The wordstartui loop always routes input, so
/// this is a no-op retained for the cEditorBase contract.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SetEnabled(bool /*enabled*/)
{
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return int - detected clipboard tool code
///
/// @brief
/// Detect an available system clipboard tool once and cache the result in
/// mClipboardTool. Codes: 0 undetected, 1 none, 2 wl-copy/wl-paste,
/// 3 xclip, 4 xsel, 5 pbcopy/pbpaste. Called lazily by copy/paste.
///
/////////////////////////////////////////////////////////////////////////////
static int DetectClipboardTool(void)
{
#ifdef __APPLE__
    return 5;
#else
    if (system("which wl-copy > /dev/null 2>&1") == 0)
    {
        return 2;
    }
    if (system("which xclip > /dev/null 2>&1") == 0)
    {
        return 3;
    }
    if (system("which xsel > /dev/null 2>&1") == 0)
    {
        return 4;
    }
    return 1;
#endif
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Copy the selected block to the system clipboard using an external tool
/// (wl-copy, xclip, xsel, or pbcopy).
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ClipboardCopy(void)
{
    if (RefuseHiddenBlock() == true)
    {
        return;
    }
    cHiddenBlockShown shown(mDocument);

    if (!mDocument)
    {
        return;
    }

    if (mClipboardTool == 0)
    {
        mClipboardTool = DetectClipboardTool();
    }

    POSITION_T start = 0;
    POSITION_T end = 0;

    if (mDocument->GetBlock(start, end))
    {
        std::string str = GetClipboardText();

        const char* cmd = nullptr;
        switch (mClipboardTool)
        {
            case 2: { cmd = "wl-copy 2>/dev/null"; break; }
            case 3: { cmd = "xclip -selection clipboard 2>/dev/null"; break; }
            case 4: { cmd = "xsel --clipboard --input 2>/dev/null"; break; }
            case 5: { cmd = "pbcopy 2>/dev/null"; break; }
            default: { return; }
        }

        FILE* pipe = popen(cmd, "w");
        if (pipe)
        {
            fwrite(str.c_str(), 1, str.size(), pipe);
            pclose(pipe);
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Paste text from the system clipboard at the current cursor position
/// using an external tool (wl-paste, xclip, xsel, or pbpaste).
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ClipboardPaste(void)
{
    if (!mDocument)
    {
        return;
    }

    if (mClipboardTool == 0)
    {
        mClipboardTool = DetectClipboardTool();
    }

    const char* cmd = nullptr;
    switch (mClipboardTool)
    {
        case 2: { cmd = "wl-paste 2>/dev/null"; break; }
        case 3: { cmd = "xclip -selection clipboard -o 2>/dev/null"; break; }
        case 4: { cmd = "xsel --clipboard --output 2>/dev/null"; break; }
        case 5: { cmd = "pbpaste 2>/dev/null"; break; }
        default:
        {
            ShowError("Error", "No clipboard tool available.");
            return;
        }
    }

    FILE* pipe = popen(cmd, "r");
    if (pipe)
    {
        std::string text;
        char buf[4096];
        while (fgets(buf, sizeof(buf), pipe))
        {
            text += buf;
        }
        pclose(pipe);

        if (!text.empty())
        {
            InsertPastedText(text);
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  key [in] key about to be handled (unused)
///
/// @brief
/// Clears the search highlight. Find sets it again while the key runs.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::BeforeKey(const sKeyStroke& key)
{
    UNUSED_ARGUMENT(key);
    ClearSearchHighlight();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Turns the highlight of the last search match off.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ClearSearchHighlight(void)
{
    mSearchBlockSet = false;
    mStartSearchBlock = 0;
    mEndSearchBlock = 0;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] text pasted by the terminal
///
/// @return nothing
///
/// @brief
/// Insert a terminal paste at the cursor as one undo step. Tabs and line
/// breaks stay, other control characters are dropped. While a command
/// sequence is pending, the paste cancels it and is dropped.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::TerminalPaste(const std::string& text)
{
    IInputHandler* input = GetInput();
    if ((input != nullptr) && (input->CheckControlMode() == true))
    {
        input->CancelPrefix();
        return;
    }

    std::string plain;
    for (size_t index = 0; index < text.size(); ++index)
    {
        const unsigned char byte = static_cast<unsigned char>(text[index]);

        // U+0080 to U+009F
        if ((byte == 0xC2U) && (index + 1 < text.size()) &&
            (static_cast<unsigned char>(text[index + 1]) >= 0x80U) &&
            (static_cast<unsigned char>(text[index + 1]) <= 0x9FU))
        {
            ++index;
            continue;
        }

        if (((byte >= 0x20U) && (byte != 0x7FU)) || (byte == '\t') || (byte == '\r') || (byte == '\n'))
        {
            plain += text[index];
        }
    }

    ClearSearchHighlight();
    CloseTypingGroup();
    InsertPastedText(plain);
    CloseTypingGroup();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  request [in,out] current values on entry, the answer on return
///
/// @return false if cancelled or there is no dialog host
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::PromptFind(sFindRequest& request)
{
    if (!mHost)
    {
        return false;
    }

    wsdialogs::sFindOptions initial;
    initial.text = request.text;
    initial.wholeWord = request.wholeWord;
    initial.ignoreCase = request.ignoreCase;
    initial.backward = request.backward;
    initial.wildcard = request.wildcard;
    initial.scope = (request.scope == 1) ? 1 : 0;

    wsdialogs::sFindOptions result = wsdialogs::FindDialog(mHost, initial);
    if (!result.ok)
    {
        return false;
    }

    request.text = result.text;
    request.wholeWord = result.wholeWord;
    request.ignoreCase = result.ignoreCase;
    request.backward = result.backward;
    request.wildcard = result.wildcard;
    request.scope = result.scope;
    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Repeat the last search using the saved search parameters. Searches
/// forward or backward from the current position and updates the search
/// block highlight when a match is found.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::FindAgain(void)
{
    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup();
    POSITION_T fpos = NOT_SET;

    if (mSearchBackwards == false)
    {
        fpos = mDocument->FindNext(mSearchText, NextSearchStart(), mWildCard, mCaseCmp, mWholeWord);

        if (fpos == mDocument->GetTextSize())
        {
            ShowMessage("Not found", "Search word: " + mSearchText + "  not found.");
        }
        else
        {
            fpos = SkipOverHiddenContent(fpos, +1);
            mDocument->SetPosition(fpos);
            mStartSearchBlock = fpos;

            std::vector<POSITION_T> matchOffsets;
            POSITION_T searchGraphemes = static_cast<POSITION_T>(mDocument->GraphemeCount(mSearchText, matchOffsets));
            mEndSearchBlock = fpos + searchGraphemes;
            mSearchBlockSet = true;

            CalculateCaretPosition();
            ScrollIntoView();
            Repaint();
        }
    }
    else
    {
        fpos = mDocument->FindPrev(mSearchText, NextSearchStart(), mWildCard, mCaseCmp, mWholeWord);

        if (fpos == NOT_SET)
        {
            ShowMessage("Not found", "Search word: " + mSearchText + "  not found.");
        }
        else
        {
            fpos = SkipOverHiddenContent(fpos, -1);
            mDocument->SetPosition(fpos);
            mStartSearchBlock = fpos;

            std::vector<POSITION_T> matchOffsets;
            POSITION_T searchGraphemes = static_cast<POSITION_T>(mDocument->GraphemeCount(mSearchText, matchOffsets));
            mEndSearchBlock = fpos + searchGraphemes;
            mSearchBlockSet = true;

            CalculateCaretPosition();
            ScrollIntoView();
            Repaint();
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  noquery [in] if true, skip the confirmation prompt (batch mode)
///
/// @return bool - true if no more matches (end of document), false otherwise
///
/// @brief
/// Perform a single find-and-replace from the current position. Searches for
/// mSearchText, asks for confirmation when mReplaceAsk is set and not in
/// batch mode, then deletes the match and inserts mReplaceText.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::ReplaceAgain(bool noquery)
{
    if (!mDocument)
    {
        return true;
    }

    bool retval = false;
    POSITION_T fpos = NOT_SET;

    if (mSearchBackwards == false)
    {
        if (mWholeFile)
        {
            mDocument->SetPosition(0);
        }

        fpos = mDocument->FindNext(mSearchText, NextSearchStart(), mWildCard, mCaseCmp, mWholeWord);

        if (fpos == mDocument->GetTextSize())
        {
            if (mReplaceAsk == true)
            {
                ShowMessage("Not Found", "At end of document.");
            }
            retval = true;
        }
        else
        {
            mDocument->SetPosition(fpos);

            std::vector<POSITION_T> matchOffsets;
            POSITION_T graphemeCount = static_cast<POSITION_T>(mDocument->GraphemeCount(mSearchText, matchOffsets));
            mReplaceSize = graphemeCount;

            mStartSearchBlock = fpos;
            mEndSearchBlock = fpos + graphemeCount;
            mSearchBlockSet = true;

            if (!noquery)
            {
                PARAGRAPH_T foundPara = mDocument->GetParagraphFromPosition(fpos);
                mLayout->LayoutParagraph(foundPara);
                CalculateCaretPosition();
                ScrollIntoView();

                PARAGRAPH_T startPara = (mVisibleStart > 0) ? mVisibleStart - 1 : 0;
                PARAGRAPH_T endPara = GetLastVisibleParagraph() + 1;
                PARAGRAPH_T totalParagraphs = mDocument->GetNumberofParagraphs();
                if (endPara >= totalParagraphs)
                {
                    endPara = totalParagraphs - 1;
                }
                for (PARAGRAPH_T para = startPara; para <= endPara; ++para)
                {
                    mLayout->LayoutParagraph(para);
                }
                CalculateCaretPosition();
                Repaint();
            }

            bool rep = true;
            if (mReplaceAsk == true && !noquery)
            {
                rep = AskYesNo("Replace", "Replace?");
            }

            if (rep == true)
            {
                BeginBatchUpdate();
                const std::string replacement = ReplacementText(mReplaceSize);
                Delete(mDocument->GetPosition(), mReplaceSize);
                mDocument->Insert(replacement);
                EndBatchUpdate();
            }
        }
    }
    else
    {
        if (mWholeFile)
        {
            mDocument->SetPosition(mDocument->GetTextSize() - 2);
        }

        fpos = FindPrevToReplace();

        if (fpos == NOT_SET)
        {
            if (mReplaceAsk == true)
            {
                ShowMessage("Not Found", "At start of document.");
            }
            retval = true;
        }
        else
        {
            mDocument->SetPosition(fpos);

            std::vector<POSITION_T> matchOffsets;
            POSITION_T graphemeCount = static_cast<POSITION_T>(mDocument->GraphemeCount(mSearchText, matchOffsets));
            mReplaceSize = graphemeCount;

            mStartSearchBlock = fpos;
            mEndSearchBlock = fpos + graphemeCount;
            mSearchBlockSet = true;

            if (!noquery)
            {
                PARAGRAPH_T foundPara = mDocument->GetParagraphFromPosition(fpos);
                mLayout->LayoutParagraph(foundPara);
                CalculateCaretPosition();
                ScrollIntoView();

                PARAGRAPH_T startPara = (mVisibleStart > 0) ? mVisibleStart - 1 : 0;
                PARAGRAPH_T endPara = GetLastVisibleParagraph() + 1;
                PARAGRAPH_T totalParagraphs = mDocument->GetNumberofParagraphs();
                if (endPara >= totalParagraphs)
                {
                    endPara = totalParagraphs - 1;
                }
                for (PARAGRAPH_T para = startPara; para <= endPara; ++para)
                {
                    mLayout->LayoutParagraph(para);
                }
                CalculateCaretPosition();
                Repaint();
            }

            bool rep = true;
            if (mReplaceAsk == true && !noquery)
            {
                rep = AskYesNo("Replace", "Replace?");
            }

            if (rep == true)
            {
                BeginBatchUpdate();
                const std::string replacement = ReplacementText(mReplaceSize);
                Delete(mDocument->GetPosition(), mReplaceSize);
                mDocument->Insert(replacement);
                mDocument->SetPosition(fpos);
                EndBatchUpdate();
            }
        }
    }

    return retval;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  request [in,out] current values on entry, the answer on return
///
/// @return false if cancelled or there is no dialog host
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::PromptReplace(sFindRequest& request)
{
    if (!mHost)
    {
        return false;
    }

    wsdialogs::sReplaceOptions initial;
    initial.find = request.text;
    initial.replace = request.replace;
    initial.scope = request.scope;
    initial.dontAsk = request.dontAsk;
    initial.maintainCase = request.maintainCase;
    initial.wholeWord = request.wholeWord;
    initial.ignoreCase = request.ignoreCase;
    initial.backward = request.backward;
    initial.wildcard = request.wildcard;

    wsdialogs::sReplaceOptions result = wsdialogs::ReplaceDialog(mHost, initial);
    if (!result.ok)
    {
        return false;
    }

    request.text = result.find;
    request.replace = result.replace;
    request.wholeWord = result.wholeWord;
    request.ignoreCase = result.ignoreCase;
    request.backward = result.backward;
    request.wildcard = result.wildcard;
    request.dontAsk = result.dontAsk;
    request.maintainCase = result.maintainCase;
    request.scope = result.scope;
    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Jump to the next occurrence of a user-specified character (forward).
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::GotoCharacter(void)
{
    if (!mHost || !mDocument)
    {
        return;
    }

    std::string character;
    if (!wsdialogs::InputBox(mHost, "Go To Character", "Character", character))
    {
        return;
    }

    if (!character.empty())
    {
        mWholeFile = false;
        mCaseCmp = false;
        mSearchBackwards = false;
        mWildCard = false;
        mWholeWord = false;

        mSearchText = character;

        POSITION_T oldPos = mDocument->GetPosition();
        FindAgain();

        if (mDocument->GetPosition() == oldPos)
        {
            POSITION_T safePos = SkipOverHiddenContent(mDocument->GetTextSize(), -1);
            mDocument->SetPosition(safePos);
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Jump to the previous occurrence of a user-specified character (backward).
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::GotoCharacterBackward(void)
{
    if (!mHost || !mDocument)
    {
        return;
    }

    std::string character;
    if (!wsdialogs::InputBox(mHost, "Go To Character Backward", "Character", character))
    {
        return;
    }

    if (!character.empty())
    {
        mWholeFile = false;
        mCaseCmp = false;
        mSearchBackwards = true;
        mWildCard = false;
        mWholeWord = false;

        mSearchText = character;

        POSITION_T oldPos = mDocument->GetPosition();
        FindAgain();

        if (mDocument->GetPosition() == oldPos)
        {
            POSITION_T safePos = SkipOverHiddenContent(0, +1);
            mDocument->SetPosition(safePos);
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Jump to the first line of a user-specified page number.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::GotoPage(void)
{
    if (!mHost || !mDocument || !mLayout)
    {
        return;
    }

    std::string pageStr;
    if (!wsdialogs::InputBox(mHost, "Go To Page", "Page number", pageStr))
    {
        return;
    }

    if (pageStr.empty())
    {
        return;
    }

    PAGE_T page = 0;
    try
    {
        page = std::stol(pageStr);
    }
    catch (...)
    {
        return;
    }

    if (page > 0 && page <= mLayout->GetNumberOfPages())
    {
        PARAGRAPH_T para = mLayout->GetFirstParagraphOnPage(page);
        if (para < mLayout->GetNumberOfParagraphs())
        {
            const sParagraphLayout* paraLayout = mLayout->GetParagraphLayout(para);
            if (paraLayout)
            {
                for (const auto& line : paraLayout->lines)
                {
                    if (line.pagenumber == page)
                    {
                        CloseTypingGroup();
                        mDocument->SetPosition(line.documentPosition);
                        ScrollIntoView();
                        CalculateCaretPosition();
                        Repaint();
                        break;
                    }
                }
            }
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// F1 F1: prompt for a new help level, except at level 4, where the level
/// is changed through Help > Change Help Level.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ChangeHelpLevel(void)
{
    if (mHelpLevel == 4)
    {
        return;
    }

    PromptHelpLevel();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Prompt for and apply a new WordStar 7 help level. Per the real
/// manual's "Change Help Level" reference:
///   4 - Pull-down menu bar shown; all prompts displayed. Looks the same
///       as 0/1 here since the TUI's menu bar is always shown regardless
///       of level -- no classic Edit Menu or submenus either way.
///   3 - Classic Edit Menu and submenus (^K/^Q/^O/^P/^M) both displayed.
///   2 - Classic Edit Menu hidden; submenus still displayed after a pause.
///   1 - No classic menus displayed.
///   0 - Same as 1 here (unlike the GUI, the TUI doesn't also hide the
///       status line at level 0).
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::PromptHelpLevel(void)
{
    if (!mHost)
    {
        return;
    }

    std::string levelStr;
    if (!wsdialogs::InputBox(mHost, "Help Level", "What help level do you want? (0-4)", levelStr))
    {
        return;
    }

    int level = 0;
    try
    {
        level = std::stoi(levelStr);
    }
    catch (...)
    {
        return;
    }

    if (level < 0 || level > 4)
    {
        return;
    }

    mHelpLevel = level;
    mHelpDisplay = (level == 3) ? HELP_MAIN : HELP_NONE;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Delete text from the current position to the next occurrence of a
/// user-specified character.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::DeleteToChar(void)
{
    if (!mHost || !mDocument)
    {
        return;
    }

    std::string character;
    if (!wsdialogs::InputBox(mHost, "Delete To Character", "Character", character))
    {
        return;
    }

    if (!character.empty())
    {
        POSITION_T spos = mDocument->GetPosition();

        mWholeFile = false;
        mCaseCmp = false;
        mSearchBackwards = false;
        mWildCard = false;
        mWholeWord = false;

        mSearchText = character;
        FindAgain();

        POSITION_T epos = mDocument->GetPosition();

        if (spos != epos)
        {
            Delete(spos, epos - spos);
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show the font selection dialog. Lets the user pick a font family and point
/// size, then inserts the font into the document.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SelectFont(void)
{
    if (!mHost || !mLayout || !mDocument)
    {
        return;
    }

    std::string currentFont = GetFont();
    std::string fontFamily;
    std::string fontSize = "12.0";

    if (!currentFont.empty())
    {
        size_t pipe1 = currentFont.find('|');
        if (pipe1 != std::string::npos)
        {
            fontFamily = currentFont.substr(0, pipe1);
            size_t pipe2 = currentFont.find('|', pipe1 + 1);
            if (pipe2 != std::string::npos)
            {
                fontSize = currentFont.substr(pipe1 + 1, pipe2 - pipe1 - 1);
            }
        }
    }

    cLayout* tui = static_cast<cLayout*>(mLayout);
    if (!tui->IsFontEnumerationDone())
    {
        tui->WaitForFontEnumeration();
    }

    std::vector<std::string> families = tui->GetFontFamilies();

    std::string family = fontFamily;
    std::string size = fontSize;
    if (!wsdialogs::SelectFontDialog(mHost, families, fontFamily, fontSize, family, size))
    {
        return;
    }

    fontFamily = family;
    fontSize = size;

    double pointSize = 12.0;
    try
    {
        pointSize = std::stod(fontSize);
    }
    catch (...)
    {
        pointSize = 12.0;
    }
    if (pointSize < 1.0)
    {
        pointSize = 1.0;
    }
    if (pointSize > 144.0)
    {
        pointSize = 144.0;
    }

    sInternalFonts intfont;
    intfont.fontname = fontFamily;
    intfont.name = fontFamily;
    intfont.size = pointSize;
    intfont.haveWSFont = false;

    intfont.wsfont.width = 0;
    intfont.wsfont.height = static_cast<uint16_t>(pointSize) * 20;
    intfont.wsfont.style = 0x9FFF;
    intfont.wsfont.prevwidth = 0;
    intfont.wsfont.prevheight = 0;
    intfont.wsfont.prevstyle = 0;

    GetDocument()->InsertFont(intfont);
    LayoutDocument(false);
    PerformVisualUpdate();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show the color selection dialog. Inserts the chosen RGB color (or the
/// default-color sentinel) into the document.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SelectColor(void)
{
    if (!mHost || !mDocument)
    {
        return;
    }

    wsdialogs::sColorResult result = wsdialogs::SelectColorDialog(mHost, 0, 0, 0, false);
    if (!result.ok)
    {
        return;
    }

    sSeqRGBColor color;

    if (result.useDefault)
    {
        color.red = -1;
        color.green = -1;
        color.blue = -1;
        color.alpha = -1;
    }
    else
    {
        int r = result.red;
        int g = result.green;
        int b = result.blue;
        if (r < 0) { r = 0; }
        if (r > 255) { r = 255; }
        if (g < 0) { g = 0; }
        if (g > 255) { g = 255; }
        if (b < 0) { b = 0; }
        if (b > 255) { b = 255; }

        color.red = static_cast<short>(r);
        color.green = static_cast<short>(g);
        color.blue = static_cast<short>(b);
        color.alpha = 255;
    }

    GetDocument()->InsertColor(color);
    LayoutDocument(false);
    PerformVisualUpdate();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show the page-layout dialog and insert the resulting margin dot commands.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::PageLayout(void)
{
    if (mHost == nullptr)
    {
        return;
    }

    double divisor = TWIPSPERINCH;
    std::string unitSuffix = "\"";

    if (mMeasure == MSR_MILLIMETERS)
    {
        divisor = TWIPSPERMM;
        unitSuffix = "mm";
    }
    else if (mMeasure == MSR_CENTIMETERS)
    {
        divisor = TWIPSPERCM;
        unitSuffix = "cm";
    }

    auto fmt = [&](COORD_T twips) -> std::string
    {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(twips) / divisor);
        return std::string(buffer);
    };

    wsdialogs::sPageLayoutValues values;
    values.top = fmt(mLayout->GetTopMargin());
    values.bottom = fmt(mLayout->GetBottomMargin());
    values.left = fmt(mLayout->GetLeftMargin());
    values.right = fmt(mLayout->GetRightMargin());
    values.oddOffset = fmt(mLayout->GetPageOffsetOdd());
    values.evenOffset = fmt(mLayout->GetPageOffsetEven());
    values.headerMargin = fmt(mLayout->GetHeaderMargin());
    values.footerMargin = fmt(mLayout->GetFooterMargin());

    const std::vector<std::string> names = {
        "Top margin", "Bottom margin", "Left margin", "Right margin",
        "Odd offset", "Even offset", "Header margin", "Footer margin",
    };

    // A changed field that is not one measurement reopens the dialog with
    // the text as typed.
    wsdialogs::sPageLayoutValues shown = values;
    std::vector<sPageLayoutField> fields;
    while (true)
    {
        wsdialogs::sPageLayoutValues result = wsdialogs::PageLayoutDialog(mHost, values, unitSuffix);
        if (result.ok == false)
        {
            return;
        }

        fields = {
            {".mt", shown.top, result.top},
            {".mb", shown.bottom, result.bottom},
            {".lm", shown.left, result.left},
            {".rm", shown.right, result.right},
            {".poo", shown.oddOffset, result.oddOffset},
            {".poe", shown.evenOffset, result.evenOffset},
            {".hm", shown.headerMargin, result.headerMargin},
            {".fm", shown.footerMargin, result.footerMargin},
        };

        int invalid = cDocument::FirstInvalidPageLayoutField(fields);
        if (invalid < 0)
        {
            break;
        }

        ShowMessage("Page Layout", names[invalid] + ": \"" + fields[invalid].entered
                    + "\" is not one measurement.");
        values = result;
    }

    std::vector<std::string> lines = mDocument->PageLayoutLines(fields, false, false, mMeasure);
    if (lines.empty())
    {
        return;
    }

    // Insert the dot commands at the start of the current paragraph, as one
    // undo step.
    CloseTypingGroup();

    PARAGRAPH_T para = mDocument->GetParagraphFromPosition(GetCaretDocumentPosition());
    POSITION_T paraStart = 0;
    POSITION_T paraEnd = 0;
    mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd);
    mDocument->SetPosition(paraStart);
    mDocument->BeginUndoGroup();

    BeginBatchUpdate();

    for (const std::string& line : lines)
    {
        mDocument->Insert(line + "\r");
    }

    EndBatchUpdate();
    mDocument->EndUndoGroup();

    LayoutDocument(true);
    PerformVisualUpdate();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Paginate the laid-out document into text and show it in a scrollable viewer.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::PrintPreview(void)
{
    // Generate a PDF via Quartz/Core Text and open it in the system viewer.
    // The printout is backend-neutral (cEditorBase + system frameworks).
    cTUIPrintout printout(this);
    printout.PrintPreview();
}


#ifndef _WIN32
/////////////////////////////////////////////////////////////////////////////
///
/// @return names of installed CUPS destinations (possibly empty)
///
/// @brief
/// Runs `lpstat -p` and parses each "printer NAME is ..." line for the
/// destination name.
///
/////////////////////////////////////////////////////////////////////////////
static std::vector<std::string> GetCupsPrinters(void)
{
    std::vector<std::string> printers;

    FILE* pipe = popen("lpstat -p 2>/dev/null", "r");
    if (!pipe)
    {
        return printers;
    }

    char buf[256];
    while (fgets(buf, sizeof(buf), pipe))
    {
        std::string line(buf);
        if (line.rfind("printer ", 0) == 0)
        {
            size_t nameStart = 8;
            size_t nameEnd = line.find(' ', nameStart);
            if (nameEnd != std::string::npos)
            {
                printers.push_back(line.substr(nameStart, nameEnd - nameStart));
            }
        }
    }
    pclose(pipe);

    return printers;
}
#endif


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Print the document: the Print dialog, then the chosen pages as a PDF
/// (Quartz/Core Text), saved as the file named there or handed
/// to the system print spooler. On non-Windows platforms this targets a CUPS
/// destination: the configured default if there is one, the sole installed
/// printer if there's exactly one, or a user pick from a list otherwise
/// (mirroring the "Name of printer?" prompt in real WordStar's print flow).
/// On failure the PDF path is reported so the user can print it manually.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::Print(void)
{
    if (mHost == nullptr)
    {
        return;
    }

    cTUIPrintout printout(this);
    std::error_code ec;
    std::string stem = mFileName.empty() ? std::string("untitled") : mFileName;
    std::filesystem::path path;
    std::filesystem::path target;

    wsdialogs::sPrintOptions options;
    const std::string defaultFile = std::filesystem::path(stem).replace_extension(".pdf").string();
    options.file = defaultFile;

    while (true)
    {
        if (wsdialogs::PrintDialog(mHost, options) == false)
        {
            return;
        }

        // ~ is the home folder; a relative name is taken from the document's
        target = options.file;
        const char* home = std::getenv("HOME");
        if ((home != nullptr) && ((options.file == "~") || (options.file.rfind("~/", 0) == 0)))
        {
            const std::string name = options.file.substr(std::min<size_t>(2, options.file.size()));
            target = std::string(home) + "/" + (name.empty() ? defaultFile : name);
        }
        if ((target.is_relative() == true) && (mFileDir.empty() == false))
        {
            target = std::filesystem::path(mFileDir) / target;
        }
        if ((options.toFile == true) && (std::filesystem::exists(target, ec) == true) &&
            (AskReplaceFile("Print", target.filename().string() + " exists. Replace it?") == false))
        {
            continue;
        }

        path = cTUIPrintout::PrivatePath("WordTsar-" + stem + "-print.pdf");
        if ((path.empty() == false) && (printout.GeneratePDF(path.string(), options.from, options.to) == true))
        {
            break;
        }

        if (path.empty() == false)
        {
            std::filesystem::remove_all(path.parent_path(), ec);
        }
        if ((path.empty() == true) || (options.from <= printout.GetPageCount()))
        {
            ShowError("Print", "Could not generate the document for printing.");
            return;
        }
        ShowError("Print", "The last page is " + std::to_string(printout.GetPageCount()) + ".");
    }

    if (options.toFile == true)
    {
        std::filesystem::copy_file(path, target, std::filesystem::copy_options::overwrite_existing, ec);
        const bool saved = !ec;
        std::filesystem::remove_all(path.parent_path(), ec);
        if (saved == true)
        {
            SetStatusMessage("Saved as " + target.filename().string(), false, 90);
        }
        else
        {
            ShowError("Print", "Could not write:\n" + target.string());
        }
        return;
    }

#ifdef _WIN32
    HINSTANCE result = ShellExecuteA(nullptr, "print", path.string().c_str(),
                                      nullptr, nullptr, SW_HIDE);
    if (reinterpret_cast<INT_PTR>(result) > 32)
    {
        SetStatusMessage("Sent to printer", false, 90);
    }
    else
    {
        ShowMessage("Print", "Saved to:\n" + path.string() +
                             "\n\nOpen it in your PDF viewer to print.");
    }
#else
    std::string printerName = abouttext::QueryDefaultPrinter();

    if (printerName.empty())
    {
        std::vector<std::string> printers = GetCupsPrinters();
        if (printers.size() == 1)
        {
            printerName = printers.front();
        }
        else if (printers.size() > 1)
        {
            if (!wsdialogs::SelectPrinterDialog(mHost, printers, printerName))
            {
                ShowMessage("Print", "Saved to:\n" + path.string() +
                                     "\n\nOpen it in your PDF viewer to print.");
                return;
            }
        }
    }

    if (printerName.empty())
    {
        ShowError("Print", "No printer is configured.\n"
                           "The PDF was written to:\n" + path.string());
        return;
    }

    int result = wsprogram::Run({"lp", "-d", printerName, "-n", std::to_string(options.copies),
                                 "-o", "collate=true", path.string()});
    if (result == 0)
    {
        // lp has its own copy
        std::filesystem::remove_all(path.parent_path(), ec);
        SetStatusMessage("Sent to " + printerName, false, 90);
    }
    else
    {
        ShowError("Print", "Could not send the document to \"" + printerName + "\".\n"
                           "The PDF was written to:\n" + path.string());
    }
#endif
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  pos         [in] position of the first character to replace
/// @param  length      [in] number of characters to replace
/// @param  replacement [in] the new text
///
/// @return nothing
///
/// @brief
/// Replaces a word for the spell check, as one undo step. The replacement is
/// inserted, also in overwrite mode.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::ReplaceSpellWord(POSITION_T pos, POSITION_T length, const std::string& replacement)
{
    CloseTypingGroup();
    mDocument->BeginUndoGroup();
    mDocument->SetPosition(pos);
    Delete(pos, length);

    bool insertMode = mInsertMode;
    mInsertMode = true;
    InsertText(replacement);
    mInsertMode = insertMode;
    CloseTypingGroup();
    mDocument->EndUndoGroup();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Spell check from the start of the cursor's paragraph to the end of the
/// document, prompting to correct each misspelled word.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SpellCheckDocument(void)
{
    if (mHost == nullptr)
    {
        return;
    }

    cSpellChecker checker(mSpellCheckLanguage);
    std::set<std::string> ignored;
    std::map<std::string, std::string> corrections;     // Global Replacement: word -> correction
    bool global = false;
    PARAGRAPH_T total = mDocument->GetNumberofParagraphs();
    PARAGRAPH_T first = mDocument->GetParagraphFromPosition(mDocument->GetPosition());
    int misspelled = 0;

    mDocument->SaveBlocks();

    for (PARAGRAPH_T para = first; para < total; ++para)
    {
        bool rescan = true;
        size_t resume = 0;      // grapheme index the next scan starts at

        while (rescan == true)
        {
            rescan = false;

            std::vector<std::string> graphemes;
            std::vector<POSITION_T> offsets;
            mDocument->GetParagraphGraphemes(para, graphemes, offsets);
            if (PrepareSpellLine(graphemes, mSpellCheckDotCommands) == false)
            {
                break;
            }

            POSITION_T paraStart = 0;
            POSITION_T paraEnd = 0;
            mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd);

            std::vector<sSpellWord> words = FindSpellWords(graphemes);

            for (const sSpellWord& found : words)
            {
                const std::string& word = found.text;
                size_t wordStart = found.start;
                size_t index = found.end;
                size_t wordGraphemeCount = found.end - found.start;

                if (wordStart < resume)
                {
                    continue;
                }

                if ((ignored.count(word) == 0) && (checker.CheckWord(word) == false))
                {
                    misspelled++;

                    std::string replacement;
                    int action = wsdialogs::SPELL_DIALOG_REPLACE;
                    auto known = corrections.find(word);
                    if (known != corrections.end())
                    {
                        replacement = known->second;
                    }
                    else
                    {
                        std::vector<std::string> suggestions = checker.suggestions(word);
                        action = wsdialogs::SpellCheckDialog(mHost, word, suggestions, replacement, global);
                        if ((action == wsdialogs::SPELL_DIALOG_REPLACE) && (global == true))
                        {
                            corrections[word] = replacement;
                        }
                    }

                    if (action == wsdialogs::SPELL_DIALOG_CANCEL)
                    {
                        mDocument->RestoreBlocks();
                        return;
                    }
                    else if (action == wsdialogs::SPELL_DIALOG_IGNORE)
                    {
                        ignored.insert(word);
                    }
                    else if (action == wsdialogs::SPELL_DIALOG_REPLACE)
                    {
                        // Also replace punctuation after the word that the replacement ends with.
                        size_t trailingCount = SpellTrailingCount(graphemes, index, replacement);

                        POSITION_T pos = paraStart + static_cast<POSITION_T>(wordStart);
                        POSITION_T replacedEnd = pos + static_cast<POSITION_T>(wordGraphemeCount + trailingCount);
                        POSITION_T sizeBefore = mDocument->GetTextSize();
                        ReplaceSpellWord(pos, static_cast<POSITION_T>(wordGraphemeCount + trailingCount), replacement);
                        mDocument->AdjustSavedBlocks(replacedEnd, mDocument->GetTextSize() - sizeBefore);
                        LayoutDocument(false);
                        resume = wordStart;
                        if (known != corrections.end())
                        {
                            // continue after a correction applied without asking
                            std::vector<POSITION_T> replacementOffsets;
                            resume = wordStart + mDocument->GraphemeCount(replacement, replacementOffsets);
                        }
                        rescan = true;
                        break;
                    }
                    else if (action == wsdialogs::SPELL_DIALOG_ADD)
                    {
                        checker.AddWord(word);
                        ignored.insert(word);
                    }
                }
            }
        }
    }

    mDocument->RestoreBlocks();

    ShowMessage("Spell Check", "Spell check complete. " + std::to_string(misspelled) + " misspelled word(s) found.");
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Spell check the word at the cursor. A misspelled word is offered with
/// suggestions and replaced by the one picked.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SpellCheckWord(void)
{
    if (mHost == nullptr)
    {
        return;
    }

    POSITION_T pos = mDocument->GetPosition();
    PARAGRAPH_T para = mDocument->GetParagraphFromPosition(pos);
    std::vector<std::string> graphemes;
    std::vector<POSITION_T> offsets;
    mDocument->GetParagraphGraphemes(para, graphemes, offsets);
    POSITION_T paraStart = 0;
    POSITION_T paraEnd = 0;
    mDocument->GetParagraphStartandEnd(para, paraStart, paraEnd);

    // the word around the cursor or just before it
    const size_t caret = static_cast<size_t>(pos - paraStart);
    std::vector<sSpellWord> words = FindSpellWords(graphemes);
    auto found = std::find_if(words.begin(), words.end(), [caret](const sSpellWord& candidate)
    {
        return (caret >= candidate.start) && (caret <= candidate.end);
    });
    if (found == words.end())
    {
        ShowMessage("Spell Check", "No word at the cursor.");
        return;
    }

    cSpellChecker checker(mSpellCheckLanguage);
    if (checker.CheckWord(found->text) == true)
    {
        ShowMessage("Spell Check", "\"" + found->text + "\" is spelled correctly.");
        return;
    }

    std::string replacement;
    if (AskSpelling(checker, found->text, replacement) == true)
    {
        size_t trailingCount = SpellTrailingCount(graphemes, found->end, replacement);
        ReplaceSpellWord(paraStart + static_cast<POSITION_T>(found->start),
                         static_cast<POSITION_T>(found->end - found->start + trailingCount), replacement);
        LayoutDocument(false);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  checker     [in,out] the spell checker; Add adds the word to it
/// @param  word        [in] the misspelled word
/// @param  replacement [out] the correction picked or typed
///
/// @return true when a correction was chosen
///
/// @brief
/// The Spelling Check dialog for a single word (^QN, ^QO).
///
/////////////////////////////////////////////////////////////////////////////
bool cWSEditorCtrl::AskSpelling(cSpellChecker& checker, const std::string& word, std::string& replacement)
{
    bool global = false;
    int action = wsdialogs::SpellCheckDialog(mHost, word, checker.suggestions(word), replacement, global, false);
    if (action == wsdialogs::SPELL_DIALOG_ADD)
    {
        checker.AddWord(word);
    }
    return action == wsdialogs::SPELL_DIALOG_REPLACE;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Prompt for a word and check it; a misspelled word is shown with suggestions.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::SpellCheckEnterWord(void)
{
    if (mHost == nullptr)
    {
        return;
    }

    std::string word;
    if (wsdialogs::InputBox(mHost, "Spell Check", "Enter a word to check:", word) == false)
    {
        return;
    }

    if (word.empty() == true)
    {
        return;
    }

    cSpellChecker checker(mSpellCheckLanguage);

    if (checker.CheckWord(word) == true)
    {
        ShowMessage("Spell Check", "\"" + word + "\" is spelled correctly.");
        return;
    }

    std::string replacement;
    AskSpelling(checker, word, replacement);    // no word in the text to replace
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Real WordStar 7 ^QJ: looks up the word at the cursor. The TUI has no
/// inline popover surface, so this shells out to `open dict://<word>` --
/// the same "launch the real macOS app" pattern already used for TUI print
/// preview (LaunchPDFViewer() in tuiprintout.cpp) -- opening Dictionary.app
/// to that word, with whatever thesaurus sources are enabled there.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::Thesaurus(void)
{
    if (mHost == nullptr || mDocument == nullptr)
    {
        return;
    }

    POSITION_T pos = GetCaretDocumentPosition();
    POSITION_T wordStart = mDocument->GetPrevWordPosition(pos + 1);
    POSITION_T wordEnd = mDocument->GetNextWordPosition(pos);

    std::string word;
    if (wordEnd > wordStart)
    {
        word = mDocument->GetBlockText(wordStart, wordEnd);
    }

    // Trim trailing non-word characters, same approach as SpellCheckWord().
    {
        std::u32string codepoints = unicode::utf8::decode(word);
        while ((codepoints.empty() == false)
            && (unicode::is_alphabetic(codepoints.back()) == 0)
            && (codepoints.back() != U'\''))
        {
            codepoints.pop_back();
        }
        word = unicode::utf8::encode(codepoints);
    }

    if (word.empty() == true)
    {
        ShowMessage("Thesaurus", "No word at the cursor.");
        return;
    }

    // Only plain word characters go into the dict:// URL.
    for (char ch : word)
    {
        bool ok = std::isalnum(static_cast<unsigned char>(ch))
               || (ch == '\'') || (ch == '-')
               || (static_cast<unsigned char>(ch) >= 0x80);  // UTF-8 continuation/lead bytes
        if (!ok)
        {
            ShowMessage("Thesaurus", "No word at the cursor.");
            return;
        }
    }

    wsprogram::Start({"open", "dict://" + word});
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] - the file WriteBlockToFile() is about to write to
///
/// @return Overwrite, Append, or Cancel per the user's choice
///
/// @brief
/// ^KW's own O/A/Esc prompt when the target file already exists, styled for
/// the TUI. cEditorBase::WriteBlockToFile() calls this and handles the rest.
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase::eFileExistsChoice cWSEditorCtrl::ConfirmOverwriteOrAppend(const std::string& filename)
{
    if (mHost == nullptr)
    {
        return eFileExistsChoice::Cancel;
    }

    int choice = wsdialogs::ThreeChoice(mHost, "Write Block",
                                        "\"" + filename + "\" already exists.",
                                        "Overwrite", "Append", "Cancel", true);
    if (choice == 1)
    {
        return eFileExistsChoice::Append;
    }
    if (choice == 0)
    {
        return eFileExistsChoice::Overwrite;
    }
    return eFileExistsChoice::Cancel;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Count words in the marked block (or the whole document) and show the total.
///
/////////////////////////////////////////////////////////////////////////////
void cWSEditorCtrl::WordCountBlock(void)
{
    if (mHost == nullptr)
    {
        return;
    }

    long words = 0;
    POSITION_T start = 0;
    POSITION_T end = 0;

    if (mDocument->GetBlock(start, end) == true)
    {
        words = mDocument->GetWordCount(start, end);
    }
    else
    {
        words = mDocument->GetWordCount();
    }

    ShowMessage("Word Count", "Word Count: " + std::to_string(words));
}
