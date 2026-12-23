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
 * @file main.cpp
 *
 * @brief GUI application entry point for WordTsar.
 *
 * Initializes the Qt application, installs crash handlers and creates the
 * main application window.
 *
 * @section main_startup Startup Sequence
 * 1. Creates cWordTsarApplication (a QApplication subclass that also catches
 *    QEvent::FileOpen -- how Finder/Launch Services-routed opens actually
 *    arrive, as opposed to a direct command-line invocation's argv)
 * 2. Installs crash handlers via the chillout library for crash reporting
 * 3. Creates the main cWordTsar window (QMainWindow) and registers it with
 *    the application object so a FileOpen event has somewhere to deliver to
 * 4. If a filename is passed on the command line, loads it after the window
 *    is shown
 * 5. Enters the Qt event loop (QApplication::exec())
 *
 * @section main_crash Crash Handling
 * The chillout crash callback is invoked on unhandled exceptions and signals.
 * It generates a cDebugReport (system info, backtrace, core dump) and writes
 * a dump file before exiting. The crash handler runs outside the normal event
 * loop to maximize the chance of successful report generation.
 * SIGTERM is not a crash: cTerminateSignal takes it over, saves unsaved
 * changes to the recovery file and exits without a report or dialog.
 *
 * @author Gerald Brandt
 * @copyright GNU Affero General Public License v3.0
 *
 * @see cWordTsar Main application window class
 * @see cDebugReport Crash report generator
 */

#include <cstdlib>
#include <QApplication>
#include <QFileOpenEvent>
#include <QStringList>

#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif

#include "src/gui/wordtsar.h"
#include "src/core/include/version.h"
#include "src/core/include/utils.h"
#include "src/core/utils/config.h"
#include "src/gui/debugreport/debugreport.h"
#include "src/gui/utils/terminatesignal.h"
#include "src/gui/utils/maceditmenu.h"


#include "chillout/chillout.h"

cDebugReport *gReport ;

/////////////////////////////////////////////////////////////////////////////
///
/// @class cWordTsarApplication
///
/// @brief
/// QApplication subclass that catches QEvent::FileOpen -- how macOS actually
/// delivers "open this file" requests routed through Launch Services (Finder
/// double-click, drag-onto-dock-icon, or "open -a WordTsar.app file.docx"
/// when the app isn't already running). Plain argv only covers direct
/// command-line invocation of the binary itself; Finder-style opens never
/// reach argc/argv at all. Qt queues a FileOpen event that arrives before
/// the event loop starts and delivers it once exec() runs, so setting
/// mMainWindow before exec() (done in main(), below) is sufficient even
/// though the event itself may arrive earlier.
///
/////////////////////////////////////////////////////////////////////////////
class cWordTsarApplication : public QApplication
{
public:
    cWordTsarApplication(int &argc, char **argv) : QApplication(argc, argv) {}

    // Call once the main window has actually been shown (not right after
    // construction) -- flushes any FileOpen event queued before this point.
    // A cold `open -a WordTsar.app file` launch (Finder double-click /
    // right-click Open With) can deliver the Apple Event early enough that
    // it arrives before the window even exists, and Qt only delivers a
    // given FileOpen event once, so it must be queued rather than dropped.
    // Flushing it here rather than right after construction matters:
    // LoadFile()'s layout pass (LayoutDocument(), CalculateCaretPosition(),
    // ScrollIntoView()) needs a real, shown editor viewport -- run it
    // against the construction-time widget (default/zero geometry) and it
    // hangs/crashes. A plain command-line launch never hit this, because
    // its LoadFile() call already ran after w.show().
    // Returns true if a queued file was loaded. WordTsar is single-document,
    // so if more than one FileOpen event queued up before the window was
    // shown (e.g. a multi-file Finder selection), only the last one is
    // loaded -- loading the earlier ones would just be immediately
    // discarded work. The return value lets main() skip a redundant argv
    // load of the same file.
    bool SetMainWindow(cWordTsar *window)
    {
        mMainWindow = window;
        bool loadedFile = !mPendingFiles.isEmpty();
        if (loadedFile)
        {
            mMainWindow->LoadFile(mPendingFiles.last());
        }
        mPendingFiles.clear();
        return loadedFile;
    }

    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::FileOpen)
        {
            QFileOpenEvent *openEvent = static_cast<QFileOpenEvent*>(e);
            if (mMainWindow != nullptr)
            {
                mMainWindow->LoadFile(openEvent->file());
            }
            else
            {
                mPendingFiles.append(openEvent->file());
            }
            return true;
        }
        return QApplication::event(e);
    }

private:
    cWordTsar *mMainWindow = nullptr;
    QStringList mPendingFiles;
};

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int argc [in] number of command-line arguments
/// @param  char *argv[] [in] command-line argument strings
///
/// @return application exit code
///
/// @brief
/// Application entry point. Initializes Qt, installs crash handlers,
/// creates the main WordTsar window, and enters the event loop. Loads a file from the command line if provided.
///
/////////////////////////////////////////////////////////////////////////////
int main(int argc, char *argv[])
{
    // AppKit reads these when the QApplication builds the menu bar
    RegisterMacEditMenuDefaults();
    InstallMacEditMenuCleanup();

    cWordTsarApplication app(argc, argv);

    // QApplication sets the locale from the environment
    UseCDecimalPoint();

    // install crash handler
    cDebugReport mReport ;
    gReport = &mReport ;
    gReport->SetName(argv[0]) ;

#ifndef DEBUG
    auto &chillout = Debug::Chillout::getInstance();
    // install various crash handlers
#ifdef _WIN32
    wchar_t *buffer = _wgetcwd(NULL, 0);
    chillout.init(L"WordTsar", buffer);
#else
    chillout.init("WordTsar", cConfig::GetLogDir());
    gReport->SetBacktraceFile(chillout.getBacktraceFilePath());
#endif
    chillout.setBacktraceCallback([](const char * const stackEntry) {
        fprintf(stderr, "my trace:  %s", stackEntry);
    });

    chillout.setCrashCallback([&chillout]()
    {
        // Generate backtrace and core dump first
        chillout.backtrace();
        chillout.createCrashDump();

        // Create the ZIP crash report before attempting Qt dialog.
        // Coalesce() must run first because Show() calls QDialog::exec()
        // which is unsafe in signal context and may crash or hang.
        gReport->Coalesce();

        // Best-effort: show dialog for user notes (may fail in signal context)
        gReport->Show();

        std::_Exit(1);      // no clean-up in a crashed process
    });
#endif


    cWordTsar w(argc, argv);

    // SIGTERM (kill, logout) is a request to quit, not a crash: replaces
    // chillout's SIGTERM action. The emergency save runs in the event loop,
    // then the loop exits without the close prompt.
    cTerminateSignal terminateSignal([&w]()
    {
        EmergencySaveOnTerminate(w.GetEditorCtrl());
        QCoreApplication::exit(0);
    });

    // Window size and centering on the primary screen are applied in
    // cWordTsar::ReadConfig()'s deferred callback, after the first layout.

    w.show();
    app.processEvents();

    // The recovery files left behind come before any file to open
    bool recovered = w.StartupRecovery();

    // Register the main window now that it's actually shown and laid out
    // -- see cWordTsarApplication::SetMainWindow() for why this can't
    // happen any earlier. Delivers any FileOpen event (Finder "Open With"
    // / dock-drop launch) queued up to this point.
    bool openedFromFinder = app.SetMainWindow(&w);

    // filename as argument -- skip if a Finder-delivered file was already
    // loaded above, so the same file isn't parsed and laid out twice, or
    // when a document was recovered
    if(argc > 1 && !openedFromFinder && recovered)
    {
        w.SetStatus(QString("A document was recovered, so ") + QString(argv[1]) + QString(" was not opened.")) ;
    }
    else if(argc > 1 && !openedFromFinder)
    {
        QString arg(argv[1]) ;
        app.processEvents() ;

        w.LoadFile(arg) ;
    }

#ifdef DO_TEST
    cTest test ;
    test.StartTest() ;
#endif

    return app.exec();
}
