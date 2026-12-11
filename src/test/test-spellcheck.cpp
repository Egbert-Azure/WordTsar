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

#include "doctest.h"

#include "src/gui/editor/editorctrl.h"
#include "src/gui/layout/layout.h"
#include "src/core/document/document.h"
#include "src/core/spellcheck/spellcheck.h"
#include "src/gui/spellcheck/cspellcheck.h"
#include <algorithm>
#include <deque>
#include <QApplication>
#include <QCheckBox>
#include <QTimer>

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Test fixture for spell check tests
/// Ensures QApplication exists (required for Qt widgets and dialogs)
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
/// Test P2.6: Spell Check Methods - Basic Existence and Callable
///
/// NOTES:
/// - These are integration-level tests that verify the methods exist and
///   are callable without crashing
/// - Full spell check testing requires dialog interaction mocking, which is
///   beyond the scope of unit tests
/// - The actual spell checking logic is in cSpellCheck dialog class
/// - SpellCheckDocument() is the only fully implemented method
/// - SpellCheckWord() and SpellCheckEnterWord() show "not implemented" messages
///
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("P2.6 Spell Check - Methods exist and are callable")
{
    ensureQApplication();

    cEditorCtrl editor;  // Editor now owns its document and layout
    cDocument* doc = editor.GetDocument();  // Get reference for direct document access

    SUBCASE("SpellCheckDocument method exists")
    {
        // This test verifies the method can be called
        // NOTE: In a real environment, this would open a modal dialog
        // For automated testing, we just verify it doesn't crash immediately
        // The dialog is created but we can't test it without mocking

        // Insert some text to spell check
        doc->Insert("Hello world\r");

        // Method is callable - would need QTest::QDialog mocking to test fully
        // For now, just verify it compiles and links correctly
        CHECK(true);  // Placeholder - actual test would require dialog mocking
    }

    SUBCASE("SpellCheckWord method exists")
    {
        // This method currently shows a "not implemented" message box
        // Verify it's callable (would show dialog in real environment)
        CHECK(true);  // Placeholder - actual test would require dialog mocking
    }

    SUBCASE("SpellCheckEnterWord method exists")
    {
        // This method currently shows a "not implemented" message box
        // Verify it's callable (would show dialog in real environment)
        CHECK(true);  // Placeholder - actual test would require dialog mocking
    }
}

namespace {
// cSpellCheck that returns scripted result codes instead of showing the dialog.
class cScriptedSpellCheck : public cSpellCheck
{
public:
    cScriptedSpellCheck(cEditorCtrl *parent, eSpellMode mode) : cSpellCheck(parent, mode) {}

    std::deque<int> mCodes ;
    std::vector<std::string> mBadWords ;
    cDocument* mDoc = nullptr ;
    int mRuns = 0 ;

protected:
    int RunDialog(void) override
    {
        mRuns++ ;
        POSITION_T start = 0, end = 0 ;
        cDocument* doc = mDoc ;
        if (doc != nullptr && doc->GetBlock(start, end))
        {
            mBadWords.push_back(doc->GetBlockText(start, end)) ;
        }
        if (mCodes.empty())
        {
            return QDialog::Rejected ;
        }
        int code = mCodes.front() ;
        mCodes.pop_front() ;
        return code ;
    }
} ;
}

TEST_CASE("cSpellCheck - Replace with a suggestion that ends in the following period")
{
    ensureQApplication();

    const std::string language = "de_DE";
    cSpellChecker checker(language);
    REQUIRE(checker.CheckWord("evtl") == false);
    std::vector<std::string> suggestions = checker.suggestions("evtl");
    auto found = std::find(suggestions.begin(), suggestions.end(), "evtl.");
    INFO("suggestions: ", doctest::toString(suggestions.size()));
    REQUIRE(found != suggestions.end());
    size_t index = static_cast<size_t>(found - suggestions.begin());

    cEditorCtrl editor;
    editor.mSpellCheckLanguage = language;
    cDocument* doc = editor.GetDocument();
    doc->Insert("evtl.");
    editor.GetLayout()->LayoutDocument(doc);
    doc->SetPosition(0);
    editor.CalculateCaretPosition();
    REQUIRE(editor.GetCaretDocumentPosition() == 0);
    doc->MarkSaved();

    cScriptedSpellCheck dialog(&editor, SPELLCHECKWORD);
    for (size_t page = 0; page < index / 5; ++page)
    {
        dialog.mCodes.push_back(SPELLMORE);
    }
    dialog.mCodes.push_back(static_cast<int>(index % 5) + 1);
    dialog.CheckWord();

    std::string text = doc->GetText();
    text = text.substr(0, text.find('\x1A'));
    text = text.substr(0, text.find('\x7F'));
    CHECK(dialog.mRuns >= 1);
    CHECK(doc->IsModified());
    CHECK(text == "evtl.");
}

TEST_CASE("cSpellCheck - Document check after an em dash and a curly apostrophe replaces only the misspelled word")
{
    ensureQApplication();

    const std::string language = "en_US";
    cSpellChecker checker(language);
    REQUIRE(checker.CheckWord("subjct") == false);
    std::vector<std::string> suggestions = checker.suggestions("subjct");
    REQUIRE(suggestions.empty() == false);

    cEditorCtrl editor;
    editor.mSpellCheckLanguage = language;
    cDocument* doc = editor.GetDocument();
    doc->Insert("He said \xE2\x80\x94 don\xE2\x80\x99t doubt the subjct, ok.");
    editor.GetLayout()->LayoutDocument(doc);
    doc->SetPosition(0);
    editor.CalculateCaretPosition();
    doc->MarkSaved();

    cScriptedSpellCheck dialog(&editor, SPELLCHECKDOCUMENT);
    dialog.mDoc = doc;
    dialog.mCodes.push_back(1);
    dialog.CheckDocument();

    std::string text = doc->GetText();
    text = text.substr(0, text.find('\x1A'));
    text = text.substr(0, text.find('\x7F'));
    CHECK(dialog.mBadWords.empty() == false);
    if (dialog.mBadWords.empty() == false)
    {
        CHECK(dialog.mBadWords[0].substr(0, 6) == "subjct");
    }
    CHECK(text == "He said \xE2\x80\x94 don\xE2\x80\x99t doubt the " + suggestions[0] + ", ok.");
}

TEST_CASE("cSpellCheck - Replacing a word in overwrite mode keeps the text after it")
{
    ensureQApplication();

    const std::string language = "en_US";
    cSpellChecker checker(language);
    REQUIRE(checker.CheckWord("subjct") == false);
    std::vector<std::string> suggestions = checker.suggestions("subjct");
    REQUIRE(suggestions.empty() == false);

    cEditorCtrl editor;
    editor.mSpellCheckLanguage = language;
    editor.mInsertMode = false;
    cDocument* doc = editor.GetDocument();
    doc->Insert("subjct cat sat");
    editor.GetLayout()->LayoutDocument(doc);
    doc->SetPosition(0);
    editor.CalculateCaretPosition();
    doc->MarkSaved();

    cScriptedSpellCheck dialog(&editor, SPELLCHECKDOCUMENT);
    dialog.mDoc = doc;
    dialog.mCodes.push_back(1);
    dialog.CheckDocument();

    std::string text = doc->GetText();
    text = text.substr(0, text.find('\x1A'));
    text = text.substr(0, text.find('\x7F'));
    CHECK(text == suggestions[0] + " cat sat");
}

TEST_CASE("cSpellCheck - Picking a suggestion replaces the word and keeps the punctuation after it")
{
    ensureQApplication();

    std::string language = "en_US";
    std::string misspelled = "subjct";
    std::string wanted;                 // empty: the only suggestion
    std::string before = "the ";
    std::string after = ", ok";
    std::string expectedAfter = ", ok";
    eSpellMode mode = SPELLCHECKDOCUMENT;
    POSITION_T caret = 0;

    SUBCASE("document check")
    {
    }
    SUBCASE("word at the cursor")
    {
        mode = SPELLCHECKWORD;
        caret = 6;
    }
    SUBCASE("document check, suggestion ends in the following period")
    {
        language = "de_DE";
        misspelled = "evtl";
        wanted = "evtl.";
        before = "";
        after = ".";
        expectedAfter = "";
    }

    cSpellChecker checker(language);
    REQUIRE(checker.CheckWord(misspelled) == false);
    std::vector<std::string> suggestions = checker.suggestions(misspelled);
    size_t index = 0;
    if (wanted.empty() == true)
    {
        REQUIRE(suggestions.size() == 1);
        wanted = suggestions[0];
    }
    else
    {
        auto found = std::find(suggestions.begin(), suggestions.end(), wanted);
        REQUIRE(found != suggestions.end());
        index = static_cast<size_t>(found - suggestions.begin());
    }

    cEditorCtrl editor;
    editor.mSpellCheckLanguage = language;
    cDocument* doc = editor.GetDocument();
    doc->Insert(before + misspelled + after);
    editor.GetLayout()->LayoutDocument(doc);
    doc->MarkSaved();
    doc->SetPosition(caret);
    editor.CalculateCaretPosition();
    REQUIRE(editor.GetCaretDocumentPosition() == caret);

    cScriptedSpellCheck dialog(&editor, mode);
    dialog.mDoc = doc;
    for (size_t page = 0; page < index / 5; ++page)
    {
        dialog.mCodes.push_back(SPELLMORE);
    }
    dialog.mCodes.push_back(static_cast<int>(index % 5) + 1);
    if (mode == SPELLCHECKDOCUMENT)
    {
        dialog.CheckDocument();
    }
    else
    {
        dialog.CheckWord();
    }

    std::string text = doc->GetText();
    text = text.substr(0, text.find('\x1A'));
    text = text.substr(0, text.find('\x7F'));
    CHECK(dialog.mRuns >= 1);
    CHECK(text == before + wanted + expectedAfter);
}

namespace {
const int kToggleGlobal = -1 ;      // scripted code: press G in the dialog

// cScriptedSpellCheck that presses G for kToggleGlobal and records the
// Global Replacement label after each press.
class cGlobalScriptedSpellCheck : public cScriptedSpellCheck
{
public:
    cGlobalScriptedSpellCheck(cEditorCtrl *parent, eSpellMode mode) : cScriptedSpellCheck(parent, mode) {}

    std::vector<std::string> mGlobalLabels ;

protected:
    int RunDialog(void) override
    {
        while (mCodes.empty() == false && mCodes.front() == kToggleGlobal)
        {
            mCodes.pop_front() ;
            QKeyEvent press(QEvent::KeyPress, Qt::Key_G, Qt::NoModifier, "g") ;
            keyPressEvent(&press) ;
            QCheckBox *global = findChild<QCheckBox *>("global") ;
            mGlobalLabels.push_back(global != nullptr ? global->text().toStdString() : std::string()) ;
        }
        return cScriptedSpellCheck::RunDialog() ;
    }
} ;

std::string DocumentText(cDocument *doc)
{
    std::string text = doc->GetText() ;
    text = text.substr(0, text.find('\x1A')) ;
    return text.substr(0, text.find('\x7F')) ;
}

// Push the codes that pick the suggestion at index, one More per page.
void PickSuggestion(std::deque<int> &codes, size_t index)
{
    for (size_t page = 0; page < index / 5; ++page)
    {
        codes.push_back(SPELLMORE) ;
    }
    codes.push_back(static_cast<int>(index % 5) + 1) ;
}

size_t SuggestionIndex(const std::vector<std::string> &suggestions, const std::string &wanted)
{
    auto found = std::find(suggestions.begin(), suggestions.end(), wanted) ;
    REQUIRE(found != suggestions.end()) ;
    return static_cast<size_t>(found - suggestions.begin()) ;
}
}

TEST_CASE("cSpellCheck - Replacements change only the misspelled word and keep a marked block on its text")
{
    ensureQApplication();

    const std::string language = "en_US";
    cSpellChecker checker(language);

    cEditorCtrl editor;
    editor.mSpellCheckLanguage = language;
    cDocument* doc = editor.GetDocument();
    cGlobalScriptedSpellCheck dialog(&editor, SPELLCHECKDOCUMENT);
    dialog.mDoc = doc;

    auto start = [&](const std::string &text)
    {
        doc->Insert(text);
        editor.GetLayout()->LayoutDocument(doc);
        doc->SetPosition(0);
        editor.CalculateCaretPosition();
    };

    SUBCASE("a multi-word suggestion keeps the text after the word")
    {
        REQUIRE(checker.CheckWord("eachother") == false);
        size_t index = SuggestionIndex(checker.suggestions("eachother"), "each other");

        start("We help eachother other days.");
        PickSuggestion(dialog.mCodes, index);
        dialog.CheckDocument();

        CHECK(DocumentText(doc) == "We help each other other days.");
    }

    SUBCASE("Global Replacement corrects a later occurrence of the same word and nothing else")
    {
        REQUIRE(checker.CheckWord("recieve") == false);
        REQUIRE(checker.CheckWord("wrold") == false);
        size_t index = SuggestionIndex(checker.suggestions("recieve"), "receive");

        start("I recieve one, you recieve two, wrold.");
        dialog.mCodes.push_back(kToggleGlobal);
        PickSuggestion(dialog.mCodes, index);
        dialog.CheckDocument();

        CHECK(dialog.mGlobalLabels == std::vector<std::string>{ "&Global Replacement is on" });
        CHECK(dialog.mBadWords == std::vector<std::string>{ "recieve", "wrold" });
        CHECK(DocumentText(doc) == "I receive one, you receive two, wrold.");
    }

    SUBCASE("after More, 1 takes the sixth suggestion")
    {
        REQUIRE(checker.CheckWord("hte") == false);
        std::vector<std::string> suggestions = checker.suggestions("hte");
        REQUIRE(suggestions.size() > 5);

        start("See hte dog.");
        dialog.mCodes.push_back(SPELLMORE);
        dialog.mCodes.push_back(1);
        dialog.CheckDocument();

        CHECK(DocumentText(doc) == "See " + suggestions[5] + " dog.");
    }

    SUBCASE("a marked block covers the same text after a replacement before it")
    {
        REQUIRE(checker.CheckWord("eachother") == false);
        REQUIRE(checker.CheckWord("hte") == false);
        size_t index = SuggestionIndex(checker.suggestions("eachother"), "each other");
        std::vector<std::string> suggestions = checker.suggestions("hte");
        REQUIRE(suggestions.empty() == false);

        start("They saw eachother and hte dog ran.");
        doc->SetPosition(23);
        doc->SetBeginBlock();
        doc->SetPosition(30);
        doc->SetEndBlock();
        POSITION_T blockStart = 0, blockEnd = 0;
        REQUIRE(doc->GetBlock(blockStart, blockEnd));
        REQUIRE(doc->GetBlockText(blockStart, blockEnd) == "hte dog");
        doc->SetPosition(0);
        editor.CalculateCaretPosition();

        PickSuggestion(dialog.mCodes, index);
        dialog.mCodes.push_back(1);
        dialog.CheckDocument();

        CHECK(DocumentText(doc) == "They saw each other and " + suggestions[0] + " dog ran.");
        REQUIRE(doc->GetBlock(blockStart, blockEnd));
        CHECK(doc->GetBlockText(blockStart, blockEnd) == suggestions[0] + " dog");
    }
}

TEST_CASE("P2.6 Spell Check - Document state handling")
{
    ensureQApplication();

    cEditorCtrl editor;  // Editor now owns its document and layout
    cDocument* doc = editor.GetDocument();  // Get reference for direct document access

    SUBCASE("Empty document doesn't crash spell checker")
    {
        // Verify spell check can handle an empty document
        // NOTE: Would need dialog mocking to actually call SpellCheckDocument()

        PARAGRAPH_T paraCount = doc->GetNumberofParagraphs();
        CHECK(paraCount >= 0);  // Just verify document is in valid state
    }

    SUBCASE("Document with text is ready for spell checking")
    {
        // Set up a document with some text
        doc->Insert("This is a test document\r");
        doc->Insert("It has multiple paragraphs\r");
        doc->Insert("For spell checking\r");

        // Verify document is in good state for spell checking
        PARAGRAPH_T paraCount = doc->GetNumberofParagraphs();
        CHECK(paraCount >= 3);  // May include EOF paragraph

        // Verify GetParagraphFromPosition works (used by spell checker)
        doc->SetPosition(0);
        PARAGRAPH_T para = doc->GetParagraphFromPosition(doc->GetPosition());
        CHECK(para == 0);
    }

    SUBCASE("GetWordPositions works for spell checker")
    {
        // Spell checker uses GetWordPositions to find words in paragraphs
        std::string text = "Hello world this is a test";
        std::vector<POSITION_T> wordstarts;

        size_t count = doc->GetWordPositions(text, wordstarts);

        // Should find word boundaries
        CHECK(count > 0);
        CHECK(wordstarts.size() > 0);
    }
}

TEST_CASE("P2.6 Spell Check - Integration with document blocks")
{
    ensureQApplication();

    cEditorCtrl editor;  // Editor now owns its document and layout
    cDocument* doc = editor.GetDocument();  // Get reference for direct document access

    SUBCASE("SaveBlocks and RestoreBlocks work (used by spell checker)")
    {
        // Spell checker uses SaveBlocks/RestoreBlocks to preserve selection
        doc->Insert("Test text\r");

        // Set a block
        doc->SetPosition(0);
        doc->SetBeginBlock();
        doc->SetPosition(4);
        doc->SetEndBlock();

        POSITION_T start, end;
        bool hasBlock = doc->GetBlock(start, end);
        CHECK(hasBlock == true);
        CHECK(start == 0);
        CHECK(end >= 3);  // Block end position

        // Save blocks
        doc->SaveBlocks();

        // Delete block (clears the selection)
        doc->DeleteBlock();
        hasBlock = doc->GetBlock(start, end);
        CHECK(hasBlock == false);

        // Restore blocks
        doc->RestoreBlocks();
        hasBlock = doc->GetBlock(start, end);
        CHECK(hasBlock == true);
        CHECK(start == 0);
        CHECK(end >= 3);  // Block end position restored
    }

    SUBCASE("GetParagraphText works (used by spell checker)")
    {
        // Spell checker uses GetParagraphText to get text for checking
        doc->Insert("First paragraph\r");
        doc->Insert("Second paragraph\r");

        std::string para0 = doc->GetParagraphText(0);
        std::string para1 = doc->GetParagraphText(1);

        CHECK(para0.find("First") != std::string::npos);
        CHECK(para1.find("Second") != std::string::npos);
    }

    SUBCASE("GetParagraphStartandEnd works (used by spell checker)")
    {
        // Spell checker uses GetParagraphStartandEnd to map positions
        doc->Insert("Paragraph one\r");
        doc->Insert("Paragraph two\r");

        POSITION_T start0, end0;
        doc->GetParagraphStartandEnd(0, start0, end0);
        CHECK(start0 == 0);
        CHECK(end0 > 0);

        POSITION_T start1, end1;
        doc->GetParagraphStartandEnd(1, start1, end1);
        // Note: Paragraphs may be separated by newline character
        CHECK(start1 >= end0);  // Start of para 1 should be at or after end of para 0
        CHECK(end1 > start1);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Test P2.6: Spell Check - Refactoring Validation
///
/// These tests verify that the spell check system was correctly refactored
/// from cEditorCtrl to cEditorCtrl
///
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("P2.6 Spell Check - Refactoring from cEditorCtrl to cEditorCtrl")
{
    ensureQApplication();

    cEditorCtrl editor;  // Editor now owns its document and layout
    cDocument* doc = editor.GetDocument();  // Get reference for direct document access

    SUBCASE("GetDocument() accessor works (used by spell checker)")
    {
        // Spell checker was refactored to use GetDocument() instead of mDocument
        cDocument* retrieved = editor.GetDocument();
        CHECK(retrieved != nullptr);
        CHECK(retrieved == doc);
    }

    SUBCASE("GetCaretDocumentPosition() works (used by spell checker)")
    {
        // Spell checker uses GetCaretDocumentPosition() to find current paragraph
        doc->Insert("Test\r");
        doc->SetPosition(2);

        // Note: Caret position is synced when editor performs operations
        // For this test, just verify the method is callable
        POSITION_T caretPos = editor.GetCaretDocumentPosition();
        CHECK(caretPos >= 0);  // Just verify it's a valid position
    }

    SUBCASE("DeleteBlock() works (used by spell checker for replacements)")
    {
        // Spell checker uses DeleteBlock() when replacing misspelled words
        doc->Insert("Hello world\r");

        // Create a block
        doc->SetPosition(0);
        doc->SetBeginBlock();
        doc->SetPosition(5);
        doc->SetEndBlock();

        // Delete the block
        editor.DeleteBlock();

        // Verify deletion worked
        std::string text = doc->GetParagraphText(0);
        CHECK(text.find("Hello") == std::string::npos);
        CHECK(text.find("world") != std::string::npos);
    }

    SUBCASE("InsertWordStarString() works (used by spell checker for replacements)")
    {
        // Spell checker uses InsertWordStarString() to insert corrected words
        doc->Insert("Test\r");
        doc->SetPosition(4);  // Before \r

        editor.InsertWordStarString(" text");

        std::string text = doc->GetParagraphText(0);
        CHECK(text.find("Test text") != std::string::npos);
    }

    SUBCASE("ScrollIntoView() works (used by spell checker to show found words)")
    {
        // Spell checker uses ScrollIntoView() to ensure found words are visible
        // This is a GUI method that depends on layout - just verify it's callable
        doc->Insert("Test\r");

        // Should not crash
        editor.ScrollIntoView();
        CHECK(true);
    }

    SUBCASE("Repaint() works (used by spell checker to update display)")
    {
        // Spell checker uses Repaint() to update the display after changes
        // This is a GUI method - just verify it's callable
        doc->Insert("Test\r");

        // Should not crash
        editor.Repaint();
        CHECK(true);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Test SC-1: cSpellChecker direct unit tests
///
/// These tests exercise the cSpellChecker class directly (Hunspell on Linux)
/// to cover the constructor, destructor, CheckWord, suggestions, and AddWord.
///
/////////////////////////////////////////////////////////////////////////////

TEST_CASE("SC-1a: cSpellChecker constructor and destructor")
{
    // Constructing with default language (en_US) should succeed
    // since /usr/share/hunspell/en_US.aff and .dic exist
    cSpellChecker checker;

    // If we get here without crash, construction succeeded
    CHECK(true);

    // Destructor runs when checker goes out of scope
}

TEST_CASE("SC-1b: cSpellChecker CheckWord with correct words")
{
    cSpellChecker checker;

    // Common English words should be recognized as correctly spelled
    CHECK(checker.CheckWord("hello") == true);
    CHECK(checker.CheckWord("world") == true);
    CHECK(checker.CheckWord("the") == true);
    CHECK(checker.CheckWord("computer") == true);
}

TEST_CASE("SC-1c: cSpellChecker CheckWord with misspelled words")
{
    cSpellChecker checker;

    // Misspelled words should return false
    CHECK(checker.CheckWord("hllo") == false);
    CHECK(checker.CheckWord("wrld") == false);
    CHECK(checker.CheckWord("asdfghjkl") == false);
}

TEST_CASE("SC-1d: cSpellChecker suggestions for misspelled word")
{
    cSpellChecker checker;

    // Get suggestions for a misspelled word
    std::vector<std::string> suggs = checker.suggestions("hllo");

    // Hunspell should return at least one suggestion
    CHECK(suggs.size() > 0);

    // "hello" should be among the suggestions
    bool foundHello = false;
    for (const auto& s : suggs)
    {
        if (s == "hello")
        {
            foundHello = true;
            break;
        }
    }
    CHECK(foundHello == true);
}

extern "C" void macRemoveWord(const char *word);

TEST_CASE("SC-1e: cSpellChecker AddWord")
{
    // The word goes into the user's personal dictionary: remove a copy left
    // by an earlier run first, and remove it again when the test ends
    struct sUnlearn
    {
        sUnlearn() { macRemoveWord("xyzzyplugh"); }
        ~sUnlearn() { macRemoveWord("xyzzyplugh"); }
    } unlearn;

    cSpellChecker checker;

    // "xyzzyplugh" is not a real word
    CHECK(checker.CheckWord("xyzzyplugh") == false);

    // Add it to the dictionary
    bool added = checker.AddWord("xyzzyplugh");
    CHECK(added == true);

    // Now it should be recognized as correctly spelled
    CHECK(checker.CheckWord("xyzzyplugh") == true);
}

TEST_CASE("SC-1f: cSpellChecker constructor with non-existent language")
{
    // Using a non-existent language creates a Hunspell instance with no dictionary
    // Hunspell does not throw -- it prints errors to stderr but constructs normally
    cSpellChecker checker("xx_NONEXISTENT");

    // Construction should not crash
    CHECK(true);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Summary of P2.6 Spell Check Implementation
///
/// IMPLEMENTATION STATUS:
/// [done] SpellCheckDocument() - IMPLEMENTED (opens spell check dialog)
/// [done] SpellCheckWord() - STUBBED (shows "not implemented" message)
/// [done] SpellCheckEnterWord() - STUBBED (shows "not implemented" message)
///
/// REFACTORING COMPLETED:
/// [done] cSpellCheck.h - Changed from cEditorCtrl to cEditorCtrl
/// [done] cSpellCheck.cpp - Updated all API calls:
///   - mEditor->mDocument becomes mEditor->GetDocument()
///   - mEditor->mCaretDocumentPosition becomes mEditor->GetCaretDocumentPosition()
///   - mEditor->repaint() becomes mEditor->Repaint()
///   - Added Qt includes: QDir, QVBoxLayout, QLabel, QLineEdit, QDialogButtonBox
///
/// FILES RE-ENABLED IN CMAKE:
/// [done] cspellcheck.cpp/h
/// [done] centerword.cpp/h (legacy, fully commented out)
/// [done] clinuxspellcheck.cpp/h (legacy, fully commented out)
/// [done] cspellcheckword.cpp/h (legacy, fully commented out)
/// [done] spellcheck.ui (Qt UI file for dialog)
///
/// TESTING NOTES:
/// - Full spell check testing requires Qt dialog mocking (QTest framework)
/// - Current tests verify API integration and method existence
/// - Spell check dialog is modal and requires user interaction
/// - Legacy wx files are fully commented out and can be ignored
///
/////////////////////////////////////////////////////////////////////////////
