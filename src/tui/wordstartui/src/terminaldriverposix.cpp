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

#include "terminaldriverposix.h"

#ifndef _WIN32

#include "utf8helper.h"
#include "colorutils.h"
#include "src/core/include/utils.h"
#include "src/tui/editor/posix/runprogram.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <clocale>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <unistd.h>

namespace
{
volatile sig_atomic_t gResizePending = 0;

// Terminal settings before Open(), for EmergencyRestore()
termios gCrashTermios;
volatile sig_atomic_t gTerminalOpen = 0;
volatile sig_atomic_t gClustersOn = 0;

// The longest wait for the answers to one round of questions
const int REPLY_TIMEOUT_MS = 1000;

// Device Attributes: every terminal answers it, so it ends each round
const std::string DEVICE_ATTRIBUTES = "\x1b[c";

// Graphemes of several codepoints: a skin tone, a joined family, a flag
const std::vector<std::string> WIDTH_SAMPLES =
{
    "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD",
    "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7",
    "\xF0\x9F\x87\xA8\xF0\x9F\x87\xA6"
};

// Bracketed paste markers
const std::string PASTE_START = "\x1b[200~";
const std::string PASTE_END = "\x1b[201~";

// The longest wait for the next byte of a key's sequence or character
const int SEQUENCE_WAIT_MS = 50;

// Silence that ends one event of a paste
const int PASTE_STALL_MS = 1000;

void PosixResizeHandler(int signalNumber)
{
    if (signalNumber == SIGWINCH)
    {
        gResizePending = 1;
    }
}
}

namespace wordstartui
{

/////////////////////////////////////////////////////////////////////////////
///
/// @class cTerminalDriverPosix
///
/// @brief
/// Implements a non-serial POSIX terminal backend using termios and ANSI/VT
/// output.
///
/////////////////////////////////////////////////////////////////////////////

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Construct the POSIX terminal driver.
///
/////////////////////////////////////////////////////////////////////////////
cTerminalDriverPosix::cTerminalDriverPosix(void)
{
    mOpen = false;
    mHaveOriginalTermios = false;
    mCursorVisible = true;
    mClustersOn = false;
    mLastReadTimedOut = false;
    mInPaste = false;
    mCursorShape = CURSOR_SHAPE_DEFAULT;
    mSize.rows = 25;
    mSize.cols = 80;

    mCapabilities.color16 = true;
    mCapabilities.color256 = true;
    mCapabilities.trueColor = true;
    mCapabilities.bold = true;
    mCapabilities.dim = true;
    mCapabilities.italic = true;
    mCapabilities.underline = true;
    mCapabilities.strikethrough = true;
    mCapabilities.inverse = true;
    mCapabilities.blink = false;
    mCapabilities.unicode = true;
    mCapabilities.mouse = true;
    mCapabilities.resizeEvents = true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Destroy the POSIX terminal driver and restore the terminal if required.
///
/////////////////////////////////////////////////////////////////////////////
cTerminalDriverPosix::~cTerminalDriverPosix(void)
{
    Close();
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  entry [in] a terminfo entry as `infocmp -1 -x` prints it
/// @param  italic [out] true if it has sitm (enter italics)
/// @param  strikethrough [out] true if it has smxx (enter strikethrough)
/// @param  colors [out] its colors number; -1 if it has none
///
/// @return nothing
///
/// @brief
/// Reads the italic, strikethrough and colour capabilities from a terminfo
/// entry. A cancelled capability (name@) counts as missing.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::ParseTerminfo(const std::string& entry, bool& italic, bool& strikethrough, int& colors)
{
    italic = false;
    strikethrough = false;
    colors = -1;

    size_t start = 0;
    while (start < entry.size())
    {
        size_t end = entry.find('\n', start);
        if (end == std::string::npos)
        {
            end = entry.size();
        }
        std::string line = entry.substr(start, end - start);
        start = end + 1;

        size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos)
        {
            continue;
        }
        line = line.substr(first);
        if (line.rfind("sitm=", 0) == 0)
        {
            italic = true;
        }
        else if (line.rfind("smxx=", 0) == 0)
        {
            strikethrough = true;
        }
        else if (line.rfind("colors#", 0) == 0)
        {
            colors = static_cast<int>(std::strtol(line.c_str() + 7, nullptr, 0));
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Probe the terminal for italic and strikethrough support and its colour
/// count from its terminfo entry (one `infocmp -1 -x` run, no shell). Bold,
/// underline, dim and inverse are treated as universal. Unsupported
/// attributes fall back to color rendering.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::DetectCapabilities(void)
{
    const char* term = std::getenv("TERM");

    if ((term == nullptr) || (std::string(term) == "dumb"))
    {
        mCapabilities.italic = false;
        mCapabilities.strikethrough = false;
        mCapabilities.trueColor = false;
        mCapabilities.color256 = false;
        mCapabilities.color16 = true;
        return;
    }

    int tputColors = -1;
    ParseTerminfo(wsprogram::Read({"infocmp", "-1", "-x"}), mCapabilities.italic,
                  mCapabilities.strikethrough, tputColors);

    const char* colorterm = std::getenv("COLORTERM");
    eColorLevel level = DetectColorLevel(colorterm, term, tputColors);

    mCapabilities.trueColor = (level == COLOR_LEVEL_TRUECOLOR);
    mCapabilities.color256 = ((level == COLOR_LEVEL_TRUECOLOR) || (level == COLOR_LEVEL_256));
    mCapabilities.color16 = true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return true when the terminal was opened and raw mode was entered
///
/// @brief
/// Enter raw terminal mode and initialize the screen.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::Open(void)
{
    if (mOpen == true)
    {
        return true;
    }

    std::setlocale(LC_ALL, "");
    UseCDecimalPoint();

    DetectCapabilities();

    if (tcgetattr(STDIN_FILENO, &mOriginalTermios) != 0)
    {
        return false;
    }

    mHaveOriginalTermios = true;

    termios raw = mOriginalTermios;
    raw.c_iflag &= static_cast<tcflag_t>(~(BRKINT | ICRNL | INPCK | ISTRIP | IXON | IXOFF));
    raw.c_oflag &= static_cast<tcflag_t>(~(OPOST));
    raw.c_cflag |= CS8;
    raw.c_lflag &= static_cast<tcflag_t>(~(ECHO | ICANON | IEXTEN | ISIG));
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;

    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0)
    {
        return false;
    }

    std::signal(SIGWINCH, PosixResizeHandler);

    mSize = GetSize();
    mOpen = true;
    gCrashTermios = mOriginalTermios;
    gTerminalOpen = 1;

    WriteString("\x1b[?1049h");      // alternate screen
    WriteString("\x1b[?25l");
    WriteString("\x1b[?1000h");
    WriteString("\x1b[?1002h");
    WriteString("\x1b[?1006h");
    WriteString("\x1b[?2004h");      // bracketed paste
    WriteString("\x1b[0m");
    WriteString("\x1b[2J");
    WriteString("\x1b[H");
    Flush();

    const char* term = std::getenv("TERM");
    if ((term != nullptr) && (std::string(term) != "dumb") && (isatty(STDOUT_FILENO) == 1))
    {
        MeasureTerminal();
    }

    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Find out how the terminal draws a grapheme of several codepoints. Mode
/// 2027 (grapheme clusters) is turned on where it is offered; otherwise the
/// cursor column after each sample shows whether the widths are added up.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::MeasureTerminal(void)
{
    // A terminal that does not know the request may print part of it
    WriteString("\x1b[?2027$p\x1b[2J\x1b[H" + DEVICE_ATTRIBUTES);
    Flush();

    std::vector<std::string> replies;
    if (ReadReplies(replies) == false)
    {
        return;
    }

    for (const std::string& reply : replies)
    {
        if (reply == "\x1b[?2027;2$y")
        {
            WriteString("\x1b[?2027h");
            Flush();
            mClustersOn = true;
            gClustersOn = 1;
        }
        if ((mClustersOn == true) || (reply == "\x1b[?2027;1$y") || (reply == "\x1b[?2027;3$y"))
        {
            return;
        }
    }

    for (const std::string& sample : WIDTH_SAMPLES)
    {
        WriteString("\x1b[1;1H" + sample + "\x1b[6n");
    }
    WriteString("\x1b[2J\x1b[H" + DEVICE_ATTRIBUTES);
    Flush();

    // A column past the third: the sample took more than two cells
    replies.clear();
    ReadReplies(replies);
    mSummedWidths = (replies.size() == WIDTH_SAMPLES.size()) &&
                    std::any_of(replies.begin(), replies.end(), [](const std::string& reply)
    {
        const size_t semicolon = reply.find(';');
        return (semicolon != std::string::npos) && (std::atoi(reply.c_str() + semicolon + 1U) > 3);
    });
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  replies [out] the answers of the terminal, without the last one
///
/// @return true when the terminal answered Device Attributes in time
///
/// @brief
/// Read the answers to one round of questions. Everything else that arrives,
/// such as typed keys, is pending for ReadEvent(), in order.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::ReadReplies(std::vector<std::string>& replies)
{
    std::vector<uint8_t> keys;
    keys.swap(mPendingBytes);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(REPLY_TIMEOUT_MS);
    std::string sequence;       // an escape sequence that is not complete
    bool answered = false;

    while (answered == false)
    {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        uint8_t byte = 0;
        if ((left.count() <= 0) || (ReadSequenceByte(byte, static_cast<int>(left.count())) == false))
        {
            break;
        }

        if (byte == 0x1BU)
        {
            keys.insert(keys.end(), sequence.begin(), sequence.end());
            sequence = "\x1b";
            continue;
        }

        sequence.push_back(static_cast<char>(byte));
        const bool csi = (sequence.compare(0, 2, "\x1b[") == 0);
        if ((csi == true) && ((sequence.size() == 2U) || (byte < 0x40U) || (byte > 0x7EU)))
        {
            continue;
        }

        const bool question = (csi == true) && (sequence[2] == '?');
        if ((question == true) && (byte == 'c'))
        {
            answered = true;
        }
        else if (((question == true) && (byte == 'y')) || ((csi == true) && (byte == 'R')))
        {
            replies.push_back(sequence);
        }
        else
        {
            keys.insert(keys.end(), sequence.begin(), sequence.end());
        }
        sequence.clear();
    }

    keys.insert(keys.end(), sequence.begin(), sequence.end());
    mPendingBytes.insert(mPendingBytes.begin(), keys.begin(), keys.end());
    return answered;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Restore the terminal to the mode in effect before Open().
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::Close(void)
{
    if (mOpen == false)
    {
        return;
    }

    if (mClustersOn == true)
    {
        WriteString("\x1b[?2027l");
        mClustersOn = false;
        gClustersOn = 0;
    }
    WriteString("\x1b[?2004l");
    WriteString("\x1b[?1006l");
    WriteString("\x1b[?1002l");
    WriteString("\x1b[?1000l");
    WriteString("\x1b[0m");
    WriteString("\x1b[0 q");        // restore default cursor shape
    WriteString("\x1b[?25h");
    WriteString("\x1b[2J");
    WriteString("\x1b[H");
    WriteString("\x1b[?1049l");      // main screen
    Flush();

    if (mHaveOriginalTermios == true)
    {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &mOriginalTermios);
    }

    mOpen = false;
    gTerminalOpen = 0;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// After a crash: turn off what Open() turned on, go back to the main screen
/// and restore the terminal settings. Does nothing while no terminal is open.
/// Safe in a signal handler: write(), tcflush() and tcsetattr() only.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::EmergencyRestore(void)
{
    if (gTerminalOpen == 0)
    {
        return;
    }
    gTerminalOpen = 0;

    static const char restore[] = "\x1b[?2026l\x1b[?2004l\x1b[?1006l\x1b[?1002l\x1b[?1000l"
                                  "\x1b[0m\x1b[0 q\x1b[?25h\x1b[?1049l";
    static const char clustersOff[] = "\x1b[?2027l";
    ssize_t written = (gClustersOn != 0) ? write(STDOUT_FILENO, clustersOff, sizeof(clustersOff) - 1U) : 0;
    written = write(STDOUT_FILENO, restore, sizeof(restore) - 1U);
    (void)written;
    tcflush(STDIN_FILENO, TCIFLUSH);
    tcsetattr(STDIN_FILENO, TCSANOW, &gCrashTermios);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return terminal size in rows and columns
///
/// @brief
/// Query the current terminal window size.
///
/////////////////////////////////////////////////////////////////////////////
sTerminalSize cTerminalDriverPosix::GetSize(void) const
{
    winsize size;
    sTerminalSize result;

    result.rows = 25;
    result.cols = 80;

    std::memset(&size, 0, sizeof(size));

    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0)
    {
        if ((size.ws_row > 0) && (size.ws_col > 0))
        {
            result.rows = static_cast<int>(size.ws_row);
            result.cols = static_cast<int>(size.ws_col);
        }
    }

    mSize = result;

    return result;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return terminal capability flags
///
/// @brief
/// Return the capabilities used by the ANSI/VT backend.
///
/////////////////////////////////////////////////////////////////////////////
sTerminalCapabilities cTerminalDriverPosix::GetCapabilities(void) const
{
    return mCapabilities;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  sInputEvent& event [out] event read from the terminal
/// @param  int timeoutMs [in] maximum time to wait in milliseconds
///
/// @return true when an event was read
///
/// @brief
/// Read and decode one input event.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::ReadEvent(sInputEvent& event, int timeoutMs)
{
    InitializeEvent(event);
    mLastReadTimedOut = false;

    if (gResizePending != 0)
    {
        gResizePending = 0;
        sTerminalSize size = GetSize();
        event.type = INPUT_TYPE_RESIZE;
        event.resizeRows = size.rows;
        event.resizeCols = size.cols;
        return true;
    }

    if (mInPaste == true)
    {
        return ReadPaste(event, timeoutMs);
    }

    std::vector<uint8_t> bytes;
    uint8_t firstByte = 0;

    if (ReadByte(firstByte, timeoutMs) == false)
    {
        mLastReadTimedOut = true;
        return false;
    }

    bytes.push_back(firstByte);

    if (CompletePasteStart(firstByte) == true)
    {
        return ReadPaste(event, PASTE_STALL_MS);
    }

    if (bytes[0] == 0x1BU)
    {
        // The wait is long enough for the "OP" of Fn+F1, which can arrive
        // late, and too short to notice after a lone Escape.
        ReadEscape(bytes);

        // An old-style mouse report has three more bytes, none a control
        if ((bytes.size() == 3U) && (bytes[1] == '[') && (bytes[2] == 'M'))
        {
            uint8_t byte = 0;
            for (int count = 0; (count < 3) && (ReadSequenceByte(byte, SEQUENCE_WAIT_MS) == true); ++count)
            {
                if (byte < 0x20U)
                {
                    PushBack({byte});
                    break;
                }
            }
            return false;
        }

        const std::string sequence(bytes.begin(), bytes.end());
        if (sequence == PASTE_START)
        {
            return ReadPaste(event, PASTE_STALL_MS);
        }
        if (PASTE_START.starts_with(sequence) == true)
        {
            mPasteStartSeen = sequence;
        }
    }
    else
    {
        ReadCharacter(bytes, bytes[0]);
    }

    return DecodeBytes(event, bytes);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  bytes [in,out] an ESC; the bytes that belong to it are added
///
/// @return nothing
///
/// @brief
/// Read the rest of an escape sequence: CSI (ESC [ ... final), SS3 (ESC O
/// final) or ESC with one character (Alt+key). An ESC always starts a new
/// sequence, so what follows it is read next. ESC ESC alone is one Escape.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::ReadEscape(std::vector<uint8_t>& bytes)
{
    uint8_t second = 0;
    if (ReadSequenceByte(second, SEQUENCE_WAIT_MS) == false)
    {
        return;
    }

    uint8_t byte = 0;
    if (second == 0x1BU)
    {
        if (ReadSequenceByte(byte, SEQUENCE_WAIT_MS) == true)
        {
            PushBack({second, byte});
        }
        return;
    }

    bytes.push_back(second);
    if ((second != '[') && (second != 'O'))
    {
        ReadCharacter(bytes, second);
        return;
    }

    while ((bytes.size() <= 64U) && (ReadSequenceByte(byte, SEQUENCE_WAIT_MS) == true))
    {
        if (byte == 0x1BU)
        {
            PushBack({byte});
            return;
        }

        bytes.push_back(byte);
        if ((byte >= 0x40U) && (byte <= 0x7EU))
        {
            return;
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  bytes [in,out] bytes read; the rest of the character is added
/// @param  lead [in] the first byte of the character
///
/// @return nothing
///
/// @brief
/// Read the bytes that complete a UTF-8 character. A byte that does not
/// belong to it is read next.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::ReadCharacter(std::vector<uint8_t>& bytes, uint8_t lead)
{
    int missing = 0;

    if ((lead & 0xE0U) == 0xC0U)
    {
        missing = 1;
    }
    else if ((lead & 0xF0U) == 0xE0U)
    {
        missing = 2;
    }
    else if ((lead & 0xF8U) == 0xF0U)
    {
        missing = 3;
    }

    uint8_t byte = 0;
    for (; (missing > 0) && (ReadSequenceByte(byte, SEQUENCE_WAIT_MS) == true); --missing)
    {
        if ((byte & 0xC0U) != 0x80U)
        {
            PushBack({byte});
            return;
        }
        bytes.push_back(byte);
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  bytes [in] bytes to read again
///
/// @return nothing
///
/// @brief
/// Make bytes the next ones ReadByte() returns.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::PushBack(const std::vector<uint8_t>& bytes)
{
    mPendingBytes.insert(mPendingBytes.begin(), bytes.begin(), bytes.end());
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  uint8_t first [in] byte just read
///
/// @return true when the byte and those after it complete the start marker of
///         a paste whose first part ReadEvent() has already handled
///
/// @brief
/// Find a paste start marker that arrives in pieces. When there is none, the
/// bytes read after the first one are pending again.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::CompletePasteStart(uint8_t first)
{
    if (mPasteStartSeen.empty() == true)
    {
        return false;
    }

    mPasteStartSeen.push_back(static_cast<char>(first));

    std::string marker = mPasteStartSeen;
    std::vector<uint8_t> rest;
    uint8_t byte = 0;
    while ((marker != PASTE_START) && (PASTE_START.starts_with(marker) == true) && (ReadSequenceByte(byte, SEQUENCE_WAIT_MS) == true))
    {
        marker.push_back(static_cast<char>(byte));
        rest.push_back(byte);
    }

    if (marker == PASTE_START)
    {
        mPasteStartSeen.clear();
        return true;
    }

    PushBack(rest);
    if (PASTE_START.starts_with(mPasteStartSeen) == false)
    {
        mPasteStartSeen.clear();
    }
    return false;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  sInputEvent& event [out] paste event with the pasted text
/// @param  int timeoutMs [in] maximum time to wait for the first byte
///
/// @return true when a paste event was read
///
/// @brief
/// Read a bracketed paste up to its end marker. A second of silence ends the
/// event but not the paste: what comes later is a paste event too, until the
/// end marker, or until an Esc with a second of silence before and after it.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::ReadPaste(sInputEvent& event, int timeoutMs)
{
    const bool resumed = mInPaste;
    const size_t held = mPasteHeld.size();
    int wait = timeoutMs;

    std::string text = mPasteHeld;
    mInPaste = true;

    while (true)
    {
        uint8_t byte = 0;
        errno = 0;
        if (ReadByte(byte, wait) == false)
        {
            if ((resumed == true) && (text.size() == held))
            {
                mLastReadTimedOut = true;
                return false;
            }
            if (errno == EINTR)
            {
                continue;
            }
            break;
        }

        wait = PASTE_STALL_MS;
        text.push_back(static_cast<char>(byte));
        if (text.ends_with(PASTE_END) == true)
        {
            text.resize(text.size() - PASTE_END.size());
            mInPaste = false;
            break;
        }
    }

    mPasteHeld.clear();
    if ((mInPaste == true) && (resumed == true) && (text.substr(held) == "\x1b"))
    {
        mInPaste = false;
        text.clear();
    }

    // The first part of an end marker waits for the rest
    for (size_t size = PASTE_END.size() - 1; (mInPaste == true) && (size > 0); --size)
    {
        if (text.ends_with(PASTE_END.substr(0, size)) == true)
        {
            mPasteHeld = PASTE_END.substr(0, size);
            text.resize(text.size() - size);
            break;
        }
    }

    event.type = INPUT_TYPE_PASTE;
    event.textUtf8 = text;
    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return true when the last ReadEvent() found no input within its timeout
///
/// @brief
/// Tell a timeout apart from input that ReadEvent() read and ignored, such as
/// an unknown or malformed escape sequence.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::LastReadTimedOut(void) const
{
    return mLastReadTimedOut;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  const std::vector<sCellRun>& runs [in] changed screen runs
///
/// @return nothing
///
/// @brief
/// Present changed cell runs to the terminal using ANSI escape sequences.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::Present(const std::vector<sCellRun>& runs)
{
    sStyle previous;
    previous.fg = MakeDefaultColor();
    previous.bg = MakeDefaultColor();
    previous.attrs = 0xFFFFFFFFU;

    for (const sCellRun& run : runs)
    {
        WriteString(MoveSequence(run.row, run.col));

        bool previousWidePrinted = false;
        int col = run.col;

        for (const sCell& cell : run.cells)
        {
            WriteString(BuildAnsiStyle(cell.style, previous, false));
            previous = cell.style;

            if (cell.wideTail == true)
            {
                if (previousWidePrinted == false)
                {
                    WriteString(" ");
                }
                previousWidePrinted = false;
            }
            else
            {
                WriteString(CellText(cell, col));

                if (cell.width > 1)
                {
                    previousWidePrinted = true;
                }
                else
                {
                    previousWidePrinted = false;
                }
            }
            col++;
        }
    }

    WriteString("\x1b[0m");
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int row [in] zero-based row
/// @param  int col [in] zero-based column
/// @param  bool visible [in] true to show the cursor
///
/// @return nothing
///
/// @brief
/// Move and show or hide the terminal cursor.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::SetCursor(int row, int col, bool visible)
{
    WriteString(MoveSequence(row, col));

    if (visible == true)
    {
        WriteString("\x1b[?25h");
        mCursorVisible = true;
    }
    else
    {
        WriteString("\x1b[?25l");
        mCursorVisible = false;
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  eCursorShape shape [in] requested cursor shape
///
/// @return nothing
///
/// @brief
/// Set the hardware cursor shape via DECSCUSR (CSI n SP q). Blinking bar for
/// insert-style editing, blinking block for overwrite. Redundant writes are
/// skipped so the shape only changes when the mode does.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::SetCursorShape(eCursorShape shape)
{
    if (shape == mCursorShape)
    {
        return;
    }

    mCursorShape = shape;

    switch (shape)
    {
        case CURSOR_SHAPE_BLOCK:
        {
            WriteString("\x1b[1 q");    // blinking block
            break;
        }
        case CURSOR_SHAPE_BLOCK_STEADY:
        {
            WriteString("\x1b[2 q");    // steady block
            break;
        }
        case CURSOR_SHAPE_UNDERLINE:
        {
            WriteString("\x1b[3 q");    // blinking underline
            break;
        }
        case CURSOR_SHAPE_BAR:
        {
            WriteString("\x1b[5 q");    // blinking bar
            break;
        }
        case CURSOR_SHAPE_DEFAULT:
        default:
        {
            WriteString("\x1b[0 q");    // terminal default
            break;
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Write the collected output in one piece, as one synchronized update for
/// terminals that know mode 2026. A signal or a full terminal only delays it.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::Flush(void)
{
    if (mPendingOutput.empty() == true)
    {
        return;
    }

    const std::string frame = "\x1b[?2026h" + mPendingOutput + "\x1b[?2026l";
    mPendingOutput.clear();

    const char* data = frame.data();
    size_t remaining = frame.size();

    while (remaining > 0U)
    {
        const ssize_t written = write(STDOUT_FILENO, data, remaining);

        if (written > 0)
        {
            data += written;
            remaining -= static_cast<size_t>(written);
        }
        else if ((written < 0) && (errno == EAGAIN))
        {
            pollfd descriptor;
            descriptor.fd = STDOUT_FILENO;
            descriptor.events = POLLOUT;
            descriptor.revents = 0;
            poll(&descriptor, 1, 100);
        }
        else if ((written == 0) || (errno != EINTR))
        {
            break;
        }
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  sInputEvent& event [out] event to initialize
///
/// @return nothing
///
/// @brief
/// Reset an input event to its default empty state.
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::InitializeEvent(sInputEvent& event) const
{
    event.type = INPUT_TYPE_NONE;
    event.special = SPECIAL_KEY_NONE;
    event.rawBytes.clear();
    event.textUtf8.clear();
    event.codepoint = 0;
    event.controlCode = 0;
    event.functionKey = 0;
    event.ctrl = false;
    event.alt = false;
    event.shift = false;
    event.resizeRows = 0;
    event.resizeCols = 0;
    event.mouseRow = 0;
    event.mouseCol = 0;
    event.mouseButton = MOUSE_BUTTON_NONE;
    event.mouseAction = MOUSE_ACTION_NONE;
    event.mouseWheel = 0;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  uint8_t& byte [out] byte read from stdin
/// @param  int timeoutMs [in] maximum time to wait
///
/// @return true when a byte was read
///
/// @brief
/// Read one byte using poll so resize and idle redraws can be processed.
/// A hangup, an error, the end of input or a failed read raises SIGHUP.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::ReadByte(uint8_t& byte, int timeoutMs)
{
    if (mPendingBytes.empty() == false)
    {
        byte = mPendingBytes.front();
        mPendingBytes.erase(mPendingBytes.begin());
        return true;
    }

    pollfd descriptor;
    descriptor.fd = STDIN_FILENO;
    descriptor.events = POLLIN;
    descriptor.revents = 0;

    const int pollResult = poll(&descriptor, 1, timeoutMs);

    if (pollResult <= 0)
    {
        return false;
    }

    if ((descriptor.revents & POLLIN) == 0)
    {
        if ((descriptor.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0)
        {
            raise(SIGHUP);
        }
        return false;
    }

    ssize_t readResult = read(STDIN_FILENO, &byte, 1);

    if (readResult == 1)
    {
        return true;
    }

    // Terminal gone (end of file or read error): reported as a hangup
    if ((readResult == 0) || ((errno != EINTR) && (errno != EAGAIN)))
    {
        raise(SIGHUP);
    }

    return false;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  uint8_t& byte [out] byte read
/// @param  int timeoutMs [in] maximum time to wait
///
/// @return true when a byte was read in time
///
/// @brief
/// ReadByte() for the rest of a sequence: a signal does not end the wait.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::ReadSequenceByte(uint8_t& byte, int timeoutMs)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    int left = timeoutMs;

    while (true)
    {
        errno = 0;
        if (ReadByte(byte, left) == true)
        {
            return true;
        }
        if (errno != EINTR)
        {
            return false;
        }

        const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        left = std::max(0, static_cast<int>(wait.count()));
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  sInputEvent& event [out] decoded input event
/// @param  const std::vector<uint8_t>& bytes [in] raw bytes read
///
/// @return true when the bytes were decoded into an event
///
/// @brief
/// Decode terminal bytes into a normalized event while retaining raw bytes.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::DecodeBytes(sInputEvent& event, const std::vector<uint8_t>& bytes)
{
    event.rawBytes = bytes;

    if (bytes.empty() == true)
    {
        return false;
    }

    const uint8_t first = bytes[0];

    if (first == 0x1BU)
    {
        return DecodeEscape(event, bytes);
    }

    if (first == 0x7FU)
    {
        event.type = INPUT_TYPE_SPECIAL;
        event.special = SPECIAL_KEY_BACKSPACE;
        return true;
    }

    if (first < 0x20U)
    {
        event.type = INPUT_TYPE_CONTROL;
        event.controlCode = first;
        event.ctrl = true;

        if (first == 0x09U)
        {
            event.type = INPUT_TYPE_SPECIAL;
            event.special = SPECIAL_KEY_TAB;
        }
        else if (first == 0x0DU)
        {
            event.type = INPUT_TYPE_SPECIAL;
            event.special = SPECIAL_KEY_ENTER;
            event.controlCode = 13;
            event.ctrl = true;
        }
        else if (first == 0x0AU)
        {
            event.type = INPUT_TYPE_CONTROL;
            event.controlCode = 10;
            event.ctrl = true;
        }

        return true;
    }

    return DecodeUtf8Text(event, bytes);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  sInputEvent& event [out] decoded event
/// @param  const std::vector<uint8_t>& bytes [in] escape sequence bytes
///
/// @return true when the escape sequence was decoded, false for a sequence
///         that is ignored
///
/// @brief
/// Decode escape and CSI sequences used by common terminals.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::DecodeEscape(sInputEvent& event, const std::vector<uint8_t>& bytes)
{
    if (bytes.size() == 1U)
    {
        event.type = INPUT_TYPE_SPECIAL;
        event.special = SPECIAL_KEY_ESCAPE;
        return true;
    }

    std::string sequence;

    for (uint8_t byte : bytes)
    {
        sequence.push_back(static_cast<char>(byte));
    }

    if (sequence.rfind("\x1b[", 0) == 0)
    {
        return DecodeCsi(event, sequence);
    }

    if (sequence == "\x1bOP")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 1;
        return true;
    }
    else if (sequence == "\x1bOQ")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 2;
        return true;
    }
    else if (sequence == "\x1bOR")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 3;
        return true;
    }
    else if (sequence == "\x1bOS")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 4;
        return true;
    }

    // SS3 arrows, Home and End: application cursor-key mode.
    if ((bytes.size() == 3U) && (bytes[1] == 'O'))
    {
        const uint8_t final = bytes[2];
        eSpecialKey key = SPECIAL_KEY_NONE;

        if (final == 'A')
        {
            key = SPECIAL_KEY_ARROW_UP;
        }
        else if (final == 'B')
        {
            key = SPECIAL_KEY_ARROW_DOWN;
        }
        else if (final == 'C')
        {
            key = SPECIAL_KEY_ARROW_RIGHT;
        }
        else if (final == 'D')
        {
            key = SPECIAL_KEY_ARROW_LEFT;
        }
        else if (final == 'H')
        {
            key = SPECIAL_KEY_HOME;
        }
        else if (final == 'F')
        {
            key = SPECIAL_KEY_END;
        }

        if (key != SPECIAL_KEY_NONE)
        {
            event.type = INPUT_TYPE_SPECIAL;
            event.special = key;
            return true;
        }
    }

    // ESC followed by a single printable byte is Alt+key (meta). Deliver it as
    // a text event with the alt modifier set so menu hotkeys and WordStar
    // Alt-chords work; the raw bytes remain available on the event.
    if ((bytes.size() == 2U) && (bytes[1] >= 0x20U) && (bytes[1] < 0x7fU))
    {
        event.type = INPUT_TYPE_TEXT;
        event.alt = true;
        event.textUtf8 = std::string(1, static_cast<char>(bytes[1]));
        event.codepoint = static_cast<char32_t>(bytes[1]);
        return true;
    }

    // Any other sequence, such as ESC DEL or ESC followed by a UTF-8
    // character: no event.
    return false;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  sInputEvent& event [out] decoded event
/// @param  const std::string& csi [in] CSI sequence
///
/// @return true when the CSI sequence was decoded, false for a sequence
///         that is not known
///
/// @brief
/// Decode common xterm/Linux-console CSI key sequences.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::DecodeCsi(sInputEvent& event, const std::string& csi)
{
    if (csi.rfind("\x1b[<", 0) == 0)
    {
        return DecodeSgrMouse(event, csi);
    }

    // "ESC [ 1 ; m A" and "ESC [ 5 ; m ~" carry the modifiers as m - 1:
    // 1 Shift, 2 Alt, 4 Ctrl. The key is the sequence without them.
    std::string sequence = csi;
    const size_t semicolon = csi.find(';');
    if (semicolon != std::string::npos)
    {
        const int modifiers = std::atoi(csi.c_str() + semicolon + 1U) - 1;
        std::string number = csi.substr(2U, semicolon - 2U);
        if ((number == "1") && (csi.back() != '~'))
        {
            number.clear();
        }
        sequence = "\x1b[" + number + csi.back();
        event.shift = ((modifiers & 1) != 0);
        event.alt = ((modifiers & 2) != 0);
        event.ctrl = ((modifiers & 4) != 0);
    }

    event.type = INPUT_TYPE_SPECIAL;

    if (sequence == "\x1b[A")
    {
        event.special = SPECIAL_KEY_ARROW_UP;
    }
    else if (sequence == "\x1b[B")
    {
        event.special = SPECIAL_KEY_ARROW_DOWN;
    }
    else if (sequence == "\x1b[C")
    {
        event.special = SPECIAL_KEY_ARROW_RIGHT;
    }
    else if (sequence == "\x1b[D")
    {
        event.special = SPECIAL_KEY_ARROW_LEFT;
    }
    else if ((sequence == "\x1b[H") || (sequence == "\x1b[1~") || (sequence == "\x1b[7~"))
    {
        event.special = SPECIAL_KEY_HOME;
    }
    else if ((sequence == "\x1b[F") || (sequence == "\x1b[4~") || (sequence == "\x1b[8~"))
    {
        event.special = SPECIAL_KEY_END;
    }
    else if (sequence == "\x1b[Z")
    {
        event.special = SPECIAL_KEY_TAB;
        event.shift = true;
    }
    else if (sequence == "\x1b[2~")
    {
        event.special = SPECIAL_KEY_INSERT;
    }
    else if (sequence == "\x1b[3~")
    {
        event.special = SPECIAL_KEY_DELETE;
    }
    else if (sequence == "\x1b[5~")
    {
        event.special = SPECIAL_KEY_PAGE_UP;
    }
    else if (sequence == "\x1b[6~")
    {
        event.special = SPECIAL_KEY_PAGE_DOWN;
    }
    else if (sequence == "\x1b[11~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 1;
    }
    else if (sequence == "\x1b[12~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 2;
    }
    else if (sequence == "\x1b[13~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 3;
    }
    else if (sequence == "\x1b[14~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 4;
    }
    else if (sequence == "\x1b[15~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 5;
    }
    else if (sequence == "\x1b[17~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 6;
    }
    else if (sequence == "\x1b[18~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 7;
    }
    else if (sequence == "\x1b[19~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 8;
    }
    else if (sequence == "\x1b[20~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 9;
    }
    else if (sequence == "\x1b[21~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 10;
    }
    else if (sequence == "\x1b[23~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 11;
    }
    else if (sequence == "\x1b[24~")
    {
        event.type = INPUT_TYPE_FUNCTION;
        event.functionKey = 12;
    }
    else
    {
        // Unknown sequence: no event.
        event.type = INPUT_TYPE_NONE;
        event.special = SPECIAL_KEY_NONE;
        return false;
    }

    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  sInputEvent& event [out] decoded mouse event
/// @param  const std::string& sequence [in] SGR mouse sequence
///
/// @return true when the sequence was decoded
///
/// @brief
/// Decode xterm SGR mouse sequences into portable mouse events.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::DecodeSgrMouse(sInputEvent& event, const std::string& sequence) const
{
    if (sequence.size() < 7U)
    {
        return false;
    }

    char final = sequence.back();

    if ((final != 'M') && (final != 'm'))
    {
        return false;
    }

    std::string body = sequence.substr(3, sequence.size() - 4);
    std::vector<int> values;
    std::string current;

    for (char ch : body)
    {
        if (ch == ';')
        {
            values.push_back(std::atoi(current.c_str()));
            current.clear();
        }
        else
        {
            current.push_back(ch);
        }
    }

    if (current.empty() == false)
    {
        values.push_back(std::atoi(current.c_str()));
    }

    if (values.size() != 3U)
    {
        return false;
    }

    int buttonCode = values[0];
    int col = values[1] - 1;
    int row = values[2] - 1;

    event.type = INPUT_TYPE_MOUSE;
    event.mouseRow = row;
    event.mouseCol = col;
    event.mouseWheel = 0;
    event.mouseButton = MOUSE_BUTTON_NONE;
    event.mouseAction = MOUSE_ACTION_NONE;

    if ((buttonCode & 4) != 0)
    {
        event.shift = true;
    }

    if ((buttonCode & 8) != 0)
    {
        event.alt = true;
    }

    if ((buttonCode & 16) != 0)
    {
        event.ctrl = true;
    }

    if ((buttonCode & 64) != 0)
    {
        event.mouseAction = MOUSE_ACTION_WHEEL;

        if ((buttonCode & 1) == 0)
        {
            event.mouseButton = MOUSE_BUTTON_WHEEL_UP;
            event.mouseWheel = -1;
        }
        else
        {
            event.mouseButton = MOUSE_BUTTON_WHEEL_DOWN;
            event.mouseWheel = 1;
        }

        return true;
    }

    int button = buttonCode & 3;

    if (button == 0)
    {
        event.mouseButton = MOUSE_BUTTON_LEFT;
    }
    else if (button == 1)
    {
        event.mouseButton = MOUSE_BUTTON_MIDDLE;
    }
    else if (button == 2)
    {
        event.mouseButton = MOUSE_BUTTON_RIGHT;
    }
    else
    {
        event.mouseButton = MOUSE_BUTTON_NONE;
    }

    if (final == 'm')
    {
        event.mouseAction = MOUSE_ACTION_RELEASE;
        return true;
    }

    if ((buttonCode & 32) != 0)
    {
        event.mouseAction = MOUSE_ACTION_DRAG;
    }
    else
    {
        event.mouseAction = MOUSE_ACTION_PRESS;
    }

    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  sInputEvent& event [out] decoded event
/// @param  const std::vector<uint8_t>& bytes [in] UTF-8 bytes
///
/// @return true when a text event was created
///
/// @brief
/// Decode UTF-8 text input into a printable grapheme event. Invalid UTF-8
/// becomes U+FFFD.
///
/////////////////////////////////////////////////////////////////////////////
bool cTerminalDriverPosix::DecodeUtf8Text(sInputEvent& event, const std::vector<uint8_t>& bytes)
{
    std::string text;

    for (uint8_t byte : bytes)
    {
        text.push_back(static_cast<char>(byte));
    }

    size_t index = 0;
    char32_t codepoint = 0;

    if (cUtf8Helper::DecodeNext(text, index, codepoint) == false)
    {
        return false;
    }

    // Bytes that are not the UTF-8 form of a character
    if ((cUtf8Helper::Encode(codepoint) != text) || ((codepoint >= 0xD800U) && (codepoint <= 0xDFFFU)))
    {
        codepoint = 0xFFFDU;
        text = cUtf8Helper::Encode(codepoint);
    }

    event.type = INPUT_TYPE_TEXT;
    event.textUtf8 = text;
    event.codepoint = codepoint;

    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  const sStyle& style [in] requested style
/// @param  const sStyle& previous [in] previously emitted style
/// @param  bool force [in] true to force all attributes
///
/// @return ANSI SGR sequence
///
/// @brief
/// Build the ANSI style sequence needed to switch to a new style.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTerminalDriverPosix::BuildAnsiStyle(const sStyle& style, const sStyle& previous, bool force) const
{
    if ((force == false) && (style.fg == previous.fg) && (style.bg == previous.bg) && (style.attrs == previous.attrs))
    {
        return std::string();
    }

    std::string text = "\x1b[0";

    if ((style.attrs & CELL_ATTR_BOLD) != 0U)
    {
        text += ";1";
    }
    if ((style.attrs & CELL_ATTR_DIM) != 0U)
    {
        text += ";2";
    }
    if ((style.attrs & CELL_ATTR_ITALIC) != 0U)
    {
        text += ";3";
    }
    if ((style.attrs & CELL_ATTR_UNDERLINE) != 0U)
    {
        text += ";4";
    }
    if ((style.attrs & CELL_ATTR_BLINK) != 0U)
    {
        text += ";5";
    }
    if ((style.attrs & CELL_ATTR_INVERSE) != 0U)
    {
        text += ";7";
    }
    if ((style.attrs & CELL_ATTR_STRIKETHROUGH) != 0U)
    {
        text += ";9";
    }

    // Emit each color at the depth the terminal supports.
    eColorLevel level = COLOR_LEVEL_16;
    if (mCapabilities.trueColor == true)
    {
        level = COLOR_LEVEL_TRUECOLOR;
    }
    else if (mCapabilities.color256 == true)
    {
        level = COLOR_LEVEL_256;
    }

    text += ";";
    text += AnsiColorParams(style.fg, true, level);
    text += ";";
    text += AnsiColorParams(style.bg, false, level);

    text += "m";

    return text;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  int row [in] zero-based row
/// @param  int col [in] zero-based column
///
/// @return ANSI cursor movement sequence
///
/// @brief
/// Build a one-based ANSI cursor movement sequence.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTerminalDriverPosix::MoveSequence(int row, int col) const
{
    std::string sequence;

    sequence = "\x1b[";
    sequence += std::to_string(row + 1);
    sequence += ";";
    sequence += std::to_string(col + 1);
    sequence += "H";

    return sequence;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  eColor color [in] TUI color
/// @param  bool foreground [in] true for foreground mapping
///
/// @return ANSI color number or -1 for default
///
/// @brief
/// Map a 16-color TUI color to ANSI SGR numbers.
///
/////////////////////////////////////////////////////////////////////////////
int cTerminalDriverPosix::AnsiColor(eColor color, bool foreground) const
{
    int base = 30;
    int result = -1;

    if (foreground == false)
    {
        base = 40;
    }

    switch (color)
    {
        case COLOR_BLACK:
        {
            result = base + 0;
            break;
        }
        case COLOR_RED:
        {
            result = base + 1;
            break;
        }
        case COLOR_GREEN:
        {
            result = base + 2;
            break;
        }
        case COLOR_BROWN:
        {
            result = base + 3;
            break;
        }
        case COLOR_BLUE:
        {
            result = base + 4;
            break;
        }
        case COLOR_MAGENTA:
        {
            result = base + 5;
            break;
        }
        case COLOR_CYAN:
        {
            result = base + 6;
            break;
        }
        case COLOR_LIGHT_GRAY:
        case COLOR_WHITE:
        {
            result = base + 7;
            break;
        }
        case COLOR_DARK_GRAY:
        {
            result = base + 60 + 0;
            break;
        }
        case COLOR_LIGHT_RED:
        {
            result = base + 60 + 1;
            break;
        }
        case COLOR_LIGHT_GREEN:
        {
            result = base + 60 + 2;
            break;
        }
        case COLOR_YELLOW:
        {
            result = base + 60 + 3;
            break;
        }
        case COLOR_LIGHT_BLUE:
        {
            result = base + 60 + 4;
            break;
        }
        case COLOR_LIGHT_MAGENTA:
        {
            result = base + 60 + 5;
            break;
        }
        case COLOR_LIGHT_CYAN:
        {
            result = base + 60 + 6;
            break;
        }
        case COLOR_DEFAULT:
        default:
        {
            result = -1;
            break;
        }
    }

    return result;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  const std::string& text [in] bytes to write
///
/// @return nothing
///
/// @brief
/// Add a string to the output written at the next Flush().
///
/////////////////////////////////////////////////////////////////////////////
void cTerminalDriverPosix::WriteString(const std::string& text)
{
    mPendingOutput += text;
}

}

#endif
