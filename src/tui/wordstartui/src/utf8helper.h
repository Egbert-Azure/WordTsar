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

#ifndef WORDTSAR_TUI_UTF8HELPER_H
#define WORDTSAR_TUI_UTF8HELPER_H

#include <cstdint>
#include <string>
#include <vector>

namespace wordstartui
{

class cUtf8Helper
{
    // =================================================================
    // METHODS
    // =================================================================

public:
    static bool DecodeNext(const std::string& text, size_t& index, char32_t& codepoint);
    static std::string Encode(char32_t codepoint);
    typedef std::vector<std::string> (*tSplitFunction)(const std::string& text);
    typedef int (*tWidthFunction)(const std::string& grapheme);

    static void SetGraphemeFunctions(tSplitFunction split, tWidthFunction width);   // the application's split and width rules
    static std::vector<std::string> SplitGraphemes(const std::string& text);
    static int GraphemeWidth(const std::string& text);
    static int TextWidth(const std::string& text);
    static std::string FitWidth(const std::string& text, int cols);
    static std::string FitWidthTail(const std::string& text, int cols);
    static std::string FirstPart(const std::string& grapheme);
    static bool IsCombining(char32_t codepoint);
    static bool IsControl(char32_t codepoint);
    static bool IsPrintable(const std::string& text);
    static char32_t FirstCodepoint(const std::string& text);

private:
    static int CodepointWidth(char32_t codepoint);
    static bool IsWide(char32_t codepoint);
};

}

#endif
