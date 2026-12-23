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

#include "terminaldriver.h"
#include "utf8helper.h"

#include <string>

namespace wordstartui
{

/////////////////////////////////////////////////////////////////////////////
///
/// @class cTerminalDriver
///
/// @brief
/// Defines the platform-specific terminal input and output backend interface.
///
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Destroy the terminal driver interface.
///
/////////////////////////////////////////////////////////////////////////////
cTerminalDriver::~cTerminalDriver(void)
{
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  eCursorShape shape [in] requested cursor shape (unused in base)
///
/// @return nothing
///
/// @brief
/// Default cursor-shape handler: do nothing. Drivers that support DECSCUSR
/// override this.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriver::SetCursorShape(eCursorShape shape)
{
    (void)shape;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return true when the last ReadEvent() returned false because no input
///         arrived within its timeout
///
/// @brief
/// Default: every ReadEvent() that returns false timed out. Drivers that
/// also return false for input they ignore override this.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriver::LastReadTimedOut(void) const
{
    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  col [in] zero-based column
///
/// @return std::string - the sequence that moves the cursor to that column
///         of the current row
///
/// @brief
/// Cursor horizontal absolute (CHA).
///
/////////////////////////////////////////////////////////////////////////////
static std::string ColumnSequence(int col)
{
    return "\x1b[" + std::to_string(col + 1) + "G";
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  cell [in] a cell that is not the tail of a wide cell
/// @param  col [in] its zero-based column; the cursor is there
///
/// @return std::string - the bytes that draw it
///
/// @brief
/// The bytes for one cell. Plain ASCII is written as is. A wide cell blanks
/// its tail first, then is written at its column. After anything other than
/// plain ASCII the cursor is moved to the next cell, so a terminal that
/// draws the grapheme at another width moves no other cell. A terminal that
/// adds up codepoint widths gets only the first part of the grapheme.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTerminalDriver::CellText(const sCell& cell, int col) const
{
    if (cell.textUtf8.empty() == true)
    {
        return " ";
    }

    bool plain = (cell.textUtf8.size() == 1) && (static_cast<unsigned char>(cell.textUtf8[0]) < 0x80U);
    if (plain == true)
    {
        return cell.textUtf8;
    }

    const std::string text = (mSummedWidths == true) ? cUtf8Helper::FirstPart(cell.textUtf8) : cell.textUtf8;

    if (cell.width > 1)
    {
        return ColumnSequence(col + 1) + " " + ColumnSequence(col) + text + ColumnSequence(col + cell.width);
    }

    return text + ColumnSequence(col + 1);
}

}
