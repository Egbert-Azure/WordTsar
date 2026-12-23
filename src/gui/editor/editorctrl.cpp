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
 * @class cEditorCtrl
 *
 * @brief Qt GUI editor control implementing the WordTsar editing surface.
 *
 * Implements the cEditorCtrl class, the QWidget-based editor that handles all
 * Qt-specific rendering and user interaction. Inherits from both QWidget
 * (for Qt integration) and cEditorBase (for shared editing logic).
 *
 * @section guieditor_rendering Rendering (paintEvent)
 * - Draws the document content using layout data (segments, lines, paragraphs)
 * - Handles font formatting: bold, italic, underline, strikethrough,
 *   superscript, subscript, color via QPainter and QFont
 * - Draws page boundaries, margin guides, and selection highlighting
 * - Renders control code characters when display mode is active
 * - Caret rendering with configurable blink rate via QTimer
 *
 * @section guieditor_input Input Handling
 * - Keyboard: keyPressEvent processes all keystrokes, delegates to
 *   cWordStarInput for WordStar command interpretation
 * - Mouse: click for caret positioning, drag for selection, double-click
 *   for word selection, scroll wheel for viewport scrolling
 * - IME: inputMethodEvent for international text composition
 * - Clipboard: Qt clipboard integration for copy/cut/paste (text and RTF)
 *
 * @section guieditor_dialogs Dialog-Driven Features
 * - Find/Replace: modal dialogs with search options
 * - Goto: page number or character position navigation
 * - Page Layout: paper size, margins, orientation configuration
 * - System Preferences: multi-tab configuration dialog
 * - Spell Check: interactive spell checking with suggestions
 * - Print Preview: QPrintPreviewDialog integration via cPrintout
 * - Font/Color Selection: QFontDialog and custom cColorDialog
 *
 * @section guieditor_fileio File I/O
 * Manages loading and saving through cWordstarFile, cRTFFile, cDOCXFile,
 * and cTextFile handlers. Includes backup file management and auto-save
 * via configurable timer intervals.
 *
 * @section guieditor_scrolling Scrollbar and Viewport
 * - Vertical scrollbar tracks document position in both continuous and
 *   page display modes
 * - ScrollIntoView() ensures the caret remains visible after navigation
 * - Page mode: stacked pages with gaps, horizontal centering
 *
 * @author Gerald Brandt
 * @copyright GNU Affero General Public License v3.0
 *
 * @see cEditorBase Base editor class with shared logic
 * @see cLayout Qt-specific layout engine
 * @see cWordTsar Main application window
 * @see cWordStarInput WordStar command interpreter
 * @see cPrintout Print/preview engine
 * @see cRulerCtrl Ruler widget
 */

#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QFont>
#include <QDebug>
#include <bitset>
#include <new>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QClipboard>
#include <QMimeData>
#ifdef Q_OS_MACOS
#include <QUtiMimeConverter>
#endif

#include <QApplication>
#include <QFileInfo>
#include <QFileDialog>
#include <QMessageBox>
#include <QColorDialog>
#include <QFontDialog>
#include <QDialog>
#include <QFontInfo>
#include <QFontDatabase>
#include <QDateTime>
#include <QInputMethod>
#include <QDir>
#include <QFile>
#include <algorithm>  // for std::sort, std::min
#include <cmath>      // for std::abs
#include <ctime>      // for time(), strftime()
#include <cstdlib>    // for std::getenv()
#include <cstring>    // for std::strcmp()
#include <map>        // for std::map
#include <limits>     // for std::numeric_limits
#include <random>     // for the clipboard copy ID

// UI dialogs
#include "ui_preferences.h"
#include "ui_systempreferences.h"
#include "src/gui/ruler/rulerctrl.h"
#include "src/gui/wordtsar.h"
#include "src/input/keystroke.h"
#include "src/gui/dialogs/colordialog.h"
#include "src/gui/dialogs/recoverydialog.h"

// File I/O handlers
#include "src/files/wordstar/wordstarfile.h"
#include "src/files/textfile.h"
#include "src/files/rtffile.h"
#include "src/files/docxfile.h"

// Dialog UI headers
#include "ui_gotochar.h"
#include "ui_gotopage.h"
#include "ui_deletetochar.h"
#include "ui_pagelayout.h"
#include "ui_find.h"
#include "ui_findreplace.h"
#include <QDialog>
#include <QInputDialog>

#include "editorctrl.h"
#include "src/gui/utils/fontutils.h"
#include "src/gui/utils/maclookup.h"
#include "src/gui/utils/macwriteblock.h"

#include <filesystem>
#include <fstream>
#include "src/core/utils/safefile.h"
#include "src/core/generate/tocindexgenerator.h"
#include "src/input/wordtsarinput.h"
#include "src/input/moderninput.h"
#include "src/core/include/version.h"
#include "src/core/include/utils.h"
#include "src/core/utils/config.h"

// Spell check
#include "src/gui/spellcheck/cspellcheck.h"

// Print support
#include "src/gui/print/printout.h"

// Forward declarations - utility functions
bool FuzzyCompare(double a, double b);  // Defined in document.cpp

// Caret blink rate is now configurable via mCaretBlinkRate (from cConfig).
// macOS needs a halved rate because its compositing is different.

constexpr double INDICATOR_SPACE_PIXELS = 60.0;  // Space for right margin line + indicators

namespace
{
/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] text to show
///
/// @return the code points of text as "U+00E4 U+0061"
///
/////////////////////////////////////////////////////////////////////////////
QString CodePoints(const QString& text)
{
    QStringList points;
    for (char32_t point : text.toUcs4())
    {
        points << QString("U+%1").arg(static_cast<uint>(point), 4, 16, QChar('0')).toUpper();
    }
    return points.join(' ');
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  accent [in] spacing accent
/// @param  bases  [out] letters the macOS US layout combines with it
///
/// @return the combining mark of an Option dead key accent (¨ ´ ` ˆ ˜),
///         or a null QChar
///
/////////////////////////////////////////////////////////////////////////////
QChar CombiningMark(QChar accent, QString* bases = nullptr)
{
    QChar mark ;
    QString letters ;
    switch (accent.unicode())
    {
        case 0x00A8: mark = QChar(0x0308) ; letters = "aeiouyAEIOUY" ; break ;   // ¨
        case 0x00B4: mark = QChar(0x0301) ; letters = "aeiouAEIOU" ;   break ;   // ´
        case 0x0060: mark = QChar(0x0300) ; letters = "aeiouAEIOU" ;   break ;   // `
        case 0x02C6: mark = QChar(0x0302) ; letters = "aeiouAEIOU" ;   break ;   // ˆ
        case 0x02DC: mark = QChar(0x0303) ; letters = "anoANO" ;       break ;   // ˜
        default:     break ;
    }
    if (bases != nullptr)
    {
        *bases = letters ;
    }
    return mark ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  event [in] event reaching the editor
///
/// @brief
/// With WORDTSAR_KEYLOG=1, appends key events and input method events to
/// ~/Library/Logs/WordTsar/keys.log, one line each.
///
/////////////////////////////////////////////////////////////////////////////
void LogInputEvent(const QEvent* event)
{
    if (qEnvironmentVariable("WORDTSAR_KEYLOG") != "1")
    {
        return;
    }

    QString line;
    QEvent::Type type = event->type();
    if ((type == QEvent::KeyPress) || (type == QEvent::KeyRelease) || (type == QEvent::ShortcutOverride))
    {
        const QKeyEvent* key = static_cast<const QKeyEvent*>(event);
        const char* name = (type == QEvent::KeyPress) ? "KeyPress" : ((type == QEvent::KeyRelease) ? "KeyRelease" : "ShortcutOverride");
        line = QString("%1 key=0x%2 modifiers=0x%3 text=[%4] native=%5 repeat=%6")
                   .arg(name)
                   .arg(key->key(), 0, 16)
                   .arg(static_cast<uint>(key->modifiers()), 0, 16)
                   .arg(CodePoints(key->text()))
                   .arg(key->nativeVirtualKey())
                   .arg(key->isAutoRepeat() ? 1 : 0);
    }
    else if (type == QEvent::InputMethod)
    {
        const QInputMethodEvent* im = static_cast<const QInputMethodEvent*>(event);
        line = QString("InputMethod preedit=[%1] commit=[%2] replace=%3,%4")
                   .arg(CodePoints(im->preeditString()))
                   .arg(CodePoints(im->commitString()))
                   .arg(im->replacementStart())
                   .arg(im->replacementLength());
    }
    else
    {
        return;
    }

    QString dir = QDir::homePath() + "/Library/Logs/WordTsar";
    QDir().mkpath(dir);
    QFile file(dir + "/keys.log");
    if (file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
    {
        QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss.zzz");
        file.write((stamp + " " + line + "\n").toUtf8());
    }
}
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  parent [in] parent widget (optional)
///
/// @return nothing
///
/// @brief
/// Constructor. Initializes Qt-specific editor control.
/// Base class cEditorBase handles all business logic initialization.
///
/////////////////////////////////////////////////////////////////////////////
cEditorCtrl::cEditorCtrl(QWidget* parent)
    : QWidget(parent)
    , cEditorBase()
    , mInput(nullptr)
    , mProgress(nullptr)
    , mScrollbar(nullptr)
    , mInputMode(INPUT_WORDSTAR)
{
    // cEditorBase constructor already initialized:
    // - mLayout = nullptr
    // - mDocument = nullptr
    // - mScrollOffset = 0
    // - mDisplaySettings with defaults
    // - mCaretX, mCaretY, mCaretWidth, mCaretHeight
    // - mCaretDocumentPosition, mCaretLine, mCaretParagraph, mCaretStickyX
    // - mDrawnCaret, mDoDrawCaret
    // - mShowViewportDebug, mShowBoxStats, mShowBoxOutlines

    // Create and own document and layout
    // Document is auto-initialized with ^Z (EOF marker) in its constructor
    mDocument = new cDocument();
    mLayout = new cLayout();

    // Common initialization (colors, timers, widget setup, etc.)
    Init() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  sharedDocument [in] existing document to share (not owned)
/// @param  parent [in] parent widget (optional)
///
/// @return nothing
///
/// @brief
/// Shared-document constructor for reveal codes pane. Uses an existing
/// document (not owned) with its own layout. The codes editor registers
/// as a listener so it receives change notifications from the shared doc.
///
/////////////////////////////////////////////////////////////////////////////
cEditorCtrl::cEditorCtrl(cDocument* sharedDocument, QWidget* parent)
    : QWidget(parent)
    , cEditorBase()
    , mInput(nullptr)
    , mProgress(nullptr)
    , mScrollbar(nullptr)
    , mInputMode(INPUT_WORDSTAR)
{
    // Share existing document (not owned by this editor)
    mDocument = sharedDocument;
    mOwnsDocument = false;
    mLayout = new cLayout();

    // Common initialization (colors, timers, widget setup, etc.)
    Init() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Common initialization shared by both constructors. Called after
/// mDocument and mLayout are set up. Initializes colors, widget
/// attributes, timers, input handler, and triggers first idle layout.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::Init(void)
{
    // Create input handler using Strategy Pattern
    SetInputMode(INPUT_WORDSTAR);

    // Qt-specific caret position (synced from base class)
    mCaretPosQt = QRectF(0, 0, 30, 300);
    mLastPaintedCaretPosQt = mCaretPosQt;
    mLastPaintedScrollOffset = mScrollOffset;

    // Enable Input Method (IME) support for CJK text input
    // This allows Japanese, Chinese, Korean, etc. input via system IME
    setAttribute(Qt::WA_InputMethodEnabled);

    // Initialize page scale to default (fixed DPI scale)
    mPageScale = 1.0 / FONTSCALE;
    mHorizScrollOffset = 0;

    // Default colors for visual display
    mBGroundColour = QColor(245, 245, 245);         // Light gray background
    mHasFocusDim = true;                              // Assume focused until told otherwise
    mTextColour = QColor(0, 0, 0);                  // Black text
    mHighlightColour = QColor(0, 150, 200, 75);    // Cyan with alpha
    mHighlightFgColour = QColor(0, 0, 0);           // Black text for control codes
    mDotColour = QColor(100, 200, 200, 190);        // Light cyan with alpha
    mDotFgColour = QColor(0, 0, 0);                 // Black text for dot commands
    mBlockColour = QColor(50, 100, 200, 75);       // Blue with alpha
    mCommentColour = QColor(255, 178, 102, 190);    // Orange with alpha
    mCommentFgColour = QColor(0, 0, 0);             // Black text for comments
    mUnknownColour = QColor(194, 70, 65, 190);      // Red with alpha
    mUnknownFgColour = QColor(255, 255, 255);       // White text for unknown
    mErrorColour = QColor(255, 200, 200);           // Light red
    mErrorFgColour = QColor(255, 255, 255);         // White text for errors
    mNotImplementedColour = QColor(255, 220, 200);  // Light orange
    mNotImplementedFgColour = QColor(0, 0, 0);      // Black text for not implemented

    // Initialize highlight tracking
    mBlockCoords.clear();
    mSearchColour = QColor(50, 100, 200, 75);      // Darker blue, more opaque (75%)

    // Initialize UI dialog state
    mPrintLayout = nullptr;                         // Created on-demand for print preview
    mInPrintPreview = false;                        // Not in print preview mode

    // Initialize main window integration
    mWordTsar = nullptr;                            // Set by SetFrame()
    mRuler = nullptr;                               // Set by SetRuler()
    mFullScreen = false;                            // Start in windowed mode

    // Initialize preferences dialog state
    mShortName = "";                                // Empty by default
    mLongName = "";                                 // Empty by default
    mAlwaysDot = true;                              // Show dots by default
    mAlwaysFlag = true;                             // Show flag column by default
    mDispScrollBar = true;                          // Display scrollbar by default
    mDispStyleBar = true;                           // Display style bar by default
    mDispStatusBar = true;                          // Display status bar by default
    mDispStatusBarBeforeHelpLevel0 = true;          // Restored when leaving help level 0
    mDispRuler = true;                              // Display ruler by default
    mDispMenu = true;                               // Display menu bar by default

    // Register as listener for document change notifications
    mDocument->AddListener(this) ;

    // Sync document's ShowControl to match display settings default (SHOW_ALL)
    // The old editor did this in its constructor via SetShowControls(SHOW_ALL)
    mDocument->SetShowControl(mDisplaySettings.showControl);
    // Prevent Qt from auto-filling background on update()
    // CRITICAL for XOR caret drawing
    setAttribute(Qt::WA_OpaquePaintEvent);

    // Allow widget to receive focus
    setFocusPolicy(Qt::StrongFocus);

    // Let idle layout handle initial layout instead of calling LayoutDocument()
    // This preserves empty mParagraphLayout for first-time incremental layout
    // IdleLayout() will be triggered below and will layout from paragraph 0
    if (mLayout && mDocument)
    {
        // Initialize incremental layout state for first layout
        mLayoutParagraph = 0;
        mLayoutInt = false;
        mLayoutRest = false;
    }

    // Initialize caret position (will be recalculated after first layout)
    CalculateCaretPosition();

    // Create caret timer
    mCaretTimer = new QTimer(this);
    mCaretTimer->setSingleShot(true);
    connect(mCaretTimer, &QTimer::timeout, this, &cEditorCtrl::OnCaretTimer);
    mCaretTimer->start(mCaretBlinkRate);

    // Create auto-save timer
    mAutoSaveTimer = new QTimer(this);
    mAutoSaveTimer->setSingleShot(false);  // Repeating timer
    connect(mAutoSaveTimer, &QTimer::timeout, this, &cEditorCtrl::OnAutoSaveTimer);
    SetAutoSaveInterval(mAutoSaveIntervalSec);

    // Create recovery file timer
    mRecoveryTimer = new QTimer(this);
    connect(mRecoveryTimer, &QTimer::timeout, this, &cEditorCtrl::OnRecoveryTimer);
    mRecoveryTimer->start(RECOVERY_INTERVAL_SEC * 1000);

    // Trigger initial idle layout after 1ms
    // Uses QTimer::singleShot() for on-demand scheduling pattern (not persistent timer)
    // Timer will reschedule itself in OnIdle() while work remains, stops when complete
    QTimer::singleShot(1, this, SLOT(OnIdle()));
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Destructor. Qt timer is auto-deleted by parent relationship.
/// Deletes WordStar input handler.
///
/////////////////////////////////////////////////////////////////////////////
cEditorCtrl::~cEditorCtrl(void)
{
    // Delete file type handlers
    for (auto* fileType : mFileTypes)
    {
        delete fileType;
    }
    mFileTypes.clear();

    // Delete input handler (polymorphic deletion)
    delete mInput;

    // Deregister from document before deleting it
    if (mDocument != nullptr)
    {
        mDocument->RemoveListener(this) ;
    }

    // Delete owned document and layout
    if (mOwnsDocument)
    {
        delete mDocument;
    }
    delete mLayout;

    // Qt timer is auto-deleted (parent is this widget)
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return QSize  minimum size hint for layout
///
/// @brief
/// Returns minimum size for this widget. Required by QVBoxLayout to
/// allocate space when hidden help panels are shown via show().
///
/////////////////////////////////////////////////////////////////////////////
QSize cEditorCtrl::minimumSizeHint(void) const
{
    return QSize(100, 100);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return QSize  preferred size hint for layout
///
/// @brief
/// Returns preferred size for this widget. Required by QVBoxLayout to
/// allocate space when hidden help panels are shown via show().
///
/////////////////////////////////////////////////////////////////////////////
QSize cEditorCtrl::sizeHint(void) const
{
    return QSize(800, 600);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  PARAGRAPH_T fromParagraph [in] earliest affected paragraph
///
/// @return nothing
///
/// @brief
/// Called by the document when it is mutated (Insert, Delete, etc.).
/// Sets dirty flags for idle layout rewind. Does NOT call PerformVisualUpdate()
/// because layout hasn't run yet -- keyPressEvent handles visual updates after
/// incremental layout with current data.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::OnDocumentChanged(PARAGRAPH_T fromParagraph)
{
    // Set dirty flags in base class (for idle layout rewind)
    cEditorBase::OnDocumentChanged(fromParagraph) ;

    // Mark that a document mutation occurred (for keyPressEvent flow tracking).
    // Suppressed during batch -- EndBatchUpdate sets the flag when count drops to 0.
    if (mBatchUpdateCount == 0)
    {
        if (mSiblingEditor == nullptr || hasFocus())
        {
            // Active editor (or sole editor): defer visual update to keyPressEvent
            mListenerHandledUpdate = true ;
        }
        else
        {
            // Sibling editor (no keyPressEvent running): self-update immediately
            PerformPostCommandUpdate() ;
            TriggerIdleLayout() ;       // re-layout paragraphs beyond visible range
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Called by the document after Clear(). Triggers full relayout
/// unless the document is loading (file I/O) or batch is active.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::OnDocumentCleared(void)
{
    // Set dirty flags in base class
    cEditorBase::OnDocumentCleared() ;

    if (!mDocument->GetLoading() && mBatchUpdateCount == 0)
    {
        LayoutDocument(true) ;
        CalculateCaretPosition() ;
        ScrollIntoView() ;
        UpdateScrollbar() ;
        update() ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  eDisplayMode newMode [in] the display mode about to be set
///
/// @return nothing
///
/// @brief
/// Hook called before display mode changes. Auto-hides the reveal codes
/// pane when leaving page mode, since reveal codes is a page-mode feature.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::OnBeforeDisplayModeChange(eDisplayMode newMode)
{
    if (mWordTsar != nullptr && mWordTsar->IsRevealCodesVisible() &&
        mDisplaySettings.mode == DISPLAY_PAGE && newMode != DISPLAY_PAGE)
    {
        mWordTsar->ToggleRevealCodes() ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  eDisplayMode newMode [in] the mode that was just set
///
/// @return nothing
///
/// @brief
/// Update the View menu label after a display mode change.
/// In page mode the menu says "Show Formatting", in continuous mode it says
/// "Command Tags".
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::OnAfterDisplayModeChange(eDisplayMode newMode)
{
    if (mWordTsar != nullptr)
    {
        mWordTsar->UpdateCommandTagsLabel(newMode) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Trigger background/idle layout via QTimer. Used by sibling editors
/// (reveal codes) to ensure paragraphs beyond the visible range get
/// re-laid-out after a document mutation in the other editor.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::TriggerIdleLayout(void)
{
    QTimer::singleShot(1, this, SLOT(OnIdle())) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return true if the last OnIdle() rescheduled itself
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::IsIdleLayoutRunning(void) const
{
    return mIdleLayoutRunning ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Single visual update method. Recalculates caret position, scrolls
/// the viewport to keep the caret visible, and triggers a repaint.
///
/// This replaces scattered CalculateCaretPosition + ScrollIntoView +
/// Repaint calls throughout the editor. All document mutations drive
/// visual updates through OnDocumentChanged calls PerformVisualUpdate.
///
/// Note: incremental layout is NOT done here -- keyPressEvent handles
/// that in its centralized update block (always, for both mutation and
/// navigation keys). This matches the current behavior where scattered
/// methods do caret+scroll+paint without layout.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::PerformVisualUpdate(void)
{
    if (!mLayout || !mDocument)
    {
        return ;
    }

    // Caret, scroll, paint
    CalculateCaretPosition() ;
    ScrollIntoView() ;
    CalculateCaretPosition() ;      // recalculate after scroll adjusts viewport
    UpdateHorizontalScroll() ;
    UpdateScrollbar() ;
    update() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Horizontal scroll follows the caret: 0 while the caret fits in the
/// unscrolled view, otherwise shift the view just enough to keep the caret's
/// display X visible (with a small margin). Lines can be wider than the view
/// when reveal decorations (control code badges, markers) extend past the
/// margin.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::UpdateHorizontalScroll(void)
{
    if (!mLayout || !mDocument)
    {
        return ;
    }

    constexpr COORD_T SCROLL_MARGIN = 360 ;     // quarter inch

    COORD_T viewWidth = static_cast<COORD_T>(width()) * FONTSCALE ;
    if (mPageScale > 0)
    {
        viewWidth = static_cast<COORD_T>(width() / mPageScale) ;
    }
    if (mDisplaySettings.mode == DISPLAY_PAGE)
    {
        viewWidth -= mDisplaySettings.pageBorder ;
    }
    else
    {
        // continuous: the text area is the paper width (the flag column is right of it)
        viewWidth = std::min(viewWidth, mLayout->GetPaperWidth()) ;
    }

    COORD_T caretRight = mCaretX + mCaretWidth + SCROLL_MARGIN ;
    if (caretRight <= viewWidth)
    {
        mHorizScrollOffset = 0 ;
    }
    else if (caretRight - mHorizScrollOffset > viewWidth)
    {
        mHorizScrollOffset = caretRight - viewWidth ;
    }
    else if (mCaretX - mHorizScrollOffset < SCROLL_MARGIN)
    {
        mHorizScrollOffset = std::max(static_cast<COORD_T>(0), mCaretX - SCROLL_MARGIN) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return COORD_T - current horizontal scroll in twips
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorCtrl::GetHorizontalScroll(void) const
{
    return mHorizScrollOffset ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  line [in] a laid-out line
///
/// @return true if the line's display end (with reveal decorations) is past
///         the right edge of the continuous view's text area at the current
///         horizontal scroll (the flag column then shows "+")
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::LineRunsPastTextArea(const sLineLayout& line) const
{
    if (!mLayout)
    {
        return false ;
    }

    COORD_T lineEnd = line.pagex + line.LayoutEndX() + line.DecorationWidth() - mHorizScrollOffset ;
    return lineEnd > mLayout->GetPaperWidth() ;
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  eInputMode mode [in] Input mode to switch to
///
/// @return nothing
///
/// @brief
/// Set the keyboard input mode 
/// Deletes the current input handler and creates a new one for the
/// specified mode. Currently only WordStar mode is supported.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetInputMode(eInputMode mode)
{
    // Build the new handler before touching mInput so it is never null
    IInputHandler *newInput = nullptr;
    switch (mode)
    {
        case INPUT_WORDSTAR:
            newInput = new cWordStarInput(this);
            break;

        case INPUT_MODERN:
            newInput = new cModernInput(this);
            break;

        default:
            // Fallback to WordStar
            newInput = new cWordStarInput(this);
            mode = INPUT_WORDSTAR;
            break;
    }

    // Swap in the new handler, then delete the old one
    IInputHandler *oldInput = mInput;
    mInput = newInput;
    delete oldInput;

    mInputMode = mode;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return eInputMode Current input mode
///
/// @brief
/// Get the current keyboard input mode.
///
/////////////////////////////////////////////////////////////////////////////
eInputMode cEditorCtrl::GetInputMode(void) const
{
    return mInputMode;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Implements pure virtual from cEditorBase.
/// Triggers Qt repaint via update().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::Repaint(void)
{
    update();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return viewport height in twips
///
/// @brief
/// Implements pure virtual from cEditorBase.
/// Returns Qt widget height converted to twips.
///
/////////////////////////////////////////////////////////////////////////////
COORD_T cEditorCtrl::GetViewportHeight(void) const
{
    // Convert pixel height to twips using actual rendering scale
    // mPageScale converts twips to pixels, so pixels to twips is 1/mPageScale
    if (mPageScale > 0)
    {
        return static_cast<COORD_T>(height() / mPageScale);
    }
    // Fallback before mPageScale is initialized
    return static_cast<COORD_T>(height()) * FONTSCALE;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  delay [in] timer delay in milliseconds
///
/// @return nothing
///
/// @brief
/// Implements pure virtual from cEditorBase.
/// Starts Qt caret blink timer.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::StartCaretTimer(long delay)
{
    mCaretTimer->start(delay);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Implements pure virtual from cEditorBase.
/// Stops Qt caret blink timer.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::StopCaretTimer(void)
{
    mCaretTimer->stop();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  offset [in] new scroll offset in twips
///
/// @return nothing
///
/// @brief
/// Overrides cEditorBase::SetScrollOffset to sync scrollbar value.
/// Calls base class implementation for clamping and state update,
/// then syncs the Qt scrollbar widget.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetScrollOffset(COORD_T offset)
{
    // Call base class implementation (handles clamping and mScrollOffset update)
    cEditorBase::SetScrollOffset(offset);

    // Sync scrollbar value to match new offset
    UpdateScrollbar();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  scrollbar [in] scrollbar widget to use (or nullptr)
///
/// @return nothing
///
/// @brief
/// Sets the scrollbar for this editor. Scrollbar is optional.
/// If provided, connects valueChanged signal to update viewport.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetScrollbar(QScrollBar* scrollbar)
{
    // Disconnect old scrollbar if it exists
    if (mScrollbar)
    {
        disconnect(mScrollbar, &QScrollBar::valueChanged,
                   this, &cEditorCtrl::OnScrollbarChanged);
    }

    // Store new scrollbar
    mScrollbar = scrollbar;

    // Connect new scrollbar if provided
    if (mScrollbar)
    {
        connect(mScrollbar, &QScrollBar::valueChanged,
                this, &cEditorCtrl::OnScrollbarChanged);

        // Initial update to sync scrollbar with current state
        UpdateScrollbar();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Updates scrollbar range and position based on document height.
/// Uses Y-coordinates (twips), NOT line numbers.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::UpdateScrollbar(void)
{
    // Guard: scrollbar is optional
    if (!mScrollbar || !mLayout)
    {
        return;
    }

    // Get total document height in twips
    COORD_T totalHeight = CalculateTotalDocumentHeight();

    // Get viewport height in twips
    COORD_T viewportHeight = GetViewportHeight();

    // Calculate maximum scroll position
    COORD_T maxScroll = totalHeight - viewportHeight;
    if (maxScroll < 0)
    {
        maxScroll = 0;
    }

    // Block signals to prevent OnScrollbarChanged loop
    QSignalBlocker blocker(mScrollbar);

    // Set scrollbar range
    mScrollbar->setRange(0, static_cast<int>(maxScroll));

    // Set scrollbar current position
    mScrollbar->setValue(static_cast<int>(mScrollOffset));

    // Set page step
    mScrollbar->setPageStep(static_cast<int>(viewportHeight));

    // Set single step
    COORD_T avgLineHeight = mLayout->GetAverageLineHeight();
    mScrollbar->setSingleStep(static_cast<int>(avgLineHeight));
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Recalculate mPageScale from current display mode and window geometry.
/// Shared by paintEvent (for rendering) and keyPressEvent (for viewport
/// calculations before GetLastVisibleParagraph).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::RecalculatePageScale(void)
{
    if (!mLayout)
    {
        return;
    }

    if (mDisplaySettings.mode == DISPLAY_CONTINUOUS)
    {
        COORD_T mPaperWidth = mLayout->GetPaperWidth();
        if (mPaperWidth > 0)
        {
            mPageScale = (static_cast<double>(width()) - INDICATOR_SPACE_PIXELS) / mPaperWidth;
        }
    }
    else
    {
        // Page mode
        COORD_T mPaperWidth = mLayout->GetPaperWidth();
        COORD_T pageBorder = mDisplaySettings.pageBorder;
        if (mPaperWidth > 0)
        {
            mPageScale = static_cast<double>(width()) / (mPaperWidth + 2 * pageBorder);
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return const QRectF& - Qt caret rectangle
///
/// @brief
/// Returns the Qt-specific caret rectangle (synced from base class).
///
/////////////////////////////////////////////////////////////////////////////
const QRectF& cEditorCtrl::GetCaretPosQt(void) const
{
    return mCaretPosQt;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the highlight color for control code backgrounds.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetHighlightColour(const QColor& color)
{
    mHighlightColour = QColor(color.red(), color.green(), color.blue(), 190);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the foreground color for control code text.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetHighlightFgColour(const QColor& color)
{
    mHighlightFgColour = color;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the color for DOT_GOOD commands (green).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetDotColour(const QColor& color)
{
    mDotColour = QColor(color.red(), color.green(), color.blue(), 190);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the foreground color for DOT_GOOD command text.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetDotFgColour(const QColor& color)
{
    mDotFgColour = color;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the color for comment backgrounds (blue).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetCommentColour(const QColor& color)
{
    mCommentColour = QColor(color.red(), color.green(), color.blue(), 190);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the foreground color for comment text.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetCommentFgColour(const QColor& color)
{
    mCommentFgColour = color;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the color for DOT_UNKNOWN commands (yellow).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetUnknownColour(const QColor& color)
{
    mUnknownColour = QColor(color.red(), color.green(), color.blue(), 190);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the foreground color for DOT_UNKNOWN command text.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetUnknownFgColour(const QColor& color)
{
    mUnknownFgColour = color;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the color for DOT_ERROR commands (red).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetErrorColour(const QColor& color)
{
    mErrorColour = QColor(color.red(), color.green(), color.blue(), 190);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the foreground color for DOT_ERROR command text.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetErrorFgColour(const QColor& color)
{
    mErrorFgColour = color;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the color for DOT_NOTIMPLEMENTED commands (orange).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetNotImplementedColour(const QColor& color)
{
    mNotImplementedColour = QColor(color.red(), color.green(), color.blue(), 190);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the foreground color for DOT_NOTIMPLEMENTED command text.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetNotImplementedFgColour(const QColor& color)
{
    mNotImplementedFgColour = color;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the default text color.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetTextColour(const QColor& color)
{
    mTextColour = color;

    // NOTE: No layout propagation needed -- rendering checks IsDefault()
    // on the sentinel and uses mTextColour at draw time.
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] block highlight color
///
/// @return nothing
///
/// @brief
/// Sets block highlight color with alpha transparency.
/// Forces alpha to 127 (50% opacity) for semi-transparent overlay.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetBlockColour(const QColor& color)
{
    mBlockColour = QColor(color.red(), color.green(), color.blue(), 127);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] search highlight color
///
/// @return nothing
///
/// @brief
/// Sets search highlight color with alpha transparency.
/// Forces alpha to 190 (75% opacity) for slightly more opaque overlay.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetSearchColour(const QColor& color)
{
    mSearchColour = QColor(color.red(), color.green(), color.blue(), 75);
}


/////////////////////////////////////////////////////////////////////////////
// COLOR GETTERS AND SETTERS
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @param  color [in] color to set
///
/// @return nothing
///
/// @brief
/// Sets the background color for the editor.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetBGroundColour(const QColor& color)
{
    mBGroundColour = color;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QColor - current background color
///
/// @brief
/// Returns the background color for the editor.
///
/////////////////////////////////////////////////////////////////////////////
QColor cEditorCtrl::GetBGroundColour(void) const
{
    return mBGroundColour;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QColor - current text color
///
/// @brief
/// Returns the default text color.
///
/////////////////////////////////////////////////////////////////////////////
QColor cEditorCtrl::GetTextColour(void) const
{
    return mTextColour;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QColor - current highlight color
///
/// @brief
/// Returns the highlight color for control code backgrounds.
///
/////////////////////////////////////////////////////////////////////////////
QColor cEditorCtrl::GetHighlightColour(void) const
{
    return mHighlightColour;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QColor - current dot color
///
/// @brief
/// Returns the color for DOT_GOOD commands.
///
/////////////////////////////////////////////////////////////////////////////
QColor cEditorCtrl::GetDotColour(void) const
{
    return mDotColour;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QColor - current block color
///
/// @brief
/// Returns the block highlight color.
///
/////////////////////////////////////////////////////////////////////////////
QColor cEditorCtrl::GetBlockColour(void) const
{
    return mBlockColour;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QColor - current comment color
///
/// @brief
/// Returns the color for comment backgrounds.
///
/////////////////////////////////////////////////////////////////////////////
QColor cEditorCtrl::GetCommentColour(void) const
{
    return mCommentColour;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QColor - current error color
///
/// @brief
/// Returns the color for DOT_ERROR commands.
///
/////////////////////////////////////////////////////////////////////////////
QColor cEditorCtrl::GetErrorColour(void) const
{
    return mErrorColour;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QColor - current unknown color
///
/// @brief
/// Returns the color for DOT_UNKNOWN commands.
///
/////////////////////////////////////////////////////////////////////////////
QColor cEditorCtrl::GetUnknownColour(void) const
{
    return mUnknownColour;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QColor - current not implemented color
///
/// @brief
/// Returns the color for DOT_NOTIMPLEMENTED commands.
///
/////////////////////////////////////////////////////////////////////////////
QColor cEditorCtrl::GetNotImplementedColour(void) const
{
    return mNotImplementedColour;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Clears all highlight rectangles.
/// Called before regenerating highlights during repaint or viewport change.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::ClearHighlights(void)
{
    mBlockCoords.clear();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Syncs base class caret coordinates to Qt rectangle.
/// Called before rendering to ensure Qt rect matches base class state.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SyncCaretToQt(void)
{
    mCaretPosQt.setX(mCaretX);
    mCaretPosQt.setY(mCaretY);
    mCaretPosQt.setWidth(mCaretWidth);
    mCaretPosQt.setHeight(mCaretHeight);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return QRect - caret area in widget pixels, padded by one pixel; empty
///                 if mCaretPosQt is empty
///
/// @brief
/// Maps mCaretPosQt through the same scale and translation the caret
/// painter uses.
///
/////////////////////////////////////////////////////////////////////////////
QRect cEditorCtrl::CaretPixelRect(void) const
{
    if (mCaretPosQt.isEmpty())
    {
        return QRect();
    }

    return CaretToPixels(mCaretPosQt).adjusted(-1, -1, 1, 1);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  caret [in] caret rectangle in twips
///
/// @return QRect - the caret in widget pixels
///
/// @brief
/// Maps the caret through the same scale and translation the caret
/// painter uses.
///
/////////////////////////////////////////////////////////////////////////////
QRect cEditorCtrl::CaretToPixels(const QRectF& caret) const
{
    QTransform toPixels;
    toPixels.scale(mPageScale, mPageScale);
    if (mDisplaySettings.mode == DISPLAY_PAGE)
    {
        toPixels.translate(mDisplaySettings.pageBorder, mDisplaySettings.pageBorder);
    }
    toPixels.translate(-mHorizScrollOffset, 0);
    return toPixels.mapRect(caret).toAlignedRect();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  value [in] new scrollbar value (in twips)
///
/// @return nothing
///
/// @brief
/// Handles scrollbar value changes from user interaction.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::OnScrollbarChanged(int value)
{
    // Update scroll offset from scrollbar
    COORD_T newOffset = static_cast<COORD_T>(value);

    // Clamp to valid range
    if (newOffset < 0)
    {
        newOffset = 0;
    }

    if (mLayout)
    {
        COORD_T totalHeight = CalculateTotalDocumentHeight();
        COORD_T viewportHeight = GetViewportHeight();
        COORD_T maxScroll = totalHeight - viewportHeight;

        if (maxScroll < 0)
        {
            maxScroll = 0;
        }

        if (newOffset > maxScroll)
        {
            newOffset = maxScroll;
        }
    }

    // Update scroll offset
    mScrollOffset = newOffset;
    mViewport.scrollOffset = newOffset;

    // Recalculate viewport
    CalculateViewport();

    // Rebuild display list
    if (mLayout)
    {
        mDisplayList.Build(mViewport, mLayout);
    }

    // Recalculate caret position with new scroll offset
    CalculateCaretPosition();

    // Trigger repaint
    update();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  QResizeEvent *event [in] - the resize event
///
/// @return nothing
///
/// @brief
/// Handles widget resize. Recalculates caret position and scrolls to
/// keep the caret visible after viewport dimensions change.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event) ;

    // Recalculate page scale for new window geometry, then do full visual update
    RecalculatePageScale() ;
    PerformVisualUpdate() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  event [in] wheel event
///
/// @return nothing
///
/// @brief
/// Handles mouse wheel scrolling.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::wheelEvent(QWheelEvent* event)
{
    // Guard: need layout
    if (!mLayout)
    {
        event->ignore();
        return;
    }

    QPoint pixelDelta = event->pixelDelta();
    QPoint angleDelta = event->angleDelta();

    if (pixelDelta.y() == 0 && angleDelta.y() == 0)
    {
        event->ignore();
        return;
    }

    COORD_T scrollAmount = 0;
    if (pixelDelta.y() != 0 && mPageScale > 0)
    {
        // Trackpad: scroll by the pixel distance, converted to twips
        scrollAmount = -static_cast<COORD_T>(pixelDelta.y()) / mPageScale;
    }
    else
    {
        // Wheel: 120 units scroll one line; the remainder carries to the next event
        mWheelAngleRemainder += angleDelta.y();
        int numSteps = mWheelAngleRemainder / 120;
        mWheelAngleRemainder -= numSteps * 120;

        COORD_T lineHeight = mLayout->GetAverageLineHeight();
        scrollAmount = -numSteps * lineHeight;
    }

    // Apply scroll (base class method handles everything)
    SetScrollOffset(mScrollOffset + scrollAmount);

    // Recalculate caret position with new scroll offset
    CalculateCaretPosition();

    // Sync scrollbar if present
    if (mScrollbar)
    {
        QSignalBlocker blocker(mScrollbar);
        mScrollbar->setValue(static_cast<int>(mScrollOffset));
    }

    event->accept();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  event [in] paint event
///
/// @return nothing
///
/// @brief
/// Main paint handler. Dispatches to appropriate display mode renderer.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);

    // Check if this is a timer-triggered caret blink
    if (mDoDrawCaret)
    {
        // Guard against a stale blink tick racing a still-pending full repaint.
        // Qt coalesces multiple update() calls into a single paintEvent, so if the
        // caret-blink timer's timeout is processed after a scroll/navigation/edit
        // already requested a real repaint (via update()) but before that paint
        // event is dispatched, mDoDrawCaret can end up true here even though the
        // viewport actually needs a full redraw. Taking the cheap XOR-only caret
        // path in that case would leave stale (unscrolled) content on screen with
        // just the caret toggling on top of it -- visible as flicker/stutter
        // during sustained fast scrolling (e.g. holding an arrow key). Only take
        // the cheap path if nothing has moved since the last full repaint.
        // The caret-only path paints nothing outside the caret, so it also
        // requires the paint region to lie inside the caret area.
        // A change to the text since the last full repaint needs a full
        // repaint of the whole window.
        SyncCaretToQt();
        bool textChanged = mDocument && mDocument->GetChangeCount() != mLastPaintedChangeCount;
        if (!textChanged && mScrollOffset == mLastPaintedScrollOffset && mCaretPosQt == mLastPaintedCaretPosQt
            && event->region().subtracted(QRegion(CaretPixelRect())).isEmpty())
        {
            painter.save();
            painter.scale(mPageScale, mPageScale);
            if (mDisplaySettings.mode == DISPLAY_PAGE)
            {
                painter.translate(mDisplaySettings.pageBorder, mDisplaySettings.pageBorder);
            }
            painter.translate(-mHorizScrollOffset, 0);
            DrawCaret(painter);
            painter.restore();
            return;
        }

        // Stale -- fall through to a full repaint below instead.
        if (textChanged)
        {
            update();
        }
        mDoDrawCaret = false;
    }

    // FULL DOCUMENT REPAINT
    mDrawnCaret = false;

    if (!mLayout)
    {
        return;
    }

    // During full layout (LayoutDocument), layout data structures are being
    // rebuilt and are not in a consistent state for rendering. Paint events
    // arrive here because the progress callback calls processEvents() to
    // update the status bar. Skip the full repaint -- the status bar update
    // is handled separately by mWordTsar->SetStatus().
    if (mLayout->InFullLayout())
    {
        return;
    }

    // Paragraphs on screen laid out before the last change to the text are
    // laid out again; the whole window is repainted when this paint covers
    // less
    if (LayoutOutdatedParagraphsOnScreen() && !QRegion(rect()).subtracted(event->region()).isEmpty())
    {
        update();
    }

    // Fill entire widget background first (pixel coordinates, no scaling)
    if (mDisplaySettings.mode == DISPLAY_PAGE)
    {
        // Page mode: desk area derives from paper color (darker neutral)
        QColor deskColor = QColor(
            static_cast<int>(mBGroundColour.red() * 0.5),
            static_cast<int>(mBGroundColour.green() * 0.5),
            static_cast<int>(mBGroundColour.blue() * 0.5));

        // Dim when this pane is inactive (reveal codes split)
        if (mSiblingEditor != nullptr && !mHasFocusDim)
        {
            deskColor = QColor(
                static_cast<int>(deskColor.red() * 0.65),
                static_cast<int>(deskColor.green() * 0.65),
                static_cast<int>(deskColor.blue() * 0.65));
        }
        painter.fillRect(rect(), deskColor);
    }
    else
    {
        // Continuous mode: use configured background color directly
        QColor bgColor = mBGroundColour;
        if (mSiblingEditor != nullptr && !mHasFocusDim)
        {
            bgColor = QColor(
                static_cast<int>(bgColor.red() * 0.65),
                static_cast<int>(bgColor.green() * 0.65),
                static_cast<int>(bgColor.blue() * 0.65));
        }
        painter.fillRect(rect(), bgColor);
    }


    // Initialize caret position if not yet set
    if (mCaretX == 0 && mCaretY == 0)
    {
        if (mLayout->GetNumberOfParagraphs() > 0)
        {
            // Use black box API instead of accessing paragraph->lines
            LINE_T firstLine = mLayout->GetFirstLineOfParagraph(0);
            if (firstLine >= 0)
            {
                mCaretX = mLayout->GetLineBaseX(firstLine);
                mCaretY = mLayout->GetLineScreenY(firstLine) - mScrollOffset;
                mCaretWidth = DEFAULT_CARET_WIDTH;
                mCaretHeight = mLayout->GetLineHeight(firstLine);
                mCaretLine = firstLine;
                AdjustCaretYForPageMode(mLayout->GetLineByRawLineNumber(firstLine));
            }
        }
    }

    // Sync base class coordinates to Qt rectangle
    SyncCaretToQt();

    // Convert viewport height to twips
    COORD_T viewportHeightTwips = GetViewportHeight();

    // Draw debug overlays FIRST (uses pixel coordinates, before scaling)
    if (mShowViewportDebug || mShowBoxStats)
    {
        painter.setRenderHint(QPainter::Antialiasing);

        QColor overlayBg(0, 0, 0, 200);
        QColor textColor(255, 255, 255);
        QColor highlightColor(0, 255, 0);

        // QFont font("Courier", 10);
        // painter.setFont(font);

        int startY = 10;
        int lineHeight = 20;
        int currentY = startY;

        const_cast<cEditorCtrl*>(this)->CalculateViewport();

        if (mShowViewportDebug)
        {
            painter.fillRect(10, startY - 5, 500, 200, overlayBg);

            painter.setPen(highlightColor);
            painter.drawText(15, currentY, "=== VIEWPORT DEBUG (Press V to hide) ===");
            currentY += lineHeight;

            painter.setPen(textColor);

            QString bounds = QString("Viewport Y Range: %1 to %2 twips")
                            .arg(mViewport.topY)
                            .arg(mViewport.bottomY);
            painter.drawText(15, currentY, bounds);
            currentY += lineHeight;

            QString height = QString("Viewport Height: %1 twips (%2 pixels)")
                            .arg(mViewport.viewportHeight)
                            .arg(this->height());
            painter.drawText(15, currentY, height);
            currentY += lineHeight;

            QString scroll = QString("Scroll Offset: %1 twips")
                            .arg(mViewport.scrollOffset);
            painter.drawText(15, currentY, scroll);
            currentY += lineHeight;

            QString boxCount = QString("Visible Boxes: %1 of %2 total")
                              .arg(mViewport.visibleBoxes.size())
                              .arg(mLayout->GetBoxCount());
            painter.drawText(15, currentY, boxCount);
            currentY += lineHeight;

            painter.setPen(highlightColor);
            painter.drawText(15, currentY, "First 5 visible boxes:");
            currentY += lineHeight;

            painter.setPen(textColor);
            int boxesToShow = std::min(5, (int)mViewport.visibleBoxes.size());
            for (int i = 0; i < boxesToShow; ++i)
            {
                const sBoxes* box = mViewport.visibleBoxes[i];
                QString boxInfo = QString("  Box %1: Y=[%2..%3] X=[%4..%5] Page %6")
                                 .arg(box->boxNumber)
                                 .arg(box->screenYTop)
                                 .arg(box->screenYBottom)
                                 .arg(box->left)
                                 .arg(box->right)
                                 .arg(box->pageNumber);
                painter.drawText(15, currentY, boxInfo);
                currentY += lineHeight;
            }

            currentY += lineHeight;
        }

        if (mShowBoxStats)
        {
            painter.fillRect(10, currentY - 5, 500, 180, overlayBg);

            painter.setPen(highlightColor);
            painter.drawText(15, currentY, "=== BOX STATISTICS (Press B to hide) ===");
            currentY += lineHeight;

            painter.setPen(textColor);

            int totalBoxes = mLayout->GetBoxCount();
            QString total = QString("Total Boxes: %1").arg(totalBoxes);
            painter.drawText(15, currentY, total);
            currentY += lineHeight;

            int pageCount = mLayout->GetNumberOfPages();
            double avgBoxesPerPage = (pageCount > 0) ? (double)totalBoxes / pageCount : 0;
            QString avg = QString("Average Boxes per Page: %1")
                         .arg(avgBoxesPerPage, 0, 'f', 2);
            painter.drawText(15, currentY, avg);
            currentY += lineHeight;

            std::map<PAGE_T, int> boxesPerPage;
            const std::vector<sBoxes>& allBoxes = mLayout->GetGlobalBoxList();
            for (const auto& box : allBoxes)
            {
                boxesPerPage[box.pageNumber]++;
            }

            painter.setPen(highlightColor);
            painter.drawText(15, currentY, "Boxes per page (first 5 pages):");
            currentY += lineHeight;

            painter.setPen(textColor);
            int pagesToShow = std::min(5, (int)boxesPerPage.size());
            auto it = boxesPerPage.begin();
            for (int i = 0; i < pagesToShow && it != boxesPerPage.end(); ++i, ++it)
            {
                QString pageInfo = QString("  Page %1: %2 boxes")
                                  .arg(it->first)
                                  .arg(it->second);
                painter.drawText(15, currentY, pageInfo);
                currentY += lineHeight;
            }

            currentY += lineHeight;
            painter.setPen(highlightColor);
            painter.drawText(15, currentY, "Document Statistics:");
            currentY += lineHeight;

            painter.setPen(textColor);
            QString lines = QString("  Total Lines: %1").arg(mLayout->GetNumberOfLines());
            painter.drawText(15, currentY, lines);
            currentY += lineHeight;

            QString paras = QString("  Total Paragraphs: %1").arg(mLayout->GetNumberOfParagraphs());
            painter.drawText(15, currentY, paras);
            currentY += lineHeight;
        }
    }

    // Apply scaling based on display mode
    painter.save();

    // Generate highlight rectangles for current viewport (before scaling)
    // This must be done once before rendering either mode
    GenerateHighlightRects();

    // Recalculate page scale for current window geometry and display mode
    RecalculatePageScale();

    if (mDisplaySettings.mode == DISPLAY_CONTINUOUS)
    {
        painter.scale(mPageScale, mPageScale);
        DrawContinuousMode(painter, viewportHeightTwips);
    }
    else
    {
        // Page mode: scale and translate for page borders
        COORD_T pageBorder = mDisplaySettings.pageBorder;
        painter.scale(mPageScale, mPageScale);
        painter.translate(pageBorder - mHorizScrollOffset, pageBorder);

        DrawPageMode(painter, viewportHeightTwips);
    }

    // Draw box outlines if enabled (now using TWIPS coordinates with scaled painter)
    if (mShowBoxOutlines)
    {
        QPen pen(QColor(255, 0, 0), 10);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);

        if (mDisplaySettings.mode == DISPLAY_CONTINUOUS)
        {
            // Linear scan through all boxes (debug-only, no need for binary search)
            const std::vector<sBoxes>& allBoxes = mLayout->GetGlobalBoxList();
            COORD_T viewportTop = mScrollOffset;
            COORD_T viewportBottom = mScrollOffset + viewportHeightTwips;

            for (const auto& box : allBoxes)
            {
                // Convert page-relative box boundaries to continuous Y coordinates
                COORD_T boxContinuousTop = box.pageStartY + box.top;
                COORD_T boxContinuousBottom = box.pageStartY + box.bottom;

                // Skip boxes outside viewport
                if (boxContinuousBottom < viewportTop || boxContinuousTop > viewportBottom)
                {
                    continue;
                }

                // Convert to screen coordinates
                COORD_T boxLeft = box.left;
                COORD_T boxRight = box.right;
                COORD_T boxTop = boxContinuousTop - mScrollOffset;
                COORD_T boxBottom = boxContinuousBottom - mScrollOffset;

                painter.drawRect(QRectF(boxLeft, boxTop,
                                boxRight - boxLeft,
                                boxBottom - boxTop));

                // Draw box number label at top-left of the box
                painter.drawText(QPointF(boxLeft - 800, boxTop + 200),
                                QString("BOX %1").arg(box.boxNumber));

                // Draw box number label at bottom-left of the box
                painter.drawText(QPointF(boxLeft - 800, boxBottom - 50),
                                QString("EBOX %1").arg(box.boxNumber));
            }
        }
        else
        {
            const std::vector<sBoxes>& allBoxes = mLayout->GetGlobalBoxList();
            PAGE_T pageCount = mLayout->GetNumberOfPages();

            if (pageCount > 0)
            {
                COORD_T mPaperHeight = mLayout->GetPaperHeight();
                COORD_T viewportTop = mScrollOffset;
                COORD_T viewportBottom = mScrollOffset + viewportHeightTwips;
                COORD_T currentPageYOffset = 0;

                for (PAGE_T page = 1; page <= pageCount; ++page)
                {
                    COORD_T pageTop = currentPageYOffset;
                    COORD_T pageBottom = currentPageYOffset + mPaperHeight;

                    if (pageBottom >= viewportTop && pageTop <= viewportBottom)
                    {
                        // Draw boxes on this page
                        for (const auto& box : allBoxes)
                        {
                            if (box.pageNumber == page)
                            {
                                // Use actual box boundaries (box.top/bottom), not content boundaries
                                // box.top/bottom are page-relative coordinates
                                COORD_T boxDocTop = box.top + currentPageYOffset;
                                COORD_T boxDocBottom = box.bottom + currentPageYOffset;

                                if (boxDocBottom >= viewportTop && boxDocTop <= viewportBottom)
                                {
                                    COORD_T boxLeft = box.left;
                                    COORD_T boxRight = box.right;
                                    COORD_T boxTop = boxDocTop - mScrollOffset;
                                    COORD_T boxBottom = boxDocBottom - mScrollOffset;

                                    painter.drawRect(QRectF(boxLeft, boxTop,
                                                    boxRight - boxLeft,
                                                    boxBottom - boxTop));

                                    // Draw box number label at top-left of the box
                                    painter.drawText(QPointF(boxLeft - 100, boxTop + 20),
                                                    QString("BOX %1").arg(box.boxNumber));

                                    // Draw box number label at bottom-left of the box
                                    painter.drawText(QPointF(boxLeft - 100, boxBottom - 5),
                                                    QString("EBOX %1").arg(box.boxNumber));
                                }
                            }
                        }
                    }

                    currentPageYOffset += mPaperHeight + mDisplaySettings.pageGap;
                }
            }
        }
    }

    // Restore painter state (end of TWIPS drawing)
    painter.restore();

    // Input method text or a held dead key accent pending at the caret, underlined
    QString pendingText = mPreedit.isEmpty() ? mHeldAccent : mPreedit;
    if (!pendingText.isEmpty() && mCaretPosQt.width() > 0 && mCaretPosQt.height() > 0)
    {
        QRect caret = CaretToPixels(mCaretPosQt);
        QFont font = this->font();
        font.setPixelSize(std::max(1, caret.height() * 3 / 4));
        font.setUnderline(true);
        QFontMetrics metrics(font);
        QRect box(caret.left(), caret.top(), metrics.horizontalAdvance(pendingText) + 1, caret.height());
        painter.save();
        painter.fillRect(box, mBGroundColour);
        painter.setFont(font);
        painter.setPen(mTextColour);
        painter.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, pendingText);
        painter.restore();
    }

    // Draw caret if positioned (uses mPageScale to match document content)
    if (mCaretPosQt.width() > 0 && mCaretPosQt.height() > 0)
    {
        painter.save();
        painter.scale(mPageScale, mPageScale);
        if (mDisplaySettings.mode == DISPLAY_PAGE)
        {
            painter.translate(mDisplaySettings.pageBorder, mDisplaySettings.pageBorder);
        }
        painter.translate(-mHorizScrollOffset, 0);

        QPainter::CompositionMode oldMode = painter.compositionMode();
        painter.setCompositionMode(QPainter::RasterOp_NotDestination);

        QColor caretColor(Qt::black);
        QBrush brush(caretColor);
        painter.fillRect(mCaretPosQt, brush);

        painter.setCompositionMode(oldMode);
        painter.restore();

        mDrawnCaret = true;
    }

    // Record the state this full repaint reflects, so a later caret-blink-only
    // tick (see the mDoDrawCaret staleness check above) can tell whether the
    // viewport has moved since and needs a full repaint instead of a cheap
    // XOR-only caret toggle.
    mLastPaintedScrollOffset = mScrollOffset;
    mLastPaintedCaretPosQt = mCaretPosQt;
    if (mDocument)
    {
        mLastPaintedChangeCount = mDocument->GetChangeCount();
    }

    // Update ruler to reflect current caret position and layout settings
    UpdateRuler();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Update ruler display based on current caret position and layout settings.
/// Called from paintEvent() to sync ruler with current document state.
/// Uses BLACK BOX API to get correct position. Mirrors old editorctrl.cpp:5014-5031.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::UpdateRuler(void)
{
    // Guard: ruler, layout, or document not set
    if (!mRuler || !mLayout || !mDocument)
    {
        return;
    }

    // Get current document position from the source of truth
    POSITION_T currentPos = mDocument->GetPosition();

    // Find which line contains the caret
    LINE_T caretLineNum = mLayout->GetLineFromPosition(currentPos);
    if (caretLineNum < 0)
    {
        return;
    }

    // Hide ruler caret when on a dot command or comment line
    PARAGRAPH_T caretPara = mLayout->GetParagraphFromLine(caretLineNum);
    bool hideCaret = mLayout->ParagraphIsCommand(caretPara) || mLayout->ParagraphIsComment(caretPara);
    mRuler->ShowCaret(!hideCaret);

    // Get ABSOLUTE X coordinate using BLACK BOX API
    COORD_T absoluteX = mLayout->FindCoordInLine(currentPos, caretLineNum);

    // Convert tab stops from vector<sTabStop> to vector<COORD_T>
    const std::vector<sTabStop>& tabs = mLayout->GetTabs();
    std::vector<COORD_T> tabPositions;
    for (const auto& tab : tabs)
    {
        tabPositions.push_back(tab.position);
    }

    // Update ruler paper width based on current layout (same as old editorctrl.cpp:4433-4446)
    COORD_T mPaperWidth = mLayout->GetPaperWidth();
    switch(mMeasure)
    {
        case MSR_INCHES:
            mRuler->SetRuler(mPaperWidth / TWIPSPERINCH, MSR_INCHES);
            break;

        case MSR_MILLIMETERS:
            mRuler->SetRuler(mPaperWidth / TWIPSPERMM, MSR_MILLIMETERS);
            break;

        default:
            mRuler->SetRuler(mPaperWidth / TWIPSPERCM, MSR_CENTIMETERS);
            break;
    }

    // Update ruler with current layout settings (same as old editorctrl.cpp:5014-5017)
    mRuler->SetTabStops(tabPositions);
    mRuler->SetParagraph(mLayout->GetParagraphMargin());  // Global state - correct
    mRuler->SetRightMargin(mLayout->GetRightMargin());
    mRuler->SetLeftMargin(mLayout->GetLeftMargin());

    // Get page info
    PAGE_T pageNum = mLayout->GetLinePageNumber(caretLineNum);
    bool evenPage = (pageNum % 2 == 0);
    COORD_T pageOffset = evenPage ? mLayout->GetPageOffsetEven() : mLayout->GetPageOffsetOdd();
    COORD_T mRightMargin = mLayout->GetRightMargin();

    // Set page margins
    mRuler->SetPageMargins(pageOffset, pageOffset + mRightMargin);

    // Calculate RELATIVE position for ruler (same as old editorctrl.cpp:5022,5028)
    // absoluteX is page coordinate, subtract page offset and left margin to get text area position
    COORD_T relativeX = absoluteX - pageOffset - mLayout->GetLeftMargin();
    mRuler->SetPosition(relativeX);

    // Pass editor scale to ruler for page mode alignment
    // In page mode, the ruler needs to match the editor's scaling and page offset
    if (mDisplaySettings.mode == DISPLAY_PAGE)
    {
        mRuler->SetEditorScale(mPageScale, mDisplaySettings.pageBorder);
    }
    else
    {
        mRuler->SetEditorScale(0, 0);
    }

    // Trigger ruler repaint (same as old editorctrl.cpp:5031)
    mRuler->update();
}


/////////////////////////////////////////////////////////////////////////////
//
// RENDERING METHODS
//
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  viewportHeight [in] viewport height in twips
///
/// @return nothing
///
/// @brief
/// Draws all visible lines in continuous scrolling mode.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawContinuousMode(QPainter& painter, COORD_T viewportHeight)
{
    if (!mLayout)
    {
        return;
    }

    COORD_T viewportTop = mScrollOffset;
    COORD_T viewportBottom = mScrollOffset + viewportHeight;

    COORD_T mPaperWidth = mLayout->GetPaperWidth();
    COORD_T indicatorX = mPaperWidth + 50;

    // Create indicator font from base font (consistent regardless of document formatting)
    QFont indicatorFont = FontUtils::FontFromDescriptor(GetFont());
    indicatorFont.setPointSizeF(indicatorFont.pointSizeF() * FONTSCALE);

    // Laid-out text is clipped to the text area and scrolled horizontally; the
    // flag column to its right stays put
    QRectF textArea(0, 0, mPaperWidth, viewportHeight);
    auto beginTextArea = [&](void)
    {
        painter.save();
        painter.setClipRect(textArea);
        painter.translate(-mHorizScrollOffset, 0);
    };

    PAGE_T lastPage = 0;

    // STEP 1: Draw dot command/comment backgrounds
    beginTextArea();
    // BLACK BOX API: Use GetParagraphLayout() instead of direct mParagraphLayout access
    for (PARAGRAPH_T paraNum = 0; paraNum < mLayout->GetNumberOfParagraphs(); paraNum++)
    {
        // Ensure paragraph is laid out before drawing.
        // Skip during full layout: LayoutDocument sets mFullLayout=true and calls
        // processEvents via progress callback, which can dispatch paint events.
        // Calling LayoutParagraph here would corrupt layout state mid-iteration.
        if (!mLayout->InFullLayout() && !mLayout->IsParagraphLaidOut(paraNum))
        {
            mLayout->LayoutParagraph(paraNum);
        }

        const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(paraNum);
        if (!paragraph)
        {
            continue;
        }

        if (!paragraph->lines.empty())
        {
            const sLineLayout& firstLine = paragraph->lines.front();
            const sLineLayout& lastLine = paragraph->lines.back();

            if (lastLine.screeny >= viewportTop && firstLine.screeny <= viewportBottom)
            {
                if (paragraph->isCommand || paragraph->isComment)
                {
                    DrawDotCommandBackground(painter, *paragraph);
                }
            }
        }
    }

    painter.restore();

    // STEP 2: Draw text and indicators
    // Reset visible line tracking for page up/down
    mPageFirstVisibleLine = 0 ;
    mPageLastVisibleLine = 0 ;
    mPageFirstVisibleLineScrollY = 0 ;
    mPageLastVisibleLineScrollY = 0 ;
    bool firstLineFound = false ;

    // BLACK BOX API: Use GetParagraphLayout() instead of direct mParagraphLayout access
    for (PARAGRAPH_T paraNum = 0; paraNum < mLayout->GetNumberOfParagraphs(); paraNum++)
    {
        const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(paraNum);
        if (!paragraph)
        {
            continue;
        }

        // Draw lines and their inline indicators
        size_t lineCount = paragraph->lines.size();
        for (size_t lineIndex = 0; lineIndex < lineCount; ++lineIndex)
        {
            const sLineLayout& line = paragraph->lines[lineIndex];

            // Check for page separator
            if (line.pagenumber != lastPage && lastPage != 0)
            {
                // Center separator in the gap (line.screeny includes full gap)
                COORD_T sepY = line.screeny - CONTINUOUS_PAGE_GAP / 2;

                if (sepY >= viewportTop && sepY <= viewportBottom)
                {
                    COORD_T lineY = sepY - mScrollOffset;

                    // Draw page separator line
                    QPen pen(mTextColour, 4);
                    painter.setPen(pen);
                    painter.drawLine(QPointF(0, lineY), QPointF(mPaperWidth, lineY));

                    // Draw "P" indicator centered on separator line
                    painter.setFont(indicatorFont);
                    QFontMetricsF fm(indicatorFont);
                    painter.drawText(QPointF(indicatorX, lineY + fm.ascent() / 2), "P");
                }
            }

            lastPage = line.pagenumber;

            if (line.screeny >= viewportTop && line.screeny <= viewportBottom)
            {
                // Track first/last visible line for page up/down
                if (!firstLineFound)
                {
                    mPageFirstVisibleLine = line.rawLineNumber ;
                    mPageFirstVisibleLineScrollY = line.screeny ;
                    mPageLastVisibleLine = line.rawLineNumber ;
                    mPageLastVisibleLineScrollY = line.screeny ;
                    firstLineFound = true ;
                }
                // The last line counts only when all of it shows
                if (line.screeny + line.lineheight <= viewportBottom)
                {
                    mPageLastVisibleLine = line.rawLineNumber ;
                    mPageLastVisibleLineScrollY = line.screeny ;
                }

                // Draw the line's text
                // Determine foreground override for dot command/comment paragraphs
                QColor lineFgOverride;
                if (paragraph->isComment)
                {
                    lineFgOverride = mCommentFgColour;
                }
                else if (paragraph->isCommand)
                {
                    switch (paragraph->dotStatus)
                    {
                        case DOT_ERROR:
                        {
                            lineFgOverride = mErrorFgColour;
                            break;
                        }
                        case DOT_UNKNOWN:
                        {
                            lineFgOverride = mUnknownFgColour;
                            break;
                        }
                        case DOT_NOTIMPLEMENTED:
                        {
                            lineFgOverride = mNotImplementedFgColour;
                            break;
                        }
                        default:
                        {
                            lineFgOverride = mDotFgColour;
                            break;
                        }
                    }
                }
                beginTextArea();
                DrawLine(painter, line, lineFgOverride);
                painter.restore();

#ifdef DEBUG
                // Draw paragraph and line numbers in left margin
                {
                    COORD_T lineY = line.screeny - mScrollOffset;
                    painter.setPen(Qt::lightGray);
                    painter.setFont(indicatorFont);

                    // Paragraph number on first line only
                    if (lineIndex == 0)
                    {
                        QString pnum = QString("%1:").arg(paraNum);
                        painter.drawText(QPointF(10, lineY + line.lineheight), pnum);
                    }
                    // Line number on every line
                    QString lnum = QString("%1").arg(line.rawLineNumber);
                    painter.drawText(QPointF(550, lineY + line.lineheight), lnum);
                }
#endif

                // Draw inline indicators at this line's Y position
                // Honor mAlwaysFlag: "Always On" shows always, "Display with Command Tags"
                // shows only when control codes are visible (SHOW_ALL mode)
                bool showIndicators = mAlwaysFlag || (GetShowControls() == SHOW_ALL);
                if (showIndicators)
                {
                    COORD_T lineY = line.screeny - mScrollOffset;

                    // A line running past the right of the text area gets "+"
                    if (LineRunsPastTextArea(line))
                    {
                        painter.setFont(indicatorFont);
                        painter.setPen(mTextColour);
                        painter.drawText(QPointF(indicatorX, lineY + line.lineheight), "+");
                    }
                    else if (paragraph->isCommand || paragraph->isComment)
                    {
                        // Draw "." or "?" for dot commands/comments (only on first line)
                        if (lineIndex == 0)
                        {
                            QString indicator;
                            if (paragraph->isComment || paragraph->dotStatus == DOT_GOOD)
                            {
                                indicator = ".";
                            }
                            else
                            {
                                indicator = "?";
                            }

                            painter.setFont(indicatorFont);
                            painter.setPen(mTextColour);
                            painter.drawText(QPointF(indicatorX, lineY + line.lineheight), indicator);
                        }
                    }
                    else if (lineIndex == lineCount - 1)
                    {
                        // Draw "CR-symbol" for end of regular paragraphs (last line only)
                        painter.setFont(indicatorFont);
                        painter.setPen(mTextColour);
                        painter.drawText(QPointF(indicatorX, lineY + line.lineheight), "↵");
                    }
                }
            }
        }
    }

    // STEP 3: Draw selection highlights LAST (on top of text and all backgrounds)
    beginTextArea();
    DrawHighlights(painter);
    painter.restore();

    // Draw vertical line at right edge of page to separate content from indicators
    // Skip when indicator column is hidden
    {
        bool showIndicators = mAlwaysFlag || (GetShowControls() == SHOW_ALL);
        if (showIndicators)
        {
            QPen pen(mTextColour, 4);
            painter.setPen(pen);
            painter.drawLine(QPointF(mPaperWidth, 0), QPointF(mPaperWidth, viewportHeight));
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  viewportHeight [in] viewport height in twips
///
/// @return nothing
///
/// @brief
/// Draws all visible pages in page view mode with gaps.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawPageMode(QPainter& painter, COORD_T viewportHeight)
{
    if (!mLayout)
    {
        return;
    }

    PAGE_T pageCount = mLayout->GetNumberOfPages();
    if (pageCount == 0)
    {
        return;
    }

    COORD_T viewportTop = mScrollOffset;
    COORD_T viewportBottom = mScrollOffset + viewportHeight;

    COORD_T mPaperWidth = mLayout->GetPaperWidth();
    COORD_T mPaperHeight = mLayout->GetPaperHeight();

    // Reset visible line tracking for page up/down
    mPageFirstVisibleLine = 0 ;
    mPageLastVisibleLine = 0 ;
    mPageFirstVisibleLineScrollY = 0 ;
    mPageLastVisibleLineScrollY = 0 ;
    bool firstLineFound = false ;

    COORD_T currentPageYOffset = 0;

    for (PAGE_T page = 1; page <= pageCount; ++page)
    {
        COORD_T pageTop = currentPageYOffset;
        COORD_T pageBottom = currentPageYOffset + mPaperHeight;

        if (pageBottom >= viewportTop && pageTop <= viewportBottom)
        {
            // Draw shadow first, then page on top to mask interior
            COORD_T viewportPageY = currentPageYOffset - mScrollOffset;
            DrawPageShadow(painter, viewportPageY,
                          mPaperWidth, mPaperHeight);
            DrawPageBackground(painter, page, viewportPageY,
                             mPaperWidth, mPaperHeight);

            DrawHeadersFooters(painter, page, viewportPageY);

            // Draw dot command/comment backgrounds
            // BLACK BOX API: Use GetParagraphLayout() instead of direct mParagraphLayout access
            for (PARAGRAPH_T paraNum = 0; paraNum < mLayout->GetNumberOfParagraphs(); paraNum++)
            {
                const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(paraNum);
                if (!paragraph)
                {
                    continue;
                }

                if (!paragraph->lines.empty() && paragraph->lines.front().pagenumber == page)
                {
                    const sLineLayout& firstLine = paragraph->lines.front();
                    const sLineLayout& lastLine = paragraph->lines.back();

                    COORD_T firstScreenY = firstLine.pagey + currentPageYOffset;
                    COORD_T lastScreenY = lastLine.pagey + currentPageYOffset;

                    if (lastScreenY >= viewportTop && firstScreenY <= viewportBottom)
                    {
                        if (paragraph->isCommand || paragraph->isComment)
                        {
                            sParagraphLayout translatedPara = *paragraph;
                            for (auto& line : translatedPara.lines)
                            {
                                line.screeny = line.pagey + currentPageYOffset;
                            }

                            DrawDotCommandBackground(painter, translatedPara);
                        }
                    }
                }
            }

            // Draw text
            // BLACK BOX API: Use GetParagraphLayout() instead of direct mParagraphLayout access
            for (PARAGRAPH_T paraNum = 0; paraNum < mLayout->GetNumberOfParagraphs(); paraNum++)
            {
                const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(paraNum);
                if (!paragraph)
                {
                    continue;
                }

                for (const auto& line : paragraph->lines)
                {
                    if (line.pagenumber == page)
                    {
                        COORD_T screenY = line.pagey + currentPageYOffset;

                        if (screenY >= viewportTop && screenY <= viewportBottom)
                        {
                            // Track first/last visible line for page up/down
                            if (!firstLineFound)
                            {
                                mPageFirstVisibleLine = line.rawLineNumber ;
                                mPageFirstVisibleLineScrollY = screenY ;
                                mPageLastVisibleLine = line.rawLineNumber ;
                                mPageLastVisibleLineScrollY = screenY ;
                                firstLineFound = true ;
                            }
                            // The last line counts only when all of it shows
                            // above the bottom, which the page border moves up
                            if (screenY + line.lineheight <= viewportBottom - mDisplaySettings.pageBorder)
                            {
                                mPageLastVisibleLine = line.rawLineNumber ;
                                mPageLastVisibleLineScrollY = screenY ;
                            }

                            sLineLayout translatedLine = line;
                            translatedLine.screeny = screenY;

                            // Determine foreground override for dot command/comment paragraphs
                            QColor lineFgOverride;
                            if (paragraph->isComment)
                            {
                                lineFgOverride = mCommentFgColour;
                            }
                            else if (paragraph->isCommand)
                            {
                                switch (paragraph->dotStatus)
                                {
                                    case DOT_ERROR:
                                    {
                                        lineFgOverride = mErrorFgColour;
                                        break;
                                    }
                                    case DOT_UNKNOWN:
                                    {
                                        lineFgOverride = mUnknownFgColour;
                                        break;
                                    }
                                    case DOT_NOTIMPLEMENTED:
                                    {
                                        lineFgOverride = mNotImplementedFgColour;
                                        break;
                                    }
                                    default:
                                    {
                                        lineFgOverride = mDotFgColour;
                                        break;
                                    }
                                }
                            }
                            DrawLine(painter, translatedLine, lineFgOverride);
                        }
                    }
                }
            }

            // Draw selection highlights LAST (on top of text and all backgrounds)
            // Clip highlights to text content area of this page so they don't
            // extend into margins or page gaps between pages
            const std::vector<sBoxes>& boxList = mLayout->GetGlobalBoxList();
            COORD_T contentTop = viewportPageY;
            COORD_T contentBottom = viewportPageY + mPaperHeight;

            for (const auto& box : boxList)
            {
                if (box.pageNumber == page)
                {
                    // box.top/bottom are page-relative Y of text content area
                    contentTop = viewportPageY + box.top;
                    contentBottom = viewportPageY + box.bottom;
                    break;
                }
            }

            painter.save();
            painter.setClipRect(QRectF(0, contentTop, mPaperWidth, contentBottom - contentTop));
            DrawHighlights(painter);
            painter.restore();
        }

        currentPageYOffset += mPaperHeight + mDisplaySettings.pageGap;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  line [in] line to draw
///
/// @return nothing
///
/// @brief
/// Draws a single line at its screeny position.
/// Painter is already scaled to TWIPS by paintEvent().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawLine(QPainter& painter, const sLineLayout& line, const QColor& fgOverride)
{
    COORD_T lineY = line.screeny - mScrollOffset;

    // Compute max ascent across all segments for baseline alignment
    // All segments on a line share the same baseline = lineY + maxAscent
    COORD_T maxAscent = 0;
    for (const auto& seg : line.segments)
    {
        if (seg.position.empty() || seg.GetGraphemeCount() == 0)
        {
            continue;
        }
        QFont f = FontUtils::FontFromDescriptor(seg.font);
        f.setPointSizeF(f.pointSizeF() * FONTSCALE);
        QFontMetricsF fm(f);
        if (fm.ascent() > maxAscent)
        {
            maxAscent = fm.ascent();
        }
    }

    for (size_t segmentIndex = 0; segmentIndex < line.segments.size(); ++segmentIndex)
    {
        // All segments use line.pagex as base coordinate
        // Their position[] arrays already contain correct continuous offsets
        DrawSegment(painter, line, segmentIndex, lineY, maxAscent, fgOverride);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  segment [in] segment to check for control codes
/// @param  graphemes [in] graphemes for the segment
/// @param  lineX [in] line X position in TWIPS
/// @param  lineY [in] line Y position in TWIPS (screen coordinates)
///
/// @return nothing
///
/// @brief
/// Draws rounded rectangles behind control codes in a segment.
/// Called BEFORE drawing the segment text.
///
/// This is data-driven: the layout phase sets hasControlCodes flag
/// only when SHOW_ALL is active. When SHOW_DOT or SHOW_NONE, control
/// codes are skipped during layout and this flag is never set.
///
/// Control codes are marked with MARKER_CHAR (127) and are identified
/// by segment.hasControlCodes and segment.controlCodeIndices.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawControlCodeBackgrounds(QPainter& painter, const sLineLayout& line, size_t segmentIndex, const std::vector<std::string>& graphemes, COORD_T lineY)
{
    const sSegmentLayout& segment = line.segments[segmentIndex];
    COORD_T lineX = line.pagex;

    if (!segment.hasControlCodes || segment.controlCodeIndices.empty())
    {
        return;
    }

    if (graphemes.empty())
    {
        return;
    }

    QBrush brush(mHighlightColour);
    painter.setBrush(brush);

    // Add outline in background color
    QPen pen(mBGroundColour, 2);  // 2 pixel width outline
    painter.setPen(pen);

    for (size_t idx : segment.controlCodeIndices)
    {
        if (idx >= segment.position.size() || idx >= graphemes.size())
        {
            continue;
        }

        // A tag's badge is drawn with its own background (DrawMarkers)
        if (segment.GetTagWidth(idx) > 0)
        {
            continue;
        }

        COORD_T glyphX = lineX + segment.position[idx] + line.DecorationOffset(segmentIndex, idx);
        COORD_T glyphWidth;

        if (idx + 1 < segment.position.size())
        {
            glyphWidth = segment.position[idx + 1] - segment.position[idx];
        }
        else
        {
            // Last glyph in segment
            if (segment.isTab && segment.tabWidth > 0)
            {
                // Expanding tab (TAB_TAB/TAB_DECIMAL): use tabWidth for background
                glyphWidth = segment.tabWidth;
            }
            else if (idx == 0)
            {
                glyphWidth = segment.totalWidth;
            }
            else if (idx > 0 && idx < segment.position.size())
            {
                glyphWidth = segment.totalWidth - (segment.position[idx] - segment.position[0]);
            }
            else
            {
                glyphWidth = 200;
            }
        }

        COORD_T glyphHeight = segment.segmentheight;

        QRectF rect(glyphX, lineY, glyphWidth, glyphHeight);
        painter.drawRoundedRect(rect, 30.0, 30.0);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter      [in/out] QPainter to draw with (segment font already set)
/// @param  line         [in] line of the segment
/// @param  segmentIndex [in] segment whose markers are drawn
/// @param  lineY        [in] line Y position in TWIPS (screen coordinates)
/// @param  maxAscent    [in] line baseline offset
///
/// @return nothing
///
/// @brief
/// Draws the reveal decorations of a segment with the control code
/// highlight: block / place markers (<B>, <K>, <0>..<9>) just before the
/// marked grapheme, and control code badges (^B, <font>, !, [) at their tag.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawMarkers(QPainter& painter, const sLineLayout& line, size_t segmentIndex, COORD_T lineY, COORD_T maxAscent)
{
    const sSegmentLayout& segment = line.segments[segmentIndex];
    for (const sSegmentMarker& marker : segment.markers)
    {
        if (marker.index >= segment.position.size())
        {
            continue;
        }

        COORD_T x = line.pagex + segment.position[marker.index] + line.DecorationOffset(segmentIndex, marker.index);
        if (marker.kind == DECORATION_MARKER)
        {
            x -= marker.width;
        }

        painter.save();
        painter.setPen(QPen(mBGroundColour, 2));
        painter.setBrush(QBrush(mHighlightColour));
        painter.drawRoundedRect(QRectF(x, lineY, marker.width, segment.segmentheight), 30.0, 30.0);
        painter.setPen(mHighlightFgColour);
        painter.drawText(QPointF(x, lineY + maxAscent), QString::fromStdString(marker.text));
        painter.restore();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  segment [in] segment to draw
/// @param  lineX [in] line X position
/// @param  lineY [in] line Y position
///
/// @return nothing
///
/// @brief
/// Draws a segment with its glyphs.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawSegment(QPainter& painter, const sLineLayout& line, size_t segmentIndex, COORD_T lineY, COORD_T maxAscent, const QColor& fgOverride)
{
    const sSegmentLayout& segment = line.segments[segmentIndex];
    COORD_T lineX = line.pagex;
    PAGE_T pageNumber = line.pagenumber;

    if (!mDocument || segment.position.empty() || segment.GetGraphemeCount() == 0)
    {
        return;
    }

    // Fetch graphemes from document (MARKER_CHAR bytes converted at render time)
    std::vector<std::string> graphemes;
    segment.GetGraphemes(mDocument, graphemes);

    if (graphemes.empty())
    {
        return;
    }

    // Draw control code backgrounds FIRST (before text)
    DrawControlCodeBackgrounds(painter, line, segmentIndex, graphemes, lineY);

    // Get paragraph start position (for MARKER_CHAR document position lookup)
    POSITION_T paragraphStart = 0;
    POSITION_T paragraphEnd = 0;
    mDocument->GetParagraphStartandEnd(segment.paragraph, paragraphStart, paragraphEnd);

    // Load font from segment (already has correct size from layout phase)
    QFont font;
    if (!segment.font.empty())
    {
        font = FontUtils::FontFromDescriptor(segment.font);
    }

    // Apply screen scaling only; strikethrough is a segment flag
    font.setPointSizeF(font.pointSizeF() * FONTSCALE);
    font.setStrikeOut(segment.isStrikethrough);
    painter.setFont(font);

    // Set text color: fgOverride (dot command/comment overlay) takes priority,
    // then check if segment has the default sentinel (-1,-1,-1) meaning
    // "use editor's configured text color", otherwise use explicit document color.
    QColor textColor;
    if (fgOverride.isValid())
    {
        textColor = fgOverride;
    }
    else if (segment.textcolor.IsDefault())
    {
        // No explicit color -- use the editor's configured text color
        textColor = mTextColour;
    }
    else
    {
        // Document has explicit color for this segment -- use it
        textColor = QColor(
            segment.textcolor.red,
            segment.textcolor.green,
            segment.textcolor.blue,
            segment.textcolor.alpha
        );
    }
    painter.setPen(textColor);

    // Block / place markers drawn over the layout
    DrawMarkers(painter, line, segmentIndex, lineY, maxAscent);

    // Soft space dots on a line justified in whole spaces (.uj off)
    bool softDots = !line.justifyMicro && line.justifyUnits > 0 && SoftSpaceDotsShown();
    int separator = 0;
    for (size_t before = 0; softDots && before < segmentIndex; ++before)
    {
        std::vector<std::string> previous;
        line.segments[before].GetGraphemes(mDocument, previous);
        separator += static_cast<int>(std::count(previous.begin(), previous.end(), " "));
    }

    for (size_t i = 0; i < graphemes.size(); ++i)
    {
        COORD_T x = lineX + segment.position[i] + line.DecorationOffset(segmentIndex, i);

        if (softDots && graphemes[i] == " ")
        {
            DrawSoftSpaceDots(painter, x, lineY + maxAscent, segment.GraphemeWidth(i), line.SoftSpacesAfter(separator));
            separator++;
        }

        // Calculate absolute document position for this grapheme
        POSITION_T docPos = paragraphStart + segment.startPosition + i;

        // Y positioning: Qt drawText(QPointF) uses Y as BASELINE coordinate
        // All segments share the same baseline (lineY + maxAscent) so mixed fonts align
        COORD_T y = lineY + maxAscent;

        // Get sub/super roll from document (default 90 twips = 3/48ths inch)
        COORD_T rollAmount = mLayout->GetSubSuperRoll();

        if (segment.isSubscript)
        {
            y += rollAmount;  // Move down by .SR value
        }
        else if (segment.isSuperscript)
        {
            y -= rollAmount;  // Move up by .SR value
        }

        // Convert control codes and block markers to displayable characters
        std::string displayGrapheme = graphemes[i];
        bool isControlCode = false;

        // Soft hyphen (U+00AD, real ^OE character): invisible in normal
        // flow (mLayout->GetDisplayCharacter() handles reveal-codes
        // display), except when word wrap actually broke the line here
        // (decided once in WordWrapSegmentsIntoLines(), not re-derived
        // from line/segment position here), in which case it prints as a
        // real hyphen, same as real WS7.
        if (graphemes[i] == "\xC2\xAD")
        {
            bool isLineBreakHere = segment.explicitHyphenAtBreak && (i + 1 == graphemes.size());
            displayGrapheme = isLineBreakHere ? "-" : mLayout->GetDisplayCharacter(docPos, graphemes[i], pageNumber);

            QString glyph = QString::fromStdString(displayGrapheme);
            painter.drawText(QPointF(x, y), glyph);
            continue;
        }

        if (!graphemes[i].empty() && graphemes[i][0] == MARKER_CHAR)
        {
            // A tag is drawn as its badge (DrawMarkers); the EOF is never drawn
            if (segment.GetTagWidth(i) > 0 || mDocument->GetControlChar(docPos) == STYLE_EOF)
            {
                continue;
            }

            isControlCode = true;

            // Draw background for variables (half-intensity highlight)
            if (graphemes[i][0] == MARKER_CHAR &&
                mDocument->GetControlChar(docPos) == STYLE_VARIABLE)
            {
                // Calculate width of this glyph position
                COORD_T glyphWidth;
                if (i + 1 < segment.position.size())
                {
                    glyphWidth = segment.position[i + 1] - segment.position[i];
                }
                else
                {
                    glyphWidth = segment.totalWidth - segment.position[i];
                }

                // Draw background at half intensity of control code highlight
                QColor varColor = mHighlightColour;
                varColor.setAlpha(mHighlightColour.alpha() / 2);

                painter.save();
                painter.setPen(Qt::NoPen);
                painter.setBrush(varColor);
                QRectF rect(x, lineY, glyphWidth, segment.segmentheight);
                painter.drawRoundedRect(rect, 30.0, 30.0);
                painter.restore();
            }

            // Get display character (centralized logic handles conversion)
            displayGrapheme = mLayout->GetDisplayCharacter(docPos, graphemes[i], pageNumber);

            // Use control code foreground color for this character
            painter.setPen(mHighlightFgColour);
        }

        QString glyph = QString::fromStdString(displayGrapheme);
        painter.drawText(QPointF(x, y), glyph);

        // Restore text color after control code character
        if (isControlCode)
        {
            painter.setPen(textColor);
        }
    }

    // Automatic hyphenation (.hy): word wrap chose a dictionary break point
    // ending this segment, but no real document character backs the glyph
    // (see WordWrapSegmentsIntoLines()) -- draw it once, right after the
    // segment's real content. totalWidth already reserves its width.
    if (segment.autoHyphen && !segment.position.empty())
    {
        COORD_T hyphenGlyphWidth = mLayout->GetTextWidth("-", segment.font);
        COORD_T x = lineX + segment.position[0] + segment.totalWidth - hyphenGlyphWidth +
                    line.DecorationOffset(segmentIndex, segment.position.size());
        COORD_T y = lineY + maxAscent;
        COORD_T rollAmount = mLayout->GetSubSuperRoll();
        if (segment.isSubscript)
        {
            y += rollAmount;
        }
        else if (segment.isSuperscript)
        {
            y -= rollAmount;
        }
        painter.drawText(QPointF(x, y), QString::fromLatin1("-"));
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter    [in/out] QPainter to draw with (font and pen already set)
/// @param  x          [in] display X of the space in TWIPS
/// @param  baseline   [in] baseline Y in TWIPS
/// @param  width      [in] width of the space with its soft spaces in TWIPS
/// @param  softSpaces [in] soft spaces after the space
///
/// @return nothing
///
/// @brief
/// Draws one dot in the middle of each soft space after a space.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawSoftSpaceDots(QPainter& painter, COORD_T x, COORD_T baseline, COORD_T width, int softSpaces)
{
    const QString dot = QStringLiteral("\u00B7");
    COORD_T spaceWidth = width / (softSpaces + 1);
    COORD_T dotWidth = QFontMetricsF(painter.font()).horizontalAdvance(dot);
    for (int space = 1; space <= softSpaces; ++space)
    {
        painter.drawText(QPointF(x + spaceWidth * space + (spaceWidth - dotWidth) / 2, baseline), dot);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  pageNumber [in] page number
/// @param  pageYOffset [in] page Y offset in TWIPS
/// @param  mPaperWidth [in] paper width in TWIPS
/// @param  mPaperHeight [in] paper height in TWIPS
///
/// @return nothing
///
/// @brief
/// Draws page background. Painter is already scaled to TWIPS by paintEvent().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawPageBackground(
    QPainter& painter,
    PAGE_T pageNumber,
    COORD_T pageYOffset,
    COORD_T mPaperWidth,
    COORD_T mPaperHeight)
{
    UNUSED_ARGUMENT(pageNumber);

    // Round the paper corners
    COORD_T cornerRadius = 30;

    // Page paper uses the configured background color (the user's "normal text" bg)
    QColor pageColor = mBGroundColour;

    // Dim the page paper when this pane is inactive (reveal codes split)
    if (mSiblingEditor != nullptr && !mHasFocusDim)
    {
        pageColor = QColor(
            static_cast<int>(pageColor.red() * 0.65),
            static_cast<int>(pageColor.green() * 0.65),
            static_cast<int>(pageColor.blue() * 0.65));
    }

    QPainterPath pagePath;
    pagePath.addRoundedRect(QRectF(0, pageYOffset, mPaperWidth, mPaperHeight),
                            cornerRadius, cornerRadius);
    painter.fillPath(pagePath, pageColor);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  pageYOffset [in] page Y offset in TWIPS
/// @param  mPaperWidth [in] paper width in TWIPS
/// @param  mPaperHeight [in] paper height in TWIPS
///
/// @return nothing
///
/// @brief
/// Draws page shadow. Painter is already scaled to TWIPS by paintEvent().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawPageShadow(
    QPainter& painter,
    COORD_T pageYOffset,
    COORD_T mPaperWidth,
    COORD_T mPaperHeight)
{
    // Shadow is drawn as a gradient outline around a box that is smaller
    // than the page and offset so its right/bottom edges align with the
    // paper edges. The white page drawn on top covers the interior,
    // leaving a full shadow on right/bottom and a subtle shadow on top/left.

    // Shadow widths in screen pixels (zoom-independent)
    double subtlePixels = 4.0;
    double strongPixels = 11.0;
    COORD_T subtleWidth = static_cast<COORD_T>(subtlePixels / mPageScale);
    COORD_T strongWidth = static_cast<COORD_T>(strongPixels / mPageScale);
    int strongAlpha = 110;          // gradient opacity

    COORD_T offset = strongWidth - subtleWidth;

    // Shadow box position and size (smaller than page, offset to bottom-right)
    COORD_T shadowX = offset;
    COORD_T shadowY = pageYOffset + offset;
    COORD_T shadowW = mPaperWidth - offset;
    COORD_T shadowH = mPaperHeight - offset;

    // Full outer bounds of the shadow
    COORD_T outerLeft = shadowX - strongWidth;
    COORD_T outerTop = shadowY - strongWidth;
    COORD_T outerRight = shadowX + shadowW + strongWidth;

    QColor shadowStart(0, 0, 0, strongAlpha);
    QColor shadowEnd(0, 0, 0, 0);

    // Top strip: shadow box width only (corners handled separately)
    QLinearGradient topGrad(0, shadowY, 0, outerTop);
    topGrad.setColorAt(0.0, shadowStart);
    topGrad.setColorAt(1.0, shadowEnd);
    painter.fillRect(QRectF(shadowX, outerTop,
                            shadowW, strongWidth), topGrad);

    // Bottom strip: shadow box width only
    QLinearGradient bottomGrad(0, shadowY + shadowH,
                               0, shadowY + shadowH + strongWidth);
    bottomGrad.setColorAt(0.0, shadowStart);
    bottomGrad.setColorAt(1.0, shadowEnd);
    painter.fillRect(QRectF(shadowX, shadowY + shadowH,
                            shadowW, strongWidth), bottomGrad);

    // Left strip: shadow box height only
    QLinearGradient leftGrad(shadowX, 0, outerLeft, 0);
    leftGrad.setColorAt(0.0, shadowStart);
    leftGrad.setColorAt(1.0, shadowEnd);
    painter.fillRect(QRectF(outerLeft, shadowY,
                            strongWidth, shadowH), leftGrad);

    // Right strip: shadow box height only
    QLinearGradient rightGrad(shadowX + shadowW, 0,
                              outerRight, 0);
    rightGrad.setColorAt(0.0, shadowStart);
    rightGrad.setColorAt(1.0, shadowEnd);
    painter.fillRect(QRectF(shadowX + shadowW, shadowY,
                            strongWidth, shadowH), rightGrad);

    // Radial gradient corners with adjustable squareness
    // Corner squareness: 1.0 = fully round, higher = squarer
    double cornerSquareness = 1.33;
    COORD_T cornerRadius = static_cast<COORD_T>(strongWidth * cornerSquareness);
    double fadeStop = static_cast<double>(strongWidth) / cornerRadius;

    // Top-left corner
    QRadialGradient tlCorner(shadowX, shadowY, cornerRadius);
    tlCorner.setColorAt(0.0, shadowStart);
    tlCorner.setColorAt(fadeStop, shadowEnd);
    painter.fillRect(QRectF(outerLeft, outerTop,
                            strongWidth, strongWidth), tlCorner);

    // Top-right corner
    QRadialGradient trCorner(shadowX + shadowW, shadowY, cornerRadius);
    trCorner.setColorAt(0.0, shadowStart);
    trCorner.setColorAt(fadeStop, shadowEnd);
    painter.fillRect(QRectF(shadowX + shadowW, outerTop,
                            strongWidth, strongWidth), trCorner);

    // Bottom-left corner
    QRadialGradient blCorner(shadowX, shadowY + shadowH, cornerRadius);
    blCorner.setColorAt(0.0, shadowStart);
    blCorner.setColorAt(fadeStop, shadowEnd);
    painter.fillRect(QRectF(outerLeft, shadowY + shadowH,
                            strongWidth, strongWidth), blCorner);

    // Bottom-right corner
    QRadialGradient brCorner(shadowX + shadowW, shadowY + shadowH,
                             cornerRadius);
    brCorner.setColorAt(0.0, shadowStart);
    brCorner.setColorAt(fadeStop, shadowEnd);
    painter.fillRect(QRectF(shadowX + shadowW, shadowY + shadowH,
                            strongWidth, strongWidth), brCorner);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  page [in] page number
/// @param  pageScreenY [in] page screen Y offset
///
/// @return nothing
///
/// @brief
/// Draws headers and footers for a page.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawHeadersFooters(
    QPainter& painter,
    PAGE_T page,
    COORD_T pageScreenY)
{
    if (!mLayout)
    {
        return;
    }

    // Built for this page from the definitions in effect for it
    for (const auto& hfLine : mLayout->GetPageHeaders(page))
    {
        COORD_T screenY = hfLine.line.pagey + pageScreenY;
        DrawHeaderFooterLine(painter, hfLine, screenY);
    }

    for (const auto& hfLine : mLayout->GetPageFooters(page))
    {
        COORD_T screenY = hfLine.line.pagey + pageScreenY;
        DrawHeaderFooterLine(painter, hfLine, screenY);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  hfLine [in] header/footer line with pre-rendered graphemes
/// @param  screenY [in] screen Y position in TWIPS
///
/// @return nothing
///
/// @brief
/// Draws a header or footer line using its stored graphemes.
/// Unlike body text, header/footer text is not in the document model,
/// so graphemes are stored separately rather than read via GetGraphemes().
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawHeaderFooterLine(QPainter& painter, const sHeaderFooterLine& hfLine, COORD_T screenY)
{
    const sLineLayout& line = hfLine.line;

    if (line.segments.empty() || hfLine.graphemes.empty())
    {
        return;
    }

    // Header/footer lines have a single segment
    const sSegmentLayout& segment = line.segments[0];

    // Load font
    QFont font;
    if (!segment.font.empty())
    {
        font = FontUtils::FontFromDescriptor(segment.font);
    }
    font.setPointSizeF(font.pointSizeF() * FONTSCALE);
    font.setStrikeOut(segment.isStrikethrough);
    painter.setFont(font);

    QFontMetricsF metrics(font);
    COORD_T ascent = metrics.ascent();

    // Use editor's configured text color for default sentinel,
    // otherwise use explicit document color
    QColor textColor;
    if (segment.textcolor.IsDefault())
    {
        textColor = mTextColour;
    }
    else
    {
        textColor = QColor(
            segment.textcolor.red,
            segment.textcolor.green,
            segment.textcolor.blue,
            segment.textcolor.alpha
        );
    }
    painter.setPen(textColor);

    // Draw each grapheme at its pre-calculated position
    for (size_t i = 0; i < hfLine.graphemes.size() && i < segment.position.size(); ++i)
    {
        COORD_T x = line.pagex + segment.position[i];
        COORD_T y = screenY + ascent;

        QString glyph = QString::fromStdString(hfLine.graphemes[i]);
        painter.drawText(QPointF(x, y), glyph);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
/// @param  paragraph [in] paragraph layout
///
/// @return nothing
///
/// @brief
/// Draws colored background for dot commands and comments.
/// Called BEFORE drawing paragraph text.
///
/// This is data-driven: the layout phase sets isCommand/isComment flags
/// regardless of ShowControl mode, and only creates visible lines when
/// SHOW_ALL or SHOW_DOT is active. Therefore, this function only draws
/// backgrounds when the paragraph has visible lines.
///
/// Color depends on dotStatus:
/// - DOT_GOOD: light green
/// - DOT_ERROR: light red (parse failed)
/// - DOT_UNKNOWN: yellow (not in WordStar spec)
/// - DOT_NOTIMPLEMENTED: orange (known but not implemented)
/// - Comment: light blue
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawDotCommandBackground(QPainter& painter, const sParagraphLayout& paragraph)
{
    if (!paragraph.isCommand && !paragraph.isComment)
    {
        return;
    }

    if (paragraph.lines.empty())
    {
        return;
    }

    const sLineLayout& firstLine = paragraph.lines.front();
    const sLineLayout& lastLine = paragraph.lines.back();

    COORD_T x = firstLine.pagex;
    COORD_T y = firstLine.screeny - mScrollOffset;
    COORD_T width = paragraph.boxRight - x;  // Use right margin stored at layout time, not current global
    COORD_T height = (lastLine.screeny + lastLine.lineheight) - firstLine.screeny;

    QBrush brush;

    if (paragraph.isComment)
    {
        brush.setColor(mCommentColour);
    }
    else if (paragraph.dotStatus == DOT_ERROR)
    {
        brush.setColor(mErrorColour);
    }
    else if (paragraph.dotStatus == DOT_UNKNOWN)
    {
        brush.setColor(mUnknownColour);
    }
    else if (paragraph.dotStatus == DOT_NOTIMPLEMENTED)
    {
        brush.setColor(mNotImplementedColour);
    }
    else
    {
        brush.setColor(mDotColour);
    }

    brush.setStyle(Qt::SolidPattern);  // Set brush style to solid fill

    painter.setBrush(brush);

    // Add outline in background color
    QPen pen(mBGroundColour, 2);  // 2 pixel width outline
    painter.setPen(pen);

    QRectF rect(x, y, width, height);
    painter.drawRoundedRect(rect, 30.0, 30.0);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in] QPainter for drawing
///
/// @return nothing
///
/// @brief
/// Draws or erases the caret using XOR composition mode.
/// Caller must apply TWIPS scaling before calling.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawCaret(QPainter& painter)
{
    // Sync base class coordinates to Qt rectangle
    SyncCaretToQt();

    QPainter::CompositionMode oldMode = painter.compositionMode();
    painter.setCompositionMode(QPainter::RasterOp_NotDestination);

    QColor caretColor(Qt::black);
    QBrush brush(caretColor);
    QPen pen(caretColor);
    painter.setBrush(brush);
    painter.setPen(pen);

    if (mDrawnCaret)
    {
        if (hasFocus())
        {
            painter.fillRect(mCaretPosQt, brush);
            mDrawnCaret = false;
        }
    }
    else
    {
        painter.fillRect(mCaretPosQt, brush);
        mDrawnCaret = true;
    }

    painter.setCompositionMode(oldMode);

    mDoDrawCaret = false;

    mCaretTimer->start(mCaretBlinkRate);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Timer callback to toggle caret visibility.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::OnCaretTimer(void)
{
    mDoDrawCaret = true;

    // The blink-only paint draws just the caret, so request only the caret
    // area; a moved caret or scroll needs the whole widget.
    SyncCaretToQt();
    if (mScrollOffset == mLastPaintedScrollOffset && mCaretPosQt == mLastPaintedCaretPosQt
        && mCaretPosQt.isEmpty() == false)
    {
        update(CaretPixelRect());
    }
    else
    {
        update();
    }

    // mCaretTimer is single-shot, so it must be restarted every tick to keep
    // blinking. It used to be restarted only inside DrawCaret() -- but the
    // paintEvent this tick triggers may instead take the full-repaint path
    // (see the staleness check in paintEvent()), which never calls DrawCaret().
    // Restarting unconditionally here keeps the blink cadence alive regardless
    // of which paint path actually runs.
    mCaretTimer->start(mCaretBlinkRate);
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
bool cEditorCtrl::WriteBackup(void)
{
    // Always save backups in WordStar format -- avoids hangs from RTF/DOCX backup loading
    std::string target = BackupTarget();
    cWordstarFile backupWriter(this);
    backupWriter.SetSilent(true);
    bool success = backupWriter.SaveFile(target, mDocument->GetTextSize());

    if (success == true)
    {
        NoteBackupWritten();
    }
    else if (mWordTsar)
    {
        mWordTsar->SetStatus(QString::fromStdString("Backup save failed: " + target), false, 0);
    }

    return success;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Recovery timer callback: writes the recovery file (AutoSaveRecovery()).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::OnRecoveryTimer(void)
{
    if (IsBusy())
    {
        return;
    }
    AutoSaveRecovery();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  seconds [in] time between two backups, 0 for none
///
/// @return nothing
///
/// @brief
/// Sets the interval of the NAME-bak.ws backup and restarts its timer. A
/// note pane makes no backups.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetAutoSaveInterval(int seconds)
{
    mAutoSaveIntervalSec = seconds;
    if (seconds > 0 && mNoteOwner == nullptr)
    {
        mAutoSaveTimer->start(seconds * 1000);
    }
    else
    {
        mAutoSaveTimer->stop();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Timer callback to auto-save the backup file, every mAutoSaveIntervalSec
/// seconds.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::OnAutoSaveTimer(void)
{
    // Skip while document/layout is being mutated to avoid racing reads.
    if (IsBusy())
    {
        return;
    }

    // Only save if we have a filename and backup filename and a change to back up
    if (mFileName.empty() || mBackupFileName.empty() || (BackupNeeded() == false))
    {
        return;
    }

    // Show backup status on status bar
    if (mWordTsar)
    {
        mWordTsar->SetStatus("Saving backup...", true, 0);
    }

    bool success = WriteBackup();

    // Show completion briefly
    if (success == true && mWordTsar)
    {
        mWordTsar->SetStatus("Backup saved", false, 0);
    }

    // Compact memory after backup (matching old OnStatusTimer behavior)
    mDocument->ShrinkToFit();
    if (mLayout)
    {
        mLayout->ShrinkToFit();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Background layout timer callback. Checks if idle layout should run and
/// processes one paragraph at a time. This is the main entry point for the
/// background layout system.
///
/// Safety checks prevent layout during:
/// - Document loading
/// - Full layout operation (would conflict)
/// - Empty documents
/// - Help panels
///
/// Uses on-demand scheduling: reschedules itself with QTimer::singleShot(0)
/// if more work remains, otherwise stops naturally (matching old behavior).
///
/// Ported from old editorctrl.cpp OnIdle() lines 1463-1495.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::OnIdle(void)
{
    mIdleLayoutRunning = false;

    // SAFETY CHECKS (matches old editorctrl.cpp lines 1465-1486)

    // Don't layout while loading file
    if (mDocument->GetLoading())
    {
        return;
    }

    // Don't interfere with full layout
    if (mLayout->InFullLayout())
    {
        return;
    }

    // Empty document
    if (mDocument->GetTextSize() == 0)
    {
        return;
    }

    // PROCESS ONE PARAGRAPH
    // IdleLayout() returns true if more work remains (matches old line 1488)
    bool ret = IdleLayout();
    mIdleLayoutRunning = ret;

    // RESCHEDULE IF MORE WORK (matches old editorctrl.cpp lines 1490-1493)
    // Uses 0ms delay for aggressive continuous processing
    // If ret is false, timer stops naturally (no reschedule)
    if (ret)
    {
        QTimer::singleShot(0, this, SLOT(OnIdle()));
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return PARAGRAPH_T - last visible paragraph number based on existing layout
///
/// @brief
/// Find the last paragraph that is visible in the current viewport.
/// Uses EXISTING layout data to determine visibility - does not layout
/// any paragraphs. Used to determine the range of paragraphs to layout
/// during keypress handling.
///
/// Page mode uses pagey + page offset (stacked-page coordinates) to match
/// DrawPageMode(), AdjustCaretYForPageMode(), and ScreenYToViewportY().
/// Continuous mode uses screeny directly (compact coordinates match
/// mScrollOffset in that mode).
///
/////////////////////////////////////////////////////////////////////////////
PARAGRAPH_T cEditorCtrl::GetLastVisibleParagraph(void)
{
    if (!mLayout || !mDocument)
    {
        return 0;
    }

    // Clamp to minimum of layout and document counts.
    // After cross-paragraph deletes, layout may have stale entries
    // beyond the current document paragraph count.
    PARAGRAPH_T totalParagraphs = std::min(
        mLayout->GetNumberOfParagraphs(),
        mDocument->GetNumberofParagraphs()) ;
    PARAGRAPH_T lastVisible = 0;
    bool foundFirst = false;

    // Ensure mPageScale is current for viewport height calculation
    RecalculatePageScale();

    COORD_T viewportTop = mScrollOffset;
    // GetViewportHeight() guards against mPageScale <= 0 (e.g. the editor
    // widget hasn't been shown/sized yet); a raw height()/mPageScale here
    // would divide by zero and produce inf/NaN, wrongly marking every
    // paragraph "visible" downstream.
    COORD_T viewportHeight = GetViewportHeight();
    COORD_T viewportBottom = viewportTop + viewportHeight;

    if (mDisplaySettings.mode == DISPLAY_PAGE)
    {
        // Page mode: use pagey + page offset (stacked-page coordinates).
        // screeny is in a different (compact) coordinate space and cannot
        // be compared against mScrollOffset which is in stacked-page space.
        PAGE_T pageCount = mLayout->GetNumberOfPages();
        COORD_T mPaperHeight = mLayout->GetPaperHeight();
        COORD_T pageGap = mDisplaySettings.pageGap;
        COORD_T currentPageYOffset = 0;

        for (PAGE_T page = 1; page <= pageCount; ++page)
        {
            COORD_T pageTop = currentPageYOffset;
            COORD_T pageBottom = currentPageYOffset + mPaperHeight;

            if (pageBottom >= viewportTop && pageTop <= viewportBottom)
            {
                // This page is visible -- find paragraphs on it
                for (PARAGRAPH_T para = 0; para < totalParagraphs; ++para)
                {
                    const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(para);
                    if (!paragraph || paragraph->lines.empty())
                    {
                        continue;
                    }

                    if (paragraph->lines.front().pagenumber == page)
                    {
                        COORD_T firstScreenY = paragraph->lines.front().pagey + currentPageYOffset;
                        COORD_T lastScreenY = paragraph->lines.back().pagey + currentPageYOffset;

                        if (lastScreenY >= viewportTop && firstScreenY <= viewportBottom)
                        {
                            if (!foundFirst)
                            {
                                mVisibleStart = para;
                                foundFirst = true;
                            }
                            lastVisible = para;
                        }
                    }
                }
            }
            else if (pageTop > viewportBottom)
            {
                // Past viewport, stop searching
                break;
            }

            currentPageYOffset += mPaperHeight + pageGap;
        }
    }
    else
    {
        // Continuous mode: screeny matches mScrollOffset coordinate space
        for (PARAGRAPH_T para = 0; para < totalParagraphs; ++para)
        {
            const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(para);
            if (!paragraph || paragraph->lines.empty())
            {
                continue;
            }

            const sLineLayout& firstLine = paragraph->lines.front();
            const sLineLayout& lastLine = paragraph->lines.back();

            // Check if paragraph overlaps viewport
            if (lastLine.screeny >= viewportTop && firstLine.screeny <= viewportBottom)
            {
                // Track first visible paragraph
                if (!foundFirst)
                {
                    mVisibleStart = para;
                    foundFirst = true;
                }
                lastVisible = para;
            }
            else if (firstLine.screeny > viewportBottom)
            {
                // Past viewport, stop searching
                break;
            }
        }
    }

    return lastVisible;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if more paragraphs to layout, false if complete
///
/// @brief
/// Layout one paragraph during idle time. Implements background layout logic
/// with multi-layer resumption support. Returns true if more work remains,
/// false if background layout is complete.
///
/// Simple approach (no equality-based stopping): Always layouts paragraphs
/// sequentially, ensuring complete document formatting. Handles interrupt
/// stack for multi-layer resumption (Requirement #3).
///
/// Progress indicator updates every 10% (Requirement #4).
///
/// Ported from old editorctrl.cpp IdleLayout() lines 1576-1621.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::IdleLayout(void)
{
    // Check if document was changed (possibly by another editor via listener notification)
    // Only rewind if the change is before our current layout position
    if (mDocumentDirty)
    {
        if (mDirtyFromParagraph < mLayoutParagraph)
        {
            mLayoutParagraph = mDirtyFromParagraph ;
        }
        mDocumentDirty = false ;
    }

    PARAGRAPH_T totalParagraphs = mDocument->GetNumberofParagraphs();

    // Debug: Track when layout starts from a new position
    static PARAGRAPH_T lastStartParagraph = -1;
    if (mLayoutParagraph == 0 || lastStartParagraph != mLayoutParagraph)
    {
        // printf("[IDLE] START layout from paragraph %ld/%ld\n", mLayoutParagraph, totalParagraphs);
        lastStartParagraph = mLayoutParagraph;
    }

    // CHECK IF DONE (reached end of document)
    if (mLayoutParagraph >= totalParagraphs)
    {
        // Check for saved positions to resume from (Requirement #3: Multi-layer resumption)
        if (!mInterruptStack.empty())
        {
            // Pop and resume from saved position
            mLayoutParagraph = mInterruptStack.back();
            mInterruptStack.pop_back();
            return true;  // Continue from saved position
        }

        // Truly complete - clear status
        if (mWordTsar != nullptr)
        {
            mWordTsar->SetStatus(" ", false, 0);
        }
        mLayoutRest = false;

        return false;  // STOP - no more work
    }

    // LAYOUT ONE PARAGRAPH (Requirement #1: Equality-based stopping)
    // LayoutParagraph returns true if layout unchanged from previous, false if changed
    // Repaint when the paragraph's old or new lines are on screen
    // (page view: pagey + page offset, as GetLastVisibleParagraph)
    COORD_T viewportTop = mScrollOffset;
    COORD_T viewportBottom = mScrollOffset + GetViewportHeight();
    auto lineY = [this](const sLineLayout& line) -> COORD_T
    {
        if (mDisplaySettings.mode == DISPLAY_PAGE)
        {
            return line.pagey + (line.pagenumber - 1) * (mLayout->GetPaperHeight() + mDisplaySettings.pageGap);
        }
        return line.screeny;
    };
    auto onScreen = [&](PARAGRAPH_T para)
    {
        if (para >= mLayout->GetNumberOfParagraphs())
        {
            return false;
        }
        const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(para);
        if (!paragraph || paragraph->lines.empty())
        {
            return false;
        }
        const sLineLayout& lastLine = paragraph->lines.back();
        return lineY(lastLine) + lastLine.lineheight >= viewportTop
               && lineY(paragraph->lines.front()) <= viewportBottom;
    };
    bool wasOnScreen = onScreen(mLayoutParagraph);

    bool same = mLayout->LayoutParagraph(mLayoutParagraph);

    if (wasOnScreen || onScreen(mLayoutParagraph))
    {
        update();
    }

    // CHECKPOINT-BASED EARLY STOPPING
    // If formatting state at a checkpoint boundary matches the old checkpoint,
    // all subsequent paragraphs will produce identical layout (stronger guarantee
    // than per-paragraph equality since it covers the next CHECKPOINT_INTERVAL paragraphs)
    if (mLayout->LastCheckpointMatched() && !mLayoutRest)
    {
        // Formatting state unchanged at checkpoint boundary -- stop idle layout
        if (!mInterruptStack.empty())
        {
            PARAGRAPH_T savedPosition = mInterruptStack.back();
            if (mLayoutParagraph < savedPosition)
            {
                mLayoutParagraph = savedPosition;
                mInterruptStack.pop_back();
                return true;  // Continue from saved position
            }
            else
            {
                mInterruptStack.pop_back();
            }
        }

        // No more saved positions -- truly complete
        if (mWordTsar != nullptr)
        {
            mWordTsar->SetStatus(" ", false, 0);
        }
        mLayoutRest = false;

        return false;  // STOP -- checkpoint matched, formatting state unchanged
    }

    // EQUALITY-BASED EARLY STOPPING (50-500x speedup)
    // If layout unchanged AND not forcing complete layout, stop here
    if (same && !mLayoutRest)
    {
        // Layout unchanged - we can stop early
        // But first check if we have saved positions to resume from
        if (!mInterruptStack.empty())
        {
            // We stopped before a saved position - resume from it
            PARAGRAPH_T savedPosition = mInterruptStack.back();

            // Only resume if saved position is after current position
            if (mLayoutParagraph < savedPosition)
            {
                mLayoutParagraph = savedPosition;
                mInterruptStack.pop_back();
                return true;  // Continue from saved position
            }
            else
            {
                // We reached or passed the saved position - discard it
                mInterruptStack.pop_back();
            }
        }

        // No more saved positions - truly complete
        if (mWordTsar != nullptr)
        {
            mWordTsar->SetStatus(" ", false, 0);
        }
        mLayoutRest = false;

// printf("[IDLE] early stop at paragraph %ld/%ld\n", mLayoutParagraph, totalParagraphs);
        return false;  // STOP - layout unchanged, no more saved positions
    }

    // Layout changed or forcing complete - continue to next paragraph
    mLayoutParagraph++;
    mLayoutInt = false;

    // Activate busy indicator at start of background layout (no percentage text)
    if (mWordTsar != nullptr && mLayoutParagraph == 1)
    {
        mWordTsar->SetStatus(" ", true, 0);
    }

    return true;  // CONTINUE to next paragraph
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  event [in] event for the editor
///
/// @return true if the event was recognized
///
/// @brief
/// Logs key and input method events (WORDTSAR_KEYLOG=1), then hands the
/// event to QWidget.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::event(QEvent* event)
{
    LogInputEvent(event);
    return QWidget::event(event);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  event [in] key event
///
/// @return nothing
///
/// @brief
/// Handles keyboard input for navigation and editing.
/// Implements arrow keys, word navigation, page scrolling, and document jumps.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::keyPressEvent(QKeyEvent* event)
{
    // Guard: need document and layout for most operations
    if (!mDocument || !mLayout)
    {
        QWidget::keyPressEvent(event);
        return;
    }

    try
    {

    // No key runs a command or types while input method text is pending
    if (!mPreedit.isEmpty())
    {
        event->accept();
        return;
    }

    if (HandleDeadAccent(event))
    {
        event->accept();
        return;
    }

    bool handled = false;
    sKeyStroke stroke;

    if (KeyEventToStroke(event, stroke) == true)
    {
        handled = FeedKey(stroke);
    }
    else
    {
        // Keys that run a GUI action directly instead of going to the input handler
        BeforeKey(stroke);

        Qt::KeyboardModifiers modifiers = event->modifiers();
        int key = event->key();
        bool ctrl = (modifiers & Qt::ControlModifier) != 0 ;
        bool alt = (modifiers & Qt::AltModifier) != 0 ;
        bool meta = (modifiers & Qt::MetaModifier) != 0 ;   // physical Cmd key (AA_MacDontSwapCtrlAndMeta)
        bool postUpdate = true;

        // macOS-idiomatic shortcuts for commands this app also puts on bare
        // F-keys (F1/F3/F11). macOS reserves those for brightness, Mission
        // Control, and Show Desktop at the OS level, so they never reliably
        // reach any app; these Cmd-chords are the primary path here.
        // Preferences is on Cmd+, (F1 is WordStar 7's Help key).
        if (meta && !ctrl && !alt && key == Qt::Key_Comma)
        {
            SystemPreferences() ;
            handled = true ;
        }
        else if (meta && ctrl && !alt && key == Qt::Key_F)
        {
            ToggleFullscreen() ;
            handled = true ;
        }
        else if (meta && !ctrl && !alt && key == Qt::Key_G)
        {
            FindAgain() ;
            handled = true ;
        }
        else if (meta && !ctrl && !alt && key == Qt::Key_Q)
        {
            // macOS's own Quit convention (real WS7 has no such command --
            // this is a Modern/CUA-only accelerator, unlike the others above).
            ExitApplication() ;
            handled = true ;
        }
#ifdef DEBUG
        // Debug overlay toggles (these call update() themselves)
        else if (key == Qt::Key_F3)
        {
            SetShowViewportDebug(!GetShowViewportDebug()) ;
            update() ;
            handled = true ;
            postUpdate = false ;
        }
        else if (key == Qt::Key_F4)
        {
            SetShowBoxStats(!GetShowBoxStats()) ;
            update() ;
            handled = true ;
            postUpdate = false ;
        }
        else if (key == Qt::Key_F5)
        {
            SetShowBoxOutlines(!GetShowBoxOutlines()) ;
            update() ;
            handled = true ;
            postUpdate = false ;
        }
#endif

        if (handled)
        {
            FinishCommand(postUpdate);
        }
    }

    if (handled)
    {
        event->accept();
    }
    else
    {
        // Pass unhandled keys to base class
        QWidget::keyPressEvent(event);
    }

    }
    catch (const std::bad_alloc&)
    {
        // out of memory -- emergency save and shut down
        EmergencySaveFile(const_cast<char*>("Out of memory in keyPressEvent"));
        ShowError("Fatal Error", mRecoveryKeep ? "Out of memory. Your document will be offered for recovery the next time WordTsar starts." : "Out of memory.");
        Quit();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  event [in] key event
///
/// @return true if the key was used here
///
/// @brief
/// Option dead keys that arrive as key events with their spacing accent
/// (Option+U ¨, E ´, ` `, I ˆ, N ˜, without Shift) are held, not typed.
/// The next typed key combines with the held accent (NFC) if the macOS US
/// layout combines them; space types the accent; a key that does not
/// combine types the accent, then itself.
/// A command key drops the accent and runs. Modifier keys keep it.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::HandleDeadAccent(QKeyEvent* event)
{
    int key = event->key();
    if ((key == Qt::Key_Shift) || (key == Qt::Key_Alt) || (key == Qt::Key_Control) || (key == Qt::Key_Meta) ||
        (key == Qt::Key_CapsLock) || (key == Qt::Key_AltGr))
    {
        return false;
    }

    Qt::KeyboardModifiers modifiers = event->modifiers();
    bool shift = (modifiers & Qt::ShiftModifier) != 0 ;
    bool ctrl = (modifiers & Qt::ControlModifier) != 0 ;
    bool alt = (modifiers & Qt::AltModifier) != 0 ;
    bool meta = (modifiers & Qt::MetaModifier) != 0 ;
    QString text = event->text();

    if (mHeldAccent.isEmpty())
    {
        bool pending = (mInput != nullptr) && mInput->CheckControlMode() ;
        if (alt && !shift && !ctrl && !meta && !pending && (text.size() == 1) && !CombiningMark(text.at(0)).isNull())
        {
            mHeldAccent = text;
            mDoDrawCaret = false;
            update();
            return true;
        }
        return false;
    }

    QString accent = mHeldAccent;
    mHeldAccent.clear();
    mDoDrawCaret = false;
    update();

    sKeyStroke stroke;
    if ((KeyEventToStroke(event, stroke) == false) || (stroke.kind != KEYSTROKE_TEXT) || stroke.ctrl || stroke.alt || stroke.utf8.empty())
    {
        return false;
    }

    QString bases;
    QChar mark = CombiningMark(accent.at(0), &bases);
    if (text == " ")
    {
        FeedKey(TextKeyStroke(accent.toStdString(), false, false, false));
        return true;
    }
    if (text.startsWith(accent) || text.normalized(QString::NormalizationForm_D).contains(mark))
    {
        return false;
    }

    if ((text.size() == 1) && bases.contains(text.at(0)))
    {
        QString combined = (text + mark).normalized(QString::NormalizationForm_C);
        FeedKey(TextKeyStroke(combined.toStdString(), shift, false, false));
        return true;
    }

    FeedKey(TextKeyStroke(accent.toStdString(), false, false, false));
    return false;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  event  [in]  key event
/// @param  stroke [out] the key in front-end neutral form
///
/// @return true if the event is a key for the input handler, false for a
///         GUI action key (Cmd+, Cmd+Ctrl+F Cmd+G Cmd+Q, debug F3-F5) or a
///         key without text (modifier keys)
///
/// @brief
/// Ctrl and Alt letters are taken from the key code, not event->text():
/// Qt6 on macOS returns an empty text() whenever Control is held.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::KeyEventToStroke(QKeyEvent* event, sKeyStroke& stroke) const
{
    Qt::KeyboardModifiers modifiers = event->modifiers();
    int key = event->key();
    bool shift = (modifiers & Qt::ShiftModifier) != 0 ;
    bool ctrl = (modifiers & Qt::ControlModifier) != 0 ;
    bool alt = (modifiers & Qt::AltModifier) != 0 ;
    bool meta = (modifiers & Qt::MetaModifier) != 0 ;   // physical Cmd key (AA_MacDontSwapCtrlAndMeta)

    if (meta && !ctrl && !alt && ((key == Qt::Key_Comma) || (key == Qt::Key_G) || (key == Qt::Key_Q)))
    {
        return false ;
    }
    if (meta && ctrl && !alt && key == Qt::Key_F)
    {
        return false ;
    }
    if (meta && !ctrl && !alt && key == Qt::Key_Slash)
    {
        // Cmd+/ is F1: "press it, then press the command you want help with"
        stroke = SpecialKeyStroke(SPECIAL_F1, shift, ctrl, alt) ;
        return true ;
    }

    switch (key)
    {
        case Qt::Key_Up:        stroke = SpecialKeyStroke(SPECIAL_UP, shift, ctrl, alt) ;        return true ;
        case Qt::Key_Down:      stroke = SpecialKeyStroke(SPECIAL_DOWN, shift, ctrl, alt) ;      return true ;
        case Qt::Key_Left:      stroke = SpecialKeyStroke(SPECIAL_LEFT, shift, ctrl, alt) ;      return true ;
        case Qt::Key_Right:     stroke = SpecialKeyStroke(SPECIAL_RIGHT, shift, ctrl, alt) ;     return true ;
        case Qt::Key_Home:      stroke = SpecialKeyStroke(SPECIAL_HOME, shift, ctrl, alt) ;      return true ;
        case Qt::Key_End:       stroke = SpecialKeyStroke(SPECIAL_END, shift, ctrl, alt) ;       return true ;
        case Qt::Key_PageUp:    stroke = SpecialKeyStroke(SPECIAL_PAGE_UP, shift, ctrl, alt) ;   return true ;
        case Qt::Key_PageDown:  stroke = SpecialKeyStroke(SPECIAL_PAGE_DOWN, shift, ctrl, alt) ; return true ;
        case Qt::Key_Delete:    stroke = SpecialKeyStroke(SPECIAL_DELETE, shift, ctrl, alt) ;    return true ;
        case Qt::Key_Backspace: stroke = SpecialKeyStroke(SPECIAL_BACKSPACE, shift, ctrl, alt) ; return true ;
        case Qt::Key_Tab:       stroke = SpecialKeyStroke(SPECIAL_TAB, shift, ctrl, alt) ;       return true ;
        case Qt::Key_Return:
        case Qt::Key_Enter:     stroke = SpecialKeyStroke(SPECIAL_ENTER, shift, ctrl, alt) ;     return true ;
        case Qt::Key_Escape:    stroke = SpecialKeyStroke(SPECIAL_ESCAPE, shift, ctrl, alt) ;    return true ;
        case Qt::Key_F1:        stroke = SpecialKeyStroke(SPECIAL_F1, shift, ctrl, alt) ;        return true ;
        case Qt::Key_F2:        stroke = SpecialKeyStroke(SPECIAL_F2, shift, ctrl, alt) ;        return true ;
#ifdef DEBUG
        case Qt::Key_F3:
        case Qt::Key_F4:
        case Qt::Key_F5:        return false ;   // debug overlay toggles
#else
        case Qt::Key_F3:        stroke = SpecialKeyStroke(SPECIAL_F3, shift, ctrl, alt) ;        return true ;
        case Qt::Key_F4:        stroke = SpecialKeyStroke(SPECIAL_F4, shift, ctrl, alt) ;        return true ;
        case Qt::Key_F5:        stroke = SpecialKeyStroke(SPECIAL_F5, shift, ctrl, alt) ;        return true ;
#endif
        case Qt::Key_F6:        stroke = SpecialKeyStroke(SPECIAL_F6, shift, ctrl, alt) ;        return true ;
        case Qt::Key_F7:        stroke = SpecialKeyStroke(SPECIAL_F7, shift, ctrl, alt) ;        return true ;
        case Qt::Key_F8:        stroke = SpecialKeyStroke(SPECIAL_F8, shift, ctrl, alt) ;        return true ;
        case Qt::Key_F9:        stroke = SpecialKeyStroke(SPECIAL_F9, shift, ctrl, alt) ;        return true ;
        case Qt::Key_F10:       stroke = SpecialKeyStroke(SPECIAL_F10, shift, ctrl, alt) ;       return true ;
        case Qt::Key_F11:       stroke = SpecialKeyStroke(SPECIAL_F11, shift, ctrl, alt) ;       return true ;
        case Qt::Key_F12:       stroke = SpecialKeyStroke(SPECIAL_F12, shift, ctrl, alt) ;       return true ;
        default:                break ;
    }

    // Option+- and Option+= (macro pause and end of recording)
    if (alt && !ctrl && ((key == Qt::Key_Minus) || (key == Qt::Key_Equal)))
    {
        stroke = TextKeyStroke((key == Qt::Key_Minus) ? "-" : "=", shift, false, true) ;
        return true ;
    }

    // Option keys without a command type the character macOS gives them.
    // A dead key (empty text) is left to the input method. While a prefix
    // is pending the key stays an Alt key, so nothing is typed.
    if (alt && !ctrl && !meta)
    {
        bool command = (key == Qt::Key_K) || (key == Qt::Key_Q) || (key == Qt::Key_O) || (key == Qt::Key_P) ||
                       ((key == Qt::Key_M) && (mInputMode == INPUT_WORDSTAR)) ;
        bool pending = (mInput != nullptr) && mInput->CheckControlMode() ;
        if ((command == false) && (pending == false))
        {
            QString text = event->text() ;
            if (text.isEmpty() || !text.at(0).isPrint())
            {
                return false ;
            }
            stroke = TextKeyStroke(text.toStdString(), shift, false, false) ;
            return true ;
        }
    }

    if ((ctrl || alt) && key >= Qt::Key_A && key <= Qt::Key_Z)
    {
        if (ctrl)
        {
            // Ctrl+A=1 .. Ctrl+Z=26, with or without Alt
            stroke = CharKeyStroke(static_cast<char>(key - Qt::Key_A + 1), shift, alt) ;
        }
        else
        {
            // Alt+letter
            stroke = TextKeyStroke(std::string(1, static_cast<char>(key - Qt::Key_A + 'a')), shift, false, true) ;
        }
        return true ;
    }

    // Printable characters
    QString text = event->text() ;
    if (text.isEmpty())
    {
        return false ;
    }

    stroke = TextKeyStroke(text.toStdString(), shift, ctrl, alt) ;
    return true ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the active input handler
///
/////////////////////////////////////////////////////////////////////////////
IInputHandler* cEditorCtrl::GetInput(void) const
{
    return mInput ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  key [in] key about to be handled (unused)
///
/// @brief
/// BeginCommand for a key.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::BeforeKey(const sKeyStroke& key)
{
    UNUSED_ARGUMENT(key) ;
    BeginCommand() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Run before a key, menu command or status bar click: clears the listener
/// flag and search highlighting, and interrupts background layout, saving
/// its position on the interrupt stack once.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::BeginCommand(void)
{
    // Reset listener flag -- will be set by OnDocumentChanged if a mutation occurs
    mListenerHandledUpdate = false ;

    // If background layout is active, interrupt it and save current position
    PARAGRAPH_T totalParagraphs = mDocument->GetNumberofParagraphs();
    if (mLayoutParagraph < totalParagraphs)
    {
        // Background layout was in progress - interrupt it
        mLayoutInt = true;

        // Save current background layout position to interrupt stack;
        // FinishCommand restarts layout from the edited paragraph.
        if (mInterruptStack.empty() || mInterruptStack.back() != mLayoutParagraph)
        {
            mInterruptStack.push_back(mLayoutParagraph);
        }
    }

    // Clear search highlighting on any keypress (same as mouse click behavior)
    // Find/FindAgain will re-set these inside HandleKey if needed
    mSearchBlockSet = false;
    mStartSearchBlock = 0;
    mEndSearchBlock = 0;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  key [in] key that was handled
///
/// @brief
/// Visual update after a handled key; F2 updates the view itself.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::AfterKey(const sKeyStroke& key)
{
    bool f2 = (key.kind == KEYSTROKE_SPECIAL) && (key.special == SPECIAL_F2) ;
    FinishCommand(f2 == false) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  postUpdate [in] run the incremental layout and full repaint
///
/// @brief
/// Run after a handled key, menu command or status bar click: restarts
/// background layout from the edited paragraph and schedules idle layout.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::FinishCommand(bool postUpdate)
{
    if (postUpdate)
    {
        // Incremental layout of visible range + caret + scroll + paint
        PerformPostCommandUpdate() ;
        mDoDrawCaret = false ;  // Force full repaint (not caret-only blink shortcut)
    }

    // If we interrupted background layout, restart from edited paragraph
    if (mLayoutInt)
    {
        POSITION_T editPosition = mDocument->GetPosition();
        PARAGRAPH_T editedPara = mDocument->GetParagraphFromPosition(editPosition);

        // Restart from edited paragraph (the old position is on mInterruptStack)
        mLayoutParagraph = editedPara;
    }

    // Trigger idle layout after keypress
    // Uses 1ms delay to allow screen redraw to complete first
    // OnIdle() will reschedule itself with 0ms while work remains
    QTimer::singleShot(1, this, SLOT(OnIdle()));
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  QInputMethodEvent *event [in] - the input method event
///
/// @return nothing
///
/// @brief
/// Input method events: dead keys, press and hold, Unicode Hex Input and
/// CJK input methods. The preedit string is shown at the caret and is not
/// in the document or the undo history. The commit string replaces the
/// event's replacement range, relative to the cursor, as one undo step.
/// Nothing is typed while a ^K, ^Q, ^O or ^P prefix is pending; a commit
/// cancels the prefix.
///
/// @see https://doc.qt.io/qt-6/qinputmethodevent.html
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::inputMethodEvent(QInputMethodEvent* event)
{
    // Guard: need document and layout
    if (!mDocument || !mLayout)
    {
        QWidget::inputMethodEvent(event);
        return;
    }

    try
    {
        bool pending = (mInput != nullptr) && mInput->CheckControlMode() ;
        bool commit = !event->commitString().isEmpty() || (event->replacementLength() > 0) ;

        mPreedit = pending ? QString() : event->preeditString() ;
        mHeldAccent.clear() ;

        if (commit && !pending)
        {
            CommitInputMethodText(event->commitString(), event->replacementStart(), event->replacementLength()) ;
        }
        else
        {
            if (commit)
            {
                CancelPrefix() ;
            }
            mDoDrawCaret = false ;
            update() ;
        }

        event->accept();
    }
    catch (const std::bad_alloc&)
    {
        // out of memory -- emergency save and shut down
        EmergencySaveFile(const_cast<char*>("Out of memory in inputMethodEvent"));
        ShowError("Fatal Error", mRecoveryKeep ? "Out of memory. Your document will be offered for recovery the next time WordTsar starts." : "Out of memory.");
        Quit();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text          [in] committed text
/// @param  replaceStart  [in] start of the text it replaces, in UTF-16 units
///                            relative to the cursor
/// @param  replaceLength [in] length of the text it replaces, in UTF-16 units
///
/// @brief
/// Deletes the visible characters in the replacement range, keeping
/// formatting codes, and inserts text where the range starts, without
/// overwriting. A commit without a range follows overwrite mode. The whole
/// commit is one undo step.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::CommitInputMethodText(const QString& text, int replaceStart, int replaceLength)
{
    BeginCommand() ;
    CloseTypingGroup() ;
    mDocument->BeginUndoGroup() ;
    mTypingGroupActive = true ;

    bool replacing = (replaceStart != 0) || (replaceLength > 0) ;
    bool insertMode = mInsertMode ;
    if (replacing)
    {
        QString before ;
        QString after ;
        std::vector<POSITION_T> positions ;
        std::vector<int> offsets ;
        SurroundingText(before, after, positions, offsets) ;

        POSITION_T cursor = mDocument->GetPosition() ;
        int from = static_cast<int>(before.size()) + replaceStart ;
        int to = from + std::max(0, replaceLength) ;

        std::vector<POSITION_T> doomed ;
        POSITION_T insertAt = cursor ;
        bool insertSet = (replaceStart == 0) ;
        for (size_t loop = 0; loop < positions.size(); loop++)
        {
            if ((offsets[loop] >= from) && (insertSet == false))
            {
                insertAt = positions[loop] ;
                insertSet = true ;
            }
            if ((offsets[loop] >= from) && (offsets[loop] < to))
            {
                doomed.push_back(positions[loop]) ;
            }
        }

        for (auto doomedPos = doomed.rbegin(); doomedPos != doomed.rend(); ++doomedPos)
        {
            mDocument->Delete(*doomedPos, 1) ;
            if (*doomedPos < insertAt)
            {
                insertAt-- ;
            }
        }
        mDocument->SetPosition(insertAt) ;
        mCaretDocumentPosition = insertAt ;

        // The replaced text is gone; overwrite mode must not delete more
        mInsertMode = true ;
    }

    InsertText(text.toStdString()) ;
    mInsertMode = insertMode ;
    CloseTypingGroup() ;

    FinishCommand() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  before    [out] visible text before the cursor
/// @param  after     [out] visible text after the cursor
/// @param  positions [out] document position of each visible grapheme
/// @param  offsets   [out] UTF-16 offset of each visible grapheme in
///                         before + after
///
/// @brief
/// The cursor's paragraph without formatting codes, control characters
/// and the line end: from a window start up to 2000 graphemes before the
/// cursor, to 1000 graphemes after it. The window start is set 1000
/// graphemes before the cursor (or at the paragraph start) and kept while
/// the cursor stays in the paragraph and within 2000 graphemes after it.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SurroundingText(QString& before, QString& after, std::vector<POSITION_T>& positions, std::vector<int>& offsets) const
{
    before.clear() ;
    after.clear() ;
    positions.clear() ;
    offsets.clear() ;

    if (mDocument == nullptr)
    {
        return ;
    }

    const POSITION_T window = 1000 ;
    POSITION_T cursor = mDocument->GetPosition() ;
    POSITION_T start = 0 ;
    POSITION_T end = 0 ;
    PARAGRAPH_T paragraph = mDocument->GetParagraphFromPosition(cursor) ;
    mDocument->GetParagraphStartandEnd(paragraph, start, end) ;

    // The window start stays put while the cursor is in the same paragraph
    // and within two windows after it, so positions advance with typing
    if ((paragraph != mImWindowParagraph) || (mImWindowStart < start) || (mImWindowStart > cursor) ||
        (cursor - mImWindowStart > 2 * window))
    {
        mImWindowStart = std::max(start, cursor - window) ;
        mImWindowParagraph = paragraph ;
    }
    start = mImWindowStart ;
    end = std::min(end, cursor + window) ;

    for (POSITION_T pos = start; pos <= end; pos++)
    {
        std::string ch = mDocument->GetCharNoAdvance(pos) ;
        if (ch.empty() || (static_cast<unsigned char>(ch[0]) < 0x20) || (static_cast<unsigned char>(ch[0]) == MARKER_CHAR))
        {
            continue ;
        }
        QString& side = (pos < cursor) ? before : after ;
        positions.push_back(pos) ;
        offsets.push_back(static_cast<int>((pos < cursor) ? before.size() : before.size() + after.size())) ;
        side += QString::fromStdString(ch) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  query [in] the property asked for
///
/// @return the property
///
/// @brief
/// Positions are UTF-16 offsets in the text of SurroundingText(), whose
/// start counts as 0, so ImAbsolutePosition equals ImCursorPosition. The
/// anchor is the cursor: a block is not a selection that typing replaces.
/// The cursor rectangle is the caret's.
///
/////////////////////////////////////////////////////////////////////////////
QVariant cEditorCtrl::inputMethodQuery(Qt::InputMethodQuery query) const
{
    if (!mDocument || !mLayout)
    {
        return QWidget::inputMethodQuery(query) ;
    }

    switch (query)
    {
        case Qt::ImEnabled:
            return true ;

        case Qt::ImHints:
            return static_cast<int>(inputMethodHints() | Qt::ImhMultiLine) ;

        case Qt::ImCursorRectangle:
        {
            QRectF caret(mCaretX, mCaretY, mCaretWidth, mCaretHeight) ;
            if (caret.isEmpty())
            {
                return QWidget::inputMethodQuery(query) ;
            }
            return CaretToPixels(caret) ;
        }

        case Qt::ImCursorPosition:
        case Qt::ImAbsolutePosition:
        case Qt::ImAnchorPosition:
        case Qt::ImSurroundingText:
        case Qt::ImTextBeforeCursor:
        case Qt::ImTextAfterCursor:
        {
            QString before ;
            QString after ;
            std::vector<POSITION_T> positions ;
            std::vector<int> offsets ;
            SurroundingText(before, after, positions, offsets) ;
            if (query == Qt::ImSurroundingText)
            {
                return before + after ;
            }
            if (query == Qt::ImTextBeforeCursor)
            {
                return before ;
            }
            if (query == Qt::ImTextAfterCursor)
            {
                return after ;
            }
            return static_cast<int>(before.size()) ;
        }

        default:
            return QWidget::inputMethodQuery(query) ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Ends pending input method text: the input method commits it, and what
/// it leaves is dropped.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::EndPendingText(void)
{
    if (!mHeldAccent.isEmpty())
    {
        mHeldAccent.clear() ;
        mDoDrawCaret = false ;
        update() ;
    }
    if (!mPreedit.isEmpty())
    {
        QGuiApplication::inputMethod()->commit() ;
        mPreedit.clear() ;
        mDoDrawCaret = false ;
        update() ;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  QFocusEvent* event [in] the focus event
///
/// @return nothing
///
/// @brief
/// Called when this editor gains keyboard focus. Updates the focus
/// dimming flag and triggers a repaint so the background brightens.
/// Used to visually distinguish the active pane when reveal codes
/// is showing two editors in a split view.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::focusInEvent(QFocusEvent* event)
{
    mHasFocusDim = true;

    // A command waiting in the other pane is cancelled
    if (mSiblingEditor != nullptr)
    {
        static_cast<cEditorCtrl*>(mSiblingEditor)->CancelPrefix();
    }

    update();
    QWidget::focusInEvent(event);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Cancels a pending command sequence (^K, ^O, ... or Alt+K, ...) and its
/// help menu, as Escape does.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::CancelPrefix(void)
{
    if (mInput != nullptr)
    {
        mInput->CancelPrefix();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return eHelpDisplay - the help menu to show
///
/// @brief
/// Returns the help state of the pane with keyboard focus: the sibling
/// (reveal codes) editor's when it has focus, else this editor's.
///
/////////////////////////////////////////////////////////////////////////////
eHelpDisplay cEditorCtrl::GetFocusedHelp(void)
{
    if ((mSiblingEditor != nullptr) && (static_cast<cEditorCtrl*>(mSiblingEditor)->mHasFocusDim == true))
    {
        return mSiblingEditor->mHelpDisplay;
    }
    return mHelpDisplay;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  QFocusEvent* event [in] the focus event
///
/// @return nothing
///
/// @brief
/// Called when this editor loses keyboard focus. Updates the focus
/// dimming flag and triggers a repaint so the background dims.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::focusOutEvent(QFocusEvent* event)
{
    mHasFocusDim = false;
    mPreedit.clear();
    mHeldAccent.clear();
    update();
    QWidget::focusOutEvent(event);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  note  [in] document of the note (the pane editor deletes it)
/// @param  title [in] pane title
///
/// @return the note editor
///
/// @brief
/// Creates the note editor on note, in the main window's note pane if
/// there is one, with this editor's font, code page, measurement, control
/// display, input mode, help level, file name and colours, in continuous
/// mode and without auto-save.
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase* cEditorCtrl::ShowNotePane(cDocument* note, const std::string& title)
{
    cEditorCtrl* pane = nullptr;
    if (mWordTsar != nullptr)
    {
        pane = mWordTsar->OpenNotePane(note, title);
    }
    if (pane == nullptr)
    {
        pane = new cEditorCtrl(note, nullptr);
    }
    pane->mAutoSaveTimer->stop();
    pane->mRecoveryTimer->stop();
    pane->SetInputMode(mInputMode);
    pane->mInsertMode = mInsertMode;
    pane->mHelpLevel = mHelpLevel;
    pane->mHelpDisplay = mHelpDisplay;
    pane->mDispStatusBar = mDispStatusBar;
    pane->mFileName = mFileName;
    pane->mFileDir = mFileDir;
    pane->SetCodePage(GetCodePage());
    pane->SetMeasurement(GetMeasurement());
    pane->mSpellCheckLanguage = mSpellCheckLanguage;
    if (pane->GetLayout() != nullptr)
    {
        pane->GetLayout()->SetHyphenationLanguage(mSpellCheckLanguage);
    }
    pane->SetDisplayMode(DISPLAY_CONTINUOUS);
    pane->SetShowControls(GetShowControls());
    pane->SetBGroundColour(GetBGroundColour());
    pane->SetTextColour(GetTextColour());
    pane->SetHighlightColour(GetHighlightColour());
    pane->SetDotColour(GetDotColour());
    pane->SetBlockColour(GetBlockColour());
    pane->SetFont(GetFont());
    pane->CalculateCaretPosition();
    return pane;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  pane [in] the note editor
///
/// @brief
/// Destroys the note editor once the key that closed it has run, and gives
/// this editor the focus.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::HideNotePane(cEditorBase* pane)
{
    cEditorCtrl* editor = dynamic_cast<cEditorCtrl*>(pane);
    if (editor != nullptr && editor->parentWidget() == nullptr)
    {
        editor->hide();
        editor->deleteLater();
    }
    if (mWordTsar != nullptr)
    {
        mWordTsar->CloseNotePane();
    }
    setFocus();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Generates highlight rectangles for visible block selections.
/// Called during paintEvent() to update highlights for current viewport.
///
/// Collects all rectangles from segments with isBlock flag
/// and stores them in mBlockCoords vector.
///
/// These rectangles are viewport-relative (adjusted for mScrollOffset)
/// and ready for rendering by DrawHighlights().
///
/// IMPORTANT: This iterates through visible paragraphs only, checking
/// each segment for isBlock flag set during layout phase.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::GenerateHighlightRects(void)
{
    if (!mLayout || !mDocument)
    {
        return;
    }

    // Clear old rectangles
    ClearHighlights();

    COORD_T viewportTop = mScrollOffset;
    COORD_T viewportBottom = mScrollOffset + GetViewportHeight();

    // Only process visible paragraphs, not the entire document
    PARAGRAPH_T lastVisible = GetLastVisibleParagraph();
    PARAGRAPH_T startPara = (mVisibleStart > 0) ? mVisibleStart - 1 : 0;
    PARAGRAPH_T endPara = lastVisible + 1;
    PARAGRAPH_T totalParas = mLayout->GetNumberOfParagraphs();
    if (endPara > totalParas)
    {
        endPara = totalParas;
    }

    // Process visible paragraphs to find marked segments
    // BLACK BOX API: Use GetParagraphLayout() instead of direct mParagraphLayout access
    for (PARAGRAPH_T paraNum = startPara; paraNum < endPara; paraNum++)
    {
        const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(paraNum);
        if (!paragraph)
        {
            continue;
        }

        if (paragraph->lines.empty())
        {
            continue;
        }

        // Check if any line in paragraph is visible
        const sLineLayout& firstLine = paragraph->lines.front();
        const sLineLayout& lastLine = paragraph->lines.back();

        if (lastLine.screeny < viewportTop || firstLine.screeny > viewportBottom)
        {
            continue;
        }

        // Process each visible line
        size_t lineCount = paragraph->lines.size();
        for (size_t lineIndex = 0; lineIndex < lineCount; ++lineIndex)
        {
            const sLineLayout& line = paragraph->lines[lineIndex];

            // Check line visibility
            if (line.screeny < viewportTop || line.screeny > viewportBottom)
            {
                continue;
            }

            // Check if entire line is selected (all segments are marked)
            bool allSegmentsSelected = true;
            for (const auto& seg : line.segments)
            {
                if (!seg.isBlock)
                {
                    allSegmentsSelected = false;
                    break;
                }
            }

            // Check if current line has any selected segments
            bool hasSelectedSegments = false;
            for (const auto& seg : line.segments)
            {
                if (seg.isBlock)
                {
                    hasSelectedSegments = true;
                    break;
                }
            }

            // Check if next line has any selected segments (indicating wrap)
            bool nextLineHasSelection = false;
            if (lineIndex + 1 < lineCount)
            {
                const sLineLayout& nextLine = paragraph->lines[lineIndex + 1];
                for (const auto& seg : nextLine.segments)
                {
                    if (seg.isBlock)
                    {
                        nextLineHasSelection = true;
                        break;
                    }
                }
            }

            // Collect selected segment rectangles for this line
            std::vector<QRectF> lineBlockRects;
            COORD_T maxRight = 0;  // Track rightmost edge

            // Process each segment in visible line
            for (size_t blockSegIdx = 0; blockSegIdx < line.segments.size(); ++blockSegIdx)
            {
                const sSegmentLayout& segment = line.segments[blockSegIdx];

                // Skip unmarked segments
                if (!segment.isBlock)
                {
                    continue;
                }

                // Skip empty segments
                if (segment.position.empty() || segment.GetGraphemeCount() == 0)
                {
                    continue;
                }

                // Calculate segment bounding rectangle (display X: includes the
                // place markers drawn inside the block)
                COORD_T segmentX = line.pagex + segment.position[0] +
                                   line.DecorationOffset(blockSegIdx, 0) - segment.GetMarkerWidth(0);
                COORD_T segmentY = ScreenYToViewportY(&line);
                COORD_T segmentWidth = 0;
                COORD_T segmentHeight = segment.segmentheight;

                // Calculate width from first to last glyph position + last glyph width
                // Width = span from first to last position + width of last character
                // This ensures the rectangle covers the full width of all selected text
                if (segment.position.size() > 1)
                {
                    // Width spans from first to last position
                    segmentWidth = segment.position.back() - segment.position[0];

                    // Add width of last glyph
                    if (!segment.font.empty())
                    {
                        // Get graphemes to measure last one
                        std::vector<std::string> graphemes;
                        segment.GetGraphemes(mDocument, graphemes);

                        if (!graphemes.empty())
                        {
                            QFont font = FontUtils::FontFromDescriptor(segment.font);
                            font.setPointSizeF(font.pointSizeF() * FONTSCALE);
                            QFontMetricsF metrics(font);

                            QString lastGlyph = QString::fromStdString(graphemes.back());
                            // Font is already scaled by FONTSCALE, so metrics are in twips - don't scale again!
                            COORD_T lastGlyphWidth = metrics.horizontalAdvance(lastGlyph);

                            // a control code badge is the width of its tag
                            COORD_T lastTagWidth = segment.GetTagWidth(segment.position.size() - 1);
                            if (lastTagWidth > 0)
                            {
                                lastGlyphWidth = lastTagWidth;
                            }
                            segmentWidth += lastGlyphWidth;
                        }
                    }
                }
                else
                {
                    // Single glyph - measure it
                    if (!segment.font.empty())
                    {
                        std::vector<std::string> graphemes;
                        segment.GetGraphemes(mDocument, graphemes);

                        if (!graphemes.empty())
                        {
                            QFont font = FontUtils::FontFromDescriptor(segment.font);
                            font.setPointSizeF(font.pointSizeF() * FONTSCALE);
                            QFontMetricsF metrics(font);

                            QString glyph = QString::fromStdString(graphemes[0]);
                            // Font is already scaled by FONTSCALE, so metrics are in twips - don't scale again!
                            segmentWidth = metrics.horizontalAdvance(glyph);

                            // a control code badge is the width of its tag
                            COORD_T tagWidth = segment.GetTagWidth(0);
                            if (tagWidth > 0)
                            {
                                segmentWidth = tagWidth;
                            }
                        }
                    }
                }

                // Markers inside the segment widen the display span
                segmentWidth += segment.GetMarkerWidth(0);
                if (segment.position.size() > 1)
                {
                    size_t lastIndex = segment.position.size() - 1;
                    segmentWidth += line.DecorationOffset(blockSegIdx, lastIndex) - line.DecorationOffset(blockSegIdx, 0);
                }

                // Create rectangle
                QRectF rect(segmentX, segmentY, segmentWidth, segmentHeight);

                // Track rightmost edge
                COORD_T rightEdge = segmentX + segmentWidth;
                if (rightEdge > maxRight)
                {
                    maxRight = rightEdge;
                }

                // Store in temporary line list
                lineBlockRects.push_back(rect);
            }

            // Extend rectangles to right margin if:
            // 1. Entire line is selected (full-line selection), OR
            // 2. Line has selection AND next line has selection (wrapped selection)
            bool shouldExtendToMargin = (allSegmentsSelected || (hasSelectedSegments && nextLineHasSelection));

            if (shouldExtendToMargin && !lineBlockRects.empty())
            {
                // Get the right margin from the current box
                COORD_T mRightMargin = mLayout->GetBoxRight();

                for (QRectF& rect : lineBlockRects)
                {
                    COORD_T newWidth = mRightMargin - rect.left();
                    rect.setWidth(newWidth);
                }
            }

            // Add line rectangles to global list
            mBlockCoords.insert(mBlockCoords.end(), lineBlockRects.begin(), lineBlockRects.end());
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  rects [in] vector of rectangles to build contour from
///
/// @return QPainterPath with contour path
///
/// @brief
/// Builds a selection contour path with rounded corners only on outer edges.
///
/// Creates a flowing highlight shape where consecutive lines connect
/// with sharp internal corners, but the outermost edges have rounded corners.
///
/// Implementation: Merges rectangles into plain rect shapes, then applies
/// a rounded rect mask based on the overall bounding box to create smooth
/// outer edges while preserving sharp internal corners.
///
/////////////////////////////////////////////////////////////////////////////
QPainterPath cEditorCtrl::BuildSelectionContour(const std::vector<QRectF>& rects)
{
    QPainterPath path;

    if (rects.empty())
    {
        return path;
    }

    // Corner radius in twips - provides subtle rounding without expanding shape
    constexpr double RADIUS = 60.0;

    // Add each rectangle with rounded corners
    // This approach doesn't expand the shape like the stroking technique did
    for (const QRectF& rect : rects)
    {
        path.addRoundedRect(rect, RADIUS, RADIUS);
    }

    // Merge overlapping/adjacent rectangles into unified shape
    return path.simplified();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return QPainterPath containing the block selection polygon
///
/// @brief
/// Builds a simple 8-point (or fewer) polygon for block selection,
/// LibreOffice-style: full lines extend from left margin to right margin,
/// first/last partial lines show exact selection boundaries.
///
/// Polygon structure for multi-line selection:
///
///         startX          mRightMargin
///           1-------------2
///           |             |
///           8             3
/// mLeftMargin|             |
///   7-------+-------------4 endX
///   |                     |
///   6---------------------5
///
/////////////////////////////////////////////////////////////////////////////
QPainterPath cEditorCtrl::BuildBlockPolygon(void)
{
    QPainterPath path;

    // Query block range from document (the source of truth)
    POSITION_T blockStart = 0, blockEnd = 0;
    if (!mLayout || !mDocument || !mDocument->GetBlock(blockStart, blockEnd))
    {
        return path;
    }

    if (blockStart >= blockEnd)
    {
        return path;
    }

    // A column block: one rectangle per visible line, over the line's part
    // in the rectangle
    if (IsColumnBlock())
    {
        COORD_T viewportTop = mScrollOffset;
        COORD_T viewportBottom = mScrollOffset + GetViewportHeight();
        PARAGRAPH_T startPara = (mVisibleStart > 0) ? mVisibleStart - 1 : 0;
        PARAGRAPH_T endPara = std::min(GetLastVisibleParagraph() + 1, mLayout->GetNumberOfParagraphs());

        for (PARAGRAPH_T paraNum = startPara; paraNum < endPara; paraNum++)
        {
            const sParagraphLayout* paragraph = mLayout->GetParagraphLayout(paraNum);
            if (!paragraph)
            {
                continue;
            }
            for (const sLineLayout& line : paragraph->lines)
            {
                POSITION_T from = 0, to = 0;
                if (line.screeny < viewportTop || line.screeny > viewportBottom ||
                    !GetColumnLineRange(line, from, to))
                {
                    continue;
                }
                COORD_T startX = mLayout->FindCoordInLine(from, line.rawLineNumber);
                COORD_T endX = mLayout->FindCoordInLine(to, line.rawLineNumber);
                path.addRect(QRectF(startX, ScreenYToViewportY(&line), endX - startX, line.lineheight));
            }
        }
        return path;
    }

    // Get margins (left margin is the box left edge, right margin is box right)
    COORD_T mLeftMargin = mLayout->GetBoxLeft();
    COORD_T mRightMargin = mLayout->GetBoxRight();

    // Find the line containing the start of the selection
    LINE_T firstLineNum = mLayout->GetLineFromPosition(blockStart);
    const sLineLayout* firstLine = mLayout->GetLineByRawLineNumber(firstLineNum);
    if (!firstLine)
    {
        return path;
    }

    // Find the line containing the end of the selection (end-1 because half-open interval)
    LINE_T lastLineNum = mLayout->GetLineFromPosition(blockEnd - 1);
    const sLineLayout* lastLine = mLayout->GetLineByRawLineNumber(lastLineNum);
    if (!lastLine)
    {
        return path;
    }

    // Get the X coordinate where selection starts on the first line
    COORD_T startX = mLayout->FindCoordInLine(blockStart, firstLineNum);

    // Get the X coordinate where selection ends on the last line
    // FindCoordInLine returns the LEFT edge of the character, we need to add its width
    COORD_T endX = mLayout->FindCoordInLine(blockEnd - 1, lastLineNum);

    // Add width of the last character to get right edge of selection
    // Use layout's FindCoordInLine for position blockEnd to get the next character's position
    COORD_T endXNext = mLayout->FindCoordInLine(blockEnd, lastLineNum);
    if (endXNext > endX)
    {
        endX = endXNext;
    }
    else
    {
        // If blockEnd is past the line end, extend to right margin
        // Or estimate character width (use a reasonable default)
        endX += 200;  // Default character width in twips
    }

    // Calculate Y coordinates (viewport-relative, mode-aware)
    COORD_T firstLineTop = ScreenYToViewportY(firstLine);
    COORD_T firstLineBottom = firstLineTop + firstLine->lineheight;
    COORD_T lastLineTop = ScreenYToViewportY(lastLine);
    COORD_T lastLineBottom = lastLineTop + lastLine->lineheight;

    // Build the polygon based on whether it's single-line or multi-line
    if (firstLineNum == lastLineNum)
    {
        // Single line selection: simple 4-point rectangle
        path.moveTo(startX, firstLineTop);
        path.lineTo(endX, firstLineTop);
        path.lineTo(endX, firstLineBottom);
        path.lineTo(startX, firstLineBottom);
        path.closeSubpath();
    }
    else
    {
        // Multi-line selection: 8-point polygon (or 6 if starts/ends at margins)
        // Build clockwise from top-left of selection

        // Point 1: Start of selection, top of first line
        path.moveTo(startX, firstLineTop);

        // Point 2: Right margin, top of first line
        path.lineTo(mRightMargin, firstLineTop);

        // Point 3: Right margin, top of last line
        path.lineTo(mRightMargin, lastLineTop);

        // Point 4: End of selection, top of last line
        path.lineTo(endX, lastLineTop);

        // Point 5: End of selection, bottom of last line
        path.lineTo(endX, lastLineBottom);

        // Point 6: Left margin, bottom of last line
        path.lineTo(mLeftMargin, lastLineBottom);

        // Point 7: Left margin, bottom of first line
        path.lineTo(mLeftMargin, firstLineBottom);

        // Point 8: Start of selection, bottom of first line
        path.lineTo(startX, firstLineBottom);

        path.closeSubpath();
    }

    return path;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return QPainterPath - polygon covering the current search result
///
/// @brief
/// Builds a highlight polygon for the current search result at paint time.
/// Converts mStartSearchBlock / mEndSearchBlock document positions to screen
/// coordinates using the layout's public API, following the same pattern as
/// BuildBlockPolygon().
///
/////////////////////////////////////////////////////////////////////////////
QPainterPath cEditorCtrl::BuildSearchPolygon(void)
{
    QPainterPath path;

    // No search result
    if (!mSearchBlockSet || mStartSearchBlock >= mEndSearchBlock || !mLayout || !mDocument)
    {
        return path;
    }

    // Find the line containing the start of the search result
    LINE_T firstLineNum = mLayout->GetLineFromPosition(mStartSearchBlock);
    const sLineLayout* firstLine = mLayout->GetLineByRawLineNumber(firstLineNum);
    if (!firstLine)
    {
        return path;
    }

    // Find the line containing the end of the search result (half-open interval)
    LINE_T lastLineNum = mLayout->GetLineFromPosition(mEndSearchBlock - 1);
    const sLineLayout* lastLine = mLayout->GetLineByRawLineNumber(lastLineNum);
    if (!lastLine)
    {
        return path;
    }

    // Get the X coordinate where search result starts
    COORD_T startX = mLayout->FindCoordInLine(mStartSearchBlock, firstLineNum);

    // Get the X coordinate where search result ends
    // FindCoordInLine returns the LEFT edge, so get position of mEndSearchBlock
    // to find the right edge of the last character
    COORD_T endX = mLayout->FindCoordInLine(mEndSearchBlock - 1, lastLineNum);
    COORD_T endXNext = mLayout->FindCoordInLine(mEndSearchBlock, lastLineNum);
    if (endXNext > endX)
    {
        endX = endXNext;
    }
    else
    {
        // Past end of line, estimate character width
        endX += 200;
    }

    // Calculate Y coordinates (viewport-relative, mode-aware)
    COORD_T firstLineTop = ScreenYToViewportY(firstLine);
    COORD_T firstLineBottom = firstLineTop + firstLine->lineheight;
    COORD_T lastLineTop = ScreenYToViewportY(lastLine);
    COORD_T lastLineBottom = lastLineTop + lastLine->lineheight;

    // Build the polygon
    if (firstLineNum == lastLineNum)
    {
        // Single line: simple rectangle
        path.moveTo(startX, firstLineTop);
        path.lineTo(endX, firstLineTop);
        path.lineTo(endX, firstLineBottom);
        path.lineTo(startX, firstLineBottom);
        path.closeSubpath();
    }
    else
    {
        // Multi-line search result: 8-point polygon
        COORD_T mLeftMargin = mLayout->GetBoxLeft();
        COORD_T mRightMargin = mLayout->GetBoxRight();

        path.moveTo(startX, firstLineTop);
        path.lineTo(mRightMargin, firstLineTop);
        path.lineTo(mRightMargin, lastLineTop);
        path.lineTo(endX, lastLineTop);
        path.lineTo(endX, lastLineBottom);
        path.lineTo(mLeftMargin, lastLineBottom);
        path.lineTo(mLeftMargin, firstLineBottom);
        path.lineTo(startX, firstLineBottom);
        path.closeSubpath();
    }

    return path;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  painter [in/out] QPainter to draw with
///
/// @return nothing
///
/// @brief
/// Draws block selection and search highlights.
///
/// Block selection is drawn as a simple polygon (LibreOffice-style) that
/// extends from left margin to right margin for full lines.
///
/// Search highlights use the existing per-grapheme rectangle approach.
///
/// Painter is already scaled to TWIPS coordinates by caller.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DrawHighlights(QPainter& painter)
{
    painter.setRenderHint(QPainter::Antialiasing, true);

    // Draw block selection (queries document directly for block range)
    {
        QPainterPath blockPath = BuildBlockPolygon();
        if (!blockPath.isEmpty())
        {
            painter.setPen(Qt::NoPen);
            painter.setBrush(mBlockColour);
            painter.drawPath(blockPath);
        }
    }

    // Draw search highlight on top of block selection (computed at paint time)
    if (mSearchBlockSet)
    {
        QPainterPath searchPath = BuildSearchPolygon();

        painter.setPen(Qt::NoPen);
        painter.setBrush(mSearchColour);
        painter.drawPath(searchPath);
    }

    painter.setRenderHint(QPainter::Antialiasing, false);
}


/////////////////////////////////////////////////////////////////////////////
// WORDSTAR INPUT INTEGRATION
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @param  command [in] command string to display
///
/// @return nothing
///
/// @brief
/// Shows "Not Implemented" message for commands that exist in WordStar
/// but are not yet implemented in WordTsar.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::NotImplemented(const std::string& command)
{
    if (MacroAcknowledges() == true)
    {
        return;
    }

    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return;
    }

    QString message = string_sprintf("Command %s not implemented (yet)", command.c_str()).c_str();
    QMessageBox msgBox(QMessageBox::Information, "Information", message, QMessageBox::Ok, this);
    msgBox.exec();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  command [in] invalid command string
///
/// @return nothing
///
/// @brief
/// Shows "Invalid Command" message for unrecognized WordStar commands.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::InvalidCommand(const std::string& command)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return;
    }

    QString message = string_sprintf("Invalid Command %s ", command.c_str()).c_str();
    QMessageBox msgBox(QMessageBox::Information, "Information", message, QMessageBox::Ok, this);
    msgBox.exec();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] dialog title
/// @param  message [in] error message to display
///
/// @return nothing
///
/// @brief
/// Shows an error dialog to the user.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::ShowError(const std::string& title, const std::string& message)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return;
    }

    QMessageBox msgBox(QMessageBox::Critical, QString::fromStdString(title), QString::fromStdString(message), QMessageBox::Ok, this);
    msgBox.exec();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] dialog title
/// @param  message [in] informational message to display
///
/// @return nothing
///
/// @brief
/// Shows an informational message dialog to the user.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::ShowMessage(const std::string& title, const std::string& message)
{
    if (MacroAcknowledges() == true)
    {
        return;
    }

    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return;
    }

    QMessageBox msgBox(QMessageBox::Information, QString::fromStdString(title), QString::fromStdString(message), QMessageBox::Ok, this);
    msgBox.exec();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] dialog title
/// @param  question [in] question text to display
///
/// @return true if user clicked Yes, false if No
///
/// @brief
/// Shows a Yes/No question dialog and returns the user's choice.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::AskYesNo(const std::string& title, const std::string& question)
{
    bool yes = false;
    if (MacroAnswersQuestion(yes) == true)
    {
        return yes;
    }

    return QMessageBox::question(this, QString::fromStdString(title), QString::fromStdString(question),
                                 QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file about to be saved
/// @param  losses   [in] what its format leaves out
///
/// @return true to save; true without a dialog under QT_TESTING=1
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::AskSaveLosses(const std::string& filename, const std::vector<std::string>& losses)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return true;
    }
    return cEditorBase::AskSaveLosses(filename, losses);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  name [in] name of the modified document
///
/// @return the answer: Save, Don't Save or Cancel; Cancel under QT_TESTING=1
///
/// @brief
/// "Save changes to NAME first?" with Save the default button; Esc is Cancel.
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase::eSaveChoice cEditorCtrl::AskSaveChanges(const std::string& name)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return eSaveChoice::Cancel;
    }

    QMessageBox box(QMessageBox::Question, "Save File",
                    QString("Save changes to %1 first?").arg(QString::fromStdString(name)),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    box.setDefaultButton(QMessageBox::Save);
    box.setEscapeButton(QMessageBox::Cancel);
    int result = box.exec();
    if (result == QMessageBox::Save)
    {
        return eSaveChoice::Save;
    }
    if (result == QMessageBox::Discard)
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
/// @return the entered text, empty if cancelled or under QT_TESTING=1
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorCtrl::PromptText(const std::string& title, const std::string& label)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return std::string();
    }

    bool ok = false;
    QString text = QInputDialog::getText(this, QString::fromStdString(title), QString::fromStdString(label),
                                         QLineEdit::Normal, QString(), &ok);
    if (ok == false)
    {
        return std::string();
    }
    return text.trimmed().toStdString();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] dialog title
/// @param  items [in] choices
///
/// @return the chosen item, empty if cancelled or under QT_TESTING=1
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorCtrl::ChooseFromList(const std::string& title, const std::vector<std::string>& items)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return std::string();
    }

    QStringList list;
    for (const std::string& item : items)
    {
        list << QString::fromStdString(item);
    }

    bool ok = false;
    QString choice = QInputDialog::getItem(this, QString::fromStdString(title), QString(), list, 0, false, &ok);
    if (ok == false)
    {
        return std::string();
    }
    return choice.toStdString();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Quits the application.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::Quit(void)
{
    QCoreApplication::quit();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  enabled [in] true to enable, false to disable
///
/// @return nothing
///
/// @brief
/// Enables or disables the editor widget for input.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetEnabled(bool enabled)
{
    setEnabled(enabled);
}



/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] new window title
///
/// @return nothing
///
/// @brief
/// Sets the window title (typically shows current filename).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetTitle(const std::string& title)
{
    // *** REFACTORED FROM OLD SYSTEM - editorctrl.cpp::SetTitle() (lines 813-818) ***
    // API CHANGE: mWordTsar->setWindowTitle() becomes window()->setWindowTitle()
    //   Old system had pointer to main window (mWordTsar)
    //   New system uses Qt's window() to get top-level window

    // Format title with version information
    std::string formattedTitle = string_sprintf("%s - WordTsar %ld.%ld build %ld",
                                                 title.c_str(), MAJOR, MINOR, BUILD);

    // Set window title on top-level window
    QWidget* topWindow = window();
    if (topWindow)
    {
        topWindow->setWindowTitle(QString::fromStdString(formattedTitle));
    }
}


/////////////////////////////////////////////////////////////////////////////
// BLOCK OPERATIONS
/////////////////////////////////////////////////////////////////////////////

void cEditorCtrl::SetPreviousBlock(void)
{
    // Call base class method
    cEditorBase::SetPreviousBlock();

    // Update visual state
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}

void cEditorCtrl::CopyBlock(void)
{
    // Call base class method
    // Visual update driven by listener (Paste calls NotifyChanged calls OnDocumentChanged)
    cEditorBase::CopyBlock();
}

void cEditorCtrl::MoveBlock(void)
{
    // Call base class method
    // Batch wraps Paste + Cut (2 notifications) into one visual update
    BeginBatchUpdate() ;
    cEditorBase::MoveBlock();
    EndBatchUpdate() ;
}

void cEditorCtrl::DeleteBlock(void)
{
    // Call base class method
    // Visual update driven by listener (Cut calls NotifyChanged calls OnDocumentChanged)
    cEditorBase::DeleteBlock();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Count words in block (if set) or entire document (if no block).
/// Displays result in a message box.
/// [REFACTORED from editorctrl.cpp::WordCountBlock()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::WordCountBlock(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::WordCountBlock() ***

    if (!mDocument)
    {
        return;
    }

    long words = 0;

    if (mDocument->mBlockSet == true)
    {
        words = mDocument->GetWordCount(mDocument->mStartBlock, mDocument->mEndBlock);
    }
    else
    {
        words = mDocument->GetWordCount();  // Count entire document
    }

    // Skip dialog if running in test mode (QT_TESTING environment variable set)
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        // Running in test mode - skip dialog
        return;
    }

    QString tmp = QString::asprintf("       \n\n       Word Count: %ld       \n\n\n", words);
    QMessageBox msgBox(QMessageBox::Information, "Word Count", tmp, QMessageBox::Ok, this);
    msgBox.exec();
}


/////////////////////////////////////////////////////////////////////////////
// CLIPBOARD OPERATIONS
/////////////////////////////////////////////////////////////////////////////

namespace
{

const char* const COPY_ID_TYPE = "application/x-wordtsar-copy-id" ;      ///< marks a copy made by this program
const char* const RTF_TYPE = "text/rtf" ;

std::vector<sUndoCharInfo> gClipboardBlock ;        ///< the block last copied, with its codes and data
std::string gClipboardLibrary ;                     ///< the style library of the document it was copied from
std::string gClipboardCopyID ;                      ///< the copy ID put on the clipboard with it


/////////////////////////////////////////////////////////////////////////////
///
/// @return a copy ID, different for every copy and every running program
///
/////////////////////////////////////////////////////////////////////////////
std::string NewClipboardCopyID(void)
{
    static std::random_device device ;
    static std::mt19937_64 generator(device()) ;
    static unsigned long long count = 0 ;
    count++ ;
    return "WordTsar " + std::to_string(generator()) + " " + std::to_string(count) ;
}


#ifdef Q_OS_MACOS
/////////////////////////////////////////////////////////////////////////////
///
/// @class cRTFUtiConverter
///
/// @brief
/// Puts text/rtf on the macOS pasteboard as public.rtf and reads public.rtf
/// as text/rtf, bytes unchanged.
///
/////////////////////////////////////////////////////////////////////////////
class cRTFUtiConverter : public QUtiMimeConverter
{
public:
    QString mimeForUti(const QString& uti) const override
    {
        return (uti == QStringLiteral("public.rtf")) ? QString::fromLatin1(RTF_TYPE) : QString() ;
    }

    QString utiForMime(const QString& mime) const override
    {
        return (mime == QString::fromLatin1(RTF_TYPE)) ? QStringLiteral("public.rtf") : QString() ;
    }

    QVariant convertToMime(const QString& mime, const QList<QByteArray>& data, const QString& uti) const override
    {
        if (canConvert(mime, uti) == false || data.isEmpty() == true)
        {
            return QVariant() ;
        }
        return data.first() ;
    }

    QList<QByteArray> convertFromMime(const QString& mime, const QVariant& data, const QString& uti) const override
    {
        if (canConvert(mime, uti) == false)
        {
            return QList<QByteArray>() ;
        }
        return QList<QByteArray>{ data.toByteArray() } ;
    }
} ;
#endif


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// On macOS, registers the public.rtf converter once, for the life of the
/// program.
///
/////////////////////////////////////////////////////////////////////////////
void RegisterRTFClipboardType(void)
{
#ifdef Q_OS_MACOS
    static cRTFUtiConverter* converter = new cRTFUtiConverter() ;
    (void)converter ;
#endif
}

} // namespace


/////////////////////////////////////////////////////////////////////////////
///
/// @return the marked block as clipboard data: plain text, RTF and a copy
///         ID for a paste in this program; a column block gives plain text
///         only. nullptr when no block is marked. The caller owns it.
///
/////////////////////////////////////////////////////////////////////////////
QMimeData* cEditorCtrl::ClipboardMimeData(void)
{
    POSITION_T start = 0 ;
    POSITION_T end = 0 ;
    if (!mDocument || !mDocument->GetBlock(start, end))
    {
        return nullptr ;
    }

    RegisterRTFClipboardType() ;

    QMimeData* mime = new QMimeData() ;
    mime->setText(QString::fromUtf8(GetClipboardText().c_str())) ;

    if (IsColumnBlock() == false && end > start)
    {
        gClipboardBlock = mDocument->CaptureCharacters(start, end - start, true) ;
        gClipboardLibrary = mDocument->GetStyleLibrary() ;
        gClipboardCopyID = NewClipboardCopyID() ;
        mime->setData(COPY_ID_TYPE, QByteArray::fromStdString(gClipboardCopyID)) ;

        cRTFFile rtf(this) ;
        std::string block = rtf.BlockRTF(start, end) ;
        if (block.empty() == false)
        {
            mime->setData(RTF_TYPE, QByteArray::fromStdString(block)) ;
        }
    }

    return mime ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Copies the marked block to the system clipboard (ClipboardMimeData()).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::ClipboardCopy(void)
{
    if (RefuseHiddenBlock() == true)
    {
        return;
    }
    cHiddenBlockShown shown(mDocument);

    QMimeData* mime = ClipboardMimeData() ;
    if (mime != nullptr)
    {
        QClipboard* clipboard = QApplication::clipboard();
        clipboard->setMimeData(mime, QClipboard::Clipboard);

        // Show feedback on status bar
        if (mWordTsar)
        {
            mWordTsar->SetStatus("Copied to clipboard", false, 0);
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Pastes the system clipboard at the caret (PasteMimeData()).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::ClipboardPaste(void)
{
    RegisterRTFClipboardType() ;

    const QClipboard* clipboard = QApplication::clipboard();
    PasteMimeData(clipboard->mimeData());
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  mimeData [in] clipboard data
///
/// @brief
/// Pastes at the caret: a copy made by this program with every code and its
/// data, else RTF, else plain text.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::PasteMimeData(const QMimeData* mimeData)
{
    if (!mDocument || !mimeData)
    {
        return;
    }

    // a copy made by this program goes back with every code and its data
    bool ownCopy = mimeData->hasFormat(COPY_ID_TYPE) && gClipboardBlock.empty() == false &&
                   mimeData->data(COPY_ID_TYPE).toStdString() == gClipboardCopyID ;

    // RTF formatted content keeps its formatting
    if (ownCopy || mimeData->hasFormat(RTF_TYPE))
    {
        // Suppress per-insert notifications (RTF parser makes many Insert calls).
        // Use SetSuppressNotify (not SetLoading) to preserve undo recording.
        mDocument->SetSuppressNotify(true);
        CloseTypingGroup();
        mDocument->BeginUndoGroup();

        if (ownCopy)
        {
            // paragraph styles refer to the style library of their document
            std::vector<sUndoCharInfo> block = gClipboardBlock;
            if (mDocument->GetStyleLibrary() != gClipboardLibrary)
            {
                for (sUndoCharInfo& info : block)
                {
                    info.styleTags.clear();
                }
            }
            mDocument->ReinsertCharacters(mDocument->GetPosition(), block);
        }
        else
        {
            QByteArray rtfData = mimeData->data(RTF_TYPE);
            std::string rtfString(rtfData.constData(), rtfData.size());
            cRTFFile rtf(this);
            rtf.LoadRTFString(rtfString);
        }

        mDocument->EndUndoGroup();
        mDocument->SetSuppressNotify(false);

        // Single full relayout after all inserts
        LayoutDocument(true);
        CalculateCaretPosition();
        ScrollIntoView();
        Repaint();

        // Notify sibling -- notifications suppressed during the paste
        if (mSiblingEditor != nullptr)
        {
            mSiblingEditor->LayoutDocument(true) ;
            mSiblingEditor->PerformPostCommandUpdate() ;
        }

        // Show feedback on status bar
        if (mWordTsar)
        {
            mWordTsar->SetStatus("Pasted", false, 0);
        }
        return;
    }

    // Fall back to plain text paste
    if (mimeData->hasText())
    {
        std::string utf8 = mimeData->text().toUtf8().toStdString();

        // Insert at current position
        // Visual update driven by listener (InsertText calls NotifyChanged calls OnDocumentChanged)
        InsertPastedText(utf8);

        // Show feedback on status bar
        if (mWordTsar)
        {
            mWordTsar->SetStatus("Pasted", false, 0);
        }
    }
    else
    {
        const char* qtTesting = std::getenv("QT_TESTING");
        if (qtTesting == nullptr || std::strcmp(qtTesting, "1") != 0)
        {
            ShowError("Error", "Unknown data format - cannot paste.");
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
// SEARCH/REPLACE
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @param  request [in,out] current values on entry, the answer on return
///
/// @return false if cancelled
///
/// @brief
/// Find dialog. Under QT_TESTING=1 no dialog is shown and the current
/// values are returned unchanged.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::PromptFind(sFindRequest& request)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return true;
    }

    QDialog dialog(this);
    Ui::Find find;
    find.setupUi(&dialog);
    find.mFind->setFocus();
    find.mNextOccurance->setChecked(true);

    // Pre-populate with previous search text if available
    if (!request.text.empty())
    {
        find.mFind->setText(QString::fromStdString(request.text));
        find.mFind->selectAll();
    }

    if (dialog.exec() == 0)
    {
        return false;
    }

    request.text = find.mFind->text().toStdString();
    request.scope = find.mGlobal->isChecked() ? 1 : 0;
    request.ignoreCase = find.mIgnoreCase->isChecked();
    request.backward = find.mBackward->isChecked();
    request.wildcard = find.mUseWildCard->isChecked();
    request.wholeWord = find.mWholeWord->isChecked();
    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Repeats the last search operation using saved search parameters.
/// Searches for mSearchText from NextSearchStart(), using saved
/// wildcard/case/wholeword flags.
///
/// Updates mStartSearchBlock, mEndSearchBlock, and mSearchBlockSet when found.
/// Scrolls found text into view. Search highlighting is computed at paint time
/// by BuildSearchPolygon() using these stored positions.
///
/// *** COPIED FROM OLD SYSTEM - editorctrl.cpp::FindAgain() ***
/// API CHANGE: mDocument member becomes mDocument pointer
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::FindAgain(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::FindAgain() (lines 3093-3134) ***
    // API CHANGE: mDocument.FindNext() becomes mDocument->FindNext()
    // API CHANGE: mDocument.GetPosition() becomes mDocument->GetPosition()
    // API CHANGE: mDocument.GetTextSize() becomes mDocument->GetTextSize()

    if (!mDocument)
    {
        return;
    }

    CloseTypingGroup();
    POSITION_T fpos = NOT_SET;

    if (mSearchBackwards == false)
    {
        // Search forward from NextSearchStart()
        fpos = mDocument->FindNext(mSearchText, NextSearchStart(), mWildCard, mCaseCmp, mWholeWord);

        if (fpos == mDocument->GetTextSize())
        {
            // Not found - reached end of document
            const char* qtTesting = std::getenv("QT_TESTING");
            if ((MacroAcknowledges() == false) && (qtTesting == nullptr || std::strcmp(qtTesting, "1") != 0))
            {
                QString temp = string_sprintf("Search word: %s  not found.", mSearchText.c_str()).c_str();
                QMessageBox msgBox(QMessageBox::Information, "Not found", temp, QMessageBox::Ok, this);
                msgBox.exec();
            }
        }
        else
        {
            // Found - update position and highlight
            // Skip over hidden content (dot commands/comments in SHOW_NONE mode)
            fpos = SkipOverHiddenContent(fpos, +1);
            mDocument->SetPosition(fpos);
            mStartSearchBlock = fpos;

            // Count graphemes in the search text via cDocument (black box).
            std::vector<POSITION_T> matchOffsets;
            POSITION_T searchGraphemes = static_cast<POSITION_T>(mDocument->GraphemeCount(mSearchText, matchOffsets));
            mEndSearchBlock = fpos + searchGraphemes;
            mSearchBlockSet = true;

            // Update visual state
            CalculateCaretPosition();
            ScrollIntoView();
            Repaint();
        }
    }
    else
    {
        // Search backward from NextSearchStart()
        fpos = mDocument->FindPrev(mSearchText, NextSearchStart(), mWildCard, mCaseCmp, mWholeWord);

        if (fpos == NOT_SET)
        {
            // Not found - reached start of document
            const char* qtTesting = std::getenv("QT_TESTING");
            if ((MacroAcknowledges() == false) && (qtTesting == nullptr || std::strcmp(qtTesting, "1") != 0))
            {
                QString temp = string_sprintf("Search word: %s  not found.", mSearchText.c_str()).c_str();
                QMessageBox msgBox(QMessageBox::Information, "Not found", temp, QMessageBox::Ok, this);
                msgBox.exec();
            }
        }
        else
        {
            // Found - update position and highlight
            // Skip over hidden content (dot commands/comments in SHOW_NONE mode)
            fpos = SkipOverHiddenContent(fpos, -1);
            mDocument->SetPosition(fpos);
            mStartSearchBlock = fpos;

            // Count graphemes in the search text via cDocument (black box).
            std::vector<POSITION_T> matchOffsets;
            POSITION_T searchGraphemes = static_cast<POSITION_T>(mDocument->GraphemeCount(mSearchText, matchOffsets));
            mEndSearchBlock = fpos + searchGraphemes;
            mSearchBlockSet = true;

            // Update visual state
            CalculateCaretPosition();
            ScrollIntoView();
            Repaint();
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  noquery [in] if true, skip confirmation dialog (unused in P1)
///
/// @return true if reached end of document (no more matches), false otherwise
///
/// @brief
/// Performs a single find-and-replace operation from current position.
/// Searches for mSearchText, optionally asks for confirmation (if mReplaceAsk),
/// then deletes the found text and inserts mReplaceText.
///
/// Returns true when search reaches end/start of document (no more matches).
///
/// *** COPIED FROM OLD SYSTEM - editorctrl.cpp::ReplaceAgain() ***
/// API CHANGE: mDocument member becomes mDocument pointer
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::ReplaceAgain(bool noquery)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::ReplaceAgain() (lines 2957-3055) ***
    // API CHANGE: mDocument.FindNext() becomes mDocument->FindNext()
    // API CHANGE: mDocument.FindPrev() becomes mDocument->FindPrev()
    // API CHANGE: mDocument.GetPosition() becomes mDocument->GetPosition()
    // API CHANGE: mDocument.SetPosition() becomes mDocument->SetPosition()
    // API CHANGE: mDocument.GetTextSize() becomes mDocument->GetTextSize()
    // API CHANGE: mDocument.Insert() becomes mDocument->Insert()
    // API CHANGE: Delete() is inherited from cEditorBase

    if (!mDocument)
    {
        return true;
    }

    bool retval = false;
    POSITION_T fpos = NOT_SET;

    if (mSearchBackwards == false)
    {
        // Forward search
        if (mWholeFile)
        {
            mDocument->SetPosition(0);
        }

        fpos = mDocument->FindNext(mSearchText, NextSearchStart(), mWildCard, mCaseCmp, mWholeWord);

        if (fpos == mDocument->GetTextSize())
        {
            // At end of document - no more matches
            const char* qtTesting = std::getenv("QT_TESTING");
            if ((mReplaceAsk == true) && (MacroAcknowledges() == false) &&
                (qtTesting == nullptr || std::strcmp(qtTesting, "1") != 0))
            {
                QString temp = "At end of document.";
                QMessageBox msgBox(QMessageBox::Information, "Not Found", temp, QMessageBox::Ok, this);
                msgBox.exec();
            }
            retval = true;
        }
        else
        {
            // Found match - position at start of match
            mDocument->SetPosition(fpos);

            // Grapheme count of the matched text via cDocument (black box).
            // mSearchText.length() is a BYTE count, but Delete() needs a GRAPHEME
            // count; matching is length-preserving so the match spans the same
            // number of graphemes as the (normalization-invariant) search text.
            std::vector<POSITION_T> matchOffsets;
            POSITION_T graphemeCount = static_cast<POSITION_T>(mDocument->GraphemeCount(mSearchText, matchOffsets));
            mReplaceSize = graphemeCount;

            // Highlight found text so user can see what will be replaced
            mStartSearchBlock = fpos;
            mEndSearchBlock = fpos + graphemeCount;
            mSearchBlockSet = true;

            // In interactive mode, layout and repaint so user can see the
            // highlighted match before the "Replace?" dialog.  In batch mode
            // (noquery == true) skip all visual work -- one repaint happens
            // after the entire batch loop finishes.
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
                repaint();
            }

            // Ask for confirmation if enabled (only in interactive mode)
            bool rep = true;
            if (mReplaceAsk == true && !noquery)
            {
                const char* qtTesting = std::getenv("QT_TESTING");
                if (qtTesting == nullptr || std::strcmp(qtTesting, "1") != 0)
                {
                    QMessageBox msgBox(QMessageBox::Question, "Replace", "Replace?",
                                       QMessageBox::Yes | QMessageBox::No, this);
                    msgBox.setDefaultButton(QMessageBox::Yes);
                    int answer = msgBox.exec();
                    if (answer == QMessageBox::No)
                    {
                        rep = false;
                    }
                }
            }

            if (rep == true)
            {
                // Perform replacement:
                // 1. Delete the found text (mReplaceSize graphemes)
                // 2. Insert the replacement text
                // Batch wraps Delete + Insert (2 notifications) into one visual update
                BeginBatchUpdate() ;
                const std::string replacement = ReplacementText(mReplaceSize);
                Delete(mDocument->GetPosition(), mReplaceSize);
                mDocument->Insert(replacement);
                EndBatchUpdate() ;
            }
        }
    }
    else
    {
        // Backward search
        if (mWholeFile)
        {
            mDocument->SetPosition(mDocument->GetTextSize() - 2);
        }

        fpos = FindPrevToReplace();

        if (fpos == NOT_SET)
        {
            // At start of document - no more matches
            const char* qtTesting = std::getenv("QT_TESTING");
            if ((mReplaceAsk == true) && (MacroAcknowledges() == false) &&
                (qtTesting == nullptr || std::strcmp(qtTesting, "1") != 0))
            {
                QString temp = "At start of document.";
                QMessageBox msgBox(QMessageBox::Information, "Not Found", temp, QMessageBox::Ok, this);
                msgBox.exec();
            }
            retval = true;
        }
        else
        {
            // Found match - position at start of match
            mDocument->SetPosition(fpos);

            // Grapheme count of the matched text via cDocument (black box) -- same
            // as the forward path.
            std::vector<POSITION_T> matchOffsets;
            POSITION_T graphemeCount = static_cast<POSITION_T>(mDocument->GraphemeCount(mSearchText, matchOffsets));
            mReplaceSize = graphemeCount;

            // Highlight found text so user can see what will be replaced
            mStartSearchBlock = fpos;
            mEndSearchBlock = fpos + graphemeCount;
            mSearchBlockSet = true;

            // In interactive mode, layout and repaint so user can see the
            // highlighted match.  In batch mode skip all visual work.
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
                repaint();
            }

            // Ask for confirmation if enabled (only in interactive mode)
            bool rep = true;
            if (mReplaceAsk == true && !noquery)
            {
                const char* qtTesting = std::getenv("QT_TESTING");
                if (qtTesting == nullptr || std::strcmp(qtTesting, "1") != 0)
                {
                    QMessageBox msgBox(QMessageBox::Question, "Replace", "Replace?",
                                       QMessageBox::Yes | QMessageBox::No, this);
                    msgBox.setDefaultButton(QMessageBox::Yes);
                    int answer = msgBox.exec();
                    if (answer == QMessageBox::No)
                    {
                        rep = false;
                    }
                }
            }

            if (rep == true)
            {
                // Perform replacement
                // Batch wraps Delete + Insert (2 notifications) into one visual update
                BeginBatchUpdate() ;
                const std::string replacement = ReplacementText(mReplaceSize);
                Delete(mDocument->GetPosition(), mReplaceSize);
                mDocument->Insert(replacement);
                mDocument->SetPosition(fpos);
                EndBatchUpdate() ;
            }
        }
    }

    return retval;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  request [in,out] current values on entry, the answer on return
///
/// @return false if cancelled
///
/// @brief
/// Find and Replace dialog. Under QT_TESTING=1 no dialog is shown and the
/// current values are returned unchanged.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::PromptReplace(sFindRequest& request)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return true;
    }

    QDialog dialog(this);
    Ui::FindReplace findandreplace;
    findandreplace.setupUi(&dialog);
    findandreplace.mFind->setFocus();
    findandreplace.mNextOccurance->setChecked(true);
    findandreplace.mMaintCase->setChecked(request.maintainCase);

    // Pre-populate with previous search/replace text if available
    if (!request.text.empty())
    {
        findandreplace.mFind->setText(QString::fromStdString(request.text));
    }
    if (!request.replace.empty())
    {
        findandreplace.mReplace->setText(QString::fromStdString(request.replace));
    }

    if (dialog.exec() == 0)
    {
        return false;
    }

    request.text = findandreplace.mFind->text().toStdString();
    request.replace = findandreplace.mReplace->text().toStdString();
    request.ignoreCase = findandreplace.mIgnoreCase->isChecked();
    request.backward = findandreplace.mBackward->isChecked();
    request.wildcard = findandreplace.mUseWildCard->isChecked();
    request.wholeWord = findandreplace.mWholeWords->isChecked();
    request.dontAsk = findandreplace.mDontAsk->isChecked();
    request.maintainCase = findandreplace.mMaintCase->isChecked();
    request.scope = 0;
    if (findandreplace.mGlobal->isChecked())
    {
        request.scope = 1;
    }
    else if (findandreplace.mRestofFile->isChecked())
    {
        request.scope = 2;
    }
    return true;
}


/////////////////////////////////////////////////////////////////////////////
// ADVANCED NAVIGATION
/////////////////////////////////////////////////////////////////////////////

void cEditorCtrl::WordLeft(void)
{
    // Wrapper for base class method
    MoveCaretWordLeft();
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}

void cEditorCtrl::WordRight(void)
{
    // Wrapper for base class method
    MoveCaretWordRight();
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}

void cEditorCtrl::PageUp(void)
{
    // Wrapper for base class method
    MoveCaretPage(-1);
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}

void cEditorCtrl::PageDown(void)
{
    // Wrapper for base class method
    MoveCaretPage(1);
    CalculateCaretPosition();
    ScrollIntoView();
    Repaint();
}


/////////////////////////////////////////////////////////////////////////////
// DELETE OPERATIONS
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Delete from caret to next occurrence of user-specified character.
/// Prompts user for character via dialog.
/// [REFACTORED from editorctrl.cpp::DeleteToChar()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::DeleteToChar(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::DeleteToChar() ***

    QDialog dialog(this);

    Ui::DelToChar gotochar;
    gotochar.setupUi(&dialog);

    gotochar.character->setFocus();

    dialog.setWindowTitle("Delete to Character");
    int ecode = dialog.exec();

    if (ecode != 0)
    {
        POSITION_T spos = mDocument->GetPosition();

        if (gotochar.character->text().length() != 0)
        {
            // Set search parameters for forward character search
            mWholeFile = false;
            mCaseCmp = false;
            mSearchBackwards = false;
            mWildCard = false;
            mWholeWord = false;

            mSearchText = gotochar.character->text().toStdString();
            FindAgain();
        }

        POSITION_T epos = mDocument->GetPosition();

        // Delete from start to found position
        if (spos != epos)
        {
            Delete(spos, epos - spos);
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
// GOTO OPERATIONS
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Jump to next occurrence of user-specified character (forward search).
/// Prompts user for character via dialog.
/// [REFACTORED from editorctrl.cpp::GotoCharacter()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::GotoCharacter(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::GotoCharacter() ***

    QDialog dialog(this);

    Ui::GotoChar gotochar;
    gotochar.setupUi(&dialog);

    gotochar.character->setFocus();

    dialog.setWindowTitle("Goto to Character");
    int ecode = dialog.exec();

    if (ecode != 0)
    {
        if (gotochar.character->text().length() != 0)
        {
            // Set search parameters for forward character search
            mWholeFile = false;
            mCaseCmp = false;
            mSearchBackwards = false;
            mWildCard = false;
            mWholeWord = false;

            mSearchText = gotochar.character->text().toStdString();

            // Save current position to detect if FindAgain succeeded
            POSITION_T oldPos = mDocument->GetPosition();
            FindAgain();

            // If position didn't change, character was not found - move to end
            // Skip hidden content at document end
            if (mDocument->GetPosition() == oldPos)
            {
                POSITION_T safePos = SkipOverHiddenContent(mDocument->GetTextSize(), -1);
                mDocument->SetPosition(safePos);
            }
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Jump to previous occurrence of user-specified character (backward search).
/// Prompts user for character via dialog.
/// [REFACTORED from editorctrl.cpp::GotoCharacterBackward()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::GotoCharacterBackward(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::GotoCharacterBackward() ***

    QDialog dialog(this);

    Ui::GotoChar gotochar;
    gotochar.setupUi(&dialog);

    gotochar.character->setFocus();

    dialog.setWindowTitle("Go to to Character");
    int ecode = dialog.exec();

    if (ecode != 0)
    {
        if (gotochar.character->text().length() != 0)
        {
            // Set search parameters for backward character search
            mWholeFile = false;
            mCaseCmp = false;
            mSearchBackwards = true;  // API NOTE: This is the only difference from GotoCharacter()
            mWildCard = false;
            mWholeWord = false;

            mSearchText = gotochar.character->text().toStdString();

            // Save current position to detect if FindAgain succeeded
            POSITION_T oldPos = mDocument->GetPosition();
            FindAgain();

            // If position didn't change, character was not found - move to start
            // Skip hidden content at document start
            if (mDocument->GetPosition() == oldPos)
            {
                POSITION_T safePos = SkipOverHiddenContent(0, +1);
                mDocument->SetPosition(safePos);
            }
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Jump to first line of specified page number.
/// Prompts user for page number via dialog.
/// [REFACTORED from editorctrl.cpp::GotoPage()]
///
/// @note API CHANGE: Old code directly accessed mParagraphLayout.
///       New code uses black box layout APIs (GetNumberOfParagraphs,
///       GetFirstLineOfParagraph, GetNumberofLinesinParagraph, etc.)
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::GotoPage(void)
{
    // *** REFACTORED FROM OLD SYSTEM - editorctrl.cpp::GotoPage() ***

    QDialog dialog(this);

    Ui::GotoPage gotopage;
    gotopage.setupUi(&dialog);

    gotopage.pagenumber->setFocus();

    dialog.setWindowTitle("Go to Page Number");
    int ecode = dialog.exec();

    if (ecode != 0)
    {
        PAGE_T page = gotopage.pagenumber->text().toLong();
        if (page > 0 && page <= mLayout->GetNumberOfPages())
        {
            // Find the first paragraph that has lines on the target page
            PARAGRAPH_T para = mLayout->GetFirstParagraphOnPage(page) ;
            if (para < mLayout->GetNumberOfParagraphs())
            {
                const sParagraphLayout* paraLayout = mLayout->GetParagraphLayout(para) ;
                if (paraLayout)
                {
                    // Find the first LINE on the target page (paragraph may start on previous page)
                    for (const auto& line : paraLayout->lines)
                    {
                        if (line.pagenumber == page)
                        {
                            CloseTypingGroup() ;
                            mDocument->SetPosition(line.documentPosition) ;
                            ScrollIntoView() ;
                            CalculateCaretPosition() ;
                            Repaint() ;
                            break ;
                        }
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
/// Prompt for and apply a new WordStar 7 help level (F1 F1). Per the real
/// manual's "Change Help Level" reference:
///   4 - Pull-down menu bar shown (Alt+letter opens a menu); all prompts
///       displayed. WordTsar's menu bar is always shown regardless of
///       level, so this looks the same as 0/1 here -- no classic Edit
///       Menu or submenus, since the pull-down bar is the access point.
///   3 - Classic Edit Menu and submenus (^K/^Q/^O/^P/^M) both displayed.
///   2 - Classic Edit Menu hidden; submenus still displayed after a pause.
///   1 - No classic menus displayed.
///   0 - Same as 1, plus the status line is hidden too -- WordTsar's own
///       choice for "as minimal as it gets," not from the manual, which
///       instead distinguishes 0 by letting you operate on hidden blocks
///       (RefuseHiddenBlock).
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::ChangeHelpLevel(void)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return;
    }

    bool ok = false ;
    int level = QInputDialog::getInt(this, "Help Level", "What help level do you want? (0-4)",
                                      mHelpLevel, 0, 4, 1, &ok) ;
    if(ok == false)
    {
        return ;
    }

    bool wasLevel0 = (mHelpLevel == 0) ;
    mHelpLevel = level ;
    mHelpDisplay = (level == 3) ? HELP_MAIN : HELP_NONE ;

    if(level == 0)
    {
        // Only capture the pre-level-0 state on the transition into it --
        // selecting 0 again while already at 0 must not overwrite the saved
        // flag with the current (already-false) mDispStatusBar, or the next
        // transition back out would have nothing true to restore.
        if(wasLevel0 == false)
        {
            mDispStatusBarBeforeHelpLevel0 = mDispStatusBar ;
        }
        mDispStatusBar = false ;
    }
    else if(mDispStatusBarBeforeHelpLevel0 == true)
    {
        mDispStatusBar = true ;
    }
}


/////////////////////////////////////////////////////////////////////////////
// SPELL CHECKING
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Spell check the entire document starting from current position.
/// [REFACTORED from editorctrl.cpp::SpellCheckDocument()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SpellCheckDocument(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::SpellCheckDocument() ***

    cSpellCheck dialog(this, SPELLCHECKDOCUMENT) ;

    dialog.CheckDocument() ;

    ScrollIntoView() ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Spell check the word at the current cursor position.
/// Uses Unicode word boundary detection to find the word, then
/// shows the spell check dialog with suggestions if misspelled.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SpellCheckWord(void)
{
    cSpellCheck dialog(this, SPELLCHECKWORD) ;
    dialog.CheckWord() ;
    ScrollIntoView() ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Prompt the user to enter a word, then check its spelling.
/// Shows the spell check dialog with suggestions if misspelled.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SpellCheckEnterWord(void)
{
    cSpellCheck dialog(this, SPELLENTERWORD) ;
    dialog.CheckEnteredWord() ;
    ScrollIntoView() ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Real WordStar 7 ^QJ: looks up the word at the cursor via macOS's native
/// Look Up popover (same one Safari/TextEdit/Notes show for right-click
/// "Look Up"), backed by whatever dictionary/thesaurus sources are enabled
/// in Dictionary.app. No custom synonym UI or parsing -- just anchors the
/// system popover at the caret.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::Thesaurus(void)
{
    if (!mDocument)
    {
        return ;
    }

    // Same Unicode-aware word-boundary extraction as SpellCheckWord().
    POSITION_T pos = GetCaretDocumentPosition() ;
    POSITION_T wordStart = mDocument->GetPrevWordPosition(pos + 1) ;
    POSITION_T wordEnd = mDocument->GetNextWordPosition(pos) ;

    std::string word ;
    if (wordEnd > wordStart)
    {
        word = mDocument->GetBlockText(wordStart, wordEnd) ;
    }

    if (word.empty())
    {
        QMessageBox::information(this, tr("Thesaurus"), tr("No word at cursor position.")) ;
        return ;
    }

    QRectF caretRect = GetCaretPosQt() ;
    void* nsView = reinterpret_cast<void*>(winId()) ;
    ShowMacDefinitionPopover(nsView, word, caretRect.left(), caretRect.bottom()) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] - the file WriteBlockToFile() is about to write to
///
/// @return Overwrite, Append, or Cancel per the user's choice
///
/// @brief
/// ^KW's own O/A/Esc prompt when the target file already exists, styled for
/// the GUI. cEditorBase::WriteBlockToFile() calls this and handles the rest.
///
/////////////////////////////////////////////////////////////////////////////
cEditorBase::eFileExistsChoice cEditorCtrl::ConfirmOverwriteOrAppend(const std::string& filename)
{
    QMessageBox box(this) ;
    box.setWindowTitle(tr("Write Block")) ;
    box.setText(tr("\"%1\" already exists.").arg(QString::fromStdString(filename))) ;
    QPushButton* overwriteBtn = box.addButton(tr("Overwrite"), QMessageBox::DestructiveRole) ;
    QPushButton* appendBtn = box.addButton(tr("Append"), QMessageBox::AcceptRole) ;
    box.addButton(QMessageBox::Cancel) ;
    box.exec() ;

    if (box.clickedButton() == appendBtn)
    {
        return eFileExistsChoice::Append ;
    }
    if (box.clickedButton() == overwriteBtn)
    {
        return eFileExistsChoice::Overwrite ;
    }
    return eFileExistsChoice::Cancel ;
}


/////////////////////////////////////////////////////////////////////////////
// UNDO/REDO
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Refresh the display after cEditorBase::Undo() or Redo() changed the
/// document: caret from the document position, full re-layout, scroll, and
/// the sibling (reveal codes) editor, which is not notified during undo/redo.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::UpdateAfterUndoRedo(void)
{
    // update caret from document position
    mCaretDocumentPosition = mDocument->GetPosition() ;

    LayoutDocument(true) ;
    CalculateCaretPosition() ;
    ScrollIntoView() ;
    update() ;

    // Notify sibling -- notifications suppressed during undo/redo
    if (mSiblingEditor != nullptr)
    {
        mSiblingEditor->LayoutDocument(true) ;
        mSiblingEditor->PerformPostCommandUpdate() ;
    }
}


/////////////////////////////////////////////////////////////////////////////
// UI DIALOGS
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Display page layout dialog to set page size, margins, and orientation.
/// [REFACTORED from editorctrl.cpp::PageLayout()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::PageLayout(void)
{
    // *** COPIED FROM OLD SYSTEM - editorctrl.cpp::PageLayout() ***

    QDialog dialog(this);

    Ui::PageLayout pagelayout;
    pagelayout.setupUi(&dialog);

    cLayoutBase* layout = GetLayout();
    cDocument* doc = GetDocument();

    auto sizeText = [this](const QString& name, double widthTwips, double heightTwips) -> QString
    {
        if (mMeasure == MSR_CENTIMETERS || mMeasure == MSR_MILLIMETERS)
        {
            return string_sprintf("%s, %d x %d mm", name.toUtf8().constData(),
                                  static_cast<int>(std::lround(widthTwips / TWIPSPERMM)),
                                  static_cast<int>(std::lround(heightTwips / TWIPSPERMM))).c_str();
        }
        return string_sprintf("%s, %.2f x %.2f in", name.toUtf8().constData(),
                              widthTwips / TWIPSPERINCH, heightTwips / TWIPSPERINCH).c_str();
    };

    // Page size in twips from its exact definition
    auto pageTwips = [](const QPageSize& psize) -> QSizeF
    {
        QSizeF size = psize.definitionSize();
        switch (psize.definitionUnits())
        {
            case QPageSize::Millimeter:
                return size * TWIPSPERMM;
            case QPageSize::Inch:
                return size * TWIPSPERINCH;
            default:
                return QSizeF(psize.sizePoints()) * POINTSTOTWIPS;
        }
    };

    // Paper size in effect, either way round since .pr or=l swaps it
    COORD_T paperShort = std::min(layout->GetPaperWidth(), layout->GetPaperHeight());
    COORD_T paperLong = std::max(layout->GetPaperWidth(), layout->GetPaperHeight());
    constexpr double PAPER_TOLERANCE = 30.0;      // twips
    int paperIndex = -1;

    // 6 x 9 in has no QPageSize id; item data PAPER_6X9 stands for it
    constexpr int PAPER_6X9 = -2;
    const QSizeF sixByNine(6.0 * TWIPSPERINCH, 9.0 * TWIPSPERINCH);
    int sixByNineIndex = -1;
    bool sixByNineMatches = std::fabs(sixByNine.width() - paperShort) <= PAPER_TOLERANCE &&
                            std::fabs(sixByNine.height() - paperLong) <= PAPER_TOLERANCE;
    auto addSixByNine = [&]()
    {
        if (sixByNineMatches)
        {
            sixByNineIndex = pagelayout.mPaperSize->count();
        }
        pagelayout.mPaperSize->addItem(sizeText("6 x 9 in", sixByNine.width(), sixByNine.height()), PAPER_6X9);
    };

    // Populate page size combo list; item data is the QPageSize id, -1 for Custom.
    // 6 x 9 in goes directly before 7 x 9 in.
    bool sixByNineAdded = false;
    for (int loop = 0; loop <= QPageSize::LastPageSize; loop++)
    {
        QPageSize psize(static_cast<QPageSize::PageSizeId>(loop));
        if (psize.isValid() == false)
        {
            continue;
        }

        if (loop == QPageSize::Imperial7x9)
        {
            addSixByNine();
            sixByNineAdded = true;
        }

        QSizeF pageSize = pageTwips(psize);
        double widthTwips = pageSize.width();
        double heightTwips = pageSize.height();

        if (paperIndex < 0 &&
            std::fabs(std::min(widthTwips, heightTwips) - paperShort) <= PAPER_TOLERANCE &&
            std::fabs(std::max(widthTwips, heightTwips) - paperLong) <= PAPER_TOLERANCE)
        {
            paperIndex = pagelayout.mPaperSize->count();
        }

        pagelayout.mPaperSize->addItem(sizeText(psize.name(), widthTwips, heightTwips), loop);
    }
    if (!sixByNineAdded)
    {
        addSixByNine();
    }

    // A matching QPageSize entry takes precedence over 6 x 9 in
    if (paperIndex < 0)
    {
        paperIndex = sixByNineIndex;
    }

    if (paperIndex < 0)
    {
        paperIndex = pagelayout.mPaperSize->count();
        pagelayout.mPaperSize->addItem(sizeText("Custom", paperShort, paperLong), -1);
    }
    pagelayout.mPaperSize->setCurrentIndex(paperIndex);

    // Orientation in effect at the start of the cursor's paragraph: the last
    // .pr or= before it, portrait when there is none.
    PARAGRAPH_T cursorPara = doc->GetParagraphFromPosition(doc->GetPosition());
    bool landscapeShown = false;
    for (PARAGRAPH_T para = 0; para < cursorPara; para++)
    {
        const sParagraphLayout* paraLayout = layout->GetParagraphLayout(para);
        if (paraLayout != nullptr && !paraLayout->isCommand)
        {
            continue;
        }

        std::string text = doc->GetParagraphText(para);
        if (text.length() < 3 || text[0] != '.' || toupper(text[1]) != 'P' || toupper(text[2]) != 'R')
        {
            continue;
        }
        for (char& ch : text)
        {
            ch = static_cast<char>(toupper(static_cast<unsigned char>(ch)));
        }
        if (text.find("OR=L") != std::string::npos)
        {
            landscapeShown = true;
        }
        else if (text.find("OR=P") != std::string::npos)
        {
            landscapeShown = false;
        }
    }
    pagelayout.mLandscape->setChecked(landscapeShown);
    pagelayout.mPortrait->setChecked(!landscapeShown);

    std::vector<sPageLayoutField> fields = {
        {".poo", "", ""},
        {".poe", "", ""},
        {".mt", "", ""},
        {".mb", "", ""},
        {".rm", "", ""},
        {".hm", "", ""},
        {".fm", "", ""},
    };
    std::vector<QLineEdit*> edits = {
        pagelayout.mOddPageOffset, pagelayout.mEvenPageOffset, pagelayout.mTopMargin,
        pagelayout.mBottomMargin, pagelayout.mRightMargin, pagelayout.mHeader, pagelayout.mFooter,
    };
    std::vector<COORD_T> twips = {
        layout->GetPageOffsetOdd(), layout->GetPageOffsetEven(), layout->GetTopMargin(),
        layout->GetBottomMargin(), layout->GetRightMargin(), layout->GetHeaderMargin(),
        layout->GetFooterMargin(),
    };
    for (size_t index = 0; index < fields.size(); index++)
    {
        fields[index].shown = cDocument::FormatPageLayoutValue(twips[index], mMeasure);
        edits[index]->setText(QString::fromStdString(fields[index].shown));
    }

    const std::vector<std::string> names = {
        "Odd Page Offset", "Even Page Offset", "Top Margin", "Bottom Margin", "Right Margin",
        "Header", "Footer",
    };

    // A changed field that is not one measurement keeps the dialog open
    // and nothing is applied.
    while (dialog.exec() == QDialog::Accepted)
    {
        for (size_t index = 0; index < fields.size(); index++)
        {
            fields[index].entered = edits[index]->text().toStdString();
        }

        int invalid = cDocument::FirstInvalidPageLayoutField(fields);
        if (invalid >= 0)
        {
            ShowMessage("Page Layout", names[invalid] + ": \"" + fields[invalid].entered
                        + "\" is not one measurement.");
            continue;
        }

        std::vector<std::string> lines = doc->PageLayoutLines(fields, landscapeShown,
                                                              pagelayout.mLandscape->isChecked(), mMeasure);

        if (!lines.empty())
        {
            // Insert at the beginning of the cursor's paragraph, as one undo step
            CloseTypingGroup();

            POSITION_T start, end;
            doc->GetParagraphStartandEnd(cursorPara, start, end);
            doc->SetPosition(start);
            doc->BeginUndoGroup();

            for (const std::string& line : lines)
            {
                doc->Insert(line);
                doc->Insert(HARD_RETURN);
            }

            doc->EndUndoGroup();
        }

        // Paper size has no dot command: it goes to Preferences, not the document
        int newPaper = pagelayout.mPaperSize->currentData().toInt();
        if (pagelayout.mPaperSize->currentIndex() != paperIndex && (newPaper >= 0 || newPaper == PAPER_6X9))
        {
            QSizeF newSize = newPaper == PAPER_6X9
                ? sixByNine
                : pageTwips(QPageSize(static_cast<QPageSize::PageSizeId>(newPaper)));
            COORD_T width = static_cast<COORD_T>(std::lround(newSize.width()));
            COORD_T height = static_cast<COORD_T>(std::lround(newSize.height()));

            cConfig config;
            config.Load();
            config.mPaperWidth = width;
            config.mPaperHeight = height;
            config.Save();

            SetPaperSize(width, height);
        }
        break;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Display print preview dialog.
/// [REFACTORED from editorctrl.cpp::PrintPreview()]
///
/// @note
/// Uses cPrintout which handles all printing/preview logic.
/// The new system's layout is always up-to-date, so no need for
/// special print layout or IdleLayout calls like the old system.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::PrintPreview(void)
{
    // *** SIMPLIFIED FROM OLD SYSTEM - editorctrl.cpp::PrintPreview() ***

    // The new system doesn't need mPrintLayout or special layout handling
    // because the main layout is already in the correct format for printing.
    // cPrintout can use the editor's existing layout directly.

    // API UPDATE: cPrintout becomes cPrintout
    cPrintout print(this);
    print.PrintPreview();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Display the system print dialog and send the document straight to a
/// printer, bypassing preview. Uses the same cPrintout engine as
/// PrintPreview.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::Print(void)
{
    cPrintout print(this);
    print.PrintDocument();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Display font selection dialog and insert selected font into document.
/// [REFACTORED from editorctrl.cpp::SelectFont()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SelectFont(void)
{
    // Font in effect at the caret: the segment under it, else the base font
    std::string startFont = GetFont();
    if (mLayout)
    {
        const sLineLayout* line = mLayout->GetLineByRawLineNumber(GetCaretLine());
        if (line && !line->segments.empty())
        {
            POSITION_T offset = GetCaretDocumentPosition() - line->documentPosition;
            const sSegmentLayout* chosen = &line->segments.back();
            POSITION_T consumed = 0;
            for (const auto& seg : line->segments)
            {
                consumed += seg.length;
                if (offset < consumed)
                {
                    chosen = &seg;
                    break;
                }
            }
            if (!chosen->font.empty())
            {
                startFont = chosen->font;
            }
        }
    }

    // Qt's own dialog: the native macOS font panel has no OK/Cancel on macOS 27
    QFontDialog dlg(FontUtils::FontFromDescriptor(startFont), this);
    dlg.setOption(QFontDialog::DontUseNativeDialog, true);
    bool ok = (dlg.exec() == QDialog::Accepted);
    QFont font = dlg.selectedFont();

    if (ok)
    {
        sInternalFonts intfont;
        intfont.name = font.family().toStdString();
        intfont.fontname = font.family().toStdString();
        intfont.size = font.pointSizeF();
        intfont.haveWSFont = false;
        // Typestyle bits are set by the file saver (cWSFontClassifier)
        // at save time, not here. SelectFont only stores the font identity.

        // API UPDATE: mDocument becomes GetDocument()
        GetDocument()->InsertFont(intfont);

        // API UPDATE: use existing method (already refactored)
        LayoutDocument(false);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Display color selection dialog and insert selected color into document.
/// [REFACTORED from editorctrl.cpp::SelectColor()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SelectColor(void)
{
    cColorDialog dlg(this) ;
    if (dlg.exec() == QDialog::Accepted)
    {
        sSeqRGBColor color = dlg.GetSelectedColor() ;
        GetDocument()->InsertColor(color) ;
        LayoutDocument(false) ;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Display About dialog with version information.
/// [REFACTORED from editorctrl.cpp::About()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::About(void)
{
    // Helper to format bytes as KB or MB
    auto formatBytes = [](size_t bytes) -> QString
    {
        if (bytes >= 1024 * 1024)
        {
            return QString::number(bytes / (1024.0 * 1024.0), 'f', 1) + " MB" ;
        }
        return QString::number(bytes / 1024.0, 'f', 1) + " KB" ;
    } ;

    // Collect memory usage from subsystems
    sDocumentMemoryUsage docMem = {} ;
    if (mDocument)
    {
        docMem = mDocument->GetMemoryUsage() ;
    }

    sLayoutMemoryUsage layMem = {} ;
    if (mLayout)
    {
        layMem = mLayout->GetMemoryUsage() ;
    }

    // Helper to format "used / allocated" pair
    auto formatUsedAlloc = [&formatBytes](size_t used, size_t alloc) -> QString
    {
        return formatBytes(used) + " / " + formatBytes(alloc) ;
    } ;

    // Calculate totals (allocated)
    size_t docTotal = docMem.textBytes + docMem.attributeBytes +
                      docMem.undoBytes + docMem.redoBytes + docMem.copyBufferBytes ;
    size_t layTotal = layMem.paragraphBytes + layMem.lineBytes + layMem.segmentBytes +
                      layMem.checkpointBytes + layMem.boxBytes ;
    size_t grandTotal = docTotal + layTotal ;

    // Calculate totals (used)
    size_t docUsedTotal = docMem.textUsedBytes + docMem.attributeUsedBytes +
                          docMem.undoBytes + docMem.redoBytes + docMem.copyBufferBytes ;
    size_t layUsedTotal = layMem.paragraphUsedBytes + layMem.lineUsedBytes + layMem.segmentUsedBytes +
                          layMem.checkpointBytes + layMem.boxBytes ;
    size_t grandUsedTotal = docUsedTotal + layUsedTotal ;

    // Format the display text (used / allocated)
    QString text ;
    text += QString("WordTsar %1\n\n").arg(FULLVERSION_STRING) ;
    text += QString("Memory: used / allocated\n\n") ;

    text += QString("Document: %1 paragraphs\n").arg(docMem.paragraphCount) ;
    text += QString("  Text:          %1\n").arg(formatUsedAlloc(docMem.textUsedBytes, docMem.textBytes)) ;
    text += QString("  Attributes:    %1\n").arg(formatUsedAlloc(docMem.attributeUsedBytes, docMem.attributeBytes)) ;
    text += QString("    pairs:       %1\n").arg(formatBytes(docMem.attrPairsBytes)) ;
    text += QString("    format:      %1\n").arg(formatBytes(docMem.attrFormatBytes)) ;
    text += QString("    font:        %1\n").arg(formatBytes(docMem.attrFontBytes)) ;
    text += QString("    tab:         %1\n").arg(formatBytes(docMem.attrTabBytes)) ;
    text += QString("    color:       %1\n").arg(formatBytes(docMem.attrColorBytes)) ;
    text += QString("    footnote:    %1\n").arg(formatBytes(docMem.attrFootnoteBytes)) ;
    text += QString("    endnote:     %1\n").arg(formatBytes(docMem.attrEndnoteBytes)) ;
    text += QString("    variable:    %1\n").arg(formatBytes(docMem.attrVariableBytes)) ;
    text += QString("    offsets:     %1\n").arg(formatBytes(docMem.attrOffsetsBytes)) ;
    text += QString("  Undo:          %1  (%2 groups)\n").arg(formatBytes(docMem.undoBytes)).arg(docMem.undoGroupCount) ;
    text += QString("  Redo:          %1  (%2 groups)\n").arg(formatBytes(docMem.redoBytes)).arg(docMem.redoGroupCount) ;
    text += QString("  Copy buffer:   %1\n").arg(formatBytes(docMem.copyBufferBytes)) ;
    text += QString("  Subtotal:      %1\n\n").arg(formatUsedAlloc(docUsedTotal, docTotal)) ;

    text += QString("Layout: %1 paragraphs, %2 lines, %3 segments\n")
                .arg(layMem.paragraphCount).arg(layMem.lineCount).arg(layMem.segmentCount) ;
    text += QString("  Paragraphs:    %1\n").arg(formatUsedAlloc(layMem.paragraphUsedBytes, layMem.paragraphBytes)) ;
    text += QString("  Lines:         %1\n").arg(formatUsedAlloc(layMem.lineUsedBytes, layMem.lineBytes)) ;
    text += QString("  Segments:      %1\n").arg(formatUsedAlloc(layMem.segmentUsedBytes, layMem.segmentBytes)) ;
    text += QString("    struct:      %1\n").arg(formatBytes(layMem.segStructBytes)) ;
    text += QString("    positions:   %1\n").arg(formatBytes(layMem.segPositionBytes)) ;
    text += QString("    fonts:       %1\n").arg(formatBytes(layMem.segFontBytes)) ;
    text += QString("    ctrl codes:  %1\n").arg(formatBytes(layMem.segControlBytes)) ;
    text += QString("  Checkpoints:   %1  (%2 checkpoints)\n").arg(formatBytes(layMem.checkpointBytes)).arg(layMem.checkpointCount) ;
    text += QString("  Pages/Boxes:   %1\n").arg(formatBytes(layMem.boxBytes)) ;
    text += QString("  Subtotal:      %1\n\n").arg(formatUsedAlloc(layUsedTotal, layTotal)) ;

    text += QString("Total:           %1\n").arg(formatUsedAlloc(grandUsedTotal, grandTotal)) ;

    QMessageBox::information(this, "WordTsar Status", text) ;
}


/////////////////////////////////////////////////////////////////////////////
// TAB OPERATIONS
/////////////////////////////////////////////////////////////////////////////


/////////////////////////////////////////////////////////////////////////////
// SETTINGS
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// ^OD: command tags on (SHOW_ALL) or off (TagsOffShowControl()). In page
/// view it opens or closes the reveal codes pane.
/// [REFACTORED from F2 key handler in editorctrl.cpp::keyPressEvent()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::ToggleShowControl(void)
{
    // Guard: need layout
    if (!mLayout)
    {
        return;
    }

    // If reveal codes pane is visible, ^OD always toggles it off
    if (mWordTsar != nullptr && mWordTsar->IsRevealCodesVisible())
    {
        mWordTsar->ToggleRevealCodes() ;
        return;
    }

    if (GetDisplayMode() == DISPLAY_PAGE)
    {
        // Page mode: toggle reveal codes pane on
        if (mWordTsar != nullptr)
        {
            mWordTsar->ToggleRevealCodes() ;
        }
    }
    else
    {
        // Continuous mode: command tags on or off
        eShowControl nextMode = (mLayout->GetShowControl() == SHOW_ALL) ? TagsOffShowControl() : SHOW_ALL;

        // Set new mode (syncs to both layout and document)
        SetShowControls(nextMode);

        // Re-layout document (showing/hiding control codes affects layout)
        LayoutWholeDocument();

        // Update display
        UpdateScrollbar();
        update();
    }
}



/////////////////////////////////////////////////////////////////////////////
// FILE I/O
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::string filename [in] - File to load
///
/// @return bool - true if loaded successfully
///
/// @brief
/// Load a file. Detects file type and uses appropriate file reader.
/// Supports WordStar 4, WordStar 7, RTF, DOCX, Text formats. A failed load
/// leaves an empty untitled document and shows an error.
///
/// [REFACTORED from editorctrl.cpp::LoadFile()]
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::LoadFile(const std::string& filename)
{
    if (filename.empty() || IsNoteEditor())
    {
        return false;
    }

    // Convert to QString for QFileInfo path operations later
    QString qfilename = QString::fromStdString(filename);

    // Detect file type using each handler's CheckType()
    // WordStar CheckType includes content-based detection for unknown extensions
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
        // No known format detected: load as plain text
        fileReader = new cTextFile(this);
        loadedAsText = true;
    }

    // A Word or RTF name is an original whatever reader its content needs
    if (qfilename.endsWith(".docx", Qt::CaseInsensitive) ||
        qfilename.endsWith(".rtf", Qt::CaseInsensitive))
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
    // QProgressDialog processes events, which could trigger OnIdle before loading completes
    mDocument->SetLoading(true);

    // Start busy indicator in status bar
    StartProgress("Loading...");

    // Block UI re-entrancy: FileIOProgress() pumps the event loop via processEvents().
    QProgressDialog progress("Loading file...", "Cancel", 0, 100, this);
    progress.setWindowModality(Qt::ApplicationModal);
    mProgress = &progress;

    // Clears mProgress on every exit, before progress is destroyed
    struct sProgressReset
    {
        QProgressDialog*& pointer;
        ~sProgressReset() { pointer = nullptr; }
    } progressReset{mProgress};

    progress.show();

    // Load file using file handler
    bool success = fileReader->LoadFile(filename);
    bool damaged = (wsReader != nullptr) && (wsReader->GetDamage().empty() == false);
    bool skippedRecords = (wsReader != nullptr) && (wsReader->HasSkippedRecords() == true);

    // Clean up progress dialog
    mProgress = nullptr;

    // Stop busy indicator
    StopProgress();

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
        // Reset editor state for newly loaded document
        SetScrollOffset(0);

        // Unset any block selection and clear undo history
        if (mDocument)
        {
            mDocument->UnsetBlock();
            mDocument->SetPosition(0);  // Move to start of document
            mDocument->ClearUndoHistory();
            mDocument->SetTextFile(loadedAsText);
            MarkDocumentSaved();
        }

        // Restore per-file editor state (cursor, saved positions, block)
        LoadFileState(filename);

        // Trigger full layout
        LayoutDocument(true);  // Force layout

        // Recalculate caret position
        CalculateCaretPosition();

        // Scroll to show caret
        ScrollIntoView();

        // Recalculate after scroll adjusts viewport (mCaretY depends on mScrollOffset)
        CalculateCaretPosition();

        // Update display
        update();

        // Store filename, directory, and file-set flag
        QFileInfo fi(qfilename);
        mFileName = fi.fileName().toStdString();
        mFileDir = fi.path().toStdString();
        mFileSet = true;
        mNeedsWordStarName = loadedAsExport || damaged;
        mLoadedDamaged = damaged;

        // Wire filename to layout for variable expansion (&*&, &.&, &\&)
        mLayout->SetFilename(mFileName);
        mLayout->SetFileDir(mFileDir);

        // Update window title with new filename
        SetTitle(mFileName);

        // Backups are WordStar files named after the file's extension
        mBackupFileName = BackupNameFor(filename);
        std::string keptBackup = KeepNewerBackup(filename);

        RecordRecentFile(filename);
        NoteLoadedFile(filename, damaged);
        NoteSkippedRecords(skippedRecords);

        if (keptBackup.empty() == false)
        {
            ShowMessage("Backup Kept", KeptBackupMessage(keptBackup));
        }

        // Emit signal for file loaded (signal not yet implemented)
        // emit FileLoaded(qfilename);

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
        update();

        ShowError("Error", OpenFailedMessage(filename, loadError));
    }

    return success;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::string filename [in] - File to insert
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
bool cEditorCtrl::InsertFileAtCursor(const std::string& filename)
{
    if (filename.empty())
    {
        return false;
    }

    if (!mDocument)
    {
        return false;
    }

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

    StartProgress("Inserting...");
    QProgressDialog progress("Inserting file...", "Cancel", 0, 100, this);
    progress.setWindowModality(Qt::ApplicationModal);
    mProgress = &progress;

    // Clears mProgress on every exit, before progress is destroyed
    struct sProgressReset
    {
        QProgressDialog*& pointer;
        ~sProgressReset() { pointer = nullptr; }
    } progressReset{mProgress};

    progress.show();

    POSITION_T sizeBefore = mDocument->GetTextSize();
    bool success = fileReader->LoadFile(filename);
    bool partial = (success == false) && (mDocument->GetTextSize() != sizeBefore);

    mProgress = nullptr;
    StopProgress();

    mDocument->EndFileInsert();

    std::string loadError = fileReader->GetLoadError();
    delete fileReader;

    if (success || partial)
    {
        LayoutDocument(true);
        CalculateCaretPosition();
        ScrollIntoView();
        update();
    }
    if (success == false)
    {
        ShowError("Error", InsertFailedMessage(filename, loadError, partial));
    }

    return success;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  QString filename [in] - File to save to
///
/// @return bool - true if saved successfully
///
/// @brief
/// Save the document. Detects file type from extension.
/// Supports WordStar 7, RTF, Text formats for saving. An extension with no
/// known format keeps the format of the last load or successful save with a
/// WordStar or text extension: text for a document loaded or saved as text,
/// otherwise WordStar 7. An RTF or DOCX save exports a copy: it leaves the
/// format, file name, title, recent files and backup as they were. A
/// failed save shows SaveFailedMessage().
///
/// [REFACTORED from editorctrl.cpp::SaveFile()]
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::SaveFile(const std::string& filename)
{
    // A note editor writes its note into the document instead
    if (IsNoteEditor())
    {
        CloseNote(true);
        return true;
    }

    QString qfilename = QString::fromStdString(filename);
    if (qfilename.isEmpty() || !mDocument)
    {
        return false;
    }

    // Detect file type from extension and create appropriate file handler
    cFile* fileWriter = nullptr;
    bool savesAsText = false;
    bool isExport = false;

    if (qfilename.endsWith(".ws", Qt::CaseInsensitive) ||
        qfilename.endsWith(".ws7", Qt::CaseInsensitive) ||
        qfilename.endsWith(".ws4", Qt::CaseInsensitive))
    {
        fileWriter = new cWordstarFile(this);
    }
    else if (qfilename.endsWith(".rtf", Qt::CaseInsensitive))
    {
        fileWriter = new cRTFFile(this);
        isExport = true;
    }
    else if (qfilename.endsWith(".txt", Qt::CaseInsensitive))
    {
        fileWriter = new cTextFile(this);
        savesAsText = true;
    }
    else if (qfilename.endsWith(".docx", Qt::CaseInsensitive))
    {
        fileWriter = new cDOCXFile(this);
        isExport = true;
    }
    else if (mDocument->IsTextFile())
    {
        fileWriter = new cTextFile(this);
        savesAsText = true;
    }
    else
    {
        // Default to WordStar 7 format
        fileWriter = new cWordstarFile(this);
    }

    // A format that leaves out part of the document asks first
    std::vector<std::string> losses;
    fileWriter->CheckSave(losses);
    if (losses.empty() == false && AskSaveLosses(filename, losses) == false)
    {
        delete fileWriter;
        return false;
    }

    // Get document size for save
    POSITION_T docSize = mDocument->GetTextSize();

    // Start busy indicator in status bar
    StartProgress("Saving...");

    // Save file using file handler
    safefile::ClearFolderFailure();
    bool success = fileWriter->SaveFile(filename, docSize);

    // Stop busy indicator
    StopProgress();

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
            if (mWordTsar)
            {
                mWordTsar->SetStatus("Exported to " + QFileInfo(qfilename).fileName(), false, 0);
            }
            return true;
        }

        // Show "File saved" on status bar
        if (mWordTsar)
        {
            mWordTsar->SetStatus("File saved", false, 0);
        }

        RemoveRecoveryFile();

        // Store filename and wire to layout for variable expansion
        QFileInfo saveInfo(qfilename);
        mFileName = saveInfo.fileName().toStdString();
        mFileDir = saveInfo.path().toStdString();
        mFileSet = true;
        mLayout->SetFilename(mFileName);
        mLayout->SetFileDir(mFileDir);

        RecordRecentFile(filename);
        mNeedsWordStarName = false;

        // Update window title with new filename
        SetTitle(mFileName);

        mBackupFileName = BackupNameFor(filename);

        // Create backup file in WordStar format
        WriteBackup();

        // Sync reveal codes visibility to base member before saving per-file state
        if (mWordTsar != nullptr)
        {
            mRevealCodesVisible = mWordTsar->IsRevealCodesVisible();
        }

        // Save per-file editor state (cursor, saved positions, block, display mode, reveal codes)
        SaveFileState(filename);
    }
    else
    {
        const char* qtTesting = std::getenv("QT_TESTING");
        if (qtTesting == nullptr || std::strcmp(qtTesting, "1") != 0)
        {
            ShowError("Error", SaveFailedMessage(filename));
        }
    }

    return success;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  char *text [in] - Crash message logged to stderr
///
/// @return nothing
///
/// @brief
/// Emergency save on a fatal error or a termination signal: writes the
/// recovery file of a modified document (EmergencyRecoverySave()), offered
/// at the next start. An open note is first written into the document
/// without a dialog (CloseNote quiet); if that fails the document is saved
/// without it. A note editor saves the document it edits a note of.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::EmergencySaveFile(char *text)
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

    if (EmergencyRecoverySave() == true)
    {
        fprintf(stderr, "Emergency save successful: %s\n", GetRecoveryPath().c_str());
    }
    else if ((mDocument != nullptr) && mDocument->IsModified())
    {
        fprintf(stderr, "Emergency save FAILED\n");
    }
    if (text)
    {
        fprintf(stderr, "Crash message: %s\n", text);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  entries [in]  the recovery files, newest first
/// @param  index   [out] the entry the answer is for
///
/// @return the start-up recovery dialog's answer; with QT_TESTING=1 the
///         answer of cEditorBase::AskRecovery()
///
/////////////////////////////////////////////////////////////////////////////
recoveryfile::eAction cEditorCtrl::AskRecovery(std::vector<recoveryfile::sEntry>& entries, size_t& index)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if ((qtTesting != nullptr) && (std::strcmp(qtTesting, "1") == 0))
    {
        return cEditorBase::AskRecovery(entries, index);
    }
    return RecoveryDialog(this, entries, index);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int percent [in] - Progress percentage (0-100)
///
/// @return nothing
///
/// @brief
/// Update progress display during file I/O operations.
/// Called by file handlers during load/save operations.
///
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::FileIOProgress(int percent)
{
    // Update progress dialog if active
    if (mProgress != nullptr)
    {
        mProgress->setValue(percent);
    }

    // Process events to keep UI responsive during I/O
    QApplication::processEvents();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  std::string message [in] - Progress message to display
///
/// @return nothing
///
/// @brief
/// Start progress indicator in status bar with message.
/// Calls cWordTsar::SetStatus() to show animated busy indicator.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::StartProgress(const std::string& message)
{
    if (mWordTsar)
    {
        mWordTsar->SetStatus(QString::fromStdString(message), true, 0);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int percent [in] - Progress percentage (0-100)
///
/// @return nothing
///
/// @brief
/// Update progress indicator percentage.
/// Updates status bar message with percentage value.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::UpdateProgress(int percent)
{
    if (mWordTsar)
    {
        QString msg = QString("Progress: %1%").arg(percent);
        mWordTsar->SetStatus(msg, true, percent);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Stop progress indicator and clear status message.
/// Hides the animated busy indicator in the status bar.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::StopProgress(void)
{
    if (mWordTsar)
    {
        mWordTsar->SetStatus("", false, 0);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  bool forSave [in] - true for save dialog, false for load dialog
///
/// @return QString - Filter string for QFileDialog (e.g., "WordStar Files (*.ws);;RTF Files (*.rtf)")
///
/// @brief
/// Build file filter string by querying all file handler types.
/// Respects CanLoad()/CanSave() flags for each handler.
///
///
/////////////////////////////////////////////////////////////////////////////
QString cEditorCtrl::BuildFileFilterString(bool forSave)
{
    QStringList filters;

    // Create instances of each file handler to query capabilities
    cWordstarFile wsHandler(this);
    cRTFFile rtfHandler(this);
    cDOCXFile docxHandler(this);
    cTextFile textHandler(this);

    // Add WordStar if supported
    if ((forSave && wsHandler.CanSave()) || (!forSave && wsHandler.CanLoad()))
    {
        filters << QString::fromStdString(wsHandler.GetExtensions());
    }

    // Add RTF if supported
    if ((forSave && rtfHandler.CanSave()) || (!forSave && rtfHandler.CanLoad()))
    {
        filters << QString::fromStdString(rtfHandler.GetExtensions());
    }

    // Add DOCX if supported (load only)
    if ((forSave && docxHandler.CanSave()) || (!forSave && docxHandler.CanLoad()))
    {
        filters << QString::fromStdString(docxHandler.GetExtensions());
    }

    // Add Text/All Files if supported
    if ((forSave && textHandler.CanSave()) || (!forSave && textHandler.CanLoad()))
    {
        filters << QString::fromStdString(textHandler.GetExtensions());
    }

    // Join with ;; separator for Qt file dialog
    return filters.join(";;");
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return std::string - Selected filename, or empty string if cancelled
///
/// @brief
/// Show file open dialog with appropriate file type filters.
/// Returns filename if user selects a file, empty string if cancelled.
///
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorCtrl::PromptForLoadFile(void)
{
    QString filters = BuildFileFilterString(false);  // false = load dialog
    QString filename = QFileDialog::getOpenFileName(
        this,
        "Open File",
        QString::fromStdString(mFileDir),
        filters
    );

    return filename.toStdString();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return QString - Selected filename, or empty string if cancelled
///
/// @brief
/// Show file save dialog with appropriate file type filters.
/// Returns filename if user selects a file, empty string if cancelled.
///
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorCtrl::PromptForSaveFile(void)
{
    // A Word or RTF original offers NAME.ws; the dialog asks before replacing a file
    std::string start = SaveAsSuggestion();
    if (start.empty() == true)
    {
        start = mFileDir;
    }

    QString filters = BuildFileFilterString(true);  // true = save dialog
    QString filename = QFileDialog::getSaveFileName(
        this,
        "Save File",
        QString::fromStdString(start),
        filters
    );

    return filename.toStdString();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  asciiFormat [in,out] - Copy in ASCII Format box state
/// @param  asciiLocked [in]     - the box cannot be changed
///
/// @return the chosen file name, empty if cancelled
///
/// @brief
/// ^KW file prompt: the native save panel with the Copy in ASCII Format
/// box. Returns empty under QT_TESTING=1.
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorCtrl::PromptForWriteBlockFile(bool& asciiFormat, bool asciiLocked)
{
    const char* qtTesting = std::getenv("QT_TESTING") ;
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return "" ;
    }

    return ShowMacWriteBlockPanel(mFileDir, asciiFormat, asciiLocked) ;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if a file was loaded, false if user cancelled or load failed
///
/// @brief
/// Prompt for a file to load, then load it. Used by menu File->Open.
/// Logic mirrors cWordStarInput::OnControlKChar case 'r' so WordStar-mode
/// keyboard input and menu invocation produce identical behavior.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::Open(void)
{
    std::string filename = PromptForLoadFile();
    if (filename.empty() || (SaveBeforeReplace() == false))
    {
        return false;
    }

    SetEnabled(false);
    bool ok = LoadFile(filename);
    SetEnabled(true);

    return ok;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true on successful save, false otherwise (including no-op for unchanged doc)
///
/// @brief
/// Save the current document. Falls back to SaveAs when CurrentSavePath()
/// is empty. No-op when PlainSaveNeeded() is false. Mirrors
/// cWordStarInput::OnControlKChar case 's'.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::Save(void)
{
    if (GetDocument() == nullptr || PlainSaveNeeded() == false)
    {
        return false;
    }

    std::string fname = CurrentSavePath();
    if (fname.empty() == true)
    {
        return SaveAs();
    }

    bool ok = SaveFile(fname);
    if (ok == false)
    {
        return false;
    }

    MarkDocumentSaved();
    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if file was saved, false if user cancelled or save failed
///
/// @brief
/// Prompt for a save filename, then save. SaveFile() updates the file name
/// and title; an export to .rtf or .docx leaves the document as it was.
/// Mirrors cWordStarInput::OnControlKChar case 't'.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::SaveAs(void)
{
    std::string filename = PromptForSaveFile();
    if (filename.empty())
    {
        return false;
    }

    bool ok = SaveFile(filename);
    if (ok == false)
    {
        return false;
    }

    if (IsExportName(filename) == true)
    {
        return true;
    }

    if (GetDocument())
    {
        MarkDocumentSaved();
    }

    std::string msg = string_sprintf("File %s saved", filename.c_str());
    ShowMessage("Save OK", msg);

    std::string temp = mFileName;
    SetTitle(temp);
    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if save succeeded (or doc was unchanged) and document was cleared
///
/// @brief
/// Save the current document then clear the buffer to a fresh "Unknown.ws".
/// Mirrors cWordStarInput::OnControlKChar case 'd'.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::SaveAndClose(void)
{
    // a document with no unsaved changes closes without a save
    bool ok = true;

    if (GetDocument() && PlainSaveNeeded())
    {
        std::string fname = CurrentSavePath();
        if (fname.empty() == false)
        {
            ok = SaveFile(fname);
            if (ok == true)
            {
                MarkDocumentSaved();
            }
        }
        else
        {
            // An export leaves the document to save
            ok = SaveAs() && (PlainSaveNeeded() == false);
        }
    }

    if (ok == true && GetDocument())
    {
        GetDocument()->Clear();
        LayoutDocument(true);
        mFileDir = DefaultFileDir();
        mFileName = "Unknown.ws";
        mFileSet = false;
        mNeedsWordStarName = false;
        ResetBackupName();
        SetTitle(mFileName);
        GetLayout()->SetFilename(mFileName);
        GetLayout()->SetFileDir(mFileDir);
    }

    return ok;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Request application exit. Mirrors cWordStarInput::OnControlKChar case 'x'.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::ExitApplication(void)
{
    Quit();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true while a full layout is in progress or a file load is
///                mutating the document, false otherwise
///
/// @brief
/// Timer-handler gate: returns true while cLayout or cDocument is being
/// mutated. Used by UpdateStatus() and OnAutoSaveTimer() to early-return and
/// avoid racing reads when QApplication::processEvents() pumps timer events
/// mid-layout or mid-load.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::IsBusy(void) const
{
    return (mLayout && mLayout->InFullLayout())
        || (mDocument && mDocument->GetLoading());
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  bool force [in] - Force relayout even if not dirty
///
/// @return nothing
///
/// @brief
/// Trigger document layout. Uses layout black box API.
/// Called after edits, file loads, or when forced.
///
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::LayoutDocument(bool force)
{
    (void)force;  // No longer used - layout always runs when called

    if (!mLayout || !mDocument)
    {
        return;
    }

    // Start formatting progress indicator
    StartProgress("Formatting...");

    // Trigger full layout with progress callback (BLACK BOX API)
    // Callback receives 10-percent values (0-10 scale) for 10% display resolution
    LayoutWholeDocument([this](int tenPercent)
    {
        if (mWordTsar)
        {
            int displayPercent = tenPercent * 10 ;
            QString statusText = QString("Formatting %1%...").arg(displayPercent) ;
            mWordTsar->SetStatus(statusText, true, displayPercent) ;
        }
        // Process events so the animation and text actually render
        // ExcludeUserInputEvents prevents keyboard/mouse during format
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    });

    mChangedSinceUpdate = false ;

    // Stop formatting progress indicator
    StopProgress();

    // Update scrollbar range after layout
    UpdateScrollbar();

    // Recalculate caret position after layout
    CalculateCaretPosition();

    // Update display
    update();
}


/////////////////////////////////////////////////////////////////////////////
// MOUSE HANDLING
/////////////////////////////////////////////////////////////////////////////


/////////////////////////////////////////////////////////////////////////////
///
/// @param  const QPoint& point [in] - Mouse click position in widget pixels
///
/// @return POSITION_T - Document position at mouse click, or NOT_SET if invalid
///
/// @brief
/// Convert mouse click coordinates to document position.
/// Uses BLACK BOX API (FindPositionInLine, GetLineScreenY, GetLineBaseX).
///
/// Coordinate transformation:
/// 1. Mouse comes in as Qt widget pixels
/// 2. Convert to twips by multiplying by FONTSCALE (and applying page scale)
/// 3. Add scroll offset to get document Y coordinate
/// 4. Find line at that Y coordinate
/// 5. Use FindPositionInLine() to get position within line
///
/////////////////////////////////////////////////////////////////////////////
POSITION_T cEditorCtrl::PositionFromPoint(const QPoint& point)
{
    if (!mLayout || !mDocument)
    {
        return NOT_SET;
    }

    // Convert Qt pixel coordinates to twips
    // Account for page scale (different in continuous vs page mode)
    // Both X and Y must use the same transformation since painter.scale() applies to both axes
    COORD_T xTwips = static_cast<COORD_T>(point.x()) / mPageScale;
    COORD_T yTwips = static_cast<COORD_T>(point.y()) / mPageScale;

    // In page mode, undo the painter.translate(border, border) applied in paintEvent
    if (mDisplaySettings.mode == DISPLAY_PAGE)
    {
        xTwips -= mDisplaySettings.pageBorder;
        yTwips -= mDisplaySettings.pageBorder;
    }

    // Undo the horizontal scroll
    xTwips += mHorizScrollOffset;

    // Mouse Y is viewport-relative, but line.screeny is document-absolute
    // So we need to convert viewport Y to document Y by adding scroll offset
    COORD_T docY = yTwips + mScrollOffset;

    // Find which line was clicked (passing absolute document Y)
    LINE_T clickedLine = LineFromY(docY);

    if (clickedLine == NOT_SET)
    {
        return NOT_SET;
    }

    // Use black box API to find position within line
    // FindPositionInLine expects ABSOLUTE X coordinate in twips
    POSITION_T pos = mLayout->FindPositionInLine(xTwips, clickedLine);

    return pos;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  QMouseEvent* event [in] - Mouse press event
///
/// @return nothing
///
/// @brief
/// Handle mouse press event. Implements single-click
/// caret positioning.
///
/// Left click: Position caret at click location
/// Other buttons: Ignored for now
///
/// [REFACTORED from editorctrl.cpp::mousePressEvent()]
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::mousePressEvent(QMouseEvent* event)
{
    EndPendingText();

    // Clear search highlighting on mouse click
    mSearchBlockSet = false;
    mStartSearchBlock = 0;
    mEndSearchBlock = 0;

    // While a note is open the cursor stays at its marker
    cEditorCtrl* note = dynamic_cast<cEditorCtrl*>(GetNoteEditor());
    if (note != nullptr)
    {
        note->setFocus();
        return;
    }

    // Only handle left button
    if (event->button() == Qt::LeftButton)
    {
        // Convert mouse click to document position
        POSITION_T clickPos = PositionFromPoint(event->pos());

        if (clickPos != NOT_SET)
        {
            CloseTypingGroup();

            // Set caret to clicked position
            mCaretDocumentPosition = clickPos;
            mDocument->SetPosition(clickPos);

            // Recalculate caret visual position
            CalculateCaretPosition();

            // Update display
            update();
        }
    }

    // Pass to base class for default behavior
    QWidget::mousePressEvent(event);
}


/////////////////////////////////////////////////////////////////////////////
// MAIN WINDOW INTEGRATION
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @param  frame [in] pointer to main window
///
/// @return nothing
///
/// @brief
/// Store reference to main window and update window title.
/// Sets up connection to main window's scrollbar.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetFrame(cWordTsar* frame)
{
    mWordTsar = frame;

    // Cannot call mWordTsar methods here due to incomplete type
    // (forward declaration only, full definition in wordtsar.h)
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  ruler [in] pointer to ruler control
///
/// @return nothing
///
/// @brief
/// Store reference to ruler control and initialize ruler settings.
/// Sets ruler mMeasurement system, page width, margins, and position.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SetRuler(cRulerCtrl* ruler)
{
    mRuler = ruler;

    // Initialize ruler with default paper width based on mMeasurement system
    // mMeasure should already be set from INI file by this point
    // (same as old editorctrl.cpp:745-762)
    switch(mMeasure)
    {
        case MSR_INCHES:
            mRuler->SetRuler(8.5, MSR_INCHES);  // US Letter width
            break;

        case MSR_MILLIMETERS:
            mRuler->SetRuler(215.9, MSR_MILLIMETERS);  // A4 width
            break;

        default:
            mRuler->SetRuler(21.59, MSR_CENTIMETERS);  // A4 width
            break;
    }

    // Set default page margins (will be updated by UpdateRuler on first paint)
    mRuler->SetPageMargins(TWIPSPERINCH, TWIPSPERINCH * 7.5);
    mRuler->SetRightMargin((TWIPSPERINCH * 7.5) - TWIPSPERINCH);
    mRuler->SetPosition(0);

    // Set ruler background to match page background
    mRuler->SetBackgroundColour(mBGroundColour);

    mRuler->update();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return bool - true if close should proceed, false to cancel
///
/// @brief
/// Handle window close event. Prompts to save if document is modified.
/// Returns true to allow close, false to cancel close operation.
///
/////////////////////////////////////////////////////////////////////////////
bool cEditorCtrl::CloseEvent(void)
{
    if (GetDocument() && GetDocument()->IsModified())
    {
        QMessageBox::StandardButton result = QMessageBox::question(
            this,
            "Save and Exit",
            "Save File Before Exiting?",
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);

        if (result == QMessageBox::Yes)
        {
            // Save the file directly (same logic as ^KS/^KT)
            std::string fname = CurrentSavePath();
            if (fname.empty() == false)
            {
                // We have a filename, save directly
                if (!SaveFile(fname))
                {
                    return false;  // Save failed, cancel close
                }
                MarkDocumentSaved();
            }
            else
            {
                // No filename set, prompt for Save As
                std::string saveFilename = PromptForSaveFile();
                if (saveFilename.empty())
                {
                    return false;  // User cancelled Save As dialog
                }
                if (!SaveFile(saveFilename))
                {
                    return false;  // Save failed, cancel close
                }
                if (IsExportName(saveFilename) == true)
                {
                    return false;  // An export leaves the document unsaved
                }
                MarkDocumentSaved();
            }
            return true;  // Saved successfully, allow close
        }
        else if (result == QMessageBox::No)
        {
            return true;  // User doesn't want to save, allow close
        }
        else
        {
            return false;  // Cancel clicked, don't close
        }
    }
    return true;  // No changes, allow close
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  title [in] dialog title
/// @param  defaultPath [in] file or directory the dialog starts at
///
/// @return the chosen file, empty if cancelled or under QT_TESTING=1
///
/////////////////////////////////////////////////////////////////////////////
std::string cEditorCtrl::PromptForGenerateSource(const std::string& title, const std::string& defaultPath)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return "";
    }

    QString filename = QFileDialog::getOpenFileName(
        this,
        QString::fromStdString(title),
        QString::fromStdString(defaultPath),
        BuildFileFilterString(false)
    );
    return filename.toStdString();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] name of the modified document
///
/// @return the answer: Save, Don't Save or Cancel; Cancel under QT_TESTING=1
///
/////////////////////////////////////////////////////////////////////////////
cEditorCtrl::eSaveQuestion cEditorCtrl::AskSaveBeforeGenerate(const std::string& filename)
{
    const char* qtTesting = std::getenv("QT_TESTING");
    if (qtTesting != nullptr && std::strcmp(qtTesting, "1") == 0)
    {
        return SAVE_QUESTION_CANCEL;
    }

    QMessageBox box(QMessageBox::Question, "Save File",
                    QString("Save changes to %1 first?").arg(QString::fromStdString(filename)),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    box.setDefaultButton(QMessageBox::Save);
    int result = box.exec();
    if (result == QMessageBox::Save)
    {
        return SAVE_QUESTION_SAVE;
    }
    if (result == QMessageBox::Discard)
    {
        return SAVE_QUESTION_DONT_SAVE;
    }
    return SAVE_QUESTION_CANCEL;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Utilities > Generate Table of Contents: writes name.TOC and
/// name.TO1..name.TO9 next to a chosen source file.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::GenerateTOCFromFile(void)
{
    GenerateFromFile(false);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Utilities > Generate Index: writes name.IDX next to a chosen source file.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::GenerateIndexFromFile(void)
{
    GenerateFromFile(true);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  index [in] true for the index, false for the table of contents
///
/// @return nothing
///
/// @brief
/// Asks for the source file, starting at this document's file or, for an
/// untitled document, at its directory. A source with a generated file's
/// name (cTOCIndexGenerator::IsOutputName) is refused. A modified source that is this
/// document is saved first or not, as the user answers. The source is
/// loaded into a hidden editor, without the newer-backup check, that the
/// generator runs on and that is destroyed before the result is shown;
/// this editor's document is not touched. No generated file is opened;
/// after a full success the status line names the files written.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::GenerateFromFile(bool index)
{
    const std::string chooserTitle = index ? "Generate Index" : "Generate Table of Contents";
    const std::string messageTitle = index ? "Index" : "Table of Contents";

    std::string current;
    if (mFileSet)
    {
        current = (std::filesystem::path(mFileDir) / mFileName).string();
    }

    std::string source = PromptForGenerateSource(chooserTitle, mFileSet ? current : mFileDir);
    if (source.empty())
    {
        return;
    }
    if (cTOCIndexGenerator::IsOutputName(source))
    {
        ShowError(messageTitle, cTOCIndexGenerator::OutputNameMessage(source));
        return;
    }

    std::error_code ec;
    bool isCurrent = mFileSet && std::filesystem::equivalent(source, current, ec);
    if (isCurrent && mDocument != nullptr && mDocument->IsModified())
    {
        eSaveQuestion answer = AskSaveBeforeGenerate(mFileName);
        if (answer == SAVE_QUESTION_CANCEL)
        {
            return;
        }
        if (answer == SAVE_QUESTION_SAVE)
        {
            if (CurrentSavePath().empty() == true)
            {
                // A Word or RTF original is saved under a new name, which is the source
                if ((SaveAs() == false) || (CurrentSavePath().empty() == true))
                {
                    return;
                }
                source = (std::filesystem::path(mFileDir) / mFileName).string();
            }
            else
            {
                if (SaveFile(current) == false)
                {
                    return;
                }
                MarkDocumentSaved();
            }
        }
    }

    std::vector<std::string> written;
    std::vector<std::string> failed;
    bool readable = std::ifstream(source, std::ios::binary).good();
    if (readable)
    {
        cEditorCtrl generator;
        generator.mAutoSaveTimer->stop();
        generator.mRecoveryTimer->stop();
        generator.SetCheckNewerBackup(false);
        generator.SetFont(GetFont());
        generator.SetCodePage(GetCodePage());
        generator.mSpellCheckLanguage = mSpellCheckLanguage;
        generator.GetLayout()->SetHyphenationLanguage(mSpellCheckLanguage);
        if (mLayout != nullptr)
        {
            generator.SetPageSetup(mLayout->GetPageSetup());
            generator.GetLayout()->SetNoteFont(NOTE_KIND_FOOTNOTE, mLayout->GetNoteFont(NOTE_KIND_FOOTNOTE));
            generator.GetLayout()->SetNoteFont(NOTE_KIND_ENDNOTE, mLayout->GetNoteFont(NOTE_KIND_ENDNOTE));
        }

        readable = generator.LoadFile(source);
        if (readable && index)
        {
            std::string outputFile;
            std::string failedFile;
            if (cTOCIndexGenerator::GenerateIndex(&generator, source, outputFile, &failedFile))
            {
                written.push_back(outputFile);
            }
            if (failedFile.empty() == false)
            {
                failed.push_back(failedFile);
            }
        }
        else if (readable)
        {
            cTOCIndexGenerator::GenerateTOC(&generator, source, written, &failed);
        }
    }

    auto lines = [](const std::vector<std::string>& paths)
    {
        std::string text;
        for (size_t loop = 0; loop < paths.size(); loop++)
        {
            text += (loop > 0 ? "\n" : "") + paths[loop];
        }
        return text;
    };

    if (readable == false)
    {
        ShowError(messageTitle, "Cannot read\n" + source);
    }
    else if (failed.empty() == false)
    {
        std::string text = "Cannot write\n" + lines(failed);
        if (written.empty() == false)
        {
            text += "\n\nWrote:\n" + lines(written);
        }
        ShowError(messageTitle, text);
    }
    else if (written.empty())
    {
        ShowMessage(messageTitle, std::string("No ") + (index ? "index" : "table of contents") +
                                  " entries were found in\n" + source);
    }
    else
    {
        ShowMessage(messageTitle, "Wrote:\n" + lines(written));
        SetStatusMessage(cTOCIndexGenerator::WrittenStatus(written));
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  tab [in] which preferences tab to display (0=default, 1=color, 2=user, 3=screen)
///
/// @return nothing
///
/// @brief
/// Display the preferences dialog with the specified tab selected.
/// Allows user to configure colors, display options, mMeasurement units, etc.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::Preferences(void)
{
    QDialog preferences(this);

    Ui::Preferences ui;
    ui.setupUi(&preferences);

    // Set dot command display mode
    if (mAlwaysDot == true)
    {
        ui.radioButton_6->setChecked(true);
    }
    else
    {
        ui.radioButton_7->setChecked(true);
    }

    // Set flag column display mode
    if (mAlwaysFlag == true)
    {
        ui.mFlagAwlaysOn->setChecked(true);
    }
    else
    {
        ui.mFlagWithTags->setChecked(true);
    }

    // Set soft space dots
    QRadioButton* softDots[] = {ui.radioButton_3, ui.radioButton_4, ui.radioButton_5};
    softDots[cConfig::SoftDotsToIndex(mSoftSpaceDots)]->setChecked(true);

    // Set mMeasurement units
    switch (mMeasure)
    {
        case MSR_INCHES:
        {
            ui.mInches->setChecked(true);
            break;
        }

        case MSR_CENTIMETERS:
        {
            ui.mCM->setChecked(true);
            break;
        }

        default:
        {
            ui.mMM->setChecked(true);
            break;
        }
    }

    // Set UI element visibility checkboxes
    ui.mScrollBar->setChecked(mDispScrollBar);
    ui.mStyleBar->setChecked(mDispStyleBar);
    ui.mStatusLine->setChecked(mDispStatusBar);
    ui.mRulerLine->setChecked(mDispRuler);
    ui.mMenuBar->setChecked(mDispMenu);

    int ecode = preferences.exec();

    if (ecode != 0)
    {
        // Update mMeasurement units
        if (ui.mInches->isChecked())
        {
            mMeasure = MSR_INCHES;
            SetMeasurement("0i");
        }
        else if (ui.mCM->isChecked())
        {
            mMeasure = MSR_CENTIMETERS;
            SetMeasurement("0cm");
        }
        else
        {
            mMeasure = MSR_MILLIMETERS;
            SetMeasurement("0mm");
        }

        // Update dot command display
        if (ui.radioButton_6->isChecked())
        {
            mAlwaysDot = true;
            if (GetShowControls() == SHOW_ALL)
            {
                SetShowDot(true);
            }
        }
        else
        {
            mAlwaysDot = false;
            if (GetShowControls() == SHOW_DOT)
            {
                SetShowDot(false);
            }
        }
        if (SetCommandTags(GetShowControls() == SHOW_ALL) == true)
        {
            LayoutWholeDocument();
            UpdateScrollbar();
        }

        // Update flag column display
        if (ui.mFlagAwlaysOn->isChecked())
        {
            mAlwaysFlag = true;
        }
        else
        {
            mAlwaysFlag = false;
        }

        // Update soft space dots
        for (int index = 0; index < 3; index++)
        {
            if (softDots[index]->isChecked())
            {
                mSoftSpaceDots = cConfig::IndexToSoftDots(index);
            }
        }

        // Update UI element visibility
        mDispScrollBar = ui.mScrollBar->isChecked();
        mDispStyleBar = ui.mStyleBar->isChecked();
        mDispStatusBar = ui.mStatusLine->isChecked();
        mDispRuler = ui.mRulerLine->isChecked();
        mDispMenu = ui.mMenuBar->isChecked();

        // Apply display toggle changes to main window widgets
        mWordTsar->ApplyDisplaySettings() ;

        // Trigger repaint to show changes
        Repaint();
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Toggle fullscreen mode on the main window. Called by HandleSpecialKey
/// when F11 is pressed.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::ToggleFullscreen(void)
{
    if (mWordTsar != nullptr)
    {
        if (mFullScreen == false)
        {
            mFullScreen = true;
            mWordTsar->setWindowState(Qt::WindowFullScreen);
            QCoreApplication::processEvents();
        }
        else
        {
            mFullScreen = false;
            mWordTsar->setWindowState(Qt::WindowNoState);
            QCoreApplication::processEvents();
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  config [in,out] settings to fill
///
/// @return nothing
///
/// @brief
/// Writes the screen settings of the running program into config: command
/// tags, help level, dot commands, flag column, soft space dots and the
/// parts of the window that show.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::HarvestScreenSettings(cConfig& config) const
{
    config.mShowControls = (GetShowControls() == SHOW_ALL);
    config.mGuiShowHelp = mHelpLevel;
    config.mGuiShowRuler = mDispRuler;
    config.mGuiShowScrollBar = mDispScrollBar;
    config.mGuiShowStatusBar = mDispStatusBar;
    config.mGuiShowStyleBar = mDispStyleBar;
    config.mGuiShowMenu = mDispMenu;
    config.mGuiAlwaysDotCommands = mAlwaysDot;
    config.mGuiAlwaysFlagColumn = mAlwaysFlag;
    config.mGuiSoftSpaceDots = mSoftSpaceDots;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show the System Preferences dialog. Loads settings from cConfig, takes
/// the screen settings from the running program,
/// displays a 6-tab dialog, and saves changes back on OK.
/// This is separate from the existing Preferences dialog.
///
/////////////////////////////////////////////////////////////////////////////
void cEditorCtrl::SystemPreferences(void)
{
    // Skip dialog in automated testing mode
    const char* testing = std::getenv("QT_TESTING");
    if (testing && std::strcmp(testing, "1") == 0)
    {
        return;
    }

    // Load current config from disk
    cConfig config;
    config.Load();
    HarvestScreenSettings(config);

    // Create and set up dialog
    QDialog dialog(this);
    Ui::SystemPreferences ui;
    ui.setupUi(&dialog);

    // --- Populate Tab 1: General ---
    ui.mDefaultFont->setCurrentFont(QFont(QString::fromStdString(config.mDefaultFont)));
    ui.mDefaultFontSize->setValue(config.mDefaultFontSize);

    // Notes fonts: the first item is no font, notes then use the default font
    auto fillNoteFont = [](QComboBox* box, const std::string& font)
    {
        box->addItem(QObject::tr("(Default Font)"), QString());
        for (const QString& family : QFontDatabase::families())
        {
            box->addItem(family, family);
        }
        QString name = QString::fromStdString(font);
        int index = name.isEmpty() ? 0 : box->findData(name);
        if (index < 0)
        {
            box->addItem(name, name);
            index = box->count() - 1;
        }
        box->setCurrentIndex(index);
    };
    fillNoteFont(ui.mFootnoteFont, config.mFootnoteFont);
    ui.mFootnoteFontSize->setValue(config.mFootnoteFontSize);
    fillNoteFont(ui.mEndnoteFont, config.mEndnoteFont);
    ui.mEndnoteFontSize->setValue(config.mEndnoteFontSize);

    // Measurement: read from in-memory state (set by LoadConfig and ^OB Preferences)
    eMeasurement storedUnit = cConfig::MeasurementUnit(GetMeasurement());
    if (storedUnit == MSR_CENTIMETERS)
    {
        ui.mMeasurement->setCurrentIndex(1);  // Centimeters
    }
    else if (storedUnit == MSR_MILLIMETERS)
    {
        ui.mMeasurement->setCurrentIndex(2);  // Millimeters
    }
    else
    {
        ui.mMeasurement->setCurrentIndex(0);  // Inches
    }

    ui.mCodePage->setCurrentIndex(config.mCodePage);
    ui.mShowControls->setChecked(config.mShowControls);

    if (config.mDefaultFormat == "rtf")
    {
        ui.mDefaultFormat->setCurrentIndex(1);
    }
    else
    {
        ui.mDefaultFormat->setCurrentIndex(0);
    }

    ui.mDefaultDirectory->setText(QString::fromStdString(config.mDefaultDirectory));

    // Browse button for default directory
    QObject::connect(ui.mBrowseDir, &QPushButton::clicked, [&]()
    {
        QString dir = QFileDialog::getExistingDirectory(&dialog, "Select Default Directory",
            ui.mDefaultDirectory->text());
        if (!dir.isEmpty())
        {
            ui.mDefaultDirectory->setText(dir);
        }
    });

    // --- Populate Tab 2: Editor ---
    ui.mAutoSaveInterval->setValue(config.mAutoSaveInterval);
    ui.mCaretBlinkRate->setValue(config.mCaretBlinkRate);
    ui.mInputMode->setCurrentIndex(config.mInputMode);
    ui.mSpellCheckDotCommands->setChecked(config.mSpellCheckDotCommands);
    ui.mSpellCheckLanguage->setText(QString::fromStdString(config.mSpellCheckLanguage));

    // --- Populate Tab 3: Page Setup ---
    // Determine unit suffix based on mMeasurement selection
    char unitChar = 'i';
    int measIdx = ui.mMeasurement->currentIndex();
    if (measIdx == 1)
    {
        unitChar = 'c';
    }
    else if (measIdx == 2)
    {
        unitChar = 'm';
    }

    ui.mPaperWidth->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mPaperWidth, unitChar)));
    ui.mPaperHeight->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mPaperHeight, unitChar)));
    ui.mLeftMargin->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mLeftMargin, unitChar)));
    ui.mRightMargin->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mRightMargin, unitChar)));
    ui.mTopMargin->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mTopMargin, unitChar)));
    ui.mBottomMargin->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mBottomMargin, unitChar)));
    ui.mHeaderMargin->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mHeaderMargin, unitChar)));
    ui.mFooterMargin->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mFooterMargin, unitChar)));
    ui.mPageOffsetOdd->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mPageOffsetOdd, unitChar)));
    ui.mPageOffsetEven->setText(QString::fromStdString(cConfig::FormatMeasurement(config.mPageOffsetEven, unitChar)));

    // Refresh Page Setup fields when mMeasurement combo changes. A field
    // without a unit is in the unit selected before the change.
    char fieldUnit = unitChar;
    QObject::connect(ui.mMeasurement, QOverload<int>::of(&QComboBox::currentIndexChanged),
        [&](int idx)
    {
        char uc = 'i';
        if (idx == 1)
        {
            uc = 'c';
        }
        else if (idx == 2)
        {
            uc = 'm';
        }

        // Parse current field text to twips, re-format in new unit
        auto convert = [uc, &fieldUnit](QLineEdit* field)
        {
            COORD_T twips = cConfig::ParseMeasurement(field->text().toStdString().c_str(), fieldUnit);
            field->setText(QString::fromStdString(cConfig::FormatMeasurement(twips, uc)));
        };

        convert(ui.mPaperWidth);
        convert(ui.mPaperHeight);
        convert(ui.mLeftMargin);
        convert(ui.mRightMargin);
        convert(ui.mTopMargin);
        convert(ui.mBottomMargin);
        convert(ui.mHeaderMargin);
        convert(ui.mFooterMargin);
        convert(ui.mPageOffsetOdd);
        convert(ui.mPageOffsetEven);
        fieldUnit = uc;
    });

    ui.mLandscape->setChecked(config.mLandscape);

    // --- Populate Tab 4: Colors ---
    // Helper to set button background to show current color
    auto setButtonColor = [](QPushButton* btn, const sRGB& c)
    {
        btn->setStyleSheet(QString("background-color: rgb(%1, %2, %3);").arg(c.r).arg(c.g).arg(c.b));
        btn->setProperty("colorR", c.r);
        btn->setProperty("colorG", c.g);
        btn->setProperty("colorB", c.b);
    };

    // Helper to update a preview label with fg+bg from two buttons
    auto updatePreview = [](QLabel* lbl, QPushButton* fgBtn, QPushButton* bgBtn)
    {
        int fgR = fgBtn->property("colorR").toInt();
        int fgG = fgBtn->property("colorG").toInt();
        int fgB = fgBtn->property("colorB").toInt();
        int bgR = bgBtn->property("colorR").toInt();
        int bgG = bgBtn->property("colorG").toInt();
        int bgB = bgBtn->property("colorB").toInt();
        lbl->setStyleSheet(QString("color: rgb(%1,%2,%3); background-color: rgb(%4,%5,%6); padding: 2px;")
            .arg(fgR).arg(fgG).arg(fgB).arg(bgR).arg(bgG).arg(bgB));
    };

    // Helper to read RGB from a color button as "r,g,b" string
    auto btnRGB = [](QPushButton* btn)
    {
        return QString("%1,%2,%3")
            .arg(btn->property("colorR").toInt())
            .arg(btn->property("colorG").toInt())
            .arg(btn->property("colorB").toInt());
    };

    // Helper to build a styled div line for the editor preview
    // fg and bg are "r,g,b" strings
    auto previewDiv = [](const QString& fg, const QString& bg, const QString& text)
    {
        return QString("<div style=\"font-family:monospace; padding:2px; color:rgb(%1); background-color:rgb(%2);\">%3</div>")
            .arg(fg, bg, text);
    };

    // Helper to build an inline span with fg+bg colors
    auto previewSpan = [](const QString& fg, const QString& bg, const QString& text)
    {
        return QString("<span style=\"color:rgb(%1); background-color:rgb(%2);\">%3</span>")
            .arg(fg, bg, text);
    };

    // Build and display the composite editor preview panel
    auto updateEditorPreview = [&]()
    {
        // Read current colors from buttons
        QString textFg   = btnRGB(ui.mColorText);
        QString textBg   = btnRGB(ui.mColorBackground);
        QString hlFg     = btnRGB(ui.mColorHighlightFg);
        QString hlBg     = btnRGB(ui.mColorHighlight);
        QString dotFg    = btnRGB(ui.mColorDotFg);
        QString dotBg    = btnRGB(ui.mColorDot);
        QString blockFg  = btnRGB(ui.mColorBlockFg);
        QString blockBg  = btnRGB(ui.mColorBlock);
        QString cmtFg    = btnRGB(ui.mColorCommentFg);
        QString cmtBg    = btnRGB(ui.mColorComment);
        QString errFg    = btnRGB(ui.mColorErrorFg);
        QString errBg    = btnRGB(ui.mColorError);
        QString unkFg    = btnRGB(ui.mColorUnknownFg);
        QString unkBg    = btnRGB(ui.mColorUnknown);
        QString niFg     = btnRGB(ui.mColorNotImplementedFg);
        QString niBg     = btnRGB(ui.mColorNotImplemented);
        QString srchFg   = btnRGB(ui.mColorSearchFg);
        QString srchBg   = btnRGB(ui.mColorSearch);
        QString statFg   = btnRGB(ui.mColorStatusBarFg);
        QString statBg   = btnRGB(ui.mColorStatusBarBg);
        QString helpFg   = btnRGB(ui.mColorHelpPanelFg);
        QString helpBg   = btnRGB(ui.mColorHelpPanelBg);
        QString keyFg    = btnRGB(ui.mColorHelpKeyFg);
        QString keyBg    = btnRGB(ui.mColorHelpKeyBg);
        QString rulerFg  = btnRGB(ui.mColorRulerFg);
        QString rulerBg  = btnRGB(ui.mColorRulerBg);

        QString html;

        // Status bar
        html += previewDiv(statFg, statBg,
            "Body Text | TNR 12 | B I U &nbsp; | L C R J &nbsp;&nbsp;&nbsp; Pg 1 Ln 1 Col 1");

        // Help panel with keystroke highlights
        html += previewDiv(helpFg, helpBg,
            previewSpan(keyFg, keyBg, "^J") + " help &nbsp; " +
            previewSpan(keyFg, keyBg, "^KD") + " done &nbsp; " +
            previewSpan(keyFg, keyBg, "^KS") + " save &nbsp; " +
            previewSpan(keyFg, keyBg, "^KQ") + " quit");

        // Ruler
        html += previewDiv(rulerFg, rulerBg,
            "&#9500;&#9472;&#9472;&#9472;&#9654;&#9472;&#9472;&#9472;&#9654;&#9472;&#9472;&#9472;"
            "&#9654;&#9472;&#9472;&#9472;&#9654;&#9472;&#9472;&#9472;&#9654;&#9472;&#9472;&#9472;"
            "&#9654;&#9472;&#9472;&#9472;&#9654;&#9472;&#9472;&#9472;&#9654;&#9472;&#9472;&#9472;"
            "&#9654;&#9472;&#9472;&#9472;&#9508;");

        // Normal text
        html += previewDiv(textFg, textBg,
            "The quick brown fox jumps over the lazy dog.");

        // Control codes inline
        html += previewDiv(textFg, textBg,
            "Use " + previewSpan(hlFg, hlBg, "B") + "bold" + previewSpan(hlFg, hlBg, "B") +
            " and " + previewSpan(hlFg, hlBg, "Y") + "italic" + previewSpan(hlFg, hlBg, "Y") +
            " text.");

        // Dot command
        html += previewDiv(dotFg, dotBg, ".LH 12");

        // Comment
        html += previewDiv(cmtFg, cmtBg, ".. This is a comment line");

        // Block selection
        html += previewDiv(blockFg, blockBg,
            "This line is selected as a block.");

        // Error
        html += previewDiv(errFg, errBg, ".XX error in dot command");

        // Unknown
        html += previewDiv(unkFg, unkBg, ".ZZ unknown dot command");

        // Not implemented
        html += previewDiv(niFg, niBg, ".TC not implemented dot command");

        // Search result
        html += previewDiv(textFg, textBg,
            "Found: " + previewSpan(srchFg, srchBg, "search result") + " in document.");

        ui.mColorPreview->setText(html);
    };

    // Helper to connect a color button to a color picker dialog with change callback
    auto connectColorButton = [&](QPushButton* btn, QWidget* parent, std::function<void()> onChange = nullptr)
    {
        QObject::connect(btn, &QPushButton::clicked, [btn, parent, onChange]()
        {
            QColor initial(btn->property("colorR").toInt(),
                           btn->property("colorG").toInt(),
                           btn->property("colorB").toInt());
            QColor chosen = QColorDialog::getColor(initial, parent, "Choose Color");
            if (chosen.isValid())
            {
                btn->setStyleSheet(QString("background-color: rgb(%1, %2, %3);")
                    .arg(chosen.red()).arg(chosen.green()).arg(chosen.blue()));
                btn->setProperty("colorR", chosen.red());
                btn->setProperty("colorG", chosen.green());
                btn->setProperty("colorB", chosen.blue());
                if (onChange)
                {
                    onChange();
                }
            }
        });
    };

    // Editor colors -- foreground + background
    setButtonColor(ui.mColorText, config.mGuiForeground);
    setButtonColor(ui.mColorBackground, config.mGuiBackground);
    setButtonColor(ui.mColorHighlightFg, config.mGuiHighlightForeground);
    setButtonColor(ui.mColorHighlight, config.mGuiHighlightBackground);
    setButtonColor(ui.mColorDotFg, config.mGuiDotForeground);
    setButtonColor(ui.mColorDot, config.mGuiDotBackground);
    setButtonColor(ui.mColorBlockFg, config.mGuiBlockForeground);
    setButtonColor(ui.mColorBlock, config.mGuiBlockBackground);
    setButtonColor(ui.mColorCommentFg, config.mGuiCommentForeground);
    setButtonColor(ui.mColorComment, config.mGuiCommentBackground);
    setButtonColor(ui.mColorErrorFg, config.mGuiErrorForeground);
    setButtonColor(ui.mColorError, config.mGuiErrorBackground);
    setButtonColor(ui.mColorUnknownFg, config.mGuiUnknownForeground);
    setButtonColor(ui.mColorUnknown, config.mGuiUnknownBackground);
    setButtonColor(ui.mColorNotImplementedFg, config.mGuiNotImplementedForeground);
    setButtonColor(ui.mColorNotImplemented, config.mGuiNotImplementedBackground);
    setButtonColor(ui.mColorSearchFg, config.mGuiSearchForeground);
    setButtonColor(ui.mColorSearch, config.mGuiSearchBackground);

    // Screen colors -- foreground + background
    setButtonColor(ui.mColorStatusBarFg, config.mGuiStatusBarForeground);
    setButtonColor(ui.mColorStatusBarBg, config.mGuiStatusBarBackground);
    setButtonColor(ui.mColorHelpPanelFg, config.mGuiHelpPanelForeground);
    setButtonColor(ui.mColorHelpPanelBg, config.mGuiHelpPanelBackground);
    setButtonColor(ui.mColorHelpKeyFg, config.mGuiHelpPanelKeystrokeForeground);
    setButtonColor(ui.mColorHelpKeyBg, config.mGuiHelpPanelKeystrokeBackground);
    setButtonColor(ui.mColorRulerFg, config.mGuiRulerForeground);
    setButtonColor(ui.mColorRulerBg, config.mGuiRulerBackground);

    // Create preview labels and connect color buttons with per-row onChange callbacks
    // Each row has fg button, bg button, preview label, and grid row number
    struct ColorRow
    {
        QPushButton* fgBtn;
        QPushButton* bgBtn;
        int gridRow;
    };

    ColorRow colorRows[] = {
        // Editor colors (rows 2-10)
        { ui.mColorText,             ui.mColorBackground,     2  },
        { ui.mColorHighlightFg,      ui.mColorHighlight,      3  },
        { ui.mColorDotFg,            ui.mColorDot,            4  },
        { ui.mColorBlockFg,          ui.mColorBlock,          5  },
        { ui.mColorCommentFg,        ui.mColorComment,        6  },
        { ui.mColorErrorFg,          ui.mColorError,          7  },
        { ui.mColorUnknownFg,        ui.mColorUnknown,        8  },
        { ui.mColorNotImplementedFg, ui.mColorNotImplemented, 9  },
        { ui.mColorSearchFg,         ui.mColorSearch,         10 },
        // Screen colors (rows 12-15)
        { ui.mColorStatusBarFg,      ui.mColorStatusBarBg,    12 },
        { ui.mColorHelpPanelFg,      ui.mColorHelpPanelBg,    13 },
        { ui.mColorHelpKeyFg,        ui.mColorHelpKeyBg,      14 },
        { ui.mColorRulerFg,          ui.mColorRulerBg,        15 },
    };

    // Array to hold preview labels for palette-apply refresh
    constexpr int NUM_COLOR_ROWS = 13;
    QLabel* previewLabels[NUM_COLOR_ROWS];

    for (int i = 0; i < NUM_COLOR_ROWS; ++i)
    {
        // Create preview label
        QLabel* preview = new QLabel("Sample");
        preview->setMinimumSize(60, 24);
        preview->setAlignment(Qt::AlignCenter);
        ui.colorsGrid->addWidget(preview, colorRows[i].gridRow, 3);
        previewLabels[i] = preview;

        // Wire fg+bg buttons with onChange that updates this preview
        QPushButton* fgBtn = colorRows[i].fgBtn;
        QPushButton* bgBtn = colorRows[i].bgBtn;
        auto onChangeCallback = [preview, fgBtn, bgBtn, &updatePreview, &updateEditorPreview]()
        {
            updatePreview(preview, fgBtn, bgBtn);
            updateEditorPreview();
        };
        connectColorButton(fgBtn, &dialog, onChangeCallback);
        connectColorButton(bgBtn, &dialog, onChangeCallback);

        // Set initial preview from populated button colors
        updatePreview(preview, fgBtn, bgBtn);
    }

    // Set initial editor preview from populated button colors
    updateEditorPreview();

    // Palette selector -- built-in + custom palettes
    auto builtInPalettes = cConfig::GetGUIPalettes();
    auto customPalettes = cConfig::LoadCustomGUIPalettes();

    // Combined list for indexing (built-in first, then custom)
    std::vector<sGUIPalette> allPalettes;
    allPalettes.insert(allPalettes.end(), builtInPalettes.begin(), builtInPalettes.end());
    allPalettes.insert(allPalettes.end(), customPalettes.begin(), customPalettes.end());

    // Populate combo: (Custom) then built-in then separator then custom
    ui.mPaletteCombo->addItem("(Custom)");
    for (const auto& pal : builtInPalettes)
    {
        ui.mPaletteCombo->addItem(QString::fromStdString(pal.name));
    }
    if (!customPalettes.empty())
    {
        ui.mPaletteCombo->insertSeparator(ui.mPaletteCombo->count());
        for (const auto& pal : customPalettes)
        {
            ui.mPaletteCombo->addItem(QString::fromStdString(pal.name));
        }
    }

    int builtInCount = static_cast<int>(builtInPalettes.size());

    // Auto-detect current palette: compare config colors against all palettes
    auto matchesRGB = [](sRGB a, sRGB b)
    {
        return a.r == b.r && a.g == b.g && a.b == b.b;
    };

    for (size_t pi = 0; pi < allPalettes.size(); ++pi)
    {
        const auto& pal = allPalettes[pi];
        bool match = true;

        // Editor colors (9 FG+BG pairs)
        match = match && matchesRGB(config.mGuiBackground, pal.background);
        match = match && matchesRGB(config.mGuiForeground, pal.foreground);
        match = match && matchesRGB(config.mGuiHighlightBackground, pal.highlightBackground);
        match = match && matchesRGB(config.mGuiHighlightForeground, pal.highlightForeground);
        match = match && matchesRGB(config.mGuiDotBackground, pal.dotBackground);
        match = match && matchesRGB(config.mGuiDotForeground, pal.dotForeground);
        match = match && matchesRGB(config.mGuiBlockBackground, pal.blockBackground);
        match = match && matchesRGB(config.mGuiBlockForeground, pal.blockForeground);
        match = match && matchesRGB(config.mGuiCommentBackground, pal.commentBackground);
        match = match && matchesRGB(config.mGuiCommentForeground, pal.commentForeground);
        match = match && matchesRGB(config.mGuiErrorBackground, pal.errorBackground);
        match = match && matchesRGB(config.mGuiErrorForeground, pal.errorForeground);
        match = match && matchesRGB(config.mGuiUnknownBackground, pal.unknownBackground);
        match = match && matchesRGB(config.mGuiUnknownForeground, pal.unknownForeground);
        match = match && matchesRGB(config.mGuiNotImplementedBackground, pal.notImplementedBackground);
        match = match && matchesRGB(config.mGuiNotImplementedForeground, pal.notImplementedForeground);
        match = match && matchesRGB(config.mGuiSearchBackground, pal.searchBackground);
        match = match && matchesRGB(config.mGuiSearchForeground, pal.searchForeground);

        // Screen colors (4 FG+BG pairs)
        match = match && matchesRGB(config.mGuiStatusBarForeground, pal.statusBarForeground);
        match = match && matchesRGB(config.mGuiStatusBarBackground, pal.statusBarBackground);
        match = match && matchesRGB(config.mGuiHelpPanelForeground, pal.helpPanelForeground);
        match = match && matchesRGB(config.mGuiHelpPanelBackground, pal.helpPanelBackground);
        match = match && matchesRGB(config.mGuiHelpPanelKeystrokeForeground, pal.helpPanelKeystrokeForeground);
        match = match && matchesRGB(config.mGuiHelpPanelKeystrokeBackground, pal.helpPanelKeystrokeBackground);
        match = match && matchesRGB(config.mGuiRulerForeground, pal.rulerForeground);
        match = match && matchesRGB(config.mGuiRulerBackground, pal.rulerBackground);

        if (match)
        {
            // Map allPalettes index to combo index
            // Combo layout: 0=(Custom), 1..builtInCount=built-in, separator, custom...
            int comboIdx;
            if (static_cast<int>(pi) < builtInCount)
            {
                comboIdx = static_cast<int>(pi) + 1;  // +1 for "(Custom)" at index 0
            }
            else
            {
                // Custom palettes: skip (Custom) + built-in + separator
                comboIdx = static_cast<int>(pi) + 2;  // +1 for "(Custom)" + 1 for separator
            }
            ui.mPaletteCombo->setCurrentIndex(comboIdx);
            break;
        }
    }

    // Shared palette-apply logic: load selected palette into all color buttons and previews
    auto applySelectedPalette = [&]()
    {
        int idx = ui.mPaletteCombo->currentIndex();
        if (idx <= 0)
        {
            return;  // "(Custom)" selected
        }

        // Map combo index to allPalettes index
        // Layout: 0=(Custom), 1..builtInCount=built-in, separator, custom...
        int paletteIdx;
        if (idx <= builtInCount)
        {
            // Built-in palette (indices 1..builtInCount maps to allPalettes 0..builtInCount-1)
            paletteIdx = idx - 1;
        }
        else
        {
            // Custom palette (skip separator item)
            paletteIdx = idx - 2;  // -1 for "(Custom)", -1 for separator
        }

        if (paletteIdx < 0 || paletteIdx >= static_cast<int>(allPalettes.size()))
        {
            return;
        }
        const sGUIPalette& pal = allPalettes[paletteIdx];

        // Apply editor colors
        setButtonColor(ui.mColorText, pal.foreground);
        setButtonColor(ui.mColorBackground, pal.background);
        setButtonColor(ui.mColorHighlightFg, pal.highlightForeground);
        setButtonColor(ui.mColorHighlight, pal.highlightBackground);
        setButtonColor(ui.mColorDotFg, pal.dotForeground);
        setButtonColor(ui.mColorDot, pal.dotBackground);
        setButtonColor(ui.mColorBlockFg, pal.blockForeground);
        setButtonColor(ui.mColorBlock, pal.blockBackground);
        setButtonColor(ui.mColorCommentFg, pal.commentForeground);
        setButtonColor(ui.mColorComment, pal.commentBackground);
        setButtonColor(ui.mColorErrorFg, pal.errorForeground);
        setButtonColor(ui.mColorError, pal.errorBackground);
        setButtonColor(ui.mColorUnknownFg, pal.unknownForeground);
        setButtonColor(ui.mColorUnknown, pal.unknownBackground);
        setButtonColor(ui.mColorNotImplementedFg, pal.notImplementedForeground);
        setButtonColor(ui.mColorNotImplemented, pal.notImplementedBackground);
        setButtonColor(ui.mColorSearchFg, pal.searchForeground);
        setButtonColor(ui.mColorSearch, pal.searchBackground);

        // Apply screen colors
        setButtonColor(ui.mColorStatusBarFg, pal.statusBarForeground);
        setButtonColor(ui.mColorStatusBarBg, pal.statusBarBackground);
        setButtonColor(ui.mColorHelpPanelFg, pal.helpPanelForeground);
        setButtonColor(ui.mColorHelpPanelBg, pal.helpPanelBackground);
        setButtonColor(ui.mColorHelpKeyFg, pal.helpPanelKeystrokeForeground);
        setButtonColor(ui.mColorHelpKeyBg, pal.helpPanelKeystrokeBackground);
        setButtonColor(ui.mColorRulerFg, pal.rulerForeground);
        setButtonColor(ui.mColorRulerBg, pal.rulerBackground);

        // Refresh all per-row preview labels and the editor preview
        for (int i = 0; i < NUM_COLOR_ROWS; ++i)
        {
            updatePreview(previewLabels[i], colorRows[i].fgBtn, colorRows[i].bgBtn);
        }
        updateEditorPreview();
    };

    // Apply palette button
    QObject::connect(ui.mApplyPalette, &QPushButton::clicked, applySelectedPalette);

    // Auto-apply palette when dropdown selection changes
    QObject::connect(ui.mPaletteCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
        [&](int) { applySelectedPalette(); });

    // --- Populate Tab 5: Display ---
    // Help level 0-3 (WS4 manual's "Help levels"); combo index == level.
    ui.mShowHelp->setCurrentIndex(std::clamp(config.mGuiShowHelp, 0, 4));

    ui.mShowRuler->setChecked(config.mGuiShowRuler);
    ui.mShowScrollBar->setChecked(config.mGuiShowScrollBar);
    ui.mShowStatusBar->setChecked(config.mGuiShowStatusBar);
    ui.mShowStyleBar->setChecked(config.mGuiShowStyleBar);
    ui.mShowMenu->setChecked(config.mGuiShowMenu);
    // Set flag column display mode
    if (config.mGuiAlwaysFlagColumn)
    {
        ui.mFlagAlwaysOn->setChecked(true) ;
    }
    else
    {
        ui.mFlagWithTags->setChecked(true) ;
    }

    // Set dot command display mode
    if (config.mGuiAlwaysDotCommands)
    {
        ui.mDotAlwaysOn->setChecked(true) ;
    }
    else
    {
        ui.mDotWithTags->setChecked(true) ;
    }

    // Set soft space dots
    QRadioButton* softDots[] = {ui.mSoftSpaceAlwaysOn, ui.mSoftSpaceAlwaysOff, ui.mSoftSpaceWithTags};
    softDots[cConfig::SoftDotsToIndex(config.mGuiSoftSpaceDots)]->setChecked(true);

    // --- Populate Tab 6: User ---
    ui.mShortName->setText(QString::fromStdString(config.mShortName));
    ui.mLongName->setText(QString::fromStdString(config.mLongName));

    // Helper: read RGB from a color button's properties
    auto readButtonColor = [](QPushButton* btn) -> sRGB
    {
        return { static_cast<short>(btn->property("colorR").toInt()),
                 static_cast<short>(btn->property("colorG").toInt()),
                 static_cast<short>(btn->property("colorB").toInt()) };
    };

    // Save Theme button: build palette from current buttons and save to file
    QObject::connect(ui.mSaveTheme, &QPushButton::clicked, [&]()
    {
        // Ask user for theme name
        bool ok = false;
        QString themeName = QInputDialog::getText(&dialog, "Save Theme",
            "Theme name:", QLineEdit::Normal, "", &ok);

        if (!ok || themeName.trimmed().isEmpty())
        {
            return;
        }

        // Reject if name matches a built-in palette
        for (const auto& pal : builtInPalettes)
        {
            if (pal.name == themeName.toStdString())
            {
                QMessageBox::warning(&dialog, "Save Theme",
                    "Cannot overwrite built-in palette \"" + themeName + "\".");
                return;
            }
        }

        // Build palette from current button colors
        sGUIPalette newPal;
        newPal.name = themeName.toStdString();
        newPal.foreground                    = readButtonColor(ui.mColorText);
        newPal.background                    = readButtonColor(ui.mColorBackground);
        newPal.highlightForeground           = readButtonColor(ui.mColorHighlightFg);
        newPal.highlightBackground           = readButtonColor(ui.mColorHighlight);
        newPal.dotForeground                 = readButtonColor(ui.mColorDotFg);
        newPal.dotBackground                 = readButtonColor(ui.mColorDot);
        newPal.blockForeground               = readButtonColor(ui.mColorBlockFg);
        newPal.blockBackground               = readButtonColor(ui.mColorBlock);
        newPal.commentForeground             = readButtonColor(ui.mColorCommentFg);
        newPal.commentBackground             = readButtonColor(ui.mColorComment);
        newPal.errorForeground               = readButtonColor(ui.mColorErrorFg);
        newPal.errorBackground               = readButtonColor(ui.mColorError);
        newPal.unknownForeground             = readButtonColor(ui.mColorUnknownFg);
        newPal.unknownBackground             = readButtonColor(ui.mColorUnknown);
        newPal.notImplementedForeground      = readButtonColor(ui.mColorNotImplementedFg);
        newPal.notImplementedBackground      = readButtonColor(ui.mColorNotImplemented);
        newPal.searchForeground              = readButtonColor(ui.mColorSearchFg);
        newPal.searchBackground              = readButtonColor(ui.mColorSearch);
        newPal.statusBarForeground           = readButtonColor(ui.mColorStatusBarFg);
        newPal.statusBarBackground           = readButtonColor(ui.mColorStatusBarBg);
        newPal.helpPanelForeground           = readButtonColor(ui.mColorHelpPanelFg);
        newPal.helpPanelBackground           = readButtonColor(ui.mColorHelpPanelBg);
        newPal.helpPanelKeystrokeForeground  = readButtonColor(ui.mColorHelpKeyFg);
        newPal.helpPanelKeystrokeBackground  = readButtonColor(ui.mColorHelpKeyBg);
        newPal.rulerForeground               = readButtonColor(ui.mColorRulerFg);
        newPal.rulerBackground               = readButtonColor(ui.mColorRulerBg);

        // Save to file
        cConfig::SaveCustomGUIPalette(newPal);

        // Refresh the combo box
        customPalettes = cConfig::LoadCustomGUIPalettes();
        allPalettes.clear();
        allPalettes.insert(allPalettes.end(), builtInPalettes.begin(), builtInPalettes.end());
        allPalettes.insert(allPalettes.end(), customPalettes.begin(), customPalettes.end());

        // Block signals during combo rebuild to avoid spurious palette-apply calls
        ui.mPaletteCombo->blockSignals(true);
        ui.mPaletteCombo->clear();
        ui.mPaletteCombo->addItem("(Custom)");
        for (const auto& pal : builtInPalettes)
        {
            ui.mPaletteCombo->addItem(QString::fromStdString(pal.name));
        }
        if (!customPalettes.empty())
        {
            ui.mPaletteCombo->insertSeparator(ui.mPaletteCombo->count());
            for (const auto& pal : customPalettes)
            {
                ui.mPaletteCombo->addItem(QString::fromStdString(pal.name));
            }
        }

        // Select the newly saved palette
        int newIdx = ui.mPaletteCombo->findText(themeName);
        if (newIdx >= 0)
        {
            ui.mPaletteCombo->setCurrentIndex(newIdx);
        }
        ui.mPaletteCombo->blockSignals(false);
    });

    // --- Show dialog ---
    int ecode = dialog.exec();

    if (ecode != 0)
    {
        // --- Read back Tab 1: General ---
        config.mDefaultFont = ui.mDefaultFont->currentFont().family().toStdString();
        config.mDefaultFontSize = ui.mDefaultFontSize->value();
        config.mFootnoteFont = ui.mFootnoteFont->currentData().toString().toStdString();
        config.mFootnoteFontSize = ui.mFootnoteFontSize->value();
        config.mEndnoteFont = ui.mEndnoteFont->currentData().toString().toStdString();
        config.mEndnoteFontSize = ui.mEndnoteFontSize->value();

        int newMeasIdx = ui.mMeasurement->currentIndex();
        if (newMeasIdx == 0)
        {
            config.mMeasurement = "0i";
        }
        else if (newMeasIdx == 1)
        {
            config.mMeasurement = "0cm";
        }
        else
        {
            config.mMeasurement = "0mm";
        }

        config.mCodePage = ui.mCodePage->currentIndex();
        config.mShowControls = ui.mShowControls->isChecked();

        if (ui.mDefaultFormat->currentIndex() == 1)
        {
            config.mDefaultFormat = "rtf";
        }
        else
        {
            config.mDefaultFormat = "ws";
        }

        config.mDefaultDirectory = ui.mDefaultDirectory->text().toStdString();

        // --- Read back Tab 2: Editor ---
        config.mAutoSaveInterval = ui.mAutoSaveInterval->value();
        config.mCaretBlinkRate = ui.mCaretBlinkRate->value();
        config.mInputMode = ui.mInputMode->currentIndex();
        config.mSpellCheckDotCommands = ui.mSpellCheckDotCommands->isChecked();
        config.mSpellCheckLanguage = ui.mSpellCheckLanguage->text().toStdString();

        // --- Read back Tab 3: Page Setup ---
        // a page measurement without a unit is in the selected measurement unit
        char measUnit = 'i';
        if (newMeasIdx == 1)
        {
            measUnit = 'c';
        }
        else if (newMeasIdx == 2)
        {
            measUnit = 'm';
        }
        config.mPaperWidth = cConfig::ParseMeasurement(ui.mPaperWidth->text().toStdString().c_str(), measUnit);
        config.mPaperHeight = cConfig::ParseMeasurement(ui.mPaperHeight->text().toStdString().c_str(), measUnit);
        config.mLeftMargin = cConfig::ParseMeasurement(ui.mLeftMargin->text().toStdString().c_str(), measUnit);
        config.mRightMargin = cConfig::ParseMeasurement(ui.mRightMargin->text().toStdString().c_str(), measUnit);
        config.mTopMargin = cConfig::ParseMeasurement(ui.mTopMargin->text().toStdString().c_str(), measUnit);
        config.mBottomMargin = cConfig::ParseMeasurement(ui.mBottomMargin->text().toStdString().c_str(), measUnit);
        config.mHeaderMargin = cConfig::ParseMeasurement(ui.mHeaderMargin->text().toStdString().c_str(), measUnit);
        config.mFooterMargin = cConfig::ParseMeasurement(ui.mFooterMargin->text().toStdString().c_str(), measUnit);
        config.mPageOffsetOdd = cConfig::ParseMeasurement(ui.mPageOffsetOdd->text().toStdString().c_str(), measUnit);
        config.mPageOffsetEven = cConfig::ParseMeasurement(ui.mPageOffsetEven->text().toStdString().c_str(), measUnit);
        config.mLandscape = ui.mLandscape->isChecked();

        // --- Read back Tab 4: Colors ---
        // (readButtonColor lambda is defined above, before dialog.exec())

        // Editor colors -- foreground + background
        config.mGuiForeground = readButtonColor(ui.mColorText);
        config.mGuiBackground = readButtonColor(ui.mColorBackground);
        config.mGuiHighlightForeground = readButtonColor(ui.mColorHighlightFg);
        config.mGuiHighlightBackground = readButtonColor(ui.mColorHighlight);
        config.mGuiDotForeground = readButtonColor(ui.mColorDotFg);
        config.mGuiDotBackground = readButtonColor(ui.mColorDot);
        config.mGuiBlockForeground = readButtonColor(ui.mColorBlockFg);
        config.mGuiBlockBackground = readButtonColor(ui.mColorBlock);
        config.mGuiCommentForeground = readButtonColor(ui.mColorCommentFg);
        config.mGuiCommentBackground = readButtonColor(ui.mColorComment);
        config.mGuiErrorForeground = readButtonColor(ui.mColorErrorFg);
        config.mGuiErrorBackground = readButtonColor(ui.mColorError);
        config.mGuiUnknownForeground = readButtonColor(ui.mColorUnknownFg);
        config.mGuiUnknownBackground = readButtonColor(ui.mColorUnknown);
        config.mGuiNotImplementedForeground = readButtonColor(ui.mColorNotImplementedFg);
        config.mGuiNotImplementedBackground = readButtonColor(ui.mColorNotImplemented);
        config.mGuiSearchForeground = readButtonColor(ui.mColorSearchFg);
        config.mGuiSearchBackground = readButtonColor(ui.mColorSearch);

        // Screen colors -- foreground + background
        config.mGuiStatusBarForeground = readButtonColor(ui.mColorStatusBarFg);
        config.mGuiStatusBarBackground = readButtonColor(ui.mColorStatusBarBg);
        config.mGuiHelpPanelForeground = readButtonColor(ui.mColorHelpPanelFg);
        config.mGuiHelpPanelBackground = readButtonColor(ui.mColorHelpPanelBg);
        config.mGuiHelpPanelKeystrokeForeground = readButtonColor(ui.mColorHelpKeyFg);
        config.mGuiHelpPanelKeystrokeBackground = readButtonColor(ui.mColorHelpKeyBg);
        config.mGuiRulerForeground = readButtonColor(ui.mColorRulerFg);
        config.mGuiRulerBackground = readButtonColor(ui.mColorRulerBg);

        // --- Read back Tab 5: Display ---
        config.mGuiShowHelp = ui.mShowHelp->currentIndex();

        config.mGuiShowRuler = ui.mShowRuler->isChecked();
        config.mGuiShowScrollBar = ui.mShowScrollBar->isChecked();
        config.mGuiShowStatusBar = ui.mShowStatusBar->isChecked();
        config.mGuiShowStyleBar = ui.mShowStyleBar->isChecked();
        config.mGuiShowMenu = ui.mShowMenu->isChecked();
        config.mGuiAlwaysDotCommands = ui.mDotAlwaysOn->isChecked() ;
        config.mGuiAlwaysFlagColumn = ui.mFlagAlwaysOn->isChecked() ;
        for (int index = 0; index < 3; index++)
        {
            if (softDots[index]->isChecked())
            {
                config.mGuiSoftSpaceDots = cConfig::IndexToSoftDots(index);
            }
        }

        // --- Read back Tab 6: User ---
        config.mShortName = ui.mShortName->text().toStdString();
        config.mLongName = ui.mLongName->text().toStdString();

        // Save to disk
        config.Save();

        // Apply input mode change (swaps handler, menu provider, rebuilds menus)
        if (mWordTsar)
        {
            eInputMode newMode = static_cast<eInputMode>(config.mInputMode);
            mWordTsar->OnInputModeChanged(newMode);
        }

        // Apply to live editor state
        mAlwaysDot = config.mGuiAlwaysDotCommands;
        if (SetCommandTags(config.mShowControls) == true)
        {
            LayoutWholeDocument();
            UpdateScrollbar();
        }

        mHelpLevel = std::clamp(config.mGuiShowHelp, 0, 4);
        mHelpDisplay = (mHelpLevel == 3) ? HELP_MAIN : HELP_NONE;
        SetMeasurement(config.mMeasurement);
        SetPageSetup(config.GetPageSetup());
        SetCodePage(static_cast<eCodePage>(config.mCodePage));
        mSpellCheckLanguage = config.mSpellCheckLanguage;
        if (mLayout != nullptr)
        {
            mLayout->SetHyphenationLanguage(mSpellCheckLanguage);
            mLayout->SetNoteFont(NOTE_KIND_FOOTNOTE, config.GetFootnoteFontDescriptor().value_or(""));
            mLayout->SetNoteFont(NOTE_KIND_ENDNOTE, config.GetEndnoteFontDescriptor().value_or(""));
        }
        mSpellCheckDotCommands = config.mSpellCheckDotCommands;
        mCaretBlinkRate = config.mCaretBlinkRate;
        SetAutoSaveInterval(config.mAutoSaveInterval);
        mDefaultFormat = config.mDefaultFormat;
        mShortName = config.mShortName;
        mLongName = config.mLongName;

        // Only an untitled document moves to the default folder
        if (!mFileSet && !config.mDefaultDirectory.empty())
        {
            mFileDir = config.mDefaultDirectory;
        }

        // Apply display flags
        mDispRuler = config.mGuiShowRuler;
        mDispScrollBar = config.mGuiShowScrollBar;
        mDispStatusBar = config.mGuiShowStatusBar;
        mDispStyleBar = config.mGuiShowStyleBar;
        mDispMenu = config.mGuiShowMenu;
        mAlwaysFlag = config.mGuiAlwaysFlagColumn;
        mSoftSpaceDots = config.mGuiSoftSpaceDots;

        // Apply colors
        auto toQColor = [](sRGB c) { return QColor(c.r, c.g, c.b); };
        auto toQColorA = [](sRGB c, int a) { return QColor(c.r, c.g, c.b, a); };

        SetBGroundColour(toQColor(config.mGuiBackground));
        SetTextColour(toQColor(config.mGuiForeground));
        SetHighlightColour(toQColorA(config.mGuiHighlightBackground, 127));
        SetDotColour(toQColorA(config.mGuiDotBackground, 190));
        SetBlockColour(toQColorA(config.mGuiBlockBackground, 190));
        SetCommentColour(toQColorA(config.mGuiCommentBackground, 190));
        SetErrorColour(toQColorA(config.mGuiErrorBackground, 190));
        SetUnknownColour(toQColorA(config.mGuiUnknownBackground, 190));
        SetNotImplementedColour(toQColorA(config.mGuiNotImplementedBackground, 190));
        SetSearchColour(toQColorA(config.mGuiSearchBackground, 75));

        // Editor overlay foreground colors (opaque)
        SetHighlightFgColour(toQColor(config.mGuiHighlightForeground));
        SetDotFgColour(toQColor(config.mGuiDotForeground));
        SetCommentFgColour(toQColor(config.mGuiCommentForeground));
        SetErrorFgColour(toQColor(config.mGuiErrorForeground));
        SetUnknownFgColour(toQColor(config.mGuiUnknownForeground));
        SetNotImplementedFgColour(toQColor(config.mGuiNotImplementedForeground));

        // Tell the main window to update display settings and screen colors
        if (mWordTsar)
        {
            mWordTsar->ApplyDisplaySettings();
            mWordTsar->ApplyScreenColors();
        }

        Repaint();

        // Propagate color changes to sibling editor (reveal codes pane)
        if (mSiblingEditor != nullptr)
        {
            cEditorCtrl* sibling = static_cast<cEditorCtrl*>(mSiblingEditor);

            // Background and overlay colors
            sibling->SetBGroundColour(toQColor(config.mGuiBackground));
            sibling->SetTextColour(toQColor(config.mGuiForeground));
            sibling->SetHighlightColour(toQColorA(config.mGuiHighlightBackground, 127));
            sibling->SetDotColour(toQColorA(config.mGuiDotBackground, 190));
            sibling->SetBlockColour(toQColorA(config.mGuiBlockBackground, 190));
            sibling->SetCommentColour(toQColorA(config.mGuiCommentBackground, 190));
            sibling->SetErrorColour(toQColorA(config.mGuiErrorBackground, 190));
            sibling->SetUnknownColour(toQColorA(config.mGuiUnknownBackground, 190));
            sibling->SetNotImplementedColour(toQColorA(config.mGuiNotImplementedBackground, 190));
            sibling->SetSearchColour(toQColorA(config.mGuiSearchBackground, 75));

            // Foreground colors
            sibling->SetHighlightFgColour(toQColor(config.mGuiHighlightForeground));
            sibling->SetDotFgColour(toQColor(config.mGuiDotForeground));
            sibling->SetCommentFgColour(toQColor(config.mGuiCommentForeground));
            sibling->SetErrorFgColour(toQColor(config.mGuiErrorForeground));
            sibling->SetUnknownFgColour(toQColor(config.mGuiUnknownForeground));
            sibling->SetNotImplementedFgColour(toQColor(config.mGuiNotImplementedForeground));

            sibling->Repaint();
        }
    }
}
