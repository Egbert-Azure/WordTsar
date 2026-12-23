#ifndef SPELLCHECKER_H
#define SPELLCHECKER_H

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

#ifdef _WIN32
#include <spellcheck.h>
#include <objidl.h>
#include <comdef.h>
#include <combaseapi.h>
#endif

#include <string>
#include <vector>

// A word found in a paragraph, as a range of grapheme indexes.
struct sSpellWord
{
    size_t start;       // index of the first grapheme
    size_t end;         // index one past the last grapheme
    std::string text;   // the word as UTF-8
};

// Walks a paragraph's graphemes and returns the words to spell check.
// Letters, the ASCII apostrophe and the curly apostrophe (U+2019) belong to a
// word; apostrophes at either end do not. Runs of one grapheme and runs that
// touch a digit are skipped.
std::vector<sSpellWord> FindSpellWords(const std::vector<std::string> &graphemes);

// Prepares a paragraph's graphemes for FindSpellWords(). A dot command or
// comment line is not checked unless checkDotLines is set; its command is then
// blanked. Returns false when there is nothing to check.
bool PrepareSpellLine(std::vector<std::string> &graphemes, bool checkDotLines);

// Returns how many graphemes from wordEnd on the replacement already ends
// with, such as the period after "evtl" when the replacement is "evtl.".
// Those graphemes are replaced along with the word.
size_t SpellTrailingCount(const std::vector<std::string> &graphemes, size_t wordEnd,
                          const std::string &replacement);

class cSpellChecker
{
public:
    cSpellChecker(const std::string& language = "en_US");
    ~cSpellChecker(void);

    // Returns true if the word is spelled correctly.
    bool CheckWord(const std::string &word);

    // Returns a vector of suggested corrections for a misspelled word.
    std::vector<std::string> suggestions(const std::string &word);

    // Adds a custom word to the dictionary.
    // Returns true if the word was added successfully.
    bool AddWord(const std::string &word);

private:
    std::string mLanguage;      // dictionary language (e.g. "en_US")

    // Platform-specific members.
#ifdef _WIN32
    ISpellCheckerFactory* pSpellCheckerFactory; // actually an ISpellCheckerFactory*
    ISpellChecker* pSpellChecker;        // actually an ISpellChecker*
#elif defined(__APPLE__)
    // No member data needed here--the macOS implementation is provided
    // in a separate Objective-C++ file.
#else
    void* hunspell; // actually a Hunspell* instance
#endif
};

#endif // SPELLCHECKER_H
