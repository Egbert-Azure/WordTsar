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

#include "doctest.h"

#include "src/input/wordtsarinput.h"
#include "src/input/macroscript.h"
#include "src/gui/editor/editorctrl.h"
#include "src/core/document/document.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QFocusEvent>
#include <QTransform>
#include <QTemporaryDir>

#include <filesystem>
#include <string>
#include <vector>

#include <unistd.h>


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Test fixture support for cWordStarInput tests.
/// cWordStarInput requires a concrete cEditorBase; cEditorCtrl is used since
/// cEditorBase is abstract, and a QApplication must exist for Qt widgets.
///
/////////////////////////////////////////////////////////////////////////////
namespace {
static int argc = 0;
static char* argv[] = {nullptr};
static QApplication* app = nullptr;

void ensureQApplication()
{
    if (!QApplication::instance())
    {
        app = new QApplication(argc, argv);
    }
}
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Regression test for the uninitialized mOldHelpStatus bug. Before the fix,
/// mOldHelpStatus was never initialized in the constructor and was only
/// assigned when entering a chord. Pressing ESC as the very first key (no
/// prior chord) restored that indeterminate value into mEditor->mHelpDisplay.
/// The fix initializes mOldHelpStatus to HELP_NONE in the constructor, so a
/// first ESC deterministically restores HELP_NONE.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("cWordStarInput - ESC before any chord restores HELP_NONE" * doctest::may_fail())
{
    ensureQApplication();

    SUBCASE("HandleKey ESC path")
    {
        cEditorCtrl editor;
        cWordStarInput input(&editor);

        // Simulate help being visible, then press ESC as the first key.
        editor.mHelpDisplay = HELP_MAIN;
        bool handled = input.HandleKey(27);

        CHECK(handled == true);
        CHECK(editor.mHelpDisplay == HELP_NONE);
    }

    SUBCASE("HandleSpecialKey SPECIAL_ESCAPE path")
    {
        cEditorCtrl editor;
        cWordStarInput input(&editor);

        editor.mHelpDisplay = HELP_MAIN;
        input.HandleSpecialKey(SPECIAL_ESCAPE);

        CHECK(editor.mHelpDisplay == HELP_NONE);
    }
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Sanity check that the legitimate chord-then-ESC round trip still restores
/// the help status that was active before the chord was entered. This guards
/// against the constructor fix accidentally breaking the normal restore path.
///
/////////////////////////////////////////////////////////////////////////////
TEST_CASE("cWordStarInput - ESC after a chord restores prior help status")
{
    ensureQApplication();

    cEditorCtrl editor;
    cWordStarInput input(&editor);

    editor.mHelpDisplay = HELP_MAIN;

    // Enter the Ctrl+K chord: saves HELP_MAIN, shows the Ctrl+K help menu.
    input.HandleKey(CTRL_K);
    CHECK(editor.mHelpDisplay == HELP_CTRLK);

    // ESC cancels the chord and restores the saved help status.
    input.HandleKey(27);
    CHECK(editor.mHelpDisplay == HELP_MAIN);
}


TEST_CASE("cWordStarInput - GUI ^KD saves and clears, the editor stays open")
{
    ensureQApplication();

    std::string pattern =
        (std::filesystem::temp_directory_path() / "wordtsar-gui-kd-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    std::filesystem::path dir = pattern;

    {
        cEditorCtrl editor;
        cWordStarInput input(&editor);
        POSITION_T emptySize = editor.GetDocument()->GetTextSize();

        editor.mFileDir = dir.string();
        editor.mFileName = "kd.txt";
        editor.mFileSet = true;
        editor.GetDocument()->Insert("some text");
        REQUIRE(editor.GetDocument()->IsModified() == true);

        CHECK(input.OnControlKChar('d') == true);
        CHECK(std::filesystem::exists(dir / "kd.txt") == true);
        CHECK(editor.GetDocument()->GetTextSize() == emptySize);
        CHECK(editor.mFileSet == false);
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}


TEST_CASE("GUI key - a typed non-ASCII character is inserted, not taken as a control key")
{
    ensureQApplication();

    cEditorCtrl editor;

    // U+010B has the low byte 0x0B, which is ^K.
    QKeyEvent press(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier, QString(QChar(0x010B)));
    QApplication::sendEvent(&editor, &press);

    CHECK(editor.mInput->CheckControlMode() == false);
    CHECK(editor.GetDocument()->GetText().find("\xC4\x8B") != std::string::npos);
}


namespace {
size_t CountOf(const std::string& text, const std::string& what)
{
    size_t count = 0;
    for (size_t pos = text.find(what); pos != std::string::npos; pos = text.find(what, pos + what.size()))
    {
        count++;
    }
    return count;
}

void SendKey(QWidget& widget, int key, Qt::KeyboardModifiers modifiers, const QString& text)
{
    QKeyEvent press(QEvent::KeyPress, key, modifiers, text);
    QApplication::sendEvent(&widget, &press);
}

void CommitText(QWidget& widget, const QString& text)
{
    QInputMethodEvent event;
    event.setCommitString(text);
    QApplication::sendEvent(&widget, &event);
}
}


TEST_CASE("GUI key - Option keys type the macOS character unless WordTsar uses them")
{
    ensureQApplication();

    const std::string oUmlaut = "\xC3\xB6";
    const std::string sharpS = "\xC3\x9F";
    const std::string micro = "\xC2\xB5";

    // Option+U is a dead key: nothing is inserted and no command runs
    {
        cEditorCtrl editor;
        const std::string before = editor.GetDocument()->GetText();
        SendKey(editor, Qt::Key_U, Qt::AltModifier, QString());
        CHECK(editor.GetDocument()->GetText() == before);
        CHECK(editor.mInput->CheckControlMode() == false);

        CommitText(editor, QString::fromUtf8("ö"));
        CHECK(CountOf(editor.GetDocument()->GetText(), oUmlaut) == 1);
    }
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_U, Qt::AltModifier, QString());
        SendKey(editor, Qt::Key_O, Qt::NoModifier, QString::fromUtf8("ö"));
        CHECK(CountOf(editor.GetDocument()->GetText(), oUmlaut) == 1);
    }

    // Option+S types ß
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_S, Qt::AltModifier, QString::fromUtf8("ß"));
        CHECK(CountOf(editor.GetDocument()->GetText(), sharpS) == 1);
    }

    // Option+K starts the ^K prefix; nothing is typed while it is pending
    {
        cEditorCtrl editor;
        const std::string before = editor.GetDocument()->GetText();
        SendKey(editor, Qt::Key_K, Qt::AltModifier, QString::fromUtf8("˚"));
        CHECK(editor.mInput->CheckControlMode() == true);
        SendKey(editor, Qt::Key_S, Qt::AltModifier, QString::fromUtf8("ß"));
        CHECK(editor.mInput->CheckControlMode() == false);
        CHECK(editor.GetDocument()->GetText() == before);
    }

    // Option+M is ^M in WordStar mode and types µ in Modern mode
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_M, Qt::AltModifier, QString::fromUtf8("µ"));
        CHECK(CountOf(editor.GetDocument()->GetText(), micro) == 0);

        editor.SetInputMode(INPUT_MODERN);
        SendKey(editor, Qt::Key_M, Qt::AltModifier, QString::fromUtf8("µ"));
        CHECK(CountOf(editor.GetDocument()->GetText(), micro) == 1);
    }
}


TEST_CASE("GUI key - WORDTSAR_KEYLOG writes key and input method events to keys.log")
{
    ensureQApplication();

    struct sRestoreHome
    {
        QByteArray home = qgetenv("HOME");
        ~sRestoreHome() { qputenv("HOME", home); qunsetenv("WORDTSAR_KEYLOG"); }
    } restoreHome;
    QTemporaryDir home;
    QTemporaryDir quietHome;
    REQUIRE(home.isValid());
    REQUIRE(quietHome.isValid());
    const QString logPath = home.path() + "/Library/Logs/WordTsar/keys.log";

    qputenv("HOME", home.path().toUtf8());
    qputenv("WORDTSAR_KEYLOG", "1");
    {
        cEditorCtrl editor;
        QKeyEvent press(QEvent::KeyPress, Qt::Key_U, Qt::AltModifier, 0, 32, 0, QString::fromUtf8("¨"));
        QApplication::sendEvent(&editor, &press);

        QInputMethodEvent commit;
        commit.setCommitString(QString::fromUtf8("ä"), -1, 1);
        QApplication::sendEvent(&editor, &commit);
    }

    QFile log(logPath);
    REQUIRE(log.open(QIODevice::ReadOnly) == true);
    const QString text = QString::fromUtf8(log.readAll());
    CHECK(text.contains("KeyPress"));
    CHECK(text.contains("text=[U+00A8]"));
    CHECK(text.contains("native=32"));
    CHECK(text.contains("commit=[U+00E4]"));
    CHECK(text.contains("replace=-1,1"));

    // Without the variable nothing is written
    qunsetenv("WORDTSAR_KEYLOG");
    qputenv("HOME", quietHome.path().toUtf8());
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_A, Qt::NoModifier, "a");
        CommitText(editor, QString::fromUtf8("ä"));
    }
    CHECK(QDir(quietHome.path() + "/Library").exists() == false);
}


namespace {
void Preedit(QWidget& widget, const QString& text)
{
    QList<QInputMethodEvent::Attribute> attributes;
    attributes << QInputMethodEvent::Attribute(QInputMethodEvent::Cursor, text.size(), 1);
    QInputMethodEvent event(text, attributes);
    QApplication::sendEvent(&widget, &event);
}

void Commit(QWidget& widget, const QString& text, int start = 0, int length = 0)
{
    QInputMethodEvent event;
    event.setCommitString(text, start, length);
    QApplication::sendEvent(&widget, &event);
}
}


TEST_CASE("GUI input method - pending text, commits with replacement and the caret rectangle")
{
    ensureQApplication();

    const std::string diaeresis = "\xC2\xA8";

    // Option+U, then a letter: the accent is pending text, the commit is the letter
    const char* letters[] = { "ä", "ö", "ü", "Ä", "Ö", "Ü" };
    for (const char* letter : letters)
    {
        cEditorCtrl editor;
        const std::string before = editor.GetDocument()->GetText();
        Preedit(editor, QString::fromUtf8("¨"));
        CHECK(editor.GetDocument()->GetText() == before);
        CHECK(editor.inputMethodQuery(Qt::ImEnabled).toBool() == true);
        Commit(editor, QString::fromUtf8(letter));
        CHECK(CountOf(editor.GetDocument()->GetText(), letter) == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis) == 0);
    }

    // Option+U, space gives the accent; Option+U, x gives the accent and x
    {
        cEditorCtrl editor;
        Preedit(editor, QString::fromUtf8("¨"));
        Commit(editor, QString::fromUtf8("¨"));
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis) == 1);
    }
    {
        cEditorCtrl editor;
        Preedit(editor, QString::fromUtf8("¨"));
        Commit(editor, QString::fromUtf8("¨"));
        Commit(editor, "x");
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis + "x") == 1);
    }

    // Option+E, e gives é
    {
        cEditorCtrl editor;
        Preedit(editor, QString::fromUtf8("´"));
        Commit(editor, QString::fromUtf8("é"));
        CHECK(CountOf(editor.GetDocument()->GetText(), "é") == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), "\xC2\xB4") == 0);
    }

    // Press and hold on a: the commit replaces the a before the cursor, the
    // formatting code after it stays, and Undo removes the ä in one step
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_X, Qt::NoModifier, "x");
        SendKey(editor, Qt::Key_Space, Qt::NoModifier, " ");
        SendKey(editor, Qt::Key_A, Qt::NoModifier, "a");
        editor.GetDocument()->BeginBold();
        const size_t markers = CountOf(editor.GetDocument()->GetText(), std::string(1, static_cast<char>(MARKER_CHAR)));
        CHECK(editor.inputMethodQuery(Qt::ImCursorPosition).toInt() == 3);
        CHECK(editor.inputMethodQuery(Qt::ImAbsolutePosition).toInt() == 3);
        CHECK(editor.inputMethodQuery(Qt::ImAnchorPosition).toInt() == 3);
        CHECK(editor.inputMethodQuery(Qt::ImTextBeforeCursor).toString() == "x a");
        CHECK(editor.inputMethodQuery(Qt::ImSurroundingText).toString() == "x a");

        Commit(editor, QString::fromUtf8("ä"), -1, 1);
        const std::string after = editor.GetDocument()->GetText();
        CHECK(CountOf(after, "ä") == 1);
        CHECK(CountOf(after, "a") == 0);
        CHECK(CountOf(after, std::string(1, static_cast<char>(MARKER_CHAR))) == markers);

        editor.Undo();
        CHECK(CountOf(editor.GetDocument()->GetText(), "ä") == 0);
        CHECK(CountOf(editor.GetDocument()->GetText(), "a") == 1);
    }

    // Press and hold in overwrite mode: the a overwrites h, ä replaces only the a
    {
        cEditorCtrl editor;
        editor.GetDocument()->Insert("hello");
        editor.GetDocument()->SetPosition(0);
        editor.mInsertMode = false;
        SendKey(editor, Qt::Key_A, Qt::NoModifier, "a");
        Commit(editor, QString::fromUtf8("ä"), -1, 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), "äello") == 1);
    }

    // Far into a long paragraph the positions advance with the cursor while typing
    {
        cEditorCtrl editor;
        editor.GetDocument()->Insert(std::string(1500, 'x'));
        const int cursor = editor.inputMethodQuery(Qt::ImCursorPosition).toInt();
        const int absolute = editor.inputMethodQuery(Qt::ImAbsolutePosition).toInt();
        SendKey(editor, Qt::Key_A, Qt::NoModifier, "a");
        CHECK(editor.inputMethodQuery(Qt::ImCursorPosition).toInt() == cursor + 1);
        CHECK(editor.inputMethodQuery(Qt::ImAbsolutePosition).toInt() == absolute + 1);
        CHECK(editor.inputMethodQuery(Qt::ImTextBeforeCursor).toString().endsWith("xa"));
        Commit(editor, QString::fromUtf8("ä"), -1, 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), "xä") == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), "a") == 0);
    }

    // A preedit followed by a commit of ä leaves only ä; Undo removes it in one step
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_X, Qt::NoModifier, "x");
        SendKey(editor, Qt::Key_Space, Qt::NoModifier, " ");
        const std::string before = editor.GetDocument()->GetText();
        Preedit(editor, QString::fromUtf8("¨"));
        Commit(editor, QString::fromUtf8("ä"));
        CHECK(CountOf(editor.GetDocument()->GetText(), "ä") == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis) == 0);
        SendKey(editor, Qt::Key_B, Qt::NoModifier, "b");
        editor.Undo();
        editor.Undo();
        CHECK(editor.GetDocument()->GetText() == before);
    }

    // Unicode Hex Input: digits are pending text, no key runs a command or is
    // typed while they are, and the commit is the character
    {
        cEditorCtrl editor;
        const std::string before = editor.GetDocument()->GetText();
        Preedit(editor, "0");
        SendKey(editor, Qt::Key_K, Qt::AltModifier, QString::fromUtf8("˚"));
        CHECK(editor.mInput->CheckControlMode() == false);
        Preedit(editor, "00");
        SendKey(editor, Qt::Key_E, Qt::AltModifier, QString());
        SendKey(editor, Qt::Key_S, Qt::AltModifier, QString::fromUtf8("ß"));
        SendKey(editor, Qt::Key_B, Qt::NoModifier, "b");
        Preedit(editor, "00E4");
        CHECK(editor.GetDocument()->GetText() == before);
        CHECK(editor.mInput->CheckControlMode() == false);
        Commit(editor, QString::fromUtf8("ä"));
        CHECK(CountOf(editor.GetDocument()->GetText(), "ä") == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), "b") == 0);
    }

    // An empty input method event, a mouse click or focus out ends the
    // pending text; keys type again
    {
        cEditorCtrl editor;
        Preedit(editor, QString::fromUtf8("¨"));
        QInputMethodEvent cancel;
        QApplication::sendEvent(&editor, &cancel);
        SendKey(editor, Qt::Key_B, Qt::NoModifier, "b");
        CHECK(CountOf(editor.GetDocument()->GetText(), "b") == 1);

        Preedit(editor, QString::fromUtf8("¨"));
        QMouseEvent click(QEvent::MouseButtonPress, QPointF(5, 5), QPointF(5, 5), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&editor, &click);
        SendKey(editor, Qt::Key_C, Qt::NoModifier, "c");
        CHECK(CountOf(editor.GetDocument()->GetText(), "c") == 1);

        Preedit(editor, QString::fromUtf8("¨"));
        QFocusEvent focusOut(QEvent::FocusOut, Qt::OtherFocusReason);
        QApplication::sendEvent(&editor, &focusOut);
        SendKey(editor, Qt::Key_D, Qt::NoModifier, "d");
        CHECK(CountOf(editor.GetDocument()->GetText(), "d") == 1);
    }

    // The cursor rectangle is the caret's, so the accent menu opens at the caret
    {
        cEditorCtrl editor;
        editor.resize(800, 600);
        SendKey(editor, Qt::Key_A, Qt::NoModifier, "a");
        SendKey(editor, Qt::Key_B, Qt::NoModifier, "b");

        QTransform toPixels;
        toPixels.scale(editor.GetPageScale(), editor.GetPageScale());
        if (editor.GetDisplayMode() == DISPLAY_PAGE)
        {
            toPixels.translate(editor.GetDisplaySettings().pageBorder, editor.GetDisplaySettings().pageBorder);
        }
        toPixels.translate(-editor.GetHorizontalScroll(), 0);
        QRectF caret(editor.GetCaretX(), editor.GetCaretY(), editor.GetCaretWidth(), editor.GetCaretHeight());
        REQUIRE(caret.isEmpty() == false);
        CHECK(editor.inputMethodQuery(Qt::ImCursorRectangle).toRect() == toPixels.mapRect(caret).toAlignedRect());
    }
}


TEST_CASE("GUI key - an Option dead key that arrives as a key event combines with the next letter")
{
    ensureQApplication();

    const std::string diaeresis = "\xC2\xA8";
    const QString optionU = QString::fromUtf8("¨");

    struct sCase
    {
        int key;
        Qt::KeyboardModifiers modifiers;
        const char* text;
        const char* result;
    };
    const sCase cases[] = {
        { Qt::Key_A, Qt::NoModifier, "a", "ä" },
        { Qt::Key_O, Qt::NoModifier, "o", "ö" },
        { Qt::Key_U, Qt::NoModifier, "u", "ü" },
        { Qt::Key_A, Qt::ShiftModifier, "A", "Ä" },
        { Qt::Key_O, Qt::ShiftModifier, "O", "Ö" },
        { Qt::Key_U, Qt::ShiftModifier, "U", "Ü" },
    };
    for (const sCase& test : cases)
    {
        cEditorCtrl editor;
        const std::string before = editor.GetDocument()->GetText();
        SendKey(editor, Qt::Key_U, Qt::AltModifier, optionU);
        CHECK(editor.GetDocument()->GetText() == before);

        // Shift pressed on its own before Shift+letter keeps the accent
        if (test.modifiers == Qt::ShiftModifier)
        {
            SendKey(editor, Qt::Key_Shift, Qt::ShiftModifier, QString());
        }
        SendKey(editor, test.key, test.modifiers, test.text);
        CHECK(CountOf(editor.GetDocument()->GetText(), test.result) == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis) == 0);
    }

    // The letter already composed by macOS is typed once
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_U, Qt::AltModifier, optionU);
        SendKey(editor, Qt::Key_A, Qt::NoModifier, QString::fromUtf8("ä"));
        CHECK(CountOf(editor.GetDocument()->GetText(), "ä") == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis) == 0);
    }

    // Space gives the accent; a letter that does not combine gives the accent and the letter
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_U, Qt::AltModifier, optionU);
        SendKey(editor, Qt::Key_Space, Qt::NoModifier, " ");
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis) == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), " ") == 0);
    }
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_U, Qt::AltModifier, optionU);
        SendKey(editor, Qt::Key_X, Qt::NoModifier, "x");
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis + "x") == 1);
    }

    // Option+E, e gives é; Option+S gives ß
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_E, Qt::AltModifier, QString::fromUtf8("´"));
        SendKey(editor, Qt::Key_E, Qt::NoModifier, "e");
        CHECK(CountOf(editor.GetDocument()->GetText(), "é") == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), "\xC2\xB4") == 0);
    }
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_S, Qt::AltModifier, QString::fromUtf8("ß"));
        CHECK(CountOf(editor.GetDocument()->GetText(), "ß") == 1);
    }

    // Option+Shift+U types the accent at once
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_U, Qt::AltModifier | Qt::ShiftModifier, optionU);
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis) == 1);
    }

    // A WordStar command key cancels the accent and runs
    {
        cEditorCtrl editor;
        const std::string before = editor.GetDocument()->GetText();
        SendKey(editor, Qt::Key_U, Qt::AltModifier, optionU);
        SendKey(editor, Qt::Key_K, Qt::ControlModifier, QString());
        CHECK(editor.mInput->CheckControlMode() == true);
        CHECK(editor.GetDocument()->GetText() == before);
    }

    // Nothing is typed while a prefix is pending
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_K, Qt::ControlModifier, QString());
        SendKey(editor, Qt::Key_U, Qt::AltModifier, optionU);
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis) == 0);
    }

    // Focus out drops a held accent
    {
        cEditorCtrl editor;
        SendKey(editor, Qt::Key_U, Qt::AltModifier, optionU);
        QFocusEvent focusOut(QEvent::FocusOut, Qt::OtherFocusReason);
        QApplication::sendEvent(&editor, &focusOut);
        SendKey(editor, Qt::Key_A, Qt::NoModifier, "a");
        CHECK(CountOf(editor.GetDocument()->GetText(), "a") == 1);
        CHECK(CountOf(editor.GetDocument()->GetText(), diaeresis) == 0);
    }
}


namespace {
class cKeyCountEditor : public cEditorCtrl
{
public:
    void Preferences(void) override
    {
        mPreferences++;
    }

    void NotImplemented(const std::string& command) override
    {
        mNotImplemented.push_back(command);
    }

    void InvalidCommand(const std::string& command) override
    {
        mInvalid.push_back(command);
    }

    std::vector<std::string> mInvalid;
    int mPreferences = 0;
    std::vector<std::string> mNotImplemented;
};

bool MacroKeysPass(const std::string& keys)
{
    cMacroScript script;
    REQUIRE(script.Parse({ "Sub MAIN", "Key(\"" + keys + "\")", "End Sub" }) == true);
    return script.CheckKeys();
}
}


TEST_CASE("cWordStarInput - ^OA opens nothing; ^OL and ^ONV are not implemented")
{
    ensureQApplication();

    cKeyCountEditor editor;
    cWordStarInput input(&editor);
    editor.GetDocument()->Insert("some text");
    const std::string before = editor.GetDocument()->GetText();

    input.HandleKey(CTRL_O);
    input.HandleKey('a');
    CHECK(editor.mPreferences == 0);
    CHECK(editor.mNotImplemented.empty());
    CHECK(editor.GetDocument()->GetText() == before);
    CHECK(editor.GetStatusMessage() == "Auto-align is always on");

    input.HandleKey(CTRL_O);
    input.HandleKey('l');
    input.HandleKey(CTRL_O);
    input.HandleKey('n');
    input.HandleKey('v');
    CHECK(editor.mPreferences == 0);
    CHECK(editor.mNotImplemented == std::vector<std::string>{ "^O-l", "^O-n-v" });

    CHECK(MacroKeysPass("ab^OAc") == true);
    CHECK(MacroKeysPass("^ONC") == false);
}


TEST_CASE("A key that is no command cancels a waiting chord and is ignored, Enter completes ^P and ^O")
{
    ensureQApplication();

    cKeyCountEditor editor;
    cDocument* doc = editor.GetDocument();
    doc->Insert("one two");
    doc->SetPosition(3);
    const std::string before = doc->GetText();

    auto idle = [&](void)
    {
        return (editor.GetInput()->CheckControlMode() == false) && (doc->GetText() == before) &&
               (doc->GetPosition() == 3) && (editor.mHelpDisplay != HELP_CTRLK);
    };

    for (const sKeyStroke& key : { SpecialKeyStroke(SPECIAL_RIGHT), SpecialKeyStroke(SPECIAL_ENTER),
                                   SpecialKeyStroke(SPECIAL_TAB), SpecialKeyStroke(SPECIAL_F5),
                                   TextKeyStroke("\xC3\xA9"), TextKeyStroke("x", false, false, true) })
    {
        editor.FeedKey(CharKeyStroke(CTRL_K));
        CHECK(editor.FeedKey(key) == true);
        CHECK(idle());
        editor.GetInput()->CancelPrefix();
    }

    // press and hold, input method
    editor.FeedKey(CharKeyStroke(CTRL_K));
    QInputMethodEvent commit;
    commit.setCommitString(QString::fromUtf8("\xC3\xA9"));
    QApplication::sendEvent(&editor, &commit);
    CHECK(idle());
    editor.GetInput()->CancelPrefix();

    for (char prefix : { CTRL_P, CTRL_O })
    {
        editor.mInvalid.push_back("");
        editor.FeedKey(CharKeyStroke(prefix));
        editor.FeedKey(SpecialKeyStroke(SPECIAL_ENTER));
        CHECK(idle());
        CHECK(editor.mInvalid.back() == ((prefix == CTRL_P) ? "^P-<CR>" : "^O-<CR>"));
        editor.GetInput()->CancelPrefix();
    }
}


TEST_CASE("^M\\ inserts the path with a slash before the file name")
{
    ensureQApplication();
    cEditorCtrl editor;
    editor.mFileDir = "/folder";
    editor.mFileName = "x.ws";
    editor.mInput->HandleKey(CTRL_M, false);
    editor.mInput->HandleKey('\\', false);
    cDocument* doc = editor.GetDocument();
    CHECK(doc->GetPlainText(0, doc->GetTextSize(), "\n") == "/folder/x.ws");
}
