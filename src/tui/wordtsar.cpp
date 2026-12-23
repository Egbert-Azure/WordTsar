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

#include "wordtsar.h"
#include "editor/editorctrl.h"
#include "editor/editorview.h"
#include "dialogs/dialogs.h"
#include "src/input/wordtsarinput.h"

#include "src/tui/wordstartui/src/screen.h"
#include "src/tui/wordstartui/src/theme.h"
#include "src/tui/wordstartui/src/terminaldriver.h"
#include "src/tui/wordstartui/src/dialog.h"
#include "src/tui/wordstartui/src/tuidefs.h"
#include "src/tui/wordstartui/src/checkbox.h"
#include "src/tui/wordstartui/src/button.h"
#include "src/tui/wordstartui/src/label.h"
#include "src/tui/wordstartui/src/dropdown.h"

#include "src/core/include/version.h"
#include "src/core/include/utils.h"
#include "src/core/generate/tocindexgenerator.h"
#include "src/core/layout/layoutbase.h"
#include "src/core/layout/layoutstructs.h"
#include "src/core/document/document.h"
#include "src/core/utils/config.h"
#include "src/tui/wordstartui/src/listbox.h"
#include "src/tui/wordstartui/src/utf8helper.h"
#include "src/tui/print/tuiprintout.h"

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <unistd.h>

using wordstartui::cScreen;
using wordstartui::cTheme;
using wordstartui::cTerminalDriver;
using wordstartui::sInputEvent;
using wordstartui::sRect;
using wordstartui::sStyle;
using wordstartui::sColor;

namespace
{

// Set by the SIGTERM/SIGHUP/SIGINT handler; the terminal driver raises SIGHUP
// when the terminal is lost. The frame loop and the modal loops poll it; the
// emergency save runs in normal context (the handler stays async-signal-safe).
volatile sig_atomic_t gShutdownPending = 0;

void EmergencySignalHandler(int /*sig*/)
{
    gShutdownPending = 1;
}

// Status message for a menu entry or letter WordTsar does not implement.
const char* const kNotAvailableMessage = "Not available in WordTsar";

// Text wrapped at spaces into lines of at most width columns; a word wider
// than width is cut.
std::vector<std::string> WrapToWidth(const std::string& text, int width)
{
    std::vector<std::string> lines;
    if (width < 1)
    {
        return lines;
    }

    std::string line;
    size_t start = 0;
    while (start <= text.size())
    {
        size_t end = text.find(' ', start);
        if (end == std::string::npos)
        {
            end = text.size();
        }
        std::string word = wordstartui::cUtf8Helper::FitWidth(text.substr(start, end - start), width);
        std::string joined = line.empty() ? word : (line + " " + word);
        if ((line.empty() == false) && (wordstartui::cUtf8Helper::TextWidth(joined) > width))
        {
            lines.push_back(line);
            line = word;
        }
        else
        {
            line = joined;
        }
        start = end + 1;
    }
    if (line.empty() == false)
    {
        lines.push_back(line);
    }
    return lines;
}

struct sOpeningItem
{
    char key;           // typed hotkey
    const char* label;
    bool enabled;
    eOpeningAction action;
};

// The WordStar 7 opening menu: the left column (kOpeningLeftCount rows), the
// right column (kOpeningRightCount rows), then WordTsar's own entries, which
// are drawn in the bottom border of the menu box and answer their letters at
// help levels 0 to 3 only. F1 (help) is drawn below the left column and handled
// as a function key (see DrawOpeningPanel / HandleOpeningKey).
const sOpeningItem kOpeningItems[] =
{
    // Left column -- 9 rows, matches real WS7 exactly.
    { 'D',  "open a document",        true,  eOpeningAction::OPEN_DOCUMENT },
    { 'S',  "speed write (new file)", true,  eOpeningAction::SPEED_WRITE },
    { 'N',  "open a nondocument",     false, eOpeningAction::OPEN_NONDOCUMENT },
    { 'P',  "print a file",           true,  eOpeningAction::PRINT_FILE },
    { '\\', "fax",                    false, eOpeningAction::FAX },
    { 'K',  "print from keyboard",    false, eOpeningAction::PRINT_FROM_KEYBOARD },
    { 'I',  "index a document",       true,  eOpeningAction::INDEX_DOCUMENT },
    { 'T',  "table of contents",      true,  eOpeningAction::TABLE_OF_CONTENTS },
    { 'X',  "exit WordTsar",          true,  eOpeningAction::EXIT },

    // Right column -- 10 rows, matches real WS7 exactly.
    { 'L', "change drive/directory", true,  eOpeningAction::CHANGE_DIRECTORY },
    { 'C', "protect/unprotect a file", false, eOpeningAction::PROTECT_UNPROTECT },
    { 'E', "rename a file",          false, eOpeningAction::RENAME_FILE },
    { 'O', "copy a file",            false, eOpeningAction::COPY_FILE },
    { 'Y', "delete a file",          false, eOpeningAction::DELETE_FILE },
    { 'F', "turn directory off",     false, eOpeningAction::TURN_DIRECTORY_OFF },
    { 'M', "macros",                 false, eOpeningAction::MACROS },
    { 'R', "run a DOS command",      false, eOpeningAction::RUN_COMMAND },
    { 'A', "additional",             false, eOpeningAction::ADDITIONAL },
    { '?', "display status",         true,  eOpeningAction::DISPLAY_STATUS },

    // WordTsar's own entries.
    { 'G', "recent files",           true,  eOpeningAction::RECENT_FILES },
    { 'V', "preferences",            true,  eOpeningAction::PREFERENCES },
    { 'W', "about WordTsar",         true,  eOpeningAction::ABOUT },
};

constexpr int kOpeningLeftCount = 9;
constexpr int kOpeningRightCount = 10;
constexpr int kOpeningOwnFirst = kOpeningLeftCount + kOpeningRightCount;
constexpr int kOpeningCount = 22;

// True if a typed letter belongs to a disabled Opening item.
bool IsUnavailableOpeningKey(char typed)
{
    const int upper = std::toupper(static_cast<unsigned char>(typed));
    for (int item = 0; item < kOpeningOwnFirst; ++item)
    {
        const sOpeningItem& entry = kOpeningItems[item];
        if ((entry.enabled == false) &&
            (std::toupper(static_cast<unsigned char>(entry.key)) == upper))
        {
            return true;
        }
    }
    return false;
}

}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Construct the application, its editor control, and the editor view.
///
/////////////////////////////////////////////////////////////////////////////
cWSWordTsar::cWSWordTsar(void)
{
    mEditor = new cWSEditorCtrl();
    mEditor->SetMacroKeySink(&mMacroSink);
    mView = new cWSEditorView(mEditor);
    mMenuInput = new cWordStarInput(mEditor);
    mRows = 24;
    mCols = 80;
    mMode = APP_STARTUP;
    mBrowser.SetWordStarLayout(true);
    mHaveFileArg = false;
    mStartupSystemKnown = false;
    mShowStartupScreen = true;
    mStartupDuration = std::chrono::milliseconds(1500);
    mStartupTiming = false;
    mDropTypeAhead = false;
    mOpeningBrowserFocus = false;
    mOpeningListActive = false;
    mOpeningWantPrint = false;
    mOpeningWantTOC = false;
    mOpeningWantIndex = false;
    mShowTitle = true;
    mShowMenu = true;
    mShowTopStatus = true;
    mShowRuler = true;
    mShowBottomStatus = true;
    mLastHelpMode = HELP_NONE;
    mHelpModeChangedAt = std::chrono::steady_clock::now();
    mLastAutoSave = std::chrono::steady_clock::now();
    mLastRecovery = mLastAutoSave;
    mCapsApplied = false;
    mEmergencySaving = false;
    mBusyFrame = 0;
    mTopStatusRow = -1;
    mBottomStatusRow = -1;
    mModeClickStart = 0;
    mModeClickEnd = 0;
    mPageClickStart = 0;
    mPageClickEnd = 0;

    mTitleFg = wordstartui::MakeRgb(0, 0, 170);
    mTitleBg = wordstartui::MakeRgb(170, 170, 170);
    mStatusFg = wordstartui::MakeRgb(0, 0, 170);
    mStatusBg = wordstartui::MakeRgb(170, 170, 170);
    mRulerFg = wordstartui::MakeRgb(170, 170, 170);
    mRulerBg = wordstartui::MakeRgb(170, 170, 170);
    mHelpFg = wordstartui::MakeRgb(0, 0, 34);
    mHelpBg = wordstartui::MakeRgb(170, 170, 170);
    mHelpKeyFg = wordstartui::MakeRgb(0, 0, 180);
    mHelpKeyBg = wordstartui::MakeRgb(170, 170, 170);

    BuildOpeningMenus();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Release the view and editor control.
///
/////////////////////////////////////////////////////////////////////////////
cWSWordTsar::~cWSWordTsar(void)
{
    // Persist the session settings on normal exit (crashes call exit() and skip
    // this, which is intentional).
    if (mEditor != nullptr)
    {
        WriteConfig();
    }
    cTUIPrintout::RemovePreviews();

    delete mNoteView;
    delete mNoteMenuInput;
    delete mView;
    delete mEditor;
    delete mMenuInput;
}

#ifdef WORDTSAR_TUI_TEST_HOOKS
/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] file to load
///
/// @return nothing
///
/// @brief
/// Test-only: load a file the way the command line and the Opening screen do.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::TestOpenFromOpening(const std::string& path)
{
    mFilename = path;
    mEditor->LoadFile(mFilename);
}

int cWSWordTsar::TestCaretRow(void) const
{
    return (mNoteView != nullptr) ? mNoteView->GetCaretRow() : mView->GetCaretRow();
}
#endif

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int argc [in] argument count
/// @param  char* argv[] [in] argument values
///
/// @return process exit code
///
/// @brief
/// Load an optional file from the command line, build the menu, and run the
/// wordstartui event loop (startup screen, then opening menu or editor).
///
/////////////////////////////////////////////////////////////////////////////
int cWSWordTsar::Run(int argc, char* argv[])
{
    mEditor->SetDialogHost(this);
    mEditor->SetPreferencesHook([this](void) { OpenPreferences(); });
    mEditor->SetMacroKeyHook([this](void)
    {
        ActiveView()->EnsureCaretVisible();
        CheckCommandSignals();
    });

    // Load persisted settings and apply them before opening any file.
    cConfig startupConfig;
    startupConfig.Load();
    ApplyConfig(startupConfig, true, true);

    // Preferences default font; without one the editor keeps Courier New 12.
    // The relayout refreshes the editor's cached column width.
    std::optional<std::string> defaultFont = startupConfig.GetDefaultFontDescriptor();
    if (defaultFont)
    {
        mEditor->SetFont(*defaultFont);
        mEditor->LayoutDocument(true);
    }

    StartSession(argc, argv);

    // Save the document if the app is killed or the terminal closes. The
    // handler only sets a flag; OnAfterDraw performs the actual save. Installed
    // with sigaction after chillout's crash handlers (which claim SIGTERM) so
    // this takes over those signals for a graceful save instead of a crash dump.
    struct sigaction sa;
    std::memset(&sa, 0, sizeof(sa));
    sa.sa_handler = EmergencySignalHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);

    int result = cTuiApplication::Run();

    // A termination signal broke the loop: save the document now that the loop
    // has stopped and the terminal is restored. mEmergencySaving suppresses the
    // load-progress UI so the save does not draw to the closed terminal.
    if (gShutdownPending != 0)
    {
        mEmergencySaving = true;
        mEditor->EmergencySaveFile(const_cast<char*>("terminated by signal"));
    }

    return result;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int argc [in] argument count
/// @param  char* argv[] [in] argument values
///
/// @return nothing
///
/// @brief
/// Take the file name from the command line and build the menus. With Show
/// startup screen on, the startup screen comes first and the file opens
/// when it ends; otherwise the file opens now, or the Opening screen shows.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::StartSession(int argc, char* argv[])
{
    if (argc > 1)
    {
        mFilename = argv[1];
        mHaveFileArg = true;
    }

    mPendingRecovery = (recoveryfile::List().empty() == false);

    BuildMenus();

    if (mShowStartupScreen == true)
    {
        if (mStartupSystemKnown == false)
        {
            mStartupSystem = abouttext::QuerySystemInfo();
            mStartupSystemKnown = true;
        }
        mStartupTiming = false;
        SetMode(APP_STARTUP);
        return;
    }

    EndStartupScreen();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// End the startup screen once mStartupDuration has passed since its first
/// frame.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::TickStartupScreen(void)
{
    if ((mMode != APP_STARTUP) || (mStartupTiming == false))
    {
        return;
    }

    if ((std::chrono::steady_clock::now() - mStartupShownAt) >= mStartupDuration)
    {
        EndStartupScreen();
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Leave the startup screen: open the command-line file in the editor, or
/// show the Opening screen. With recovery files to offer, the Opening
/// screen shows and OnAfterDraw() opens the file after the offer. After a
/// startup screen, input that follows the file opening without a pause is
/// dropped.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::EndStartupScreen(void)
{
    // The recovery dialog needs the terminal: OnAfterDraw() offers the
    // recovery files, then opens the command-line file
    if (mPendingRecovery == true)
    {
        SetMode(APP_OPENING);
        return;
    }

    if (mHaveFileArg == true)
    {
        SetMode(APP_EDITOR);
        mEditor->LoadFile(mFilename);
        mEditor->RelayoutAndRedraw();
        mDropTypeAhead = mShowStartupScreen;
    }
    else
    {
        SetMode(APP_OPENING);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Once the startup screen has ended: offers the recovery files left
/// behind, then opens the command-line file unless a document was
/// recovered.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OfferStartupRecovery(void)
{
    if ((mPendingRecovery == false) || (mMode == APP_STARTUP))
    {
        return;
    }
    mPendingRecovery = false;

    if (mEditor->StartupRecovery() == true)
    {
        SetMode(APP_EDITOR);
        if (mHaveFileArg == true)
        {
            mEditor->SetStatusMessage("A document was recovered, so " + mFilename + " was not opened.", false, 300);
        }
        mEditor->RelayoutAndRedraw();
    }
    else if (mHaveFileArg == true)
    {
        SetMode(APP_EDITOR);
        mEditor->LoadFile(mFilename);
        mEditor->RelayoutAndRedraw();
    }
}

// =========================================================================
// iWSDialogHost
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @return true once the terminal is open; with the test modal counter on,
///         always true
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::HostCanRunModal(void)
{
#ifdef WORDTSAR_TUI_TEST_HOOKS
    if (mTestCountModals == true)
    {
        return true;
    }
#endif
    return HasTerminal();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cDialog& dialog [in,out] the dialog to run
///
/// @return nothing
///
/// @brief
/// Run a plain dialog modally over the editor until it reports a result.
/// A termination signal or a lost terminal ends it and the application.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::HostRunModal(wordstartui::cDialog& dialog)
{
#ifdef WORDTSAR_TUI_TEST_HOOKS
    if (mTestCountModals == true)
    {
        mTestModalCount = mTestModalCount + 1;
        mTestModalScreen.Resize(mRows, mCols);
        dialog.Draw(mTestModalScreen, GetTheme());
        dialog.SetResult(mTestAcceptModals ? wordstartui::DIALOG_RESULT_OK : wordstartui::DIALOG_RESULT_CANCEL);
        return;
    }
#endif

    // No terminal yet: the dialog is cancelled
    if (HasTerminal() == false)
    {
        dialog.SetResult(wordstartui::DIALOG_RESULT_CANCEL);
        return;
    }

    dialog.FocusForRun();

    RunModalLoop(
        [this, &dialog](cScreen& screen, const cTheme& theme)
        {
            if (gShutdownPending != 0)
            {
                Quit();
            }
            Draw(screen, theme);
            dialog.Draw(screen, theme);
        },
        [&dialog](const sInputEvent& event)
        {
            dialog.HandleEvent(event);
            return dialog.GetResult() == wordstartui::DIALOG_RESULT_NONE;
        });
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  draw [in] frame drawer
/// @param  handle [in] event handler (returns false to close)
///
/// @return nothing
///
/// @brief
/// Run a custom modal (non-cDialog) over the editor. A termination signal
/// or a lost terminal ends it and the application.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::HostRunModalRaw(
    const std::function<void(cScreen&, const cTheme&)>& draw,
    const std::function<bool(const sInputEvent&)>& handle)
{
#ifdef WORDTSAR_TUI_TEST_HOOKS
    if (mTestCountModals == true)
    {
        mTestModalCount = mTestModalCount + 1;
        if (mTestAcceptModals == true)
        {
            wordstartui::sInputEvent enter{};
            enter.type = wordstartui::INPUT_TYPE_SPECIAL;
            enter.special = wordstartui::SPECIAL_KEY_ENTER;
            handle(enter);
        }
        return;
    }
#endif

    // No terminal yet: the modal closes unanswered
    if (HasTerminal() == false)
    {
        return;
    }

    // Redraw the editor/opening background (with the menu closed) each frame so
    // custom modals never show a stale frame -- e.g. an open menu pull-down
    // left behind when a menu item launched the dialog.
    RunModalLoop(
        [this, &draw](cScreen& screen, const cTheme& theme)
        {
            if (gShutdownPending != 0)
            {
                Quit();
            }
            Draw(screen, theme);
            draw(screen, theme);
        },
        handle);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the application theme
///
/// @brief
/// Expose the theme so dialogs can style their widgets.
///
/////////////////////////////////////////////////////////////////////////////
const cTheme& cWSWordTsar::HostTheme(void)
{
    return GetTheme();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the current terminal size (rows, cols)
///
/// @brief
/// Report the screen geometry so dialogs can be centred.
///
/////////////////////////////////////////////////////////////////////////////
wordstartui::sTerminalSize cWSWordTsar::HostScreenSize(void)
{
    wordstartui::sTerminalSize size;
    size.rows = mRows;
    size.cols = mCols;
    return size;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the terminal's color capabilities
///
/// @brief
/// Report the cached terminal color capabilities so dialogs can pick a default
/// color depth.
///
/////////////////////////////////////////////////////////////////////////////
wordstartui::sTerminalCapabilities cWSWordTsar::HostCapabilities(void)
{
    return mCapabilities;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  const std::string& message [in] progress message (the filename)
/// @param  int percent [in] progress 0..100
///
/// @return nothing
///
/// @brief
/// Paint the load-progress overlay on top of the editor and flush it. Called
/// synchronously from the editor's FileIOProgress during a blocking load.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::HostShowLoadProgress(const std::string& message, int percent)
{
    if (mEmergencySaving == true)
    {
        return;
    }

    mLoadProgress.SetTitle("Loading");
    mLoadProgress.SetMessage(message);
    mLoadProgress.SetPercent(percent);

    PresentFrame(
        [this](cScreen& screen, const cTheme& theme)
        {
            Draw(screen, theme);
            mLoadProgress.Draw(screen, theme);
        });
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Remove the load-progress overlay by repainting the editor without it.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::HostHideLoadProgress(void)
{
    if (mEmergencySaving == true)
    {
        return;
    }

    PresentFrame(
        [this](cScreen& screen, const cTheme& theme)
        {
            Draw(screen, theme);
        });
}

// =========================================================================
// Command injection
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int controlCode [in] WordStar control prefix (e.g. CTRL_K)
/// @param  char follow [in] the follow-up key completing the command
///
/// @return nothing
///
/// @brief
/// Fire a two-key WordStar command through the dedicated menu input handler,
/// exactly as if the user had typed it in WordStar mode. Used by the menu bar
/// so a menu item always runs the real WordStar command regardless of the
/// user's selected keyboard mode (mMenuInput is never swapped by
/// SetInputMode()), and never collides with a chord the user has half-typed
/// on the real, active mEditor->GetInput().
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::InjectChord(int controlCode, char follow)
{
    cWordStarInput* input = MenuInput();
    input->HandleKey(static_cast<char>(controlCode), false, false);
    input->HandleKey(follow, false, false);

    ActiveView()->EnsureCaretVisible();

    CheckCommandSignals();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int controlCode [in] a single WordStar control key
///
/// @return nothing
///
/// @brief
/// Fire a single-key WordStar command through the dedicated menu input
/// handler (see InjectChord).
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::InjectControl(int controlCode)
{
    MenuInput()->HandleKey(static_cast<char>(controlCode), false, false);

    ActiveView()->EnsureCaretVisible();

    CheckCommandSignals();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  char follow [in] the key after ^O N
///
/// @brief
/// Fire a ^O N note command through the menu input handler (see
/// InjectChord).
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::InjectNoteKey(char follow)
{
    cWordStarInput* input = MenuInput();
    input->HandleKey(static_cast<char>(CTRL_O), false, false);
    input->HandleKey('n', false, false);
    input->HandleKey(follow, false, false);

    ActiveView()->EnsureCaretVisible();

    CheckCommandSignals();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Keeps the view and menu input handler in step with the note editor of
/// mEditor: made when a note opens, deleted once it has closed.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::SyncNotePane(void)
{
    cWSEditorCtrl* pane = dynamic_cast<cWSEditorCtrl*>(mEditor->GetNoteEditor());
    if (pane == mNoteEditor)
    {
        return;
    }

    delete mNoteView;
    mNoteView = nullptr;
    delete mNoteMenuInput;
    mNoteMenuInput = nullptr;
    mNoteEditor = pane;
    mNoteTextRows = 0;

    if (pane != nullptr)
    {
        pane->SetTerminalSize(mRows, mCols);
        mNoteView = new cWSEditorView(pane);
        mNoteView->SetShowScrollbar(mShowScrollBar);

        // Full width until the next draw places the pane
        int offset = 0;
        int cols = mCols;
        GetEditorHorizontalExtent(offset, cols);
        sRect bounds;
        bounds.row = 0;
        bounds.col = offset;
        bounds.rows = std::max(1, mRows / 3);
        bounds.cols = cols;
        mNoteView->SetBounds(bounds);
        mNoteMenuInput = new cWordStarInput(pane);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the editor menus act on: the note editor while a note is open,
///         otherwise the main editor
///
/////////////////////////////////////////////////////////////////////////////
cWSEditorCtrl* cWSWordTsar::Active(void)
{
    SyncNotePane();
    return (mNoteEditor != nullptr) ? mNoteEditor : mEditor;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the view of Active()
///
/////////////////////////////////////////////////////////////////////////////
cWSEditorView* cWSWordTsar::ActiveView(void)
{
    SyncNotePane();
    return (mNoteView != nullptr) ? mNoteView : mView;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the WordStar input handler for menu commands of Active()
///
/////////////////////////////////////////////////////////////////////////////
cWordStarInput* cWSWordTsar::MenuInput(void)
{
    SyncNotePane();
    return (mNoteMenuInput != nullptr) ? mNoteMenuInput : mMenuInput;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Writes an open note into the document before a command that replaces
/// or closes the document.
///
/// @return false if the note stays open (the code page warning was
///         declined, or the note cannot be written); the command then stops
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::KeepOpenNote(void)
{
    if (mEditor->IsNoteOpen() == true)
    {
        mEditor->CloseNote(true);
    }
    SyncNotePane();
    return mEditor->IsNoteOpen() == false;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// After a command runs, act on editor signals: quit (^KX) or return to the
/// opening menu (^KQ abandon, ^KD save and close).
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::CheckCommandSignals(void)
{
    if (mEditor->QuitRequested() == true)
    {
        Quit();
        return;
    }

    if (mEditor->ReturnToOpeningRequested() == true)
    {
        mEditor->ClearReturnToOpening();
        mFilename.clear();
        mOpeningBrowserFocus = false;
        mOpeningListActive = false;
        mBrowser.SetDirectory(mBrowser.GetCurrentDirectory());
        SetMode(APP_OPENING);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show the Preferences dialog: on-screen chrome toggles and measurement units.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OpenPreferences(void)
{
    cConfig config;
    config.Load();
    HarvestScreenSettings(config);

    wordstartui::sTerminalSize size = HostScreenSize();

    sRect rect;
    rect.rows = 18;
    rect.cols = 46;
    rect.row = (size.rows - rect.rows) / 2;
    rect.col = (size.cols - rect.cols) / 2;
    if (rect.row < 0)
    {
        rect.row = 0;
    }
    if (rect.col < 0)
    {
        rect.col = 0;
    }

    wordstartui::cDialog dialog(rect, "Preferences");

    auto addToggle = [&](int offset, const std::string& label, bool on) -> wordstartui::cCheckBox*
    {
        wordstartui::eTriState state = wordstartui::TRI_STATE_OFF;
        if (on == true)
        {
            state = wordstartui::TRI_STATE_ON;
        }

        sRect cr;
        cr.row = rect.row + offset;
        cr.col = rect.col + 3;
        cr.rows = 1;
        cr.cols = 38;

        std::unique_ptr<wordstartui::cCheckBox> box =
            std::make_unique<wordstartui::cCheckBox>(cr, label, state);
        wordstartui::cCheckBox* ptr = box.get();
        dialog.AddWidget(std::move(box));
        return ptr;
    };

    wordstartui::cCheckBox* cbFlag = addToggle(1, "Always show flag column", config.mTuiAlwaysFlagColumn);
    wordstartui::cCheckBox* cbDot = addToggle(2, "Always show dot commands", config.mTuiAlwaysDotCommands);
    wordstartui::cCheckBox* cbScroll = addToggle(3, "Show scroll bar", config.mTuiShowScrollBar);
    wordstartui::cCheckBox* cbTitle = addToggle(4, "Show title bar", config.mTuiShowTitleBar);
    wordstartui::cCheckBox* cbMenu = addToggle(5, "Show menu bar", config.mTuiShowMenu);
    wordstartui::cCheckBox* cbStyle = addToggle(6, "Show style bar", config.mTuiShowStyleBar);
    wordstartui::cCheckBox* cbRuler = addToggle(7, "Show ruler", config.mTuiShowRuler);
    wordstartui::cCheckBox* cbStatus = addToggle(8, "Show status bar", config.mTuiShowStatusBar);

    sRect lr;
    lr.row = rect.row + 10;
    lr.col = rect.col + 3;
    lr.rows = 1;
    lr.cols = 14;
    dialog.AddWidget(std::make_unique<wordstartui::cLabel>(lr, "Measurement:"));

    sRect dr;
    dr.row = rect.row + 10;
    dr.col = rect.col + 17;
    dr.rows = 1;
    dr.cols = 16;
    std::unique_ptr<wordstartui::cDropdown> drop = std::make_unique<wordstartui::cDropdown>(dr);
    drop->SetItems({"Inches", "Centimeters", "Millimeters"});

    int measureIndex = 0;
    eMeasurement storedUnit = cConfig::MeasurementUnit(config.mMeasurement);
    if (storedUnit == MSR_MILLIMETERS)
    {
        measureIndex = 2;
    }
    else if (storedUnit == MSR_CENTIMETERS)
    {
        measureIndex = 1;
    }
    drop->SetSelectedIndex(measureIndex);
    wordstartui::cDropdown* dropPtr = drop.get();
    dialog.AddWidget(std::move(drop));

    sRect slr;
    slr.row = rect.row + 12;
    slr.col = rect.col + 3;
    slr.rows = 1;
    slr.cols = 17;
    dialog.AddWidget(std::make_unique<wordstartui::cLabel>(slr, "Soft space dots:"));

    sRect sdr;
    sdr.row = rect.row + 12;
    sdr.col = rect.col + 20;
    sdr.rows = 1;
    sdr.cols = 22;
    std::unique_ptr<wordstartui::cDropdown> softDrop = std::make_unique<wordstartui::cDropdown>(sdr);
    softDrop->SetItems({"Always on", "Always off", "With command tags"});
    softDrop->SetSelectedIndex(cConfig::SoftDotsToIndex(config.mTuiSoftSpaceDots));
    wordstartui::cDropdown* softDropPtr = softDrop.get();
    dialog.AddWidget(std::move(softDrop));

    sRect okr;
    okr.row = rect.row + 14;
    okr.col = rect.col + 9;
    okr.rows = 1;
    okr.cols = 10;
    dialog.AddWidget(std::make_unique<wordstartui::cButton>(okr, "OK", [&dialog](void)
    {
        dialog.SetResult(wordstartui::DIALOG_RESULT_OK);
    }));

    sRect cnr;
    cnr.row = rect.row + 14;
    cnr.col = rect.col + 23;
    cnr.rows = 1;
    cnr.cols = 12;
    dialog.AddWidget(std::make_unique<wordstartui::cButton>(cnr, "Cancel", [&dialog](void)
    {
        dialog.SetResult(wordstartui::DIALOG_RESULT_CANCEL);
    }));

    HostRunModal(dialog);

    if (dialog.GetResult() != wordstartui::DIALOG_RESULT_OK)
    {
        return;
    }

    config.mTuiAlwaysFlagColumn = (cbFlag->GetState() == wordstartui::TRI_STATE_ON);
    config.mTuiAlwaysDotCommands = (cbDot->GetState() == wordstartui::TRI_STATE_ON);
    config.mTuiSoftSpaceDots = cConfig::IndexToSoftDots(softDropPtr->GetSelectedIndex());
    config.mTuiShowScrollBar = (cbScroll->GetState() == wordstartui::TRI_STATE_ON);
    config.mTuiShowTitleBar = (cbTitle->GetState() == wordstartui::TRI_STATE_ON);
    config.mTuiShowMenu = (cbMenu->GetState() == wordstartui::TRI_STATE_ON);
    config.mTuiShowStyleBar = (cbStyle->GetState() == wordstartui::TRI_STATE_ON);
    config.mTuiShowRuler = (cbRuler->GetState() == wordstartui::TRI_STATE_ON);
    config.mTuiShowStatusBar = (cbStatus->GetState() == wordstartui::TRI_STATE_ON);

    int index = dropPtr->GetSelectedIndex();
    if (index == 2)
    {
        config.mMeasurement = "0mm";
    }
    else if (index == 1)
    {
        config.mMeasurement = "0cm";
    }
    else
    {
        config.mMeasurement = "0i";
    }

    // Apply to the live app + editor and persist.
    const eShowControl shown = mEditor->GetShowControls();
    ApplyConfig(config, false, false);
    if (mEditor->GetShowControls() != shown)
    {
        mEditor->RelayoutAndRedraw();
    }
    config.Save();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  config [in] loaded configuration
/// @param  applyColors [in] true to set the editor colors as well
/// @param  applyDirectory [in] true to go to the default directory as well
///
/// @return nothing
///
/// @brief
/// Apply configuration to the editor colors, chrome visibility, and settings.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::ApplyConfig(cConfig& config, bool applyColors, bool applyDirectory)
{
    mShowTitle = config.mTuiShowTitleBar;
    mShowMenu = config.mTuiShowMenu;
    mShowTopStatus = config.mTuiShowStyleBar;
    mShowRuler = config.mTuiShowRuler;
    mShowBottomStatus = config.mTuiShowStatusBar;
    mShowScrollBar = config.mTuiShowScrollBar;
    mView->SetShowScrollbar(mShowScrollBar);
    if (mNoteView != nullptr)
    {
        mNoteView->SetShowScrollbar(mShowScrollBar);
    }
    mEditor->SetCenterView(config.mTuiCenterView);
    mShowStartupScreen = config.mTuiShowStartupScreen;

    mEditor->SetMeasurement(config.mMeasurement);
    mEditor->SetPageSetup(config.GetPageSetup());
    mEditor->SetCodePage(static_cast<eCodePage>(config.mCodePage));
    mEditor->SetInputMode(static_cast<eInputMode>(config.mInputMode));
    mEditor->mAlwaysDot = config.mTuiAlwaysDotCommands;
    mEditor->SetCommandTags(config.mShowControls);
    mEditor->mAlwaysFlag = config.mTuiAlwaysFlagColumn;
    mEditor->mHelpLevel = std::clamp(config.mTuiShowHelp, 0, 4);
    mEditor->SetHelpDisplay((mEditor->mHelpLevel == 3) ? HELP_MAIN : HELP_NONE);

    // Shared [editor]/[user] settings (match the GUI's ReadConfig).
    mEditor->mSpellCheckLanguage = config.mSpellCheckLanguage;
    if (mEditor->GetLayout() != nullptr)
    {
        mEditor->GetLayout()->SetHyphenationLanguage(config.mSpellCheckLanguage);
        mEditor->GetLayout()->SetNoteFont(NOTE_KIND_FOOTNOTE, config.GetFootnoteFontDescriptor().value_or(""));
        mEditor->GetLayout()->SetNoteFont(NOTE_KIND_ENDNOTE, config.GetEndnoteFontDescriptor().value_or(""));
    }
    mEditor->mSpellCheckDotCommands = config.mSpellCheckDotCommands;
    mEditor->mCaretBlinkRate = config.mCaretBlinkRate;
    mEditor->mAutoSaveIntervalSec = config.mAutoSaveInterval;
    mEditor->mDefaultFormat = config.mDefaultFormat;
    if (applyDirectory == true)
    {
        // The Default Directory preference, or the directory ws was
        // started from when it is empty. Only an untitled document moves
        // to it.
        std::error_code ec;
        std::string startDir = config.mDefaultDirectory.empty() == false
            ? config.mDefaultDirectory
            : std::filesystem::current_path(ec).string();
        if (startDir.empty() == true)
        {
            startDir = cEditorBase::DefaultFileDir();
        }
        if (mEditor->mFileSet == false)
        {
            mEditor->mFileDir = startDir;
        }
        mBrowser.SetDirectory(startDir);
    }
    mEditor->mShortName = config.mShortName;
    mEditor->mLongName = config.mLongName;
    mEditor->mSoftSpaceDots = config.mTuiSoftSpaceDots;

    // Editor content/style colors are applied only through System Preferences,
    // (the editor keeps its built-in defaults at
    // startup).
    if (applyColors == false)
    {
        LayoutChrome();
        return;
    }

    auto rgb = [](const sRGB& color) -> wordstartui::sColor
    {
        return wordstartui::MakeRgb(static_cast<uint8_t>(color.r),
                                    static_cast<uint8_t>(color.g),
                                    static_cast<uint8_t>(color.b));
    };

    mEditor->mBGroundColour = rgb(config.mTuiBackground);
    mEditor->mTextColour = rgb(config.mTuiForeground);
    mEditor->mHighlightColour = rgb(config.mTuiHighlightBackground);
    mEditor->mHighlightFgColour = rgb(config.mTuiHighlightForeground);
    mEditor->mDotColour = rgb(config.mTuiDotBackground);
    mEditor->mDotFgColour = rgb(config.mTuiDotForeground);
    mEditor->mBlockColour = rgb(config.mTuiBlockBackground);
    mEditor->mBlockFgColour = rgb(config.mTuiBlockForeground);
    mEditor->mCommentColour = rgb(config.mTuiCommentBackground);
    mEditor->mCommentFgColour = rgb(config.mTuiCommentForeground);
    mEditor->mErrorColour = rgb(config.mTuiErrorBackground);
    mEditor->mErrorFgColour = rgb(config.mTuiErrorForeground);
    mEditor->mUnknownColour = rgb(config.mTuiUnknownBackground);
    mEditor->mUnknownFgColour = rgb(config.mTuiUnknownForeground);
    mEditor->mNotImplementedColour = rgb(config.mTuiNotImplementedBackground);
    mEditor->mNotImplementedFgColour = rgb(config.mTuiNotImplementedForeground);
    mEditor->mSearchColour = rgb(config.mTuiSearchBackground);
    mEditor->mSearchFgColour = rgb(config.mTuiSearchForeground);

    mEditor->mBoldColour = rgb(config.mTuiBoldForeground);
    mEditor->mBoldBgColour = rgb(config.mTuiBoldBackground);
    mEditor->mItalicColour = rgb(config.mTuiItalicForeground);
    mEditor->mItalicBgColour = rgb(config.mTuiItalicBackground);
    mEditor->mUnderlineColour = rgb(config.mTuiUnderlineForeground);
    mEditor->mUnderlineBgColour = rgb(config.mTuiUnderlineBackground);
    mEditor->mStrikethroughColour = rgb(config.mTuiStrikethroughForeground);
    mEditor->mStrikethroughBgColour = rgb(config.mTuiStrikethroughBackground);
    mEditor->mSuperscriptColour = rgb(config.mTuiSuperscriptForeground);
    mEditor->mSuperscriptBgColour = rgb(config.mTuiSuperscriptBackground);
    mEditor->mSubscriptColour = rgb(config.mTuiSubscriptForeground);
    mEditor->mSubscriptBgColour = rgb(config.mTuiSubscriptBackground);

    mEditor->mScrollbarFg = rgb(config.mTuiScrollbarForeground);
    mEditor->mScrollbarBg = rgb(config.mTuiScrollbarBackground);
    mEditor->mFlagFg = rgb(config.mTuiFlagColumnForeground);
    mEditor->mFlagBg = rgb(config.mTuiFlagColumnBackground);

    // Chrome bar colors ([tui.screen]).
    mTitleFg = rgb(config.mTuiTitleBarForeground);
    mTitleBg = rgb(config.mTuiTitleBarBackground);
    mStatusFg = rgb(config.mTuiStatusBarForeground);
    mStatusBg = rgb(config.mTuiStatusBarBackground);
    mRulerFg = rgb(config.mTuiRulerForeground);
    mRulerBg = rgb(config.mTuiRulerBackground);
    mHelpFg = rgb(config.mTuiHelpPanelForeground);
    mHelpBg = rgb(config.mTuiHelpPanelBackground);
    mHelpKeyFg = rgb(config.mTuiHelpPanelKeystrokeForeground);
    mHelpKeyBg = rgb(config.mTuiHelpPanelKeystrokeBackground);

    // Build the whole toolkit theme by extrapolating every widget role from the
    // WordTsar screen + editor colors ([tui.screen]/[tui.colors]). This drives
    // the menu bar AND all dialog/button/field/list widgets from the ini palette.
    wordstartui::sThemePalette palette;
    palette.name = "WordTsar";
    palette.menuFg = rgb(config.mTuiMenuBarForeground);
    palette.menuBg = rgb(config.mTuiMenuBarBackground);
    palette.menuActiveFg = rgb(config.mTuiMenuHighlightForeground);
    palette.menuActiveBg = rgb(config.mTuiMenuHighlightBackground);
    palette.menuAccelFg = rgb(config.mTuiMenuAcceleratorForeground);
    palette.menuAccelBg = rgb(config.mTuiMenuBarBackground);
    palette.menuActiveAccelFg = rgb(config.mTuiMenuHighlightAcceleratorForeground);
    palette.menuActiveAccelBg = rgb(config.mTuiMenuHighlightAcceleratorBackground);
    palette.titleFg = rgb(config.mTuiTitleBarForeground);
    palette.titleBg = rgb(config.mTuiTitleBarBackground);
    palette.statusFg = rgb(config.mTuiStatusBarForeground);
    palette.statusBg = rgb(config.mTuiStatusBarBackground);
    palette.helpFg = rgb(config.mTuiHelpPanelForeground);
    palette.helpBg = rgb(config.mTuiHelpPanelBackground);
    palette.helpKeyFg = rgb(config.mTuiHelpPanelKeystrokeForeground);
    palette.helpKeyBg = rgb(config.mTuiHelpPanelKeystrokeBackground);
    palette.rulerFg = rgb(config.mTuiRulerForeground);
    palette.rulerBg = rgb(config.mTuiRulerBackground);
    palette.flagFg = rgb(config.mTuiFlagColumnForeground);
    palette.flagBg = rgb(config.mTuiFlagColumnBackground);
    palette.scrollFg = rgb(config.mTuiScrollbarForeground);
    palette.scrollBg = rgb(config.mTuiScrollbarBackground);
    palette.editorFg = rgb(config.mTuiForeground);
    palette.editorBg = rgb(config.mTuiBackground);
    palette.blockFg = rgb(config.mTuiBlockForeground);
    palette.blockBg = rgb(config.mTuiBlockBackground);
    GetTheme().LoadPalette(palette);

    LayoutChrome();
    mEditor->RelayoutAndRedraw();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Harvest the editor's current settings back into the INI and save it, so the
/// session persists across restarts (mirrors the GUI's WriteConfig). Loads the
/// existing file first to preserve the GUI sections, TUI colors, and comments.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::WriteConfig(void)
{
    cConfig config;
    config.Load();

    // Shared [editor]/[user] settings.
    config.mMeasurement = mEditor->GetMeasurement();
    config.mCodePage = static_cast<int>(mEditor->GetCodePage());
    config.mInputMode = static_cast<int>(mEditor->GetInputMode());
    config.mSpellCheckLanguage = mEditor->mSpellCheckLanguage;
    config.mSpellCheckDotCommands = mEditor->mSpellCheckDotCommands;
    config.mCaretBlinkRate = mEditor->mCaretBlinkRate;
    config.mAutoSaveInterval = mEditor->mAutoSaveIntervalSec;
    config.mDefaultFormat = mEditor->mDefaultFormat;
    // Default directory is a stable preference, only ever changed
    // explicitly via System Preferences (which saves it itself). Do NOT
    // persist mEditor->mFileDir here: it tracks whatever directory the
    // CURRENT document happens to live in, which changes on every
    // open/save/autosave -- including a blank/untitled document autosaving
    // somewhere unexpected -- and would silently clobber the user's real
    // preference with that transient location on every quit. (config.Load()
    // above already carries the on-disk value forward unchanged.)
    config.mShortName = mEditor->mShortName;
    config.mLongName = mEditor->mLongName;

    // TUI chrome flags (as set by ApplyConfig / System Preferences).
    HarvestScreenSettings(config);

    config.Save();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  config [in,out] settings to fill
///
/// @return nothing
///
/// @brief
/// Writes the screen settings of the running program into config: command
/// tags, help level, dot commands, flag column, soft space dots, the center
/// view and the bars that show.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::HarvestScreenSettings(cConfig& config)
{
    config.mShowControls = (mEditor->GetShowControls() == SHOW_ALL);
    config.mTuiShowHelp = mEditor->mHelpLevel;
    config.mTuiShowTitleBar = mShowTitle;
    config.mTuiShowMenu = mShowMenu;
    config.mTuiShowStyleBar = mShowTopStatus;
    config.mTuiShowRuler = mShowRuler;
    config.mTuiShowStatusBar = mShowBottomStatus;
    config.mTuiShowScrollBar = mShowScrollBar;
    config.mTuiAlwaysFlagColumn = mEditor->mAlwaysFlag;
    config.mTuiAlwaysDotCommands = mEditor->mAlwaysDot;
    config.mTuiSoftSpaceDots = mEditor->mSoftSpaceDots;
    config.mTuiCenterView = mEditor->IsCenterViewEnabled();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show the full System Preferences dialog, then apply and persist the result.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OpenSystemPreferences(void)
{
    cConfig config;
    config.Load();

    // Seed the dialog from the editor's live state (as with measurement) so it
    // reflects the current session, not just the last-saved INI. These members
    // live on cEditorBase and are applied to the editor at startup.
    config.mMeasurement = mEditor->GetMeasurement();
    config.mShortName = mEditor->mShortName;
    config.mLongName = mEditor->mLongName;
    HarvestScreenSettings(config);
    config.mDefaultFormat = mEditor->mDefaultFormat;
    const std::string storedDirectory = config.mDefaultDirectory;

    if (wsdialogs::SystemPreferences(this, config) == true)
    {
        ApplyConfig(config, true, config.mDefaultDirectory != storedDirectory);
        config.Save();

        // Rebuild the menu bar so its shortcut text matches the (possibly
        // changed) keyboard mode.
        BuildMenus();
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show the recent-files list and open the chosen file.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OpenRecentFiles(void)
{
    cConfig config;
    config.Load();

    std::vector<std::string> files;
    for (int index = 0; index < 10; ++index)
    {
        if (config.mRecentFiles[index].empty() == false)
        {
            files.push_back(config.mRecentFiles[index]);
        }
    }

    if (files.empty() == true)
    {
        wsdialogs::MessageBox(this, "Recent Files", "No recent files.");
        return;
    }

    wordstartui::sTerminalSize size = HostScreenSize();
    sRect rect;
    rect.rows = static_cast<int>(files.size()) + 6;
    rect.cols = 60;
    rect.row = (size.rows - rect.rows) / 2;
    rect.col = (size.cols - rect.cols) / 2;
    if (rect.row < 0)
    {
        rect.row = 0;
    }
    if (rect.col < 0)
    {
        rect.col = 0;
    }

    wordstartui::cDialog dialog(rect, "Recent Files");

    sRect lr;
    lr.row = rect.row + 2;
    lr.col = rect.col + 2;
    lr.rows = static_cast<int>(files.size());
    lr.cols = rect.cols - 4;
    std::vector<std::string> displayNames;
    for (const std::string &path : files)
    {
        displayNames.push_back(AbbreviatePathForDisplay(path, static_cast<size_t>(lr.cols)));
    }

    std::unique_ptr<wordstartui::cListBox> list = std::make_unique<wordstartui::cListBox>(lr);
    list->SetItems(displayNames);
    wordstartui::cListBox* listPtr = list.get();
    dialog.AddWidget(std::move(list));

    sRect okr;
    okr.row = rect.row + rect.rows - 2;
    okr.col = rect.col + 4;
    okr.rows = 1;
    okr.cols = 10;
    dialog.AddWidget(std::make_unique<wordstartui::cButton>(okr, "Open", [&dialog](void)
    {
        dialog.SetResult(wordstartui::DIALOG_RESULT_OK);
    }));

    sRect cnr;
    cnr.row = rect.row + rect.rows - 2;
    cnr.col = rect.col + 18;
    cnr.rows = 1;
    cnr.cols = 12;
    dialog.AddWidget(std::make_unique<wordstartui::cButton>(cnr, "Cancel", [&dialog](void)
    {
        dialog.SetResult(wordstartui::DIALOG_RESULT_CANCEL);
    }));

    HostRunModal(dialog);

    if (dialog.GetResult() != wordstartui::DIALOG_RESULT_OK)
    {
        return;
    }

    int selected = listPtr->GetSelectedIndex();
    if ((selected >= 0) && (selected < static_cast<int>(files.size())))
    {
        if ((KeepOpenNote() == false) || (mEditor->SaveBeforeReplace() == false))
        {
            return;
        }
        mFilename = files[static_cast<size_t>(selected)];
        mEditor->LoadFile(mFilename);
        mEditor->RelayoutAndRedraw();
        SetMode(APP_EDITOR);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// File > Open/Read: prompts for a file and replaces the whole current
/// document with it (real WS7's "Open a document"). No longer reachable via
/// ^K R, which now inserts a file at the cursor instead -- see
/// cWordStarInput::OnControlKChar case 'r'.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OpenFile(void)
{
    std::string filename = mEditor->PromptForLoadFile();
    if (!filename.empty())
    {
        if ((KeepOpenNote() == false) || (mEditor->SaveBeforeReplace() == false))
        {
            return;
        }
        mEditor->LoadFile(filename);
    }
}

// =========================================================================
// Menu bar
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Build the WordTsar menu bar, Each item fires
/// the corresponding WordStar command through the shared input handler.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::BuildMenus(void)
{
    // Rebuild from scratch so the bar can refresh when the keyboard mode
    // changes. Shortcut text (and a few labels) depend on WordStar vs Modern
    // mode, matching the GUI. SC() appends the mode's right-aligned shortcut
    // (empty when the command has none in that mode); LB() picks the label.
    mMenu.Clear();
    mMenu.SetWideOpenTitle(true);

    bool modern = (mEditor->GetInputMode() == INPUT_MODERN);
    auto SC = [modern](const std::string& ws, const std::string& mod) -> std::string
    {
        const std::string& text = modern ? mod : ws;
        if (text.empty() == true)
        {
            return std::string();
        }
        return "  " + text;
    };
    auto LB = [modern](const std::string& ws, const std::string& mod) -> std::string
    {
        return modern ? mod : ws;
    };
    auto unavailable = [this](void) { ShowNotAvailable(); };
    // A command on the main editor's document; keep: write an open note first
    auto mainChord = [this](int controlCode, char follow, bool keep)
    {
        if ((keep == true) && (KeepOpenNote() == false))
        {
            return;
        }
        mMenuInput->HandleKey(static_cast<char>(controlCode), false, false);
        mMenuInput->HandleKey(follow, false, false);
        ActiveView()->EnsureCaretVisible();
        CheckCommandSignals();
    };

    // ------------------------------- File -------------------------------
    int file = mMenu.AddMenu("File", 'F');
    mMenu.AddSubItem(file, LB("&Open/Read...", "&Open...") + SC("", "Ctrl+O"), [this](void) { OpenFile(); });
    mMenu.AddSubItem(file, std::string("&Save") + SC("^KS", "Ctrl+S"), [mainChord](void) { mainChord(CTRL_K, 's', false); });
    mMenu.AddSubItem(file, std::string("Save &As...") + SC("^KT", "Ctrl+Shift+S"), [mainChord](void) { mainChord(CTRL_K, 't', false); });
    mMenu.AddSubItem(file, std::string("Save and &Close") + SC("^KD", ""), [mainChord](void) { mainChord(CTRL_K, 'd', true); });
    mMenu.AddSeparator(file);
    mMenu.AddSubItem(file, std::string("&Print...") + SC("^KP", "Ctrl+P"), [this](void) { mEditor->Print(); });
    mMenu.AddSubItem(file, std::string("Print Pre&view") + SC("^OP", ""), [this](void) { mEditor->PrintPreview(); });
    mMenu.AddSeparator(file);
    mMenu.AddSubItem(file, std::string("&Recent Files..."), [this](void) { OpenRecentFiles(); });
    mMenu.AddSubItem(file, std::string("Pr&eferences..."), [this](void) { OpenSystemPreferences(); });
    mMenu.AddSeparator(file);
    mMenu.AddSubItem(file, std::string("E&xit WordTsar") + SC("^KX", "Alt+F4"), [mainChord](void) { mainChord(CTRL_K, 'x', true); });

    // ------------------------------- Edit -------------------------------
    int edit = mMenu.AddMenu("Edit", 'E');
    mMenu.AddSubItem(edit, std::string("&Undo") + SC("^U", "Ctrl+Z"), [this](void) { InjectControl(CTRL_U); });
    mMenu.AddSubItem(edit, std::string("&Redo") + SC("Ctrl+Alt+U", "Ctrl+Y"), [this](void) { Active()->Redo(); });
    mMenu.AddSeparator(edit);
    mMenu.AddSubItem(edit, std::string("Mark Block &Beginning") + SC("^KB", "Alt+K, B"), [this](void) { InjectChord(CTRL_K, 'b'); });
    mMenu.AddSubItem(edit, std::string("Mark Block En&d") + SC("^KK", "Alt+K, K"), [this](void) { InjectChord(CTRL_K, 'k'); });

    int editMove = mMenu.AddSubMenu(edit, "&Move");
    mMenu.AddSubMenuItem(editMove, std::string("Block") + SC("^KV", "Alt+K, V"), [this](void) { InjectChord(CTRL_K, 'v'); });

    int editCopy = mMenu.AddSubMenu(edit, "&Copy");
    mMenu.AddSubMenuItem(editCopy, std::string("Block") + SC("^KC", "Alt+K, C"), [this](void) { InjectChord(CTRL_K, 'c'); });
    mMenu.AddSubMenuItem(editCopy, LB("&From Clipboard", "&Paste") + SC("^K[", "Ctrl+V"), [this](void) { InjectChord(CTRL_K, '['); });
    mMenu.AddSubMenuItem(editCopy, LB("&To Clipboard", "&Copy") + SC("^K]", "Ctrl+C"), [this](void) { InjectChord(CTRL_K, ']'); });

    int editDelete = mMenu.AddSubMenu(edit, "De&lete");
    mMenu.AddSubMenuItem(editDelete, std::string("Block") + SC("^KY", "Alt+K, Y"), [this](void) { InjectChord(CTRL_K, 'y'); });
    mMenu.AddSubMenuItem(editDelete, std::string("Word") + SC("^T", "Ctrl+Del"), [this](void) { InjectControl(CTRL_T); });
    mMenu.AddSubMenuItem(editDelete, std::string("Line") + SC("^Y", ""), [this](void) { InjectControl(CTRL_Y); });
    mMenu.AddSubMenuItem(editDelete, std::string("Line Left") + SC("^QDel", "Alt+Q, DEL"), [this](void) { Active()->DeleteLineLeft(); Active()->PerformPostCommandUpdate(); });
    mMenu.AddSubMenuItem(editDelete, std::string("Line Right") + SC("^QY", "Alt+Q, Y"), [this](void) { Active()->DeleteLineRight(); Active()->PerformPostCommandUpdate(); });
    mMenu.AddSubMenuItem(editDelete, std::string("To Character...") + SC("^QT", "Alt+Q, T"), [this](void) { InjectChord(CTRL_Q, 't'); });

    mMenu.AddSubItem(edit, std::string("Mark Previo&us Block") + SC("^KU", "Alt+K, U"), [this](void) { InjectChord(CTRL_K, 'u'); });
    mMenu.AddSeparator(edit);
    mMenu.AddSubItem(edit, std::string("&Find...") + SC("^QF", "Ctrl+F"), [this](void) { InjectChord(CTRL_Q, 'f'); });
    mMenu.AddSubItem(edit, LB("Find and R&eplace...", "Find and &Replace...") + SC("^QA", "Ctrl+H"), [this](void) { InjectChord(CTRL_Q, 'a'); });
    mMenu.AddSubItem(edit, std::string("Find Ne&xt") + SC("^L", "F3"), [this](void) { InjectControl(CTRL_L); });
    mMenu.AddSubItem(edit, std::string("&Go to Character...") + SC("^QG", "Alt+Q, G"), [this](void) { InjectChord(CTRL_Q, 'G'); });
    mMenu.AddSubItem(edit, std::string("Goto Pa&ge...") + SC("^QI", "Ctrl+G"), [this](void) { InjectChord(CTRL_Q, 'I'); });

    int editGotoMarker = mMenu.AddSubMenu(edit, "Go &to Marker");
    for (char digit = '1'; digit <= '9'; ++digit)
    {
        std::string label = std::string("Marker ") + digit + SC(std::string("^Q") + digit, std::string("Alt+Q, ") + digit);
        mMenu.AddSubMenuItem(editGotoMarker, label, [this, digit](void) { InjectChord(CTRL_Q, digit); });
    }
    mMenu.AddSubMenuItem(editGotoMarker, std::string("Marker 0") + SC("^Q0", "Alt+Q, 0"), [this](void) { InjectChord(CTRL_Q, '0'); });

    int editGotoOther = mMenu.AddSubMenu(edit, "Go to &Other");
    mMenu.AddSubMenuItem(editGotoOther, std::string("Font Tag") + SC("^Q=", "Alt+Q, ="), [this](void) { InjectChord(CTRL_Q, '='); });
    mMenu.AddSubMenuItem(editGotoOther, std::string("Style Tag") + SC("^Q<", ""), unavailable, false);
    mMenu.AddSubMenuItem(editGotoOther, std::string("Note...") + SC("^ONG", ""), [this](void) { InjectNoteKey('g'); });
    mMenu.AddSubMenuItem(editGotoOther, std::string("Previous Position") + SC("^QP", "Alt+Q, P"), [this](void) { InjectChord(CTRL_Q, 'p'); });
    mMenu.AddSubMenuItem(editGotoOther, std::string("Last Find/Replace") + SC("^QV", "Alt+Q, V"), [this](void) { InjectChord(CTRL_Q, 'v'); });
    mMenu.AddSubMenuItem(editGotoOther, std::string("Beginning of Block") + SC("^QB", "Alt+Q, B"), [this](void) { InjectChord(CTRL_Q, 'b'); });
    mMenu.AddSubMenuItem(editGotoOther, std::string("End of Block") + SC("^QK", "Alt+Q, K"), [this](void) { InjectChord(CTRL_Q, 'k'); });
    mMenu.AddSubMenuItem(editGotoOther, std::string("Document Beginning") + SC("^QR", "Ctrl+Home"), [this](void) { InjectChord(CTRL_Q, 'r'); });
    mMenu.AddSubMenuItem(editGotoOther, std::string("Document End") + SC("^QC", "Ctrl+End"), [this](void) { InjectChord(CTRL_Q, 'c'); });
    mMenu.AddSubMenuItem(editGotoOther, std::string("Scroll Up") + SC("^QW", ""), unavailable, false);
    mMenu.AddSubMenuItem(editGotoOther, std::string("Scroll Down") + SC("^QZ", ""), unavailable, false);

    int editSetMarker = mMenu.AddSubMenu(edit, "&Set Marker");
    for (char digit = '1'; digit <= '9'; ++digit)
    {
        std::string label = std::string("Marker ") + digit + SC(std::string("^K") + digit, std::string("Alt+K, ") + digit);
        mMenu.AddSubMenuItem(editSetMarker, label, [this, digit](void) { InjectChord(CTRL_K, digit); });
    }
    mMenu.AddSubMenuItem(editSetMarker, std::string("Marker 0") + SC("^K0", "Alt+K, 0"), [this](void) { InjectChord(CTRL_K, '0'); });

    mMenu.AddSubItem(edit, std::string("Edit &Note") + SC("^OND", ""), [this](void) { InjectNoteKey('d'); });

    int editNoteOpt = mMenu.AddSubMenu(edit, "Note Optio&ns");
    mMenu.AddSubMenuItem(editNoteOpt, std::string("Convert Note...") + SC("^ONV", ""), unavailable, false);
    mMenu.AddSubMenuItem(editNoteOpt, std::string("Endnote Location") + SC(".pe", ""), [this](void) {
        Active()->MoveCursorStartLine();
        Active()->GetDocument()->MaybeInsertHardReturn();
        Active()->GetDocument()->Insert(".pe\n");
    });

    int editSettings = mMenu.AddSubMenu(edit, "Editing Se&ttings");
    mMenu.AddSubMenuItem(editSettings, std::string("Column Block Mode") + SC("^KN", ""),
                         [this](void) { InjectChord(CTRL_K, 'n'); }, true,
                         [](void) { return cEditorBase::GetColumnMode(); });
    mMenu.AddSubMenuItem(editSettings, std::string("Column Replace") + SC("^KI", ""),
                         [this](void) { InjectChord(CTRL_K, 'i'); }, true,
                         [](void) { return cEditorBase::GetColumnReplace(); });
    mMenu.AddSubMenuItem(editSettings, std::string("Auto Align") + SC("^OA", ""), unavailable, false);
    mMenu.AddSubMenuItem(editSettings, LB("Closes Dialog", "Close Dialog") + SC("^O Enter", ""), unavailable, false);

    // ------------------------------- View -------------------------------
    int view = mMenu.AddMenu("View", 'V');
    mMenu.AddSubItem(view, std::string("Print Pre&view") + SC("^OP", ""), [this](void) { mEditor->PrintPreview(); });
    mMenu.AddSeparator(view);
    mMenu.AddSubItem(view, LB("&Command Tags", "Show &Formatting") + SC("^OD", "Alt+O, D"), [this](void) { InjectChord(CTRL_O, 'd'); });
    mMenu.AddSubItem(view, std::string("Block Hig&hlighting") + SC("^KH", "Alt+K, H"), [this](void) { InjectChord(CTRL_K, 'H'); });
    mMenu.AddSeparator(view);
    mMenu.AddSubItem(view, std::string("Sc&reen Settings...") + SC("^OB", ""), [this](void) { OpenPreferences(); });
    mMenu.AddSeparator(view);
    mMenu.AddSubItem(view, std::string("Switch Modes") + SC("^OT", "Alt+O, T"), [this](void) { InjectChord(CTRL_O, 't'); });

    // ------------------------------ Insert ------------------------------
    int insert = mMenu.AddMenu("Insert", 'I');
    mMenu.AddSubItem(insert, std::string("&Page Break") + SC(".pa", ""), [this](void) {
        Active()->MoveCursorStartLine();
        Active()->GetDocument()->MaybeInsertHardReturn();
        Active()->GetDocument()->Insert(".pa\n");
    });
    mMenu.AddSeparator(insert);
    mMenu.AddSubItem(insert, std::string("&Today's Date") + SC("^M@", ""), [this](void) { InjectChord(CTRL_M, '@'); });

    int insertOther = mMenu.AddSubMenu(insert, "&Other Value");
    mMenu.AddSubMenuItem(insertOther, std::string("Current Time") + SC("^M!", ""), [this](void) { InjectChord(CTRL_M, '!'); });
    mMenu.AddSubMenuItem(insertOther, std::string("Last Math Result") + SC("^M=", ""), unavailable, false);
    mMenu.AddSubMenuItem(insertOther, std::string("Last Math Expr.") + SC("^M#", ""), unavailable, false);
    mMenu.AddSubMenuItem(insertOther, std::string("Last Math Dollar") + SC("^M$", ""), unavailable, false);
    mMenu.AddSubMenuItem(insertOther, std::string("Current Filename") + SC("^M*", ""), [this](void) { InjectChord(CTRL_M, '*'); });
    mMenu.AddSubMenuItem(insertOther, std::string("Current Directory") + SC("^M.", ""), [this](void) { InjectChord(CTRL_M, '.'); });
    mMenu.AddSubMenuItem(insertOther, std::string("Current Path") + SC("^M\\", ""), [this](void) { InjectChord(CTRL_M, '\\'); });

    int insertVar = mMenu.AddSubMenu(insert, "&Variable");
    mMenu.AddSubMenuItem(insertVar, "Date", [this](void) { Active()->InsertText("&@&"); });
    mMenu.AddSubMenuItem(insertVar, "Time", [this](void) { Active()->InsertText("&!&"); });
    mMenu.AddSubMenuItem(insertVar, "Page", [this](void) { Active()->InsertText("&#&"); });
    mMenu.AddSubMenuItem(insertVar, "Filename", [this](void) { Active()->InsertText("&*&"); });
    mMenu.AddSubMenuItem(insertVar, "Drive", [this](void) { Active()->InsertText("&:&"); });
    mMenu.AddSubMenuItem(insertVar, "Directory", [this](void) { Active()->InsertText("&.&"); });
    mMenu.AddSubMenuItem(insertVar, "Path", [this](void) { Active()->InsertText("&\\&"); });
    mMenu.AddSubMenuItem(insertVar, "Word Count", [this](void) { Active()->InsertText("&?&"); });

    mMenu.AddSubItem(insert, std::string("&Extended Char...") + SC("^P0", ""), unavailable, false);
    mMenu.AddSeparator(insert);
    mMenu.AddSubItem(insert, std::string("&File...") + SC("^KR", ""), [this](void) { InjectChord(CTRL_K, 'r'); });
    mMenu.AddSubItem(insert, std::string("File at Print Time") + SC(".fi", ""), unavailable, false);
    mMenu.AddSubItem(insert, std::string("&Graphic...") + SC("^P*", ""), unavailable, false);

    int insertNote = mMenu.AddSubMenu(insert, "&Note");
    mMenu.AddSubMenuItem(insertNote, std::string("Comment...") + SC("^ONC", ""), unavailable, false);
    mMenu.AddSubMenuItem(insertNote, std::string("Footnote...") + SC("^ONF", ""), [this](void) { InjectNoteKey('f'); });
    mMenu.AddSubMenuItem(insertNote, std::string("Endnote...") + SC("^ONE", ""), [this](void) { InjectNoteKey('e'); });
    mMenu.AddSubMenuItem(insertNote, std::string("Annotation") + SC("^ONA", ""), unavailable, false);

    mMenu.AddSeparator(insert);
    int insertIndex = mMenu.AddSubMenu(insert, "&Index/TOC Entry");
    mMenu.AddSubMenuItem(insertIndex, std::string("TOC Entry...") + SC(".tc", ""), [this](void) { InsertTOCEntry(); });
    mMenu.AddSubMenuItem(insertIndex, std::string("Index Entry...") + SC("^ONI", ""), [this](void) { InjectNoteKey('i'); });
    mMenu.AddSubMenuItem(insertIndex, std::string("Mark for Index") + SC("^PK", "Alt+P, K"), [this](void) { InjectChord(CTRL_P, 'k'); });
    mMenu.AddSubMenuItem(insertIndex, std::string("Dot Leader to Tab") + SC("^P.", ""), unavailable, false);

    mMenu.AddSubItem(insert, std::string("Outline Number...") + SC("^OZ", ""), unavailable, false);

    // ------------------------------- Style ------------------------------
    int style = mMenu.AddMenu("Style", 'S');
    mMenu.AddSubItem(style, std::string("&Bold") + SC("^PB", "Ctrl+B"), [this](void) { InjectChord(CTRL_P, 'b'); });
    mMenu.AddSubItem(style, std::string("&Italic") + SC("^PY", "Ctrl+I"), [this](void) { InjectChord(CTRL_P, 'y'); });
    mMenu.AddSubItem(style, std::string("&Underline") + SC("^PS", "Ctrl+U"), [this](void) { InjectChord(CTRL_P, 's'); });
    mMenu.AddSubItem(style, std::string("&Font...") + SC("^P=", "Ctrl+D"), [this](void) { InjectChord(CTRL_P, '='); });

    int styleOther = mMenu.AddSubMenu(style, "&Other");
    mMenu.AddSubMenuItem(styleOther, std::string("Strikeout") + SC("^PX", "Alt+P, X"), [this](void) { InjectChord(CTRL_P, 'x'); });
    mMenu.AddSubMenuItem(styleOther, std::string("Subscript") + SC("^PV", "Alt+P, V"), [this](void) { InjectChord(CTRL_P, 'v'); });
    mMenu.AddSubMenuItem(styleOther, std::string("Superscript") + SC("^PT", "Alt+P, T"), [this](void) { InjectChord(CTRL_P, 't'); });
    mMenu.AddSubMenuItem(styleOther, std::string("Doublestrike") + SC("^PD", ""), unavailable, false);
    mMenu.AddSubMenuItem(styleOther, std::string("Color...") + SC("^P-", "Alt+P, -"), [this](void) { InjectChord(CTRL_P, '-'); });

    mMenu.AddSeparator(style);
    mMenu.AddSubItem(style, std::string("Select Para Style") + SC("^OFS", ""), unavailable, false);
    mMenu.AddSubItem(style, std::string("Previous Style") + SC("^OFP", ""), unavailable, false);
    mMenu.AddSubItem(style, std::string("Define Para Style") + SC("^OFD", ""), unavailable, false);

    int styleManage = mMenu.AddSubMenu(style, "&Manage Paragraph Styles");
    mMenu.AddSubMenuItem(styleManage, std::string("Copy to Library") + SC("^OFO", ""), unavailable, false);
    mMenu.AddSubMenuItem(styleManage, std::string("Delete Library") + SC("^OFY", ""), unavailable, false);
    mMenu.AddSubMenuItem(styleManage, std::string("Rename Library") + SC("^OFR", ""), unavailable, false);
    mMenu.AddSubMenuItem(styleManage, std::string("Rename Document") + SC("^OFE", ""), unavailable, false);

    int styleCase = mMenu.AddSubMenu(style, "Convert &Case");
    mMenu.AddSubMenuItem(styleCase, std::string("Uppercase") + SC("^K\"", "Alt+K, \""), [this](void) { InjectChord(CTRL_K, '"'); });
    mMenu.AddSubMenuItem(styleCase, std::string("Lowercase") + SC("^K'", "Alt+K, '"), [this](void) { InjectChord(CTRL_K, '\''); });
    mMenu.AddSubMenuItem(styleCase, std::string("Sentence Case") + SC("^K.", "Alt+K, ."), [this](void) { InjectChord(CTRL_K, '.'); });

    mMenu.AddSeparator(style);

    // ------------------------------ Layout ------------------------------
    int layout = mMenu.AddMenu("Layout", 'L');
    mMenu.AddSubItem(layout, std::string("&Center Line") + SC("^OC", "Alt+O, C"), [this](void) { InjectChord(CTRL_O, 'c'); });
    mMenu.AddSubItem(layout, std::string("R&ight Align Line") + SC("^O]", "Alt+O, ]"), [this](void) { InjectChord(CTRL_O, ']'); });
    mMenu.AddSeparator(layout);
    mMenu.AddSubItem(layout, std::string("&Left Align Para") + SC("^O<", "Ctrl+L"), [this](void) { InjectChord(CTRL_O, '<'); });
    mMenu.AddSubItem(layout, std::string("Center &Paragraph") + SC("^O=", "Ctrl+E"), [this](void) { InjectChord(CTRL_O, '='); });
    mMenu.AddSubItem(layout, std::string("Right Align Para") + SC("^O>", "Ctrl+R"), [this](void) { InjectChord(CTRL_O, '>'); });
    mMenu.AddSubItem(layout, std::string("&Justify Paragraph") + SC("^O+", "Ctrl+J"), [this](void) { InjectChord(CTRL_O, '+'); });
    mMenu.AddSeparator(layout);
    mMenu.AddSubItem(layout, std::string("Ruler Line...") + SC("^OL", ""), unavailable, false);
    mMenu.AddSubItem(layout, std::string("Columns...") + SC("^OU", ""), unavailable, false);
    mMenu.AddSubItem(layout, std::string("Pa&ge...") + SC("^OY", "Alt+O, Y"), [this](void) { InjectChord(CTRL_O, 'Y'); });

    int layoutHF = mMenu.AddSubMenu(layout, "&Headers/Footers");
    mMenu.AddSubMenuItem(layoutHF, std::string("Header...") + SC(".he", ""), [this](void) {
        Active()->MoveCursorStartLine();
        Active()->GetDocument()->MaybeInsertHardReturn();
        Active()->GetDocument()->Insert(".he\n");
    });
    mMenu.AddSubMenuItem(layoutHF, std::string("Footer...") + SC(".fo", ""), [this](void) {
        Active()->MoveCursorStartLine();
        Active()->GetDocument()->MaybeInsertHardReturn();
        Active()->GetDocument()->Insert(".fo\n");
    });

    mMenu.AddSubItem(layout, std::string("Page Numbering...") + SC("^O#", ""), unavailable, false);
    mMenu.AddSubItem(layout, std::string("Line Numbering...") + SC(".l#", ""), unavailable, false);
    mMenu.AddSubItem(layout, std::string("Alignment/Spacing") + SC("^OS", ""), unavailable, false);

    int layoutSpecial = mMenu.AddSubMenu(layout, "Special &Effects");
    mMenu.AddSubMenuItem(layoutSpecial, std::string("Overprint Char") + SC("^PH", ""), unavailable, false);
    mMenu.AddSubMenuItem(layoutSpecial, std::string("Overprint Line") + SC("^P Enter", ""), unavailable, false);
    mMenu.AddSubMenuItem(layoutSpecial, std::string("Optional Hyphen") + SC("^OE", ""), [this](void) { InjectChord(CTRL_O, 'e'); });
    mMenu.AddSubMenuItem(layoutSpecial, std::string("Vertically Center") + SC("^OV", ""), [this](void) { InjectChord(CTRL_O, 'v'); });
    mMenu.AddSubMenuItem(layoutSpecial, std::string("Keep Word Together") + SC("^PO", ""), unavailable, false);
    mMenu.AddSubMenuItem(layoutSpecial, std::string("Keep Lines/Page") + SC(".cp", ""), [this](void) { Active()->KeepLinesTogetherPage(); });
    mMenu.AddSubMenuItem(layoutSpecial, std::string("Keep Lines/Column") + SC(".cc", ""), unavailable, false);

    // ----------------------------- Utilities ----------------------------
    int util = mMenu.AddMenu("Utilities", 'U');
    mMenu.AddSubItem(util, std::string("&Spell Check Global") + SC("^QR^QL", ""), [this](void)
    {
        InjectChord(CTRL_Q, 'r');
        InjectChord(CTRL_Q, 'l');
    });

    int utilSpell = mMenu.AddSubMenu(util, "Spell Check Ot&her");
    mMenu.AddSubMenuItem(utilSpell, std::string("Rest of Document") + SC("^QL", ""), [this](void) { InjectChord(CTRL_Q, 'l'); });
    mMenu.AddSubMenuItem(utilSpell, std::string("Word") + SC("^QN", ""), [this](void) { Active()->SpellCheckWord(); });
    mMenu.AddSubMenuItem(utilSpell, std::string("Type Word...") + SC("^QO", ""), [this](void) { InjectChord(CTRL_Q, 'o'); });

    mMenu.AddSubItem(util, std::string("&Thesaurus") + SC("^QJ", ""), [this](void) { InjectChord(CTRL_Q, 'j'); });
    mMenu.AddSeparator(util);
    mMenu.AddSubItem(util, std::string("&Inset") + SC("^P&", ""), unavailable, false);
    mMenu.AddSubItem(util, std::string("&Calculator") + SC("^QM", ""), unavailable, false);
    mMenu.AddSubItem(util, std::string("Block &Math") + SC("^KM", ""), unavailable, false);

    int utilSort = mMenu.AddSubMenu(util, "Sort &Block");
    auto sortBlock = [this](char order)
    {
        MenuInput()->HandleKey(static_cast<char>(CTRL_K), false, false);
        InjectChord('z', order);
    };
    mMenu.AddSubMenuItem(utilSort, std::string("Ascending") + SC("^KZA", ""), [sortBlock](void) { sortBlock('a'); });
    mMenu.AddSubMenuItem(utilSort, std::string("Descending") + SC("^KZD", ""), [sortBlock](void) { sortBlock('d'); });

    mMenu.AddSubItem(util, std::string("&Word Count") + SC("^K?", "Alt+K, ?"), [this](void) { InjectChord(CTRL_K, '?'); });
    mMenu.AddSeparator(util);

    // Macros: Record only while neither recording nor playing, Stop
    // Recording only while recording, the rest not while a macro plays.
    mMenuMacroState = MacroMenuState();
    bool macroRecording = (mMenuMacroState == 1);
    bool macroPlaying = (mMenuMacroState == 2);
    bool macroIdle = (mMenuMacroState == 0);
    int utilMacros = mMenu.AddSubMenu(util, "Macr&os");
    mMenu.AddSubMenuItem(utilMacros, std::string("Record") + SC("^MR", ""), [this](void)
    {
        if (mEditor->IsMacroRecording() == false)
        {
            RunMacroCommand(&cEditorBase::MacroRecord);
        }
    }, macroIdle);
    mMenu.AddSubMenuItem(utilMacros, std::string("Stop Recording") + SC("^MR", "Alt+="),
                         [this](void) { RunMacroCommand(&cEditorBase::MacroEndRecording); }, macroRecording);
    mMenu.AddSubMenuItem(utilMacros, std::string("Play...") + SC("^MP", ""),
                         [this](void) { RunMacroCommand(&cEditorBase::MacroPlay); }, macroIdle);
    mMenu.AddSubMenuSeparator(utilMacros);
    mMenu.AddSubMenuItem(utilMacros, std::string("Edit...") + SC("^MD", ""),
                         [this](void) { RunMacroCommand(&cEditorBase::MacroEdit); }, !macroPlaying);
    mMenu.AddSubMenuItem(utilMacros, std::string("Rename...") + SC("^ME", ""),
                         [this](void) { RunMacroCommand(&cEditorBase::MacroRename); }, !macroPlaying);
    mMenu.AddSubMenuItem(utilMacros, std::string("Copy...") + SC("^MO", ""),
                         [this](void) { RunMacroCommand(&cEditorBase::MacroCopy); }, !macroPlaying);
    mMenu.AddSubMenuItem(utilMacros, std::string("Delete...") + SC("^MY", ""),
                         [this](void) { RunMacroCommand(&cEditorBase::MacroDelete); }, !macroPlaying);
    mMenu.AddSubMenuSeparator(utilMacros);
    mMenu.AddSubMenuItem(utilMacros, std::string("Single Step...") + SC("^MS", ""), unavailable, false);

    int utilMerge = mMenu.AddSubMenu(util, "Merge &Print Commands");
    mMenu.AddSubMenuItem(utilMerge, std::string("Data File...") + SC(".df", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("Name Variables") + SC(".rv", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("Set Variable") + SC(".sv", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("Set Var to Math") + SC(".ma", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("Ask for Variable") + SC(".av", ""), unavailable, false);
    mMenu.AddSubMenuSeparator(utilMerge);
    mMenu.AddSubMenuItem(utilMerge, std::string("If...") + SC(".if", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("Else") + SC(".el", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("End If") + SC(".ei", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("Go to Top") + SC(".go t", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("Go to Bottom") + SC(".go b", ""), unavailable, false);
    mMenu.AddSubMenuSeparator(utilMerge);
    mMenu.AddSubMenuItem(utilMerge, std::string("Clear Screen...") + SC(".cs", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("Display Message") + SC(".dm", ""), unavailable, false);
    mMenu.AddSubMenuItem(utilMerge, std::string("Print n Times...") + SC(".rp", ""), unavailable, false);

    int utilReformat = mMenu.AddSubMenu(util, "&Reformat");
    mMenu.AddSubMenuItem(utilReformat, std::string("Rest of Document") + SC("^QU", "Alt+Q, U"), [this](void) { InjectChord(CTRL_Q, 'u'); });
    mMenu.AddSubMenuItem(utilReformat, std::string("Rest of Notes") + SC("^ONU", ""), unavailable, false);

    mMenu.AddSeparator(util);
    mMenu.AddSubItem(util, std::string("System Preferences"), [this](void) { OpenSystemPreferences(); });

    // ------------------------------- Help -------------------------------
    int help = mMenu.AddMenu("Help", 'H');
    mMenu.AddSubItem(help, "&Help  F1", [this](void)
    {
        // Same as pressing F1 in the editor.
        IInputHandler* input = Active()->GetInput();
        if (input != nullptr)
        {
            input->HandleSpecialKey(SPECIAL_F1);
        }
        CheckCommandSignals();
    });
    mMenu.AddSubItem(help, "&Change Help Level...", [this](void) { mEditor->PromptHelpLevel(); });
    mMenu.AddSeparator(help);
    mMenu.AddSubItem(help, "&About WordTsar", [this](void) { ShowAboutWordTsar(); });
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return 1 while a macro is recorded, 2 while one plays, otherwise 0
///
/////////////////////////////////////////////////////////////////////////////
int cWSWordTsar::MacroMenuState(void) const
{
    if (mEditor->IsMacroRecording() == true)
    {
        return 1;
    }
    if (mEditor->IsMacroPlaying() == true)
    {
        return 2;
    }
    return 0;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  command [in] cEditorBase macro command
///
/// @brief
/// Runs a macro command from the menu bar. It bypasses FeedKey, so it is
/// not recorded.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::RunMacroCommand(void (cEditorBase::*command)(void))
{
    (mEditor->*command)();
    ActiveView()->EnsureCaretVisible();
    CheckCommandSignals();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Opening screen Macros > Edit: opens the chosen macro file and switches
/// to the edit screen when it was loaded.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OpeningEditMacro(void)
{
    std::string before = mEditor->mFileDir + "/" + mEditor->mFileName;
    bool beforeSet = mEditor->mFileSet;

    mEditor->MacroEdit();

    std::string after = mEditor->mFileDir + "/" + mEditor->mFileName;
    if ((mEditor->mFileSet == true) && ((beforeSet == false) || (after != before)))
    {
        mFilename = (std::filesystem::path(mEditor->mFileDir) / mEditor->mFileName).string();
        mEditor->RelayoutAndRedraw();
        SetMode(APP_EDITOR);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  event [in] Opening screen event
///
/// @return true if Enter or Esc continued or cancelled a paused macro
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::OpeningMacroPauseKey(const sInputEvent& event)
{
    if ((event.type != wordstartui::INPUT_TYPE_SPECIAL) ||
        ((event.special != wordstartui::SPECIAL_KEY_ENTER) && (event.special != wordstartui::SPECIAL_KEY_ESCAPE)))
    {
        return false;
    }

    eSpecialKey key = (event.special == wordstartui::SPECIAL_KEY_ENTER) ? SPECIAL_ENTER : SPECIAL_ESCAPE;
    if (mEditor->MacroInterceptKey(SpecialKeyStroke(key)) == false)
    {
        return false;
    }
    CheckCommandSignals();
    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  key [in] played macro key
///
/// @return true if the key was handled
///
/// @brief
/// On the Opening screen the key goes to its key handler as an input event;
/// on the edit screen to the editor's FeedKey.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::cMacroKeySink::FeedMacroKey(const sKeyStroke& key)
{
    if (mApp.mMode != APP_OPENING)
    {
        return mApp.mEditor->FeedKey(key);
    }

    sInputEvent event{};
    event.shift = key.shift;
    event.ctrl = key.ctrl;
    event.alt = key.alt;
    switch (key.kind)
    {
        case KEYSTROKE_CHAR:
            event.type = wordstartui::INPUT_TYPE_CONTROL;
            event.controlCode = key.ch;
            break;

        case KEYSTROKE_TEXT:
            event.type = wordstartui::INPUT_TYPE_TEXT;
            event.textUtf8 = key.utf8;
            break;

        case KEYSTROKE_SPECIAL:
            if ((key.special >= SPECIAL_F1) && (key.special <= SPECIAL_F12))
            {
                event.type = wordstartui::INPUT_TYPE_FUNCTION;
                event.functionKey = 1 + (key.special - SPECIAL_F1);
                break;
            }
            event.type = wordstartui::INPUT_TYPE_SPECIAL;
            switch (key.special)
            {
                case SPECIAL_ENTER:     event.special = wordstartui::SPECIAL_KEY_ENTER;       break;
                case SPECIAL_TAB:       event.special = wordstartui::SPECIAL_KEY_TAB;         break;
                case SPECIAL_BACKSPACE: event.special = wordstartui::SPECIAL_KEY_BACKSPACE;   break;
                case SPECIAL_DELETE:    event.special = wordstartui::SPECIAL_KEY_DELETE;      break;
                case SPECIAL_HOME:      event.special = wordstartui::SPECIAL_KEY_HOME;        break;
                case SPECIAL_END:       event.special = wordstartui::SPECIAL_KEY_END;         break;
                case SPECIAL_PAGE_UP:   event.special = wordstartui::SPECIAL_KEY_PAGE_UP;     break;
                case SPECIAL_PAGE_DOWN: event.special = wordstartui::SPECIAL_KEY_PAGE_DOWN;   break;
                case SPECIAL_UP:        event.special = wordstartui::SPECIAL_KEY_ARROW_UP;    break;
                case SPECIAL_DOWN:      event.special = wordstartui::SPECIAL_KEY_ARROW_DOWN;  break;
                case SPECIAL_LEFT:      event.special = wordstartui::SPECIAL_KEY_ARROW_LEFT;  break;
                case SPECIAL_RIGHT:     event.special = wordstartui::SPECIAL_KEY_ARROW_RIGHT; break;
                case SPECIAL_ESCAPE:    event.special = wordstartui::SPECIAL_KEY_ESCAPE;      break;
                default:                return false;
            }
            break;

        default:
            return false;
    }
    return mApp.HandleOpeningKey(event);
}

bool cWSWordTsar::cMacroKeySink::EditsDocument(void) const
{
    return mApp.mMode != APP_OPENING;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Build the Opening screen menu bar shown at help level 4: File, Utilities,
/// Additional and Help, with Help at the right edge.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::BuildOpeningMenus(void)
{
    mOpeningMenu.Clear();
    mOpeningMenu.SetMenuGap(3);
    mOpeningMenu.SetLastMenuRightAligned(true);
    mOpeningMenu.SetLetterColumnLayout(true);
    mOpeningMenu.SetWideOpenTitle(true);

    // Entries show the classic Opening Menu letter right-aligned. Entries
    // without an Opening screen action are disabled and report that.
    auto unavailable = [this](void) { ShowNotAvailable(); };
    auto run = [this](eOpeningAction action)
    {
        return [this, action](void) { RunOpeningAction(action); };
    };

    int file = mOpeningMenu.AddMenu("File", 'F');
    mOpeningMenu.AddSubItem(file, "Ne&w  S", run(eOpeningAction::SPEED_WRITE));
    mOpeningMenu.AddSubItem(file, "Open &Document...  D", run(eOpeningAction::OPEN_DOCUMENT));
    mOpeningMenu.AddSubItem(file, "Open &Nondocument...  N", unavailable, false);
    mOpeningMenu.AddSubItem(file, "Recent F&iles...", run(eOpeningAction::RECENT_FILES));
    mOpeningMenu.AddSeparator(file);
    mOpeningMenu.AddSubItem(file, "&Print...  P", run(eOpeningAction::PRINT_FILE));
    mOpeningMenu.AddSubItem(file, "Print from &Keyboard...  K", unavailable, false);
    mOpeningMenu.AddSubItem(file, "&Fax...  \\", unavailable, false);
    mOpeningMenu.AddSeparator(file);
    mOpeningMenu.AddSubItem(file, "C&opy...  O", unavailable, false);
    mOpeningMenu.AddSubItem(file, "Dele&te...  Y", unavailable, false);
    mOpeningMenu.AddSubItem(file, "R&ename...  E", unavailable, false);
    mOpeningMenu.AddSubItem(file, "Prote&ct/Unprotect...  C", unavailable, false);
    mOpeningMenu.AddSeparator(file);
    mOpeningMenu.AddSubItem(file, "Change Dri&ve/Directory...  L", run(eOpeningAction::CHANGE_DIRECTORY));
    mOpeningMenu.AddSubItem(file, "C&hange Filename Display...", unavailable, false);
    mOpeningMenu.AddSubItem(file, "&Run DOS Command...  R", unavailable, false);
    mOpeningMenu.AddSubItem(file, "Stat&us  ?", run(eOpeningAction::DISPLAY_STATUS));
    mOpeningMenu.AddSeparator(file);
    mOpeningMenu.AddSubItem(file, "E&xit WordTsar  X", run(eOpeningAction::EXIT));

    int util = mOpeningMenu.AddMenu("Utilities", 'U');
    mOpeningMenu.AddSubItem(util, "&Index...  I", run(eOpeningAction::INDEX_DOCUMENT));
    mOpeningMenu.AddSubItem(util, "&TOC...  T", run(eOpeningAction::TABLE_OF_CONTENTS));
    int utilMacros = mOpeningMenu.AddSubMenu(util, "&Macros  \xe2\x96\xba");   // U+25BA
    mOpeningMenu.AddSubMenuItem(utilMacros, "&Record", [this](void)
    {
        mEditor->SetStatusMessage("Open a document to record a macro.");
    });
    mOpeningMenu.AddSubMenuItem(utilMacros, "&Play...", [this](void) { mEditor->MacroPlay(); });
    mOpeningMenu.AddSubMenuSeparator(utilMacros);
    mOpeningMenu.AddSubMenuItem(utilMacros, "&Edit...", [this](void) { OpeningEditMacro(); });
    mOpeningMenu.AddSubMenuItem(utilMacros, "Re&name...", [this](void) { mEditor->MacroRename(); });
    mOpeningMenu.AddSubMenuItem(utilMacros, "&Copy...", [this](void) { mEditor->MacroCopy(); });
    mOpeningMenu.AddSubMenuItem(utilMacros, "&Delete...", [this](void) { mEditor->MacroDelete(); });
    mOpeningMenu.AddSubMenuSeparator(utilMacros);
    mOpeningMenu.AddSubMenuItem(utilMacros, "Single Step...", unavailable, false);
    mOpeningMenu.AddSeparator(util);
    mOpeningMenu.AddSubItem(util, "System &Preferences...", run(eOpeningAction::PREFERENCES));
    mOpeningMenu.SetMenuBoxLayout(util, 20, 17);

    int additional = mOpeningMenu.AddMenu("Additional", 'A');
    mOpeningMenu.AddSubItem(additional, "&MailList  AM", unavailable, false);
    mOpeningMenu.AddSubItem(additional, "&TelMerge  AT", unavailable, false);
    mOpeningMenu.AddSubItem(additional, "&Star Exchange  AS", unavailable, false);

    int help = mOpeningMenu.AddMenu("Help", 'H');
    mOpeningMenu.AddSubItem(help, "&Help  F1", [this](void) { ShowOpeningHelp(); });
    mOpeningMenu.AddSubItem(help, "&Change Help Level...", [this](void) { mEditor->PromptHelpLevel(); });
    mOpeningMenu.AddSeparator(help);
    mOpeningMenu.AddSubItem(help, "&About WordTsar", run(eOpeningAction::ABOUT));
    mOpeningMenu.SetMenuBoxLayout(help, 28, 26);
}

// =========================================================================
// Layout
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int rows [in] new terminal rows
/// @param  int cols [in] new terminal cols
///
/// @return nothing
///
/// @brief
/// Recompute the chrome layout for a new terminal size.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OnResize(int rows, int cols)
{
    mRows = rows;
    mCols = cols;
    mResized = true;
    LayoutChrome();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Position the menu bar for the current terminal size.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::LayoutChrome(void)
{
    sRect menuRect;
    menuRect.row = 1;              // row 0 is the title bar
    menuRect.col = 0;
    menuRect.rows = 1;
    menuRect.cols = mCols;
    mMenu.SetBounds(menuRect);

    mEditor->SetTerminalSize(mRows, mCols);
    if (mNoteEditor != nullptr)
    {
        mNoteEditor->SetTerminalSize(mRows, mCols);
    }
}

// =========================================================================
// Help panel
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @return true when the help panel should be shown for the current mode
///
/// @brief
/// The main edit menu (HELP_MAIN) shows immediately; the context menus
/// (^K/^Q/^O/^P/^M) appear ~1 second after the chord,
/// frontend. HELP_NONE/HELP_UNKNOWN never show.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::IsHelpVisible(void)
{
    eHelpDisplay mode = Active()->GetHelpDisplay();

    if (mode != mLastHelpMode)
    {
        mLastHelpMode = mode;
        mHelpModeChangedAt = std::chrono::steady_clock::now();
    }

    if ((mode == HELP_NONE) || (mode == HELP_UNKNOWN))
    {
        return false;
    }

    if (mode == HELP_MAIN)
    {
        return true;
    }

    // mode is one of the HELP_CTRLx submenus here. Per the WS7 manual's
    // "Change Help Level", submenus only appear at levels 2-3 -- level 4
    // relies on the pull-down bar instead.
    if (Active()->mHelpLevel < 2 || Active()->mHelpLevel > 3)
    {
        return false;
    }

    std::chrono::steady_clock::duration elapsed = std::chrono::steady_clock::now() - mHelpModeChangedAt;
    return elapsed >= std::chrono::seconds(1);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the number of rows the help panel currently needs (0 if hidden)
///
/// @brief
/// Compute the help-panel height for the editor's current help mode, capped so
/// the editor keeps at least a few rows.
///
/////////////////////////////////////////////////////////////////////////////
int cWSWordTsar::HelpPanelRows(void)
{
    if (IsHelpVisible() == false)
    {
        return 0;
    }

    eHelpDisplay mode = Active()->GetHelpDisplay();
    std::string text = GetHelpText(mode);
    if (text.empty() == true)
    {
        return 0;
    }

    int lines = 1;
    for (char ch : text)
    {
        if (ch == '\n')
        {
            lines++;
        }
    }

    // Leave room for the fixed chrome (title + menu + top status + ruler +
    // bottom status = 5 rows) and at least two editor rows. The help
    // menus are up to 16 lines, so the editor shrinks to show the full panel.
    int maxRows = mRows - 5 - 2;
    if (maxRows < 0)
    {
        maxRows = 0;
    }
    if (lines > maxRows)
    {
        lines = maxRows;
    }

    return lines;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
/// @param  int startRow [in] first row of the panel
/// @param  int rows [in] panel height
///
/// @return nothing
///
/// @brief
/// Draw the WordStar help/command panel for the current help mode.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawHelpPanel(cScreen& screen, int startRow, int rows)
{
    if (rows <= 0)
    {
        return;
    }

    // Help panel colors: keystroke labels (wrapped
    // in \x01 markers in the help text) are bright and bold; the rest is plain.
    sStyle normal;
    normal.fg = mHelpFg;
    normal.bg = mHelpBg;
    normal.attrs = wordstartui::CELL_ATTR_NONE;

    sStyle key;
    key.fg = mHelpKeyFg;
    key.bg = mHelpKeyBg;
    key.attrs = wordstartui::CELL_ATTR_BOLD;

    sRect area;
    area.row = startRow;
    area.col = 0;
    area.rows = rows;
    area.cols = mCols;
    screen.FillRect(area, " ", normal);

    std::string text = GetHelpText(Active()->GetHelpDisplay());
    int row = startRow;
    size_t pos = 0;

    while ((pos <= text.size()) && (row < (startRow + rows)))
    {
        size_t nl = text.find('\n', pos);
        std::string line;
        if (nl == std::string::npos)
        {
            line = text.substr(pos);
            pos = text.size() + 1;
        }
        else
        {
            line = text.substr(pos, nl - pos);
            pos = nl + 1;
        }

        bool highlight = false;
        int col = 0;
        for (size_t index = 0; (index < line.size()) && (col < mCols); ++index)
        {
            char ch = line[index];
            if (ch == '\001')
            {
                highlight = (highlight == false);
                continue;
            }

            sStyle style = normal;
            if (highlight == true)
            {
                style = key;
            }
            screen.PutCell(row, col, std::string(1, ch), style);
            col++;
        }

        row++;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  eHelpDisplay help [in] the help mode
///
/// @return the help-panel text for that mode
///
/// @brief
/// The WordStar command-menu text shown for each control-key prefix.
///
/////////////////////////////////////////////////////////////////////////////
std::string cWSWordTsar::GetHelpText(eHelpDisplay help) const
{
    switch (help)
    {
        case HELP_MAIN:
        {
            return "                        ----- E D I T   M E N U -----\n"
                   "  CURSOR      SCROLL        DELETE      OTHER                 MENUS\n"
                   " \001^E\001 up       \001^W\001 up         \001^G\001 char    \001F1\001 help                \001^O\001 onscreen format\n"
                   " \001^X\001 down     \001^Z\001 down       \001^T\001 word    \001^I\001 tab                 \001^K\001 block & save\n"
                   " \001^S\001 left     \001^R\001 up screen  \001^Y\001 line    \001^V\001 turn insert off     \001^M\001 macros\n"
                   " \001^D\001 right    \001^C\001 down      \001Del\001 char    \001^L\001 find/replace again  \001^P\001 print controls\n"
                   " \001^A\001 word left   screen     \001^U\001 unerase                        \001^Q\001 quick functions\n"
                   " \001^F\001 word right\n"
                   "                                     \001F10\001 Menu";
        }

        case HELP_CTRLM:
        {
            return "                  ----- MACRO MENU -----\n"
                   "     MACRO FUNCTIONS                   INSERT\n"
                   " \001P\001 play          \001E\001 rename        \001@\001 today's date         \001*\001 current filename\n"
                   " \001R\001 record        \001O\001 copy          \001!\001 current time         \001:\001 current drive\n"
                   " \001D\001 edit/create   \001Y\001 delete        \001=\001 last math result     \001.\001 current directory\n"
                   " \001S\001 single step                   \001#\001 last math expression \001\\\001 current path\n"
                   "                                 \001$\001 last math as dollar";
        }

        case HELP_CTRLK:
        {
            return "                  ----- B L O C K   &   S A V E   M E N U -----\n"
                   "    SAVE                     BLOCK                       WINDOW\n"
                   "  \001D\001 save                   \001B\001 begin block               \001A\001 copy between\n"
                   "  \001T\001 save as                \001K\001 end block                 \001G\001 move between\n"
                   "  \001S\001 save and resume        \001C\001 copy                      \n"
                   "  \001X\001 save and exit          \001V\001 move                        CASE\n"
                   "  \001Q\001 abandon changes        \001Y\001 delete                    \001\"\001 upper\n"
                   "    FILE                   \001W\001 write to disk             \001'\001 lower\n"
                   "  \001O\001 copy                   \001M\001 math                      \001.\001 sentence\n"
                   "  \001E\001 rename                 \001Z\001 sort                      \n"
                   "  \001J\001 delete                 \001?\001 word count                  CURSOR\n"
                   "  \001P\001 print                  \001H\001 turn disp on/off        \0010-9\001 set marker\n"
                   "  \001\\\001 fax                    \001U\001 mark previous block       \n"
                   "  \001L\001 change drive/dir       \001<\001 unmark block                SYSTEM CLIPBOARD\n"
                   "  \001R\001 insert a file          \001N\001 turn column mode on       \001[\001 copy from clipboard\n"
                   "  \001F\001 run command            \001I\001 turn column replace on    \001]\001 copy to clipboard";
        }

        case HELP_CTRLP:
        {
            return "              ----- P R I N T   C O N T R O L S   M E N U -----\n"
                   "            BEGIN & END                                OTHER \n"
                   "    \001B\001 bold         \001X\001 strike out         \001H\001 overprint char   \001O\001 binding space\n"
                   "    \001S\001 underline    \001D\001 double strike    \001RET\001 overprint line   \001C\001 print pause\n"
                   "    \001V\001 subscript    \001Y\001 italics            \001F\001 phantom space    \001I\001 8-column tab\n"
                   "    \001T\001 superscript  \001K\001 mark for index     \001G\001 phantom rubout   \001.\001 dot leader\n"
                   "                                        \001*\001 graphics tag     \0010\001 extended characters\n"
                   "               STYLE                    \001&\001 start Inset\n"
                   "    \001=/+\001 select font \001N\001 Normal Font\n"
                   "    \001-\001 select color  \001A\001 alternate font    \001Q W E R !\001 custom    \001?\001 select printer";
        }

        case HELP_CTRLQ:
        {
            return "                      ----- Q U I C K   M E N U -----\n"
                   "            CURSOR              FIND            OTHER             SPELL\n"
                   " \001E\001 upper left   \001P\001 previous   \001F\001 find text     \001U\001 align rest doc  \001L\001 check document\n"
                   " \001X\001 lower right  \001V\001 prev find  \001A\001 find/replace  \001M\001 math  \001Q\001 repeat  \001N\001 check word\n"
                   " \001S\001 begin line   \001B\001 beg block  \001G\001 char forward  \001J\001 thesaurus       \001O\001 enter word\n"
                   " \001D\001 end line     \001K\001 end block  \001H\001 char back                         DELETE\n"
                   " \001R\001 beg doc    \0010-9\001 marker     \001I\001 page/line       SCROLL        \001Del\001 line to left\n"
                   " \001C\001 end doc                   \001=\001 next font     \001W\001 up, repeat      \001Y\001 line to right\n"
                   "                             \001<\001 next style    \001Z\001 dn, repeat      \001T\001 to character";
        }

        case HELP_CTRLO:
        {
            return "           ----- O N S C R E E N   F O R M A T   M E N U -----\n"
                   "   MARGINS & TABS            TYPING                         DISPLAY\n"
                   " \001L\001 left  \001R\001 right     \001C\001 center line                   \001P\001 page preview\n"
                   " \001G\001 temporary indent   \001]\001 right flush line              \001D\001 turn command tags off\n"
                   " \001X\001 release margin    \001V\001 vertically center             \001B\001 change screen settings\n"
                   " \001I\001 set/clear tabs    \001E\001 enter soft hyphen             \001K\001 open or switch window\n"
                   " \001O\001 ruler to text     \001H\001 turn auto-hyphenation off     \001M\001 size current window\n"
                   " \001U\001 column layout     \001J\001 turn justification on         \001?\001 status\n"
                   " \001Y\001 page layout       \001A\001 auto-align always on          \001Z\001 paragraph number\n"
                   " \001F\001 paragraph styles  \001W\001 turn word wrap off            \001#\001 page numbering\n"
                   "                     --------\n"
                   "                     \001<\001 left align paragraph\n"
                   "                     \001=\001 center paragraph\n"
                   "                     \001>\001 right align paragraph\n"
                   "                     \001+\001 justify paragraph\n"
                   "                                                     \001T\001 center view\n"
                   " \001S\001 set line spacing \001RET\001 turn Enter closes dialog off \001N\001 notes";
        }

        default:
        {
            return "";
        }
    }
}

// =========================================================================
// Drawing
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
/// @param  const cTheme& theme [in] color theme
///
/// @return nothing
///
/// @brief
/// Draw the current mode: startup screen, opening menu, or the editor.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::Draw(cScreen& screen, const cTheme& theme)
{
    if (mMode == APP_STARTUP)
    {
        if (mStartupTiming == false)
        {
            mStartupShownAt = std::chrono::steady_clock::now();
            mStartupTiming = true;
        }
        DrawStartupScreen(screen);
        return;
    }

    if (mMode == APP_OPENING)
    {
        DrawOpeningMenu(screen);
        return;
    }

    DrawEditor(screen, theme);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
///
/// @return nothing
///
/// @brief
/// Draw the startup screen. Row 0 is a bar of upper half blocks with the
/// name centred. Below it, each separated by a blank row: the product block;
/// a separator of black squares, 70 % of the width, followed by the system
/// block, which starts three columns inside the separator; a separator, a
/// blank row and
/// the technology block; the legal block. Lines are centred and wrapped to
/// leave one blank column on each side. A block that does not fit in full
/// is left out together with every block after it. Bars are in the title
/// bar foreground, everything else in the editor colours.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawStartupScreen(cScreen& screen)
{
    sStyle body = GetTheme().GetStyle(wordstartui::THEME_ROLE_EDITOR);
    body.attrs = wordstartui::CELL_ATTR_NONE;

    sStyle bar = body;
    bar.fg = mTitleFg;

    sRect full;
    full.row = 0;
    full.col = 0;
    full.rows = mRows;
    full.cols = mCols;
    screen.FillRect(full, " ", body);

    if ((mRows < 1) || (mCols < 1))
    {
        return;
    }

    auto barRow = [&](int row, int col, int cols, const char* glyph)
    {
        sRect line;
        line.row = row;
        line.col = col;
        line.rows = 1;
        line.cols = cols;
        screen.FillRect(line, glyph, bar);
    };

    barRow(0, 0, mCols, "\xe2\x96\x80");   // U+2580 UPPER HALF BLOCK
    const std::string name = " WordTsar ";
    int nameCol = std::max(0, (mCols - wordstartui::cUtf8Helper::TextWidth(name)) / 2);
    screen.PutText(0, nameCol, name, body);

    const int textWidth = std::max(1, mCols - 2);
    const int sepWidth = (mCols * 7) / 10;
    const int sepCol = (mCols - sepWidth) / 2;

    // One screen row of a block: a text line, a blank row or a separator.
    struct sRow
    {
        enum eKind { TEXT, BLANK, SEPARATOR } kind;
        std::string text;
        int col;
    };

    auto centred = [&](const std::vector<std::string>& lines, std::vector<sRow>& out)
    {
        for (const std::string& line : lines)
        {
            for (const std::string& piece : WrapToWidth(line, textWidth))
            {
                int col = std::max(0, (mCols - wordstartui::cUtf8Helper::TextWidth(piece)) / 2);
                out.push_back({ sRow::TEXT, piece, col });
            }
        }
    };

    if (mStartupSystemKnown == false)
    {
        mStartupSystem = abouttext::QuerySystemInfo();
        mStartupSystemKnown = true;
    }

    std::vector<std::vector<sRow>> blocks(4);

    blocks[0].push_back({ sRow::BLANK, "", 0 });
    centred(abouttext::ProductLines(), blocks[0]);

    blocks[1].push_back({ sRow::BLANK, "", 0 });
    blocks[1].push_back({ sRow::SEPARATOR, "", 0 });
    {
        std::vector<sRow> system;
        centred(abouttext::SystemLines(mStartupSystem, mCols, mRows), system);
        int widest = 0;
        for (const sRow& row : system)
        {
            widest = std::max(widest, wordstartui::cUtf8Helper::TextWidth(row.text));
        }
        const int leftCol = sepCol + 3;
        for (sRow& row : system)
        {
            if (leftCol + widest <= mCols - 1)
            {
                row.col = leftCol;
            }
            blocks[1].push_back(row);
        }
    }

    blocks[2].push_back({ sRow::BLANK, "", 0 });
    blocks[2].push_back({ sRow::SEPARATOR, "", 0 });
    blocks[2].push_back({ sRow::BLANK, "", 0 });
    centred(abouttext::TechnologyLines(), blocks[2]);

    blocks[3].push_back({ sRow::BLANK, "", 0 });
    centred(abouttext::LegalLines(), blocks[3]);

    int row = 1;
    for (const std::vector<sRow>& block : blocks)
    {
        if (row + static_cast<int>(block.size()) > mRows)
        {
            break;
        }
        for (const sRow& line : block)
        {
            if (line.kind == sRow::TEXT)
            {
                screen.PutText(row, line.col, line.text, body);
            }
            else if ((line.kind == sRow::SEPARATOR) && (sepWidth > 0))
            {
                barRow(row, sepCol, sepWidth, "\xe2\x96\xa0");   // U+25A0 BLACK SQUARE
            }
            ++row;
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
///
/// @return nothing
///
/// @brief
/// Draw the Opening screen: the title and menu bars at help level 4, the
/// classic command panel at levels 0 to 3.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawOpeningMenu(cScreen& screen)
{
    mOpeningPanelHits.clear();
    if (mEditor->mHelpLevel == 4)
    {
        DrawOpeningBars(screen);
    }
    else
    {
        DrawOpeningPanel(screen);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
///
/// @return nothing
///
/// @brief
/// Draw the help level 4 Opening screen: row 0 is the title bar, row 1 the
/// Opening menu bar, rows 2 to 5 an empty strip in the editor colours, then
/// the file list from row 6. The menu bar is drawn last so its pull-downs
/// overlay the file list.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawOpeningBars(cScreen& screen)
{
    sRect full;
    full.row = 0;
    full.col = 0;
    full.rows = mRows;
    full.cols = mCols;
    screen.FillRect(full, " ", GetTheme().GetStyle(wordstartui::THEME_ROLE_MENU));

    sRect strip;
    strip.row = 2;
    strip.col = 0;
    strip.rows = 4;
    strip.cols = mCols;
    screen.FillRect(strip, " ", GetTheme().GetStyle(wordstartui::THEME_ROLE_EDITOR));

    DrawOpeningTitle(screen);
    DrawOpeningFiles(screen, 7, 8, "\xe2\x96\x80", OpeningBarStyle());   // U+2580 UPPER HALF BLOCK

    sRect menuRect;
    menuRect.row = 1;
    menuRect.col = 0;
    menuRect.rows = 1;
    menuRect.cols = mCols;
    mOpeningMenu.SetBounds(menuRect);
    mOpeningMenu.Draw(screen, GetTheme());
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
///
/// @return nothing
///
/// @brief
/// Draw the Opening screen title on row 0: a fill of upper half blocks with
/// the name centred, one blank column on each side.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawOpeningTitle(cScreen& screen)
{
    sStyle base;
    base.fg = mTitleFg;
    base.bg = mTitleBg;
    base.attrs = wordstartui::CELL_ATTR_NONE;

    sRect line;
    line.row = 0;
    line.col = 0;
    line.rows = 1;
    line.cols = mCols;
    screen.FillRect(line, "\xe2\x96\x80", base);   // U+2580 UPPER HALF BLOCK

    std::string name = "WordTsar";
    int nameCol = (mCols - static_cast<int>(name.size())) / 2;
    if (nameCol < 1)
    {
        nameCol = 1;
    }
    screen.PutText(0, nameCol - 1, " " + name + " ", base);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return style of the Opening screen's half-block bars
///
/// @brief
/// The title bar colours swapped: the half block in the title bar
/// background, the rest of the cell in the title bar foreground.
///
/////////////////////////////////////////////////////////////////////////////
sStyle cWSWordTsar::OpeningBarStyle(void) const
{
    sStyle style;
    style.fg = mTitleBg;
    style.bg = mTitleFg;
    style.attrs = wordstartui::CELL_ATTR_NONE;
    return style;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
/// @param  int headerRow [in] row of the Filenames/Path line
/// @param  int listRow [in] first row of the file list
/// @param  const char* upperRule [in] glyph that fills the row above the header
/// @param  const sStyle& upperStyle [in] colours of the upperRule row
///
/// @return nothing
///
/// @brief
/// Draw a row of upperRule above the Filenames/Path line, the line
/// itself ("Filenames:" at column 1, the path and free space from column 21,
/// the scroll arrows at columns 71 to 77), the file list below it, and a
/// lower half-block bar on the last row, which also shows a transient status
/// message. Text is in the menu bar colours.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawOpeningFiles(cScreen& screen, int headerRow, int listRow, const char* upperRule,
                                   const sStyle& upperStyle)
{
    sStyle base = GetTheme().GetStyle(wordstartui::THEME_ROLE_MENU);

    auto bar = [&](int r, const char* glyph, const sStyle& style)
    {
        sRect line;
        line.row = r;
        line.col = 0;
        line.rows = 1;
        line.cols = mCols;
        screen.FillRect(line, glyph, style);
    };
    bar(headerRow, " ", base);
    bar(headerRow - 1, upperRule, upperStyle);
    bar(mRows - 1, "\xe2\x96\x84", OpeningBarStyle());   // U+2584 LOWER HALF BLOCK

    // A transient status message covers the start of the last row, after
    // the macro state while a macro is paused.
    std::string message = mEditor->GetStatusMessage();
    mEditor->TickStatusMessage();
    std::string macroState = mEditor->MacroStateText();
    if (macroState.empty() == false)
    {
        message = (message.empty() == true) ? macroState : (macroState + "  " + message);
    }
    if (message.empty() == false)
    {
        screen.PutText(mRows - 1, 1, " " + message + " ", base);
    }

    screen.PutText(headerRow, 1, "Filenames:", base);

    // The path text runs from column 21 and stops before column 70; a long
    // directory is cut at its start.
    const int pathCol = 21;
    const int pathRoom = std::min(70, mCols) - pathCol;
    std::string directory = mBrowser.GetCurrentDirectory();
    std::string free = wsui::cFileBrowser::FreeSpace(directory);
    std::string freeText = free.empty() ? std::string() : ("  " + free + " free");
    const int dirRoom = pathRoom - 6 - wordstartui::cUtf8Helper::TextWidth(freeText);
    if (wordstartui::cUtf8Helper::TextWidth(directory) > dirRoom)
    {
        directory = "\xe2\x80\xa6" + wordstartui::cUtf8Helper::FitWidthTail(directory, dirRoom - 1);   // U+2026
    }
    screen.PutText(headerRow, pathCol, "Path: " + directory + freeText, base);

    screen.PutText(headerRow, 71, "\xe2\x96\xb2", base);   // U+25B2
    screen.PutText(headerRow, 73, "\xe2\x96\xbc", base);   // U+25BC
    screen.PutText(headerRow, 75, "\xe2\x86\x91", base);   // U+2191
    screen.PutText(headerRow, 77, "\xe2\x86\x93", base);   // U+2193

    sRect browserRect;
    browserRect.row = listRow;
    browserRect.col = 0;
    browserRect.rows = mRows - 1 - listRow;
    if (browserRect.rows < 1)
    {
        browserRect.rows = 1;
    }
    browserRect.cols = mCols;
    mBrowser.SetBounds(browserRect);
    mBrowser.Draw(screen, GetTheme(), (mOpeningBrowserFocus == true) || (mOpeningListActive == true));
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
///
/// @return nothing
///
/// @brief
/// Draw the classic Opening Menu panel (two columns of choices) used at help
/// levels 0 to 3, then the file list.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawOpeningPanel(cScreen& screen)
{
    // Panel in the menu bar colours, letters in the accelerator colour. No
    // entry is highlighted.
    sStyle base = GetTheme().GetStyle(wordstartui::THEME_ROLE_MENU);

    sStyle keyStyle = base;
    keyStyle.fg = GetTheme().GetStyle(wordstartui::THEME_ROLE_MENU_ACCEL).fg;

    sRect full;
    full.row = 0;
    full.col = 0;
    full.rows = mRows;
    full.cols = mCols;
    screen.FillRect(full, " ", base);

    DrawOpeningTitle(screen);

    // A single-line box from row 1 to the row below the columns, full width,
    // with the menu name in its top border.
    const int menuRows = std::max(kOpeningLeftCount + 1, kOpeningRightCount);
    const int boxTop = 1;
    const int boxBottom = 2 + menuRows;
    const int right = mCols - 1;
    for (int col = 1; col < right; ++col)
    {
        screen.PutText(boxTop, col, "\xe2\x94\x80", base);      // U+2500
        screen.PutText(boxBottom, col, "\xe2\x94\x80", base);
    }
    for (int row = boxTop + 1; row < boxBottom; ++row)
    {
        screen.PutText(row, 0, "\xe2\x94\x82", base);          // U+2502
        screen.PutText(row, right, "\xe2\x94\x82", base);
    }
    screen.PutText(boxTop, 0, "\xe2\x94\x8c", base);           // U+250C
    screen.PutText(boxTop, right, "\xe2\x94\x90", base);       // U+2510
    screen.PutText(boxBottom, 0, "\xe2\x94\x94", base);        // U+2514
    screen.PutText(boxBottom, right, "\xe2\x94\x98", base);    // U+2518

    std::string header = " O P E N I N G   M E N U ";
    screen.PutText(boxTop, (mCols - static_cast<int>(header.size())) / 2, header, keyStyle);

    // Two columns: letters at columns 6 and 43, labels two columns further.
    // Item order in kOpeningItems is left-column-first (kOpeningLeftCount
    // rows), then right column -- rows are just the index within that run.
    const int leftCol = 6;
    const int rightCol = 43;
    for (int index = 0; index < kOpeningOwnFirst; ++index)
    {
        const sOpeningItem& item = kOpeningItems[index];
        bool onLeft = (index < kOpeningLeftCount);
        int col = onLeft ? leftCol : rightCol;
        int row = 2 + (onLeft ? index : (index - kOpeningLeftCount));

        char keyChar = (item.key != 0) ? item.key : ' ';
        std::string label = std::string(1, keyChar) + " " + item.label;

        screen.PutText(row, col, label, base);
        if (item.key != 0)
        {
            screen.PutText(row, col, std::string(1, item.key), keyStyle);
        }
        mOpeningPanelHits.push_back({row, col, col + static_cast<int>(label.size()), index});
    }

    // F1 (help) -- real WS7's own 20th opening-menu item, drawn below the
    // left column since it isn't part of kOpeningItems (it arrives as a
    // function-key event, not a typed character -- see HandleOpeningKey).
    {
        int row = 2 + kOpeningLeftCount;
        screen.PutText(row, leftCol - 1, "F1 help", base);
        screen.PutText(row, leftCol - 1, std::string("F1"), keyStyle);
        mOpeningPanelHits.push_back({row, leftCol - 1, leftCol + 6, -1});
    }

    // WordTsar's own entries in the bottom border, centred, each as
    // " letter label " with two border columns between entries.
    const int ownRow = boxBottom;
    {
        const int gap = 2;
        int width = 0;
        for (int index = kOpeningOwnFirst; index < kOpeningCount; ++index)
        {
            width += 4 + static_cast<int>(std::strlen(kOpeningItems[index].label));
            if (index > kOpeningOwnFirst)
            {
                width += gap;
            }
        }
        int col = (mCols - width) / 2;
        for (int index = kOpeningOwnFirst; index < kOpeningCount; ++index)
        {
            const sOpeningItem& item = kOpeningItems[index];
            screen.PutText(ownRow, col, std::string(" ") + item.key + " " + item.label + " ", base);
            screen.PutText(ownRow, col + 1, std::string(1, item.key), keyStyle);
            mOpeningPanelHits.push_back({ownRow, col + 1, col + 3 + static_cast<int>(std::strlen(item.label)), index});
            col += 4 + static_cast<int>(std::strlen(item.label)) + gap;
        }
    }

    // Below the box: a single line, the header, then the file list.
    DrawOpeningFiles(screen, boxBottom + 2, boxBottom + 3, "\xe2\x94\x80",
                     GetTheme().GetStyle(wordstartui::THEME_ROLE_MENU));   // U+2500
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int& offset      [out] column offset to center the pane, 0 if off
/// @param  int& contentCols [out] pane width in columns, mCols if off
///
/// @return nothing
///
/// @brief
/// See declaration in wordtsar.h.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::GetEditorHorizontalExtent(int& offset, int& contentCols) const
{
    offset = 0;
    contentCols = mCols;

    if (mEditor->IsCenterViewEnabled() == false)
    {
        return;
    }

    cLayoutBase* layout = mEditor->GetLayout();
    COORD_T twipsPerCol = mEditor->GetTwipsPerColumn();
    if ((layout == nullptr) || (twipsPerCol <= 0))
    {
        return;
    }

    COORD_T leftMargin = layout->GetLeftMargin();
    COORD_T rightMargin = layout->GetRightMargin();
    int cols = static_cast<int>((rightMargin - leftMargin) / twipsPerCol);
    if (cols < 10)
    {
        cols = 10;
    }
    if (cols > mCols)
    {
        cols = mCols;
    }

    contentCols = cols;
    offset = (mCols - cols) / 2;
    if (offset < 0)
    {
        offset = 0;
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
/// @param  const cTheme& theme [in] color theme
///
/// @return nothing
///
/// @brief
/// Draw the editor: menu bar, top status, help panel, editor area, and bottom
/// status. The editor area shrinks to make room for an active help panel.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawEditor(cScreen& screen, const cTheme& theme)
{
    SyncNotePane();
    if (mEditor->HasPendingLayout() == true)
    {
        mEditor->IdleLayout();
    }
    if ((mNoteEditor != nullptr) && (mNoteEditor->HasPendingLayout() == true))
    {
        mNoteEditor->IdleLayout();
    }

    sStyle editorStyle;
    editorStyle.fg = mEditor->mTextColour;
    editorStyle.bg = mEditor->mBGroundColour;
    editorStyle.attrs = wordstartui::CELL_ATTR_NONE;
    screen.Clear(editorStyle);

    // Assign chrome rows top-down, honouring the visibility toggles.
    int row = 0;
    int titleRow = -1;
    int menuRow = -1;
    int topStatusRow = -1;
    int rulerRow = -1;

    if (mShowTitle == true)
    {
        titleRow = row++;
    }
    if (mShowMenu == true)
    {
        menuRow = row++;
    }
    if (mShowTopStatus == true)
    {
        topStatusRow = row++;
    }
    mTopStatusRow = topStatusRow;   // remembered for click hit-testing
    mBottomStatusRow = -1;          // set by DrawBottomStatus when it is shown

    int helpTop = row;
    int helpRows = HelpPanelRows();
    row += helpRows;

    if (mShowRuler == true)
    {
        rulerRow = row++;
    }

    int editorTop = row;
    int editorBottom = (mShowBottomStatus == true) ? (mRows - 2) : (mRows - 1);
    int editorRows = editorBottom - editorTop + 1;
    if (editorRows < 1)
    {
        editorRows = 1;
    }

    int centerOffset = 0;
    int centerCols = mCols;
    GetEditorHorizontalExtent(centerOffset, centerCols);

    sRect editorRect;
    editorRect.row = editorTop;
    editorRect.col = centerOffset;
    editorRect.rows = editorRows;
    editorRect.cols = centerCols;

    if (mNoteEditor != nullptr)
    {
        // Note pane below the text: a title row and a third of the rows
        int noteRows = std::max(1, editorRows / 3);
        int textRows = std::max(1, editorRows - noteRows - 1);
        noteRows = std::max(1, editorRows - textRows - 1);

        editorRect.rows = textRows;
        mEditor->SetChromeRows(mRows - textRows);
        mView->SetBounds(editorRect);

        sRect noteRect = editorRect;
        noteRect.row = editorTop + textRows + 1;
        noteRect.rows = noteRows;
        mNoteEditor->SetChromeRows(mRows - noteRows);
        mNoteView->SetBounds(noteRect);

        if ((textRows != mNoteTextRows) || (mResized == true))
        {
            mView->EnsureCaretVisible();
            mNoteView->EnsureCaretVisible();
            mNoteTextRows = textRows;
            mResized = false;
        }

        mView->Draw(screen);

        sStyle titleStyle;
        titleStyle.fg = mTitleFg;
        titleStyle.bg = mTitleBg;
        titleStyle.attrs = wordstartui::CELL_ATTR_BOLD;
        sRect titleRect;
        titleRect.row = editorTop + textRows;
        titleRect.col = 0;
        titleRect.rows = 1;
        titleRect.cols = mCols;
        screen.FillRect(titleRect, " ", titleStyle);
        std::string title = mEditor->GetNoteTitle();
        int titleCol = std::max(0, (mCols - static_cast<int>(title.size())) / 2);
        screen.PutText(titleRect.row, titleCol, title, titleStyle);

        mNoteView->Draw(screen);
    }
    else
    {
        mEditor->SetChromeRows(mRows - editorRows);
        mView->SetBounds(editorRect);
        if (mResized == true)
        {
            mView->EnsureCaretVisible();
            mResized = false;
        }
        mView->Draw(screen);
    }

    if (helpRows > 0)
    {
        DrawHelpPanel(screen, helpTop, helpRows);
    }

    if (rulerRow >= 0)
    {
        DrawRuler(screen, rulerRow);
    }
    if (titleRow >= 0)
    {
        DrawTitleBar(screen, titleRow);
    }
    if (topStatusRow >= 0)
    {
        DrawTopStatus(screen, topStatusRow);
    }
    if (mShowBottomStatus == true)
    {
        DrawBottomStatus(screen);
    }
    if (menuRow >= 0)
    {
        sRect menuRect;
        menuRect.row = menuRow;
        menuRect.col = 0;
        menuRect.rows = 1;
        menuRect.cols = mCols;
        mMenu.SetBounds(menuRect);
        mMenu.Draw(screen, theme);

        // Right-aligned "F10=Menu" hint.
        std::string hint = "F10=Menu";
        int hintCol = mCols - static_cast<int>(hint.size()) - 1;
        if (hintCol > 0)
        {
            screen.PutText(menuRow, hintCol, hint, theme.GetStyle(wordstartui::THEME_ROLE_MENU));
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
///
/// @return nothing
///
/// @brief
/// Draw the title bar: "filename - WordTsar <version> <status>", centred.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawTitleBar(cScreen& screen, int row)
{
    sStyle style;
    style.fg = mTitleFg;
    style.bg = mTitleBg;
    style.attrs = wordstartui::CELL_ATTR_BOLD;

    sRect bar;
    bar.row = row;
    bar.col = 0;
    bar.rows = 1;
    bar.cols = mCols;
    screen.FillRect(bar, " ", style);

    std::string title = TitleText();
    int col = (mCols - static_cast<int>(title.size())) / 2;
    if (col < 0)
    {
        col = 0;
    }
    screen.PutText(row, col, title, style);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return std::string - the title bar text
///
/// @brief
/// Build the title bar text: "filename - WordTsar <version> <status>", with
/// the editor's file name, or "untitled" when the editor has none.
///
/////////////////////////////////////////////////////////////////////////////
std::string cWSWordTsar::TitleText(void) const
{
    std::string name;
    if (mEditor->mFileSet == true)
    {
        name = mEditor->mFileName;
    }
    if (name.empty() == true)
    {
        name = "untitled";
    }

    return name + " - WordTsar " + std::string(FULLVERSION_STRING);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
///
/// @return nothing
///
/// @brief
/// Draw the top style bar: paragraph style, font, bold/italic/underline
/// indicators, change flag, and paragraph alignment.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawTopStatus(cScreen& screen, int row)
{
    sStatus status;
    Active()->GetStatus(status);

    sStyle base;
    base.fg = mStatusFg;
    base.bg = mStatusBg;
    base.attrs = wordstartui::CELL_ATTR_NONE;

    sStyle bold = base;
    bold.attrs = wordstartui::CELL_ATTR_BOLD;

    sStyle dim = base;
    dim.attrs = wordstartui::CELL_ATTR_DIM;

    sRect bar;
    bar.row = row;
    bar.col = 0;
    bar.rows = 1;
    bar.cols = mCols;
    screen.FillRect(bar, " ", base);

    auto styleFor = [&](bool active) -> sStyle
    {
        if (active == true)
        {
            return bold;
        }
        return dim;
    };

    const std::string vbar = "\xe2\x94\x82";   // box vertical

    // Right-anchored indicator block: "│ B  I  U │ * │ L  C  R  J".
    int blockStart = mCols - 27;
    if (blockStart < 20)
    {
        blockStart = 20;
    }

    // "*" lights when command tags (formatting marks) are shown, matching the
    // GUI's Command Tags indicator.
    std::string flag = " ";
    if (status.showcontrol == true)
    {
        flag = "*";
    }

    screen.PutText(row, blockStart + 0, vbar, base);
    screen.PutText(row, blockStart + 2, "B", styleFor(status.bold));
    screen.PutText(row, blockStart + 5, "I", styleFor(status.italic));
    screen.PutText(row, blockStart + 8, "U", styleFor(status.underline));
    screen.PutText(row, blockStart + 10, vbar, base);
    screen.PutText(row, blockStart + 12, flag, bold);
    screen.PutText(row, blockStart + 14, vbar, base);
    screen.PutText(row, blockStart + 16, "L", styleFor(status.just == JUST_LEFT));
    screen.PutText(row, blockStart + 19, "C", styleFor(status.just == JUST_CENTER));
    screen.PutText(row, blockStart + 22, "R", styleFor(status.just == JUST_RIGHT));
    screen.PutText(row, blockStart + 25, "J", styleFor(status.just == JUST_JUST));

    // Left divider and centred font/style name.
    screen.PutText(row, 2, vbar, base);

    std::string label = status.font;
    if (status.style.empty() == false)
    {
        label = status.style + "  " + status.font;
    }
    int fieldStart = 4;
    int fieldWidth = blockStart - fieldStart - 1;
    if (fieldWidth < 1)
    {
        fieldWidth = 1;
    }
    int labelCol = fieldStart + ((fieldWidth - static_cast<int>(label.size())) / 2);
    if (labelCol < fieldStart)
    {
        labelCol = fieldStart;
    }
    screen.PutText(row, labelCol, label, base);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int col [in] clicked column on the top status row
///
/// @return true if a clickable region was hit
///
/// @brief
/// Dispatch a left click on the top status bar. The column layout mirrors
/// DrawTopStatus: the centred font/style label opens the font selector, the
/// B/I/U glyphs toggle bold/italic/underline, "*" toggles command tags, and
/// L/C/R/J set paragraph alignment. All actions run through the shared command
/// pipeline (InjectChord) so they behave exactly like the menu items.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::HandleTopStatusClick(int col)
{
    int blockStart = mCols - 27;
    if (blockStart < 20)
    {
        blockStart = 20;
    }

    // Single-glyph indicators: accept the glyph column and the space after it.
    auto hit = [col](int c) -> bool
    {
        return (col >= c) && (col <= c + 1);
    };

    if (hit(blockStart + 2) == true)            // Bold
    {
        InjectChord(CTRL_P, 'b');
        return true;
    }
    if (hit(blockStart + 5) == true)            // Italic
    {
        InjectChord(CTRL_P, 'y');
        return true;
    }
    if (hit(blockStart + 8) == true)            // Underline
    {
        InjectChord(CTRL_P, 's');
        return true;
    }
    if (hit(blockStart + 12) == true)           // Command tags
    {
        InjectChord(CTRL_O, 'd');
        return true;
    }

    // Alignment: mirror the GUI status bar exactly. SetAlignment inserts the .oj
    // dot command at the start of the current paragraph (not at the caret, and
    // without the ^O bracket/toggle behaviour), then PerformPostCommandUpdate
    // re-lays out so the command takes effect -- the GUI eventFilter does the
    // same after each status-bar action.
    bool aligned = true;
    eJustification just = JUST_LEFT;
    if (hit(blockStart + 16) == true)           // Left
    {
        just = JUST_LEFT;
    }
    else if (hit(blockStart + 19) == true)      // Center
    {
        just = JUST_CENTER;
    }
    else if (hit(blockStart + 22) == true)      // Right
    {
        just = JUST_RIGHT;
    }
    else if (hit(blockStart + 25) == true)      // Justify
    {
        just = JUST_JUST;
    }
    else
    {
        aligned = false;
    }
    if (aligned == true)
    {
        Active()->SetAlignment(just);
        Active()->PerformPostCommandUpdate();
        return true;
    }

    // Centred font/style field: the style name sits on the left, the font name
    // on the right (matching the GUI's Style + Font status widgets). The font
    // name opens the font dialog; the style region opens the character-style
    // picker.
    sStatus status;
    Active()->GetStatus(status);
    std::string label = status.font;
    if (status.style.empty() == false)
    {
        label = status.style + "  " + status.font;
    }
    int fieldStart = 4;
    int fieldWidth = blockStart - fieldStart - 1;
    if (fieldWidth < 1)
    {
        fieldWidth = 1;
    }
    int labelCol = fieldStart + ((fieldWidth - static_cast<int>(label.size())) / 2);
    if (labelCol < fieldStart)
    {
        labelCol = fieldStart;
    }

    int fontStart = labelCol;
    if (status.style.empty() == false)
    {
        fontStart = labelCol + static_cast<int>(status.style.size()) + 2;
    }
    int fontEnd = fontStart + static_cast<int>(status.font.size());

    if ((col >= fontStart) && (col < fontEnd))
    {
        InjectChord(CTRL_P, '=');   // font selector (^P=)
        return true;
    }
    if ((col >= fieldStart) && (col < fontStart))
    {
        SelectStyle();              // character-style selector
        return true;
    }

    return false;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int col [in] clicked column on the bottom status row
///
/// @return true if a clickable field was hit
///
/// @brief
/// Dispatch a left click on the bottom status bar, mirroring the GUI: clicking
/// the Insert/Overwrite mode field toggles the mode; clicking the page field
/// opens Go To Page. The field ranges are recorded by DrawBottomStatus.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::HandleBottomStatusClick(int col)
{
    if ((col >= mModeClickStart) && (col < mModeClickEnd))
    {
        Active()->ToggleInsertOverwrite();
        Active()->PerformPostCommandUpdate();
        return true;
    }
    if ((col >= mPageClickStart) && (col < mPageClickEnd))
    {
        InjectChord(CTRL_Q, 'I');   // Go To Page (^QI)
        return true;
    }
    return false;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Present the character-style selector and apply the chosen style through the
/// shared command pipeline, so it behaves exactly like the Style menu items.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::SelectStyle(void)
{
    int index = -1;
    if (wsdialogs::SelectStyleDialog(this, index) == false)
    {
        return;
    }

    switch (index)
    {
        case 0:   // Bold
        {
            InjectChord(CTRL_P, 'b');
            break;
        }
        case 1:   // Italic
        {
            InjectChord(CTRL_P, 'y');
            break;
        }
        case 2:   // Underline
        {
            InjectChord(CTRL_P, 's');
            break;
        }
        case 3:   // Strikeout
        {
            InjectChord(CTRL_P, 'x');
            break;
        }
        case 4:   // Superscript
        {
            InjectChord(CTRL_P, 't');
            break;
        }
        case 5:   // Subscript
        {
            InjectChord(CTRL_P, 'v');
            break;
        }
        case 6:   // Font...
        {
            InjectChord(CTRL_P, '=');
            break;
        }
        case 7:   // Color...
        {
            InjectChord(CTRL_P, '-');
            break;
        }
        default:
        {
            break;
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
/// @param  int row [in] the row to draw the ruler on
///
/// @return nothing
///
/// @brief
/// Draw the ruler: margins, tab stops, paragraph indent, and caret position.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawRuler(cScreen& screen, int row)
{
    sStyle style;
    style.fg = mRulerFg;
    style.bg = mRulerBg;
    style.attrs = wordstartui::CELL_ATTR_NONE;

    int offset = 0;
    int rulerCols = mCols;
    GetEditorHorizontalExtent(offset, rulerCols);

    sRect bar;
    bar.row = row;
    bar.col = offset;
    bar.rows = 1;
    bar.cols = rulerCols;
    screen.FillRect(bar, "\xe2\x94\x80", style);

    cLayoutBase* layout = Active()->GetLayout();
    COORD_T twipsPerCol = Active()->GetTwipsPerColumn();
    if ((layout == nullptr) || (twipsPerCol <= 0))
    {
        return;
    }

    COORD_T leftMargin = layout->GetLeftMargin();

    // Tab stops.
    const std::vector<sTabStop>& tabs = layout->GetTabs();
    for (const sTabStop& tab : tabs)
    {
        int tabCol = static_cast<int>((tab.position - leftMargin) / twipsPerCol);
        if ((tabCol > 0) && (tabCol < rulerCols - 1))
        {
            std::string glyph = "\xe2\x96\xba";     // right arrow
            if (tab.type == TAB_DECIMAL)
            {
                glyph = "\xe2\x80\xa2";             // bullet
            }
            screen.PutCell(row, offset + tabCol, glyph, style);
        }
    }

    // Paragraph indent.
    COORD_T paraIndent = layout->GetParagraphMargin();
    if (paraIndent != 0)
    {
        int pmCol = static_cast<int>((paraIndent - leftMargin) / twipsPerCol);
        if ((pmCol > 0) && (pmCol < rulerCols - 1))
        {
            screen.PutCell(row, offset + pmCol, "\xc2\xb6", style);
        }
    }

    // Left and right margin markers.
    screen.PutCell(row, offset, "\xe2\x94\x9c", style);
    if (rulerCols > 1)
    {
        screen.PutCell(row, offset + rulerCols - 1, "\xe2\x94\xa4", style);
    }

    // Caret column inverted, with the marker drawn there; hidden on
    // dot/comment lines.
    cDocument* doc = Active()->GetDocument();
    if (doc != nullptr)
    {
        POSITION_T pos = doc->GetPosition();
        LINE_T caretLine = layout->GetLineFromPosition(pos);
        if (caretLine >= 0)
        {
            PARAGRAPH_T caretPara = layout->GetParagraphFromLine(caretLine);
            bool hide = layout->ParagraphIsCommand(caretPara) || layout->ParagraphIsComment(caretPara);
            if (hide == false)
            {
                bool evenPage = (layout->GetLinePageNumber(caretLine) % 2) == 0;
                COORD_T pageOffset = evenPage ? layout->GetPageOffsetEven() : layout->GetPageOffsetOdd();
                COORD_T absoluteX = layout->FindLayoutCoordInLine(pos, caretLine);
                COORD_T relativeX = absoluteX - pageOffset - leftMargin;
                int caretCol = static_cast<int>(relativeX / twipsPerCol);
                if ((caretCol >= 0) && (caretCol < rulerCols))
                {
                    sStyle inv = style;
                    inv.attrs = inv.attrs | wordstartui::CELL_ATTR_INVERSE;
                    std::string glyph = "\xe2\x94\x80";
                    const wordstartui::sCell* cell = screen.GetCell(row, offset + caretCol);
                    if ((cell != nullptr) && (cell->textUtf8.empty() == false))
                    {
                        glyph = cell->textUtf8;
                    }
                    screen.PutCell(row, offset + caretCol, glyph, inv);
                }
            }
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  cScreen& screen [in,out] target screen
///
/// @return nothing
///
/// @brief
/// Draw the bottom status line: transient message, markers, insert/overwrite
/// mode, block state, page/line/column position, and word/char counts.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::DrawBottomStatus(cScreen& screen)
{
    sStatus status;
    Active()->GetStatus(status);

    sStyle style;
    style.fg = mStatusFg;
    style.bg = mStatusBg;
    style.attrs = wordstartui::CELL_ATTR_NONE;

    int row = mRows - 1;
    sRect bar;
    bar.row = row;
    bar.col = 0;
    bar.rows = 1;
    bar.cols = mCols;
    screen.FillRect(bar, " ", style);

    // Left: transient status message, or an animated busy indicator while a
    // background layout of Active() is in progress and has work left.
    std::string message = Active()->GetStatusMessage();
    Active()->TickStatusMessage();
    if (status.macroState.empty() == false)
    {
        message = (message.empty() == true) ? status.macroState : (status.macroState + "  " + message);
    }
    if (message.empty() == false)
    {
        screen.PutText(row, 1, " " + message + " ", style);
        mBusyFrame = 0;
    }
    else if ((status.backgroundBusy == true) && (Active()->HasPendingLayout() == true))
    {
        // Rising/falling block glyphs.
        static const char* busyFrames[15] =
        {
            "\xe2\x96\x81", "\xe2\x96\x82", "\xe2\x96\x83", "\xe2\x96\x84",
            "\xe2\x96\x85", "\xe2\x96\x86", "\xe2\x96\x87", "\xe2\x96\x88",
            "\xe2\x96\x87", "\xe2\x96\x86", "\xe2\x96\x85", "\xe2\x96\x84",
            "\xe2\x96\x83", "\xe2\x96\x82", "\xe2\x96\x81"
        };
        std::string spin = busyFrames[mBusyFrame % 15];
        mBusyFrame++;
        screen.PutText(row, 1, " " + spin + " working... ", style);
    }
    else
    {
        mBusyFrame = 0;
    }

    // Right: markers, mode, block, position, counts.
    std::string mode = (status.mode == true) ? "Insert" : "Overwrite";
    std::string columns = std::string((status.columnMode == true) ? " Column" : "") +
                          ((status.columnReplace == true) ? " Column-Repl" : "");
    std::string block = (status.blockSet == true) ? "<B><K>" : "      ";
    std::string suffix = status.measureSuffix;

    char buffer[256];
    std::snprintf(buffer, sizeof(buffer),
                  "%s %s%s %s  P%ld/%ld  L%ld V%.2f%s  C%ld H%.2f%s  W:%ld Ch:%ld ",
                  status.markers.c_str(), mode.c_str(), columns.c_str(), block.c_str(),
                  status.page, status.pagecount,
                  status.line, status.vPosition, suffix.c_str(),
                  status.column, status.hPosition, suffix.c_str(),
                  status.wordcount, status.charcount);

    std::string right = buffer;
    int col = mCols - static_cast<int>(right.size());
    if (col < 0)
    {
        col = 0;
    }
    screen.PutText(row, col, right, style);

    // Record clickable field ranges (absolute columns) matching the format
    // string above: "<markers> <mode><columns> <block>  P<page>/<count> ...". The mode
    // field toggles Insert/Overwrite; the page field opens Go To Page.
    char pageBuffer[64];
    int pageLen = std::snprintf(pageBuffer, sizeof(pageBuffer), "P%ld/%ld",
                                status.page, status.pagecount);
    int modeOffset = static_cast<int>(status.markers.size()) + 1;
    mModeClickStart = col + modeOffset;
    mModeClickEnd = mModeClickStart + static_cast<int>(mode.size());
    int pageOffset = modeOffset + static_cast<int>(mode.size()) + static_cast<int>(columns.size()) + 1
                     + static_cast<int>(block.size()) + 2;
    mPageClickStart = col + pageOffset;
    mPageClickEnd = mPageClickStart + pageLen;
    mBottomStatusRow = row;
}

// =========================================================================
// Input
// =========================================================================

/////////////////////////////////////////////////////////////////////////////
///
/// @param  const sInputEvent& event [in] input event
///
/// @return true if handled
///
/// @brief
/// Route input for the current mode.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::HandleEvent(const sInputEvent& event)
{
    // Input that arrived while the startup screen showed for a file name.
    if (mDropTypeAhead == true)
    {
        return true;
    }

    // A key ends the startup screen and goes on to the Opening screen; with
    // a file name it is dropped. Escape and a mouse button press only end
    // it; other mouse events are ignored.
    if (mMode == APP_STARTUP)
    {
        if (event.type == wordstartui::INPUT_TYPE_MOUSE)
        {
            if (event.mouseAction == wordstartui::MOUSE_ACTION_PRESS)
            {
                EndStartupScreen();
            }
            return true;
        }
        EndStartupScreen();
        if ((mHaveFileArg == true) ||
            ((event.type == wordstartui::INPUT_TYPE_SPECIAL) &&
             (event.special == wordstartui::SPECIAL_KEY_ESCAPE)))
        {
            return true;
        }
    }

    if (mMode == APP_OPENING)
    {
        if (OpeningMacroPauseKey(event) == true)
        {
            return true;
        }
        return HandleOpeningKey(event);
    }

    // F1 is WordStar 7's real Help key now (see cWordStarInput::HandleSpecialKey);
    // it used to open System Preferences here, ahead of the normal input
    // pipeline -- now it falls through so mView/mInput can handle it.

    if ((mMenu.IsOpen() == false) && (MacroMenuState() != mMenuMacroState))
    {
        BuildMenus();
    }
    if (mMenu.HandleEvent(event) == true)
    {
        CheckCommandSignals();
        return true;
    }

    // A left click on the top status bar acts on its regions (font/style label,
    // B/I/U, command-tags "*", L/C/R/J alignment) instead of the editor.
    if ((event.type == wordstartui::INPUT_TYPE_MOUSE) &&
        (event.mouseAction == wordstartui::MOUSE_ACTION_PRESS) &&
        (event.mouseButton == wordstartui::MOUSE_BUTTON_LEFT) &&
        (mTopStatusRow >= 0) && (event.mouseRow == mTopStatusRow))
    {
        if (HandleTopStatusClick(event.mouseCol) == true)
        {
            // Direct edits (e.g. SetAlignment) mutate the document without going
            // through the input pipeline, so refresh the view here too.
            ActiveView()->EnsureCaretVisible();
            CheckCommandSignals();
        }
        return true;
    }

    // A left click on the bottom status bar acts on its mode/page fields.
    if ((event.type == wordstartui::INPUT_TYPE_MOUSE) &&
        (event.mouseAction == wordstartui::MOUSE_ACTION_PRESS) &&
        (event.mouseButton == wordstartui::MOUSE_BUTTON_LEFT) &&
        (mBottomStatusRow >= 0) && (event.mouseRow == mBottomStatusRow))
    {
        if (HandleBottomStatusClick(event.mouseCol) == true)
        {
            ActiveView()->EnsureCaretVisible();
            CheckCommandSignals();
        }
        return true;
    }

    // While a note is open, mouse events and pastes go to the note pane and the
    // cursor in the text stays at the note; keys go through mEditor to the note.
    cWSEditorView* target = mView;
    SyncNotePane();
    if ((mNoteView != nullptr) &&
        ((event.type == wordstartui::INPUT_TYPE_MOUSE) || (event.type == wordstartui::INPUT_TYPE_PASTE)))
    {
        target = mNoteView;
    }
    bool handled = target->HandleEvent(event);

    if (handled == true)
    {
        // A scrollbar drag sets the viewport directly; don't re-center on caret.
        if (target->DidScrollByBar() == false)
        {
            ActiveView()->EnsureCaretVisible();
        }
        CheckCommandSignals();
    }

    return handled;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  const sInputEvent& event [in] input event
///
/// @return true if handled
///
/// @brief
/// Drive the Opening screen: arrows move the file list selection, Enter opens
/// the selected file, a letter runs its Opening action.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::HandleOpeningKey(const sInputEvent& event)
{
    if ((mEditor->mHelpLevel == 4) && (HandleOpeningMenuKey(event) == true))
    {
        return true;
    }

    // An Alt letter only opens a help level 4 menu.
    if ((event.type == wordstartui::INPUT_TYPE_TEXT) && (event.alt == true))
    {
        return true;
    }

    // Tab toggles focus between the menu and the file picker and drops a
    // pending print, TOC or index request.
    if ((event.type == wordstartui::INPUT_TYPE_SPECIAL) &&
        (event.special == wordstartui::SPECIAL_KEY_TAB))
    {
        mOpeningWantPrint = false;
        mOpeningWantTOC = false;
        mOpeningWantIndex = false;
        mOpeningListActive = false;
        if (mOpeningBrowserFocus == true)
        {
            mOpeningBrowserFocus = false;
        }
        else
        {
            mOpeningBrowserFocus = true;
        }
        return true;
    }

    // F1 (help) works regardless of focus, matching real WS7 -- it's not a
    // menu item you select, it's always-available help.
    if ((event.type == wordstartui::INPUT_TYPE_FUNCTION) && (event.functionKey == 1))
    {
        ShowOpeningHelp();
        return true;
    }

    if (event.type == wordstartui::INPUT_TYPE_MOUSE)
    {
        HandleOpeningClick(event);
        return true;
    }

    const bool escape = (event.type == wordstartui::INPUT_TYPE_SPECIAL) &&
                        (event.special == wordstartui::SPECIAL_KEY_ESCAPE);

    // The file list takes every key while it has focus, and the special keys
    // (arrows, paging, Enter) otherwise. Letters without focus run the
    // Opening screen actions.
    if ((mOpeningBrowserFocus == true) ||
        ((event.type == wordstartui::INPUT_TYPE_SPECIAL) && (escape == false)))
    {
        if (escape == true)
        {
            mOpeningBrowserFocus = false;
            mOpeningListActive = false;
            mOpeningWantPrint = false;
            mOpeningWantTOC = false;
            mOpeningWantIndex = false;
            return true;
        }

        // An inactive list shows no selection: a movement key activates it
        // without moving, other keys do nothing.
        if ((mOpeningBrowserFocus == false) && (mOpeningListActive == false))
        {
            switch (event.special)
            {
                case wordstartui::SPECIAL_KEY_ARROW_UP:
                case wordstartui::SPECIAL_KEY_ARROW_DOWN:
                case wordstartui::SPECIAL_KEY_ARROW_LEFT:
                case wordstartui::SPECIAL_KEY_ARROW_RIGHT:
                case wordstartui::SPECIAL_KEY_PAGE_UP:
                case wordstartui::SPECIAL_KEY_PAGE_DOWN:
                case wordstartui::SPECIAL_KEY_HOME:
                case wordstartui::SPECIAL_KEY_END:
                    mOpeningListActive = true;
                    break;
                default:
                    break;
            }
            return true;
        }

        wsui::cFileBrowser::eAction action = mBrowser.HandleEvent(event);
        if (action == wsui::cFileBrowser::ACTION_FILE)
        {
            OpenOpeningSelection();
            return true;
        }
        if ((action == wsui::cFileBrowser::ACTION_EXIT_TOP) && (mOpeningBrowserFocus == true))
        {
            mOpeningBrowserFocus = false;
            mOpeningListActive = false;
            mOpeningWantPrint = false;
            mOpeningWantTOC = false;
            mOpeningWantIndex = false;
        }
        return true;
    }

    // ----- Letters; Escape without list focus does nothing -----
    eOpeningAction action{};
    bool haveAction = false;

    if ((event.type == wordstartui::INPUT_TYPE_TEXT) && (event.textUtf8.empty() == false))
    {
        int index = 0;
        haveAction = OpeningKeyAction(event.textUtf8[0], action, index);
        if ((haveAction == false) && (IsUnavailableOpeningKey(event.textUtf8[0]) == true))
        {
            ShowNotAvailable();
        }
    }

    if (haveAction == false)
    {
        return true;
    }

    RunOpeningAction(action);

    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  const sInputEvent& event [in] mouse event
///
/// @return nothing
///
/// @brief
/// Act on a left click on the Opening screen. At help levels 0 to 3 a click
/// on a panel entry runs it like its key. A click on a file list entry
/// activates the list, selects the entry and opens it: a folder is entered,
/// a file is loaded.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::HandleOpeningClick(const sInputEvent& event)
{
    if ((event.mouseAction != wordstartui::MOUSE_ACTION_PRESS) ||
        (event.mouseButton != wordstartui::MOUSE_BUTTON_LEFT))
    {
        return;
    }

    if (mEditor->mHelpLevel != 4)
    {
        for (const sOpeningHit& hit : mOpeningPanelHits)
        {
            if ((event.mouseRow != hit.row) || (event.mouseCol < hit.col) || (event.mouseCol >= hit.end))
            {
                continue;
            }
            if (hit.item < 0)
            {
                ShowOpeningHelp();
                return;
            }
            const char key = kOpeningItems[hit.item].key;
            eOpeningAction action{};
            int index = 0;
            if (OpeningKeyAction(key, action, index) == true)
            {
                RunOpeningAction(action);
            }
            else if (IsUnavailableOpeningKey(key) == true)
            {
                ShowNotAvailable();
            }
            return;
        }
    }

    if (mBrowser.EntryAt(event.mouseRow, event.mouseCol) < 0)
    {
        return;
    }

    mOpeningListActive = true;
    if (mBrowser.HandleEvent(event) == wsui::cFileBrowser::ACTION_FILE)
    {
        OpenOpeningSelection();
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Load the file selected in the Opening list and switch to the edit screen,
/// then run a pending print, TOC or index request on it.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OpenOpeningSelection(void)
{
    mOpeningListActive = false;
    if (mEditor->SaveBeforeReplace() == false)
    {
        mOpeningWantPrint = false;
        mOpeningWantTOC = false;
        mOpeningWantIndex = false;
        return;
    }
    mFilename = mBrowser.GetSelectedFile();
    mEditor->SetStatusMessage("", false, 0);
    mEditor->LoadFile(mFilename);
    mEditor->RelayoutAndRedraw();
    if (mOpeningWantPrint == true)
    {
        mOpeningWantPrint = false;
        mEditor->Print();
    }
    if (mOpeningWantTOC == true)
    {
        mOpeningWantTOC = false;
        GenerateTOCFromFile();
    }
    if (mOpeningWantIndex == true)
    {
        mOpeningWantIndex = false;
        GenerateIndexFromFile();
    }
    // Assigned directly so a message from Print stays.
    mMode = APP_EDITOR;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  char typed [in] typed character, either case
/// @param  eOpeningAction& action [out] action of the matching item
/// @param  int& index [out] index of the matching item in kOpeningItems
///
/// @return true if an enabled Opening item has this letter
///
/// @brief
/// Find the enabled Opening item for a typed letter. WordTsar's own entries
/// answer at help levels 0 to 3 only.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::OpeningKeyAction(char typed, eOpeningAction& action, int& index) const
{
    char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(typed)));

    const int count = (mEditor->mHelpLevel == 4) ? kOpeningOwnFirst : kOpeningCount;
    for (int item = 0; item < count; ++item)
    {
        const sOpeningItem& entry = kOpeningItems[item];
        if ((entry.key != 0) && (entry.enabled == true) &&
            (std::toupper(static_cast<unsigned char>(entry.key)) == upper))
        {
            action = entry.action;
            index = item;
            return true;
        }
    }
    return false;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  const sInputEvent& event [in] input event
///
/// @return true if the Opening menu bar consumed the event
///
/// @brief
/// Route an Opening screen event to the help level 4 menu bar. An open menu
/// takes every key. F10, Alt+letter and mouse clicks go to the bar. Plain F,
/// U, A and H open their menus while the file list does not have focus;
/// other letters are left to the Opening screen actions.
///
/////////////////////////////////////////////////////////////////////////////
bool cWSWordTsar::HandleOpeningMenuKey(const sInputEvent& event)
{
    if (mOpeningMenu.IsOpen() == true)
    {
        mOpeningMenu.HandleEvent(event);
        return true;
    }

    if ((event.type == wordstartui::INPUT_TYPE_MOUSE) ||
        (event.type == wordstartui::INPUT_TYPE_FUNCTION))
    {
        return mOpeningMenu.HandleEvent(event);
    }

    if ((event.type != wordstartui::INPUT_TYPE_TEXT) || (event.textUtf8.empty() == true))
    {
        return false;
    }

    if (event.alt == true)
    {
        return mOpeningMenu.HandleEvent(event);
    }

    if (mOpeningBrowserFocus == true)
    {
        return false;
    }

    char typed = static_cast<char>(std::tolower(static_cast<unsigned char>(event.textUtf8[0])));
    if ((typed != 'f') && (typed != 'u') && (typed != 'a') && (typed != 'h'))
    {
        return false;
    }

    sInputEvent altEvent = event;
    altEvent.textUtf8 = std::string(1, typed);
    altEvent.alt = true;
    return mOpeningMenu.HandleEvent(altEvent);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  eOpeningAction action [in] Opening screen action to run
///
/// @return nothing
///
/// @brief
/// Run one Opening screen action.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::RunOpeningAction(eOpeningAction action)
{
    switch (action)
    {
        case eOpeningAction::EXIT:
            Quit();
            break;

        case eOpeningAction::OPEN_DOCUMENT:
        case eOpeningAction::CHANGE_DIRECTORY:
            mOpeningWantPrint = false;
            mOpeningWantTOC = false;
            mOpeningWantIndex = false;
            mOpeningBrowserFocus = true;
            break;

        case eOpeningAction::PRINT_FILE:
            mOpeningWantPrint = true;
            mOpeningWantTOC = false;
            mOpeningWantIndex = false;
            mOpeningBrowserFocus = true;
            break;

        case eOpeningAction::TABLE_OF_CONTENTS:
            mOpeningWantPrint = false;
            mOpeningWantTOC = true;
            mOpeningWantIndex = false;
            mOpeningBrowserFocus = true;
            break;

        case eOpeningAction::INDEX_DOCUMENT:
            mOpeningWantPrint = false;
            mOpeningWantTOC = false;
            mOpeningWantIndex = true;
            mOpeningBrowserFocus = true;
            break;

        case eOpeningAction::SPEED_WRITE:
            mFilename.clear();
            SetMode(APP_EDITOR);
            break;

        case eOpeningAction::ABOUT:
            ShowAboutWordTsar();
            break;

        case eOpeningAction::PREFERENCES:
            OpenSystemPreferences();
            break;

        case eOpeningAction::RECENT_FILES:
            OpenRecentFiles();
            break;

        case eOpeningAction::DISPLAY_STATUS:
            ShowOpeningStatus();
            break;

        default:
            // Fax, print-from-keyboard, index/TOC, protect, rename/copy/
            // delete, turn-directory-off, macros, run-a-DOS-command and
            // additional are all disabled in kOpeningItems (nobody needs a DOS shell from
            // here today, same as fax), so this is unreachable via normal
            // dispatch -- kept as a safe no-op rather than a fallthrough
            // NotImplemented, since none of these can currently be selected.
            break;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  eAppMode mode [in] screen to show
///
/// @return nothing
///
/// @brief
/// Switch between the startup, Opening and edit screens. The "Not available
/// in WordTsar" message does not carry over to a different screen; other
/// status messages stay until they time out.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::SetMode(eAppMode mode)
{
    if ((mode != mMode) && (mEditor->GetStatusMessage() == kNotAvailableMessage))
    {
        mEditor->SetStatusMessage("", false, 0);
    }
    mMode = mode;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Report on the status line that the chosen entry is not available. An
/// error message that is still showing is kept.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::ShowNotAvailable(void)
{
    if (Active()->IsStatusError() == true)
    {
        return;
    }
    Active()->SetStatusMessage(kNotAvailableMessage);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show a small status screen (version, current directory, free disk space)
/// -- real WS7's own Opening Menu "?" (display status).
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::ShowOpeningStatus(void)
{
    std::string directory = mBrowser.GetCurrentDirectory();

    std::string text = std::string("WordTsar ") + FULLVERSION_STRING + "\n";
    text += "Current directory: " + directory + "\n";

    std::error_code ec;
    std::filesystem::space_info space = std::filesystem::space(directory, ec);
    if (!ec)
    {
        text += "Disk space: " + FreeSpaceText(space.available);
    }

    wsdialogs::MessageBox(this, "Status", text);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param bytes [in] free space in bytes
///
/// @return the free space as "%.1f GB free", with 1 GB = 1000^3 bytes
///
/////////////////////////////////////////////////////////////////////////////
std::string cWSWordTsar::FreeSpaceText(std::uintmax_t bytes)
{
    double freeGb = static_cast<double>(bytes) / (1000.0 * 1000.0 * 1000.0);
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.1f GB free", freeGb);
    return buffer;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show WordTsar's real legal notices: copyright, no-warranty disclaimer,
/// redistribution rights, and how to view the full licence text -- AGPL
/// §5(d)/§0's "Appropriate Legal Notices." Reached via Help -> About
/// WordTsar. Deliberately separate from About(), which stays the
/// memory/status screen reachable via ^O? and the Opening Menu's "?".
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::ShowAboutWordTsar(void)
{
    wsdialogs::ScrollingMessageBox(this, "About WordTsar", AboutMessage());
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the message of the About WordTsar box
///
/////////////////////////////////////////////////////////////////////////////
std::string cWSWordTsar::AboutMessage(void) const
{
    return abouttext::AboutText();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Show brief instructions for the Opening Menu -- real WS7's own Opening
/// Menu "F1" (help).
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::ShowOpeningHelp(void)
{
    wsdialogs::MessageBox(this, "Help",
        "Press the highlighted letter to choose a command, or use the arrow "
        "keys and Enter. Tab moves focus into the file list below.");
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Real WS7's own Opening Menu "T" (table of contents): GenerateFromFile()
/// for the table of contents.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::GenerateTOCFromFile(void)
{
    GenerateFromFile(false);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Real WS7's own Opening Menu "I" (index a document): GenerateFromFile()
/// for the index.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::GenerateIndexFromFile(void)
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
/// A source with a generated file's name (cTOCIndexGenerator::IsOutputName)
/// is refused. mFilename is loaded into a hidden editor with mEditor's code page,
/// page setup, language and note fonts and without the newer-backup
/// check, and the generator runs on it;
/// mEditor's document is not touched. Every .tc/.tc1-.tc9 entry goes to
/// its table's file, or the .ix entries and index marks to NAME.IDX. When
/// files cannot be written, the message names them. When all were
/// written, the status line names them too. No generated file is opened.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::GenerateFromFile(bool index)
{
    const std::string title = index ? "Index" : "Table of Contents";

    if (cTOCIndexGenerator::IsOutputName(mFilename) == true)
    {
        wsdialogs::MessageBox(this, title, cTOCIndexGenerator::OutputNameMessage(mFilename));
        return;
    }

    std::vector<std::string> written;
    std::vector<std::string> failed;
    bool readable = false;
    {
        cWSEditorCtrl generator;
        generator.SetCheckNewerBackup(false);
        generator.SetCodePage(mEditor->GetCodePage());
        generator.mSpellCheckLanguage = mEditor->mSpellCheckLanguage;
        cLayoutBase* layout = mEditor->GetLayout();
        if ((layout != nullptr) && (generator.GetLayout() != nullptr))
        {
            generator.GetLayout()->SetHyphenationLanguage(mEditor->mSpellCheckLanguage);
            generator.SetPageSetup(layout->GetPageSetup());
            generator.GetLayout()->SetNoteFont(NOTE_KIND_FOOTNOTE, layout->GetNoteFont(NOTE_KIND_FOOTNOTE));
            generator.GetLayout()->SetNoteFont(NOTE_KIND_ENDNOTE, layout->GetNoteFont(NOTE_KIND_ENDNOTE));
        }

        readable = generator.LoadFile(mFilename);
        if (readable && index)
        {
            std::string outputFile;
            std::string failedFile;
            if (cTOCIndexGenerator::GenerateIndex(&generator, mFilename, outputFile, &failedFile))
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
            cTOCIndexGenerator::GenerateTOC(&generator, mFilename, written, &failed);
        }
    }

    if (readable == false)
    {
        wsdialogs::MessageBox(this, title, "Cannot read\n" + mFilename);
        return;
    }

    if (failed.empty() == false)
    {
        std::string text = "Cannot write";
        for (const std::string& path : failed)
        {
            text += "\n" + path;
        }
        if (written.empty() == false)
        {
            text += "\n\nWrote:";
            for (const std::string& path : written)
            {
                text += "\n" + path;
            }
        }
        wsdialogs::MessageBox(this, title, text);
        return;
    }

    if (written.empty() == true)
    {
        wsdialogs::MessageBox(this, title,
            std::string("No .") + (index ? "ix" : "tc") + " entries were found in\n" + mFilename);
        return;
    }

    std::string text = "Wrote:\n";
    for (const std::string& path : written)
    {
        text += path + "\n";
    }
    wsdialogs::MessageBox(this, title, text);
    mEditor->SetStatusMessage(cTOCIndexGenerator::WrittenStatus(written));
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Real WS7's own Insert -> Index/TOC Entry -> TOC Entry command (classic
/// .tc). Prompts for the entire line of text to appear in the table of
/// contents -- extra leading spaces indent it, and a bare # marks where
/// the real page number goes at generation time -- then inserts
/// ".tc <text>" as its own line right before the current one.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::InsertTOCEntry(void)
{
    std::string text;
    if (wsdialogs::InputBox(this, "Table of Contents Entry",
            "Text to appear in the table of contents:", text) == false)
    {
        return;
    }
    if (text.empty())
    {
        return;
    }

    mEditor->InsertDotCommandEntry(".tc", text);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// A read of the terminal found no input: the input typed during the
/// startup screen has all been read.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OnIdle(void)
{
    mDropTypeAhead = false;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  now [in] the current time
///
/// @return nothing
///
/// @brief
/// Periodic auto-save, driven off the frame loop: the recovery file every
/// RECOVERY_INTERVAL_SEC seconds, the -bak backup at the interval of the
/// settings, where 0 means no backup.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::TickAutoSave(std::chrono::steady_clock::time_point now)
{
    if (mMode != APP_EDITOR)
    {
        return;
    }
    if ((now - mLastRecovery) >= std::chrono::seconds(cEditorBase::RECOVERY_INTERVAL_SEC))
    {
        mEditor->AutoSaveRecovery();
        mLastRecovery = now;
    }
    if (mEditor->mAutoSaveIntervalSec > 0)
    {
        if ((now - mLastAutoSave) >= std::chrono::seconds(mEditor->mAutoSaveIntervalSec))
        {
            mEditor->AutoSaveBackup();
            mLastAutoSave = now;
        }
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  cTerminalDriver& driver [in,out] terminal driver
///
/// @return nothing
///
/// @brief
/// Place the hardware cursor at the caret in editor mode; hide it otherwise.
///
/////////////////////////////////////////////////////////////////////////////
void cWSWordTsar::OnAfterDraw(cTerminalDriver& driver)
{
    // Cache the terminal's capabilities so dialogs (e.g. the color picker) can
    // query the color depth via HostCapabilities().
    mCapabilities = driver.GetCapabilities();

    // Pass the terminal's attribute capabilities to the editor once the driver
    // is up, so unsupported attributes fall back to substitute colors.
    if (mCapsApplied == false)
    {
        mEditor->SetTermCapabilities(mCapabilities.bold, mCapabilities.italic, mCapabilities.underline, mCapabilities.strikethrough);
        mCapsApplied = true;
    }

    // A termination signal (SIGTERM/SIGHUP/SIGINT) only set a flag. Break the
    // event loop; the emergency save runs after the loop exits (in Run()), in
    // clean context with the terminal already restored -- doing a full SaveFile
    // mid-frame would re-enter the renderer.
    if (gShutdownPending != 0)
    {
        Quit();
        return;
    }

    TickStartupScreen();

    OfferStartupRecovery();

    // Messages from before the terminal opened, such as a command-line load's
    mEditor->ShowPendingMessages();

    TickAutoSave(std::chrono::steady_clock::now());

    cWSEditorView* view = (mMode == APP_EDITOR) ? ActiveView() : mView;
    if ((mMode == APP_EDITOR) && (view->CaretVisible() == true))
    {
        // Insert mode draws a blinking block; overwrite mode draws a steady
        // block that covers the character.
        wordstartui::eCursorShape shape = (Active()->mInsertMode == true)
                                              ? wordstartui::CURSOR_SHAPE_BLOCK
                                              : wordstartui::CURSOR_SHAPE_BLOCK_STEADY;
        driver.SetCursorShape(shape);
        driver.SetCursor(view->GetCaretRow(), view->GetCaretCol(), true);
    }
    else
    {
        driver.SetCursor(0, 0, false);
    }
}
