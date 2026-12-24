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
 * @class cTextFile
 *
 * @brief Plain text file loader with automatic encoding detection.
 *
 * Implements the cTextFile class, which loads plain text files into the
 * document model. Acts as the fallback loader that accepts any file type
 * not claimed by the WordStar, RTF, or DOCX handlers.
 *
 * @section textfile_encoding Encoding Detection
 * Detects file encoding using a multi-stage approach:
 * - Binary detection: rejects known binary file signatures (ELF, PE, PNG,
 *   JPEG, PDF, ZIP, GIF, GZIP) and files with high control character ratios
 * - BOM detection: recognizes UTF-32LE (FF FE 00 00), UTF-32BE (00 00 FE FF),
 *   UTF-8 (EF BB BF), UTF-16LE (FF FE), and UTF-16BE (FE FF) byte order marks
 * - Heuristic analysis: examines byte patterns to distinguish UTF-16 (null
 *   byte distribution), valid UTF-8, and legacy single-byte encodings
 * - Code page guessing: when UTF-8 validation fails, analyzes high byte
 *   patterns to distinguish Windows-1252/Latin-1 from DOS code pages
 *   (CP437 and CP850)
 * - Fallback: assumes system locale if no encoding can be determined
 *
 * @section textfile_conversion Encoding Conversion
 * - UTF-32LE/BE files are converted to UTF-8 via codepoint extraction
 * - UTF-16LE/BE files are converted to UTF-8 using cpp-unicodelib
 * - Latin-1/CP1252 files have bytes 0x80-0xFF mapped via cCodePageWin1252
 * - DOS CP437 files are converted via cCodePage437
 * - DOS CP850 files are converted via cCodePage850
 * - Line endings are normalized: LF and CR+LF are converted to CR only
 *   (WordTsar's internal paragraph delimiter). The first line ending in
 *   the file is kept for GetLineEnding(); LF if the file has none.
 * - A file that is not UTF-16 or UTF-32 ends at its first 0x1A. The bytes
 *   from there to the end are kept by GetTextTail(); SaveFile() writes the
 *   document's text tail after the text.
 * - Control bytes for which IsRawTextByte() is true are inserted as raw
 *   byte markers (cDocument::InsertRaw) and saved back unchanged, unless
 *   SetRawBytes(false) was called.
 *
 * @section textfile_capabilities Format Capabilities
 * - CanLoad(): always returns true (accepts any file as plain text)
 * - CanSave(): returns true (saves as UTF-8 with the document's line ending)
 *
 * @author Gerald Brandt
 * @copyright GNU Affero General Public License v3.0
 *
 * @see cTextFile Plain text file handler class
 * @see cFile Base file handler class
 * @see eTextEncoding Encoding type enumeration
 * @see cCodePageWin1252 Windows-1252 code page converter
 * @see cCodePage437 DOS CP437 code page converter
 * @see cCodePage850 DOS CP850 code page converter
 * @see cDocument Document model receiving loaded text
 */

#include <fstream>
#include <vector>
#include <algorithm>
#include <locale>
#include <codecvt>
#include <cstdint>

#include "textfile.h"
#include "src/core/document/document.h"
#include "src/core/codepage/cp437.h"
#include "src/core/codepage/cp850.h"
#include "src/core/codepage/cp1252.h"
#include "src/core/editor/editorbase.h"
#include "src/core/utils/safefile.h"
#include "third-party/cpp-unicodelib/unicodelib.h"
#include "third-party/cpp-unicodelib/unicodelib_encodings.h"

/// @ingroup Editor
/// @{

/////////////////////////////////////////////////////////////////////////////
///
/// @param  editor [in] pointer to editor control (optional)
///
/// @return nothing
///
/// @brief
/// Constructor.
///
/////////////////////////////////////////////////////////////////////////////
cTextFile::cTextFile(cEditorBase *editor)
    : cFile(editor)
{
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return nothing
///
/// @brief
/// Destructor.
///
/////////////////////////////////////////////////////////////////////////////
cTextFile::~cTextFile(void)
{
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] filename to check
///
/// @return true if file type is supported
///
/// @brief
/// Check if this file handler can process the given filename.
/// Plain text loader accepts any file type.
///
/////////////////////////////////////////////////////////////////////////////
bool cTextFile::CheckType(std::string filename)
{
    UNUSED_ARGUMENT(filename);  // Plain text accepts any filename
    return true;  // Try to load anything as plain text
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] first bytes of file
/// @param  bomSize [out] size of BOM in bytes (0 if no BOM)
///
/// @return detected encoding
///
/// @brief
/// Detect encoding from Byte Order Mark (BOM) at start of file.
/// Checks UTF-32 BOMs first (4 bytes) since UTF-32LE starts with the
/// same FF FE prefix as UTF-16LE. Returns the detected encoding or
/// SYSTEM_LOCALE if no BOM found.
///
/////////////////////////////////////////////////////////////////////////////
eTextEncoding cTextFile::DetectBOM(const std::vector<unsigned char>& buffer, size_t& bomSize)
{
    bomSize = 0;

    // Check 4-byte BOMs first (UTF-32 must come before UTF-16 because
    // UTF-32LE BOM FF FE 00 00 starts with the same bytes as UTF-16LE FF FE)
    if (buffer.size() >= 4)
    {
        // UTF-32 LE BOM: FF FE 00 00
        if (buffer[0] == 0xFF && buffer[1] == 0xFE && buffer[2] == 0x00 && buffer[3] == 0x00)
        {
            bomSize = 4;
            return eTextEncoding::UTF32LE;
        }

        // UTF-32 BE BOM: 00 00 FE FF
        if (buffer[0] == 0x00 && buffer[1] == 0x00 && buffer[2] == 0xFE && buffer[3] == 0xFF)
        {
            bomSize = 4;
            return eTextEncoding::UTF32BE;
        }
    }

    if (buffer.size() >= 3)
    {
        // UTF-8 BOM: EF BB BF
        if (buffer[0] == 0xEF && buffer[1] == 0xBB && buffer[2] == 0xBF)
        {
            bomSize = 3;
            return eTextEncoding::UTF8;
        }
    }

    if (buffer.size() >= 2)
    {
        // UTF-16 LE BOM: FF FE
        if (buffer[0] == 0xFF && buffer[1] == 0xFE)
        {
            bomSize = 2;
            return eTextEncoding::UTF16LE;
        }

        // UTF-16 BE BOM: FE FF
        if (buffer[0] == 0xFE && buffer[1] == 0xFF)
        {
            bomSize = 2;
            return eTextEncoding::UTF16BE;
        }
    }

    return eTextEncoding::SYSTEM_LOCALE;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  data [in] byte sequence to validate
/// @param  length [in] number of bytes to check
///
/// @return true if valid UTF-8 sequence
///
/// @brief
/// Validate a UTF-8 byte sequence per RFC 3629. Checks lead and continuation
/// byte patterns, then decodes each codepoint and rejects overlong encodings,
/// UTF-16 surrogates (U+D800..U+DFFF), and values above U+10FFFF.
///
/////////////////////////////////////////////////////////////////////////////
bool cTextFile::IsValidUTF8(const unsigned char* data, size_t length)
{
    size_t i = 0;

    while (i < length)
    {
        unsigned char byte = data[i];

        // Single-byte character (0xxxxxxx)
        if ((byte & 0x80) == 0x00)
        {
            i++;
            continue;
        }

        // Multi-byte lead byte: determine length, seed the codepoint, and set
        // the minimum legal value that rejects overlong encodings.
        size_t extraBytes = 0;
        uint32_t codepoint = 0;
        uint32_t minValue = 0;
        if ((byte & 0xE0) == 0xC0)
        {
            extraBytes = 1;             // 110xxxxx
            codepoint = byte & 0x1F;
            minValue = 0x80;
        }
        else if ((byte & 0xF0) == 0xE0)
        {
            extraBytes = 2;             // 1110xxxx
            codepoint = byte & 0x0F;
            minValue = 0x800;
        }
        else if ((byte & 0xF8) == 0xF0)
        {
            extraBytes = 3;             // 11110xxx
            codepoint = byte & 0x07;
            minValue = 0x10000;
        }
        else
        {
            return false;               // Invalid UTF-8 start byte
        }

        // Check we have enough bytes
        if (i + extraBytes >= length)
        {
            return false;
        }

        // Validate continuation bytes (10xxxxxx) and accumulate the codepoint
        for (size_t j = 1; j <= extraBytes; j++)
        {
            unsigned char continuation = data[i + j];
            if ((continuation & 0xC0) != 0x80)
            {
                return false;
            }
            codepoint = (codepoint << 6) | (continuation & 0x3F);
        }

        // Reject overlong encodings
        if (codepoint < minValue)
        {
            return false;
        }

        // Reject UTF-16 surrogate range
        if (codepoint >= 0xD800 && codepoint <= 0xDFFF)
        {
            return false;
        }

        // Reject codepoints above the Unicode maximum
        if (codepoint > 0x10FFFF)
        {
            return false;
        }

        i += extraBytes + 1;
    }

    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  fileSize [in] size reported by tellg() for a file to load
///
/// @return true if the size is non-negative and within MAX_TEXT_FILE_SIZE
///
/// @brief
/// Guard against a failed tellg() (returns -1, which would wrap to a huge
/// allocation) and against oversized files that would exhaust memory.
///
/////////////////////////////////////////////////////////////////////////////
bool cTextFile::IsAcceptableFileSize(long long fileSize)
{
    if (fileSize < 0)
    {
        return false;
    }

    if (fileSize > MAX_TEXT_FILE_SIZE)
    {
        return false;
    }

    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  out [in/out] string to append UTF-8 bytes to
/// @param  cp [in] Unicode codepoint to encode
///
/// @return nothing
///
/// @brief
/// Encode a single Unicode codepoint as UTF-8 and append it to a string.
/// Handles 1, 2, 3, and 4 byte sequences. Invalid or out-of-range
/// codepoints are replaced with U+FFFD.
///
/////////////////////////////////////////////////////////////////////////////
static void AppendCodepointAsUTF8(std::string& out, uint32_t cp)
{
    if (cp < 0x80)
    {
        out += static_cast<char>(cp);
    }
    else if (cp < 0x800)
    {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    else if (cp < 0x10000)
    {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    else if (cp <= 0x10FFFF)
    {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    else
    {
        // Invalid codepoint, insert replacement character U+FFFD
        out += "\xEF\xBF\xBD";
    }
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] file data
/// @param  start  [in] index to search from
/// @param  length [in] index to search up to (exclusive)
///
/// @return index of the first 0x1A in [start, length); length if there is none
///
/////////////////////////////////////////////////////////////////////////////
size_t cTextFile::TextEnd(const std::vector<unsigned char>& buffer, size_t start, size_t length)
{
    for (size_t i = start; i < length; i++)
    {
        if (buffer[i] == 0x1A)
        {
            return i;
        }
    }

    return length;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] file data to check
/// @param  length [in] number of bytes to analyze
///
/// @return true if file appears to be binary, false if it looks like text
///
/// @brief
/// Detect binary files by checking for known binary file signatures and
/// counting non-text control characters. Checks for ELF, PE/MZ (with a
/// zero byte in its 64-byte header), PNG,
/// JPEG, PDF, ZIP, GIF, and GZIP signatures. Then counts control bytes
/// in ranges 0x01-0x07 and 0x0E-0x1F (excluding tab, LF, CR) before the
/// first 0x1A. If they exceed 5% of the bytes before the first 0x1A, the
/// file is binary.
///
/////////////////////////////////////////////////////////////////////////////
bool cTextFile::IsBinaryFile(const std::vector<unsigned char>& buffer, size_t length)
{
    if (length < 4)
    {
        return false;
    }

    // Check common binary file signatures
    // ELF executable: 7F 45 4C 46
    if (buffer[0] == 0x7F && buffer[1] == 0x45 && buffer[2] == 0x4C && buffer[3] == 0x46)
    {
        return true;
    }

    // PE/MZ executable: 4D 5A, with a zero byte in the 64-byte header
    auto headerEnd = buffer.begin() + static_cast<std::ptrdiff_t>(std::min(length, static_cast<size_t>(64)));
    if (buffer[0] == 0x4D && buffer[1] == 0x5A && std::find(buffer.begin(), headerEnd, 0) != headerEnd)
    {
        return true;
    }

    // PNG image: 89 50 4E 47
    if (buffer[0] == 0x89 && buffer[1] == 0x50 && buffer[2] == 0x4E && buffer[3] == 0x47)
    {
        return true;
    }

    // JPEG image: FF D8 FF
    if (length >= 3 && buffer[0] == 0xFF && buffer[1] == 0xD8 && buffer[2] == 0xFF)
    {
        return true;
    }

    // PDF: %PDF (25 50 44 46)
    if (buffer[0] == 0x25 && buffer[1] == 0x50 && buffer[2] == 0x44 && buffer[3] == 0x46)
    {
        return true;
    }

    // ZIP/DOCX/JAR: 50 4B 03 04
    if (buffer[0] == 0x50 && buffer[1] == 0x4B && buffer[2] == 0x03 && buffer[3] == 0x04)
    {
        return true;
    }

    // GIF image: GIF8 (47 49 46 38)
    if (buffer[0] == 0x47 && buffer[1] == 0x49 && buffer[2] == 0x46 && buffer[3] == 0x38)
    {
        return true;
    }

    // GZIP: 1F 8B
    if (buffer[0] == 0x1F && buffer[1] == 0x8B)
    {
        return true;
    }

    // Count non-text control characters (0x01-0x07, 0x0E-0x1F) before the
    // first 0x1A. Excludes tab (0x09), LF (0x0A), CR (0x0D) which are valid in text
    size_t textLength = TextEnd(buffer, 0, length);
    int controlCount = 0;
    for (size_t i = 0; i < textLength; i++)
    {
        unsigned char byte = buffer[i];
        if ((byte >= 0x01 && byte <= 0x07) || (byte >= 0x0E && byte <= 0x1F))
        {
            controlCount++;
        }
    }

    // If more than 5% of bytes are control characters, likely binary
    if (controlCount > static_cast<int>(textLength / 20))
    {
        return true;
    }

    return false;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] file data with non-UTF-8 high bytes
/// @param  length [in] number of bytes to analyze
///
/// @return LATIN1, DOS_CP850, or DOS_CP437
///
/// @brief
/// Guess the legacy code page when UTF-8 validation fails, by votes for
/// Windows-1252, CP437 and CP850; most votes wins.
/// - A run of three or more bytes 0xB0-0xDF is a box line: one vote for
///   CP437 and one for CP850.
/// - A Windows-1252 quote or dash is one vote for Windows-1252: 0x91, 0x92
///   or 0x93 with a letter on one side and an edge on the other; 0x94 after
///   a letter with an edge after it; 0x92 between two lower case letters;
///   0x96 or 0x97 with a space or digit on both sides. An edge is a space,
///   tab, CR, LF, the start or end of the sample, or ASCII punctuation
///   (!"#$%&'()*+,-./:;<=>?@[\]^_`{|}~).
/// - Any other high byte with an ASCII letter before or after it is one
///   vote for each page that decodes it as a cased letter (Unicode Lu or Ll).
/// Without votes the box-drawing rule decides: bytes 0x81, 0x8D, 0x8F, 0x90
/// (undefined in CP1252) or box-drawing bytes (0xB0-0xCF) over a quarter of
/// the high bytes mean DOS; within DOS, more 0xE0-0xEF bytes (Greek/math in
/// CP437) than 0xD0-0xDF bytes means CP437, else CP850; otherwise LATIN1
/// (treated as CP1252). A tie that includes Windows-1252 goes to
/// Windows-1252; a tie of CP437 and CP850 goes to the box-drawing rule, or
/// CP437 if that rule picks neither.
///
/////////////////////////////////////////////////////////////////////////////
eTextEncoding cTextFile::GuessCodePage(const std::vector<unsigned char>& buffer, size_t length)
{
    // Count high bytes and look for code page indicators
    int highByteCount = 0;
    int cp1252Undefined = 0;    // bytes undefined in CP1252 (0x81, 0x8D, 0x8F, 0x90)
    int boxDrawing = 0;         // DOS box-drawing characters (0xB0-0xDF in CP437/CP850)
    int greekMath = 0;          // Greek/math bytes (0xE0-0xEF, CP437-specific)
    int latinAccented = 0;      // Latin accented in 0xD0-0xDF range (CP850 replaced CP437 box-drawing here)

    for (size_t i = 0; i < length; i++)
    {
        unsigned char byte = buffer[i];
        if (byte >= 0x80)
        {
            highByteCount++;

            // These bytes are undefined in CP1252 but valid in DOS code pages
            if (byte == 0x81 || byte == 0x8D || byte == 0x8F || byte == 0x90)
            {
                cp1252Undefined++;
            }

            // Box-drawing characters (shared by CP437 and CP850)
            if (byte >= 0xB0 && byte <= 0xCF)
            {
                boxDrawing++;
            }

            // 0xD0-0xDF: box-drawing in CP437, Latin accented in CP850
            if (byte >= 0xD0 && byte <= 0xDF)
            {
                latinAccented++;
            }

            // 0xE0-0xEF: Greek/math in CP437, Latin accented in CP850
            // Common CP437 Greek: alpha(E0), beta/ss(E1), Gamma(E2), pi(E3),
            // Sigma(E4/E5), mu(E6), tau(E7), Phi(E8)
            if (byte >= 0xE0 && byte <= 0xEF)
            {
                greekMath++;
            }
        }
    }

    if (highByteCount == 0)
    {
        // Pure ASCII, treat as UTF-8
        return eTextEncoding::UTF8;
    }

    // Box-drawing rule
    eTextEncoding boxRule = eTextEncoding::LATIN1;
    if (cp1252Undefined > 0 || boxDrawing > highByteCount / 4)
    {
        // Distinguish CP437 from CP850:
        // CP437 has Greek/math in 0xE0-0xEF and box-drawing in 0xD0-0xDF
        // CP850 has Latin accented chars in both ranges
        // If Greek/math bytes dominate over Latin accented bytes, choose CP437
        if (greekMath > latinAccented && greekMath > 0)
        {
            boxRule = eTextEncoding::DOS_CP437;
        }
        else
        {
            boxRule = eTextEncoding::DOS_CP850;
        }
    }

    // Votes: box lines, Windows-1252 quotes and dashes, cased letters
    cCodePageWin1252 cp1252;
    cCodePage437 cp437;
    cCodePage850 cp850;
    int votes1252 = 0;
    int votes437 = 0;
    int votes850 = 0;
    auto asciiLetter = [](int ch)
    {
        return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
    };
    auto lowerLetter = [](int ch)
    {
        return ch >= 'a' && ch <= 'z';
    };
    auto space = [](int ch)
    {
        return ch == ' ' || ch == '\t';
    };
    auto edge = [&space](int ch)
    {
        return ch < 0 || space(ch) || ch == '\r' || ch == '\n' ||
               (ch >= '!' && ch <= '/') || (ch >= ':' && ch <= '@') ||
               (ch >= '[' && ch <= '`') || (ch >= '{' && ch <= '~');
    };
    auto spaceOrDigit = [&space](int ch)
    {
        return space(ch) || (ch >= '0' && ch <= '9');
    };
    auto casedLetter = [](unsigned long codepoint)
    {
        if (codepoint == UINT32_MAX)
        {
            return false;
        }
        unicode::GeneralCategory category = unicode::general_category(static_cast<char32_t>(codepoint));
        return category == unicode::GeneralCategory::Lu || category == unicode::GeneralCategory::Ll;
    };
    auto boxByte = [](unsigned char ch)
    {
        return ch >= 0xB0 && ch <= 0xDF;
    };

    for (size_t i = 0; i < length; i++)
    {
        unsigned char byte = buffer[i];
        if (byte < 0x80)
        {
            continue;
        }

        // a box line: three or more bytes 0xB0-0xDF in a row
        if (boxByte(byte))
        {
            size_t runEnd = i;
            while (runEnd < length && boxByte(buffer[runEnd]))
            {
                runEnd++;
            }
            if (runEnd - i >= 3)
            {
                votes437++;
                votes850++;
                i = runEnd - 1;
                continue;
            }
        }

        // neighbours, -1 outside the sample
        int before = (i > 0) ? buffer[i - 1] : -1;
        int after = (i + 1 < length) ? buffer[i + 1] : -1;

        // Windows-1252 quotes and dashes
        bool quote = false;
        if (byte == 0x91 || byte == 0x92 || byte == 0x93)
        {
            quote = (asciiLetter(before) && edge(after)) || (edge(before) && asciiLetter(after));
        }
        if (byte == 0x94)
        {
            quote = asciiLetter(before) && edge(after);
        }
        if (byte == 0x92 && lowerLetter(before) && lowerLetter(after))
        {
            quote = true;
        }
        if (byte == 0x96 || byte == 0x97)
        {
            quote = spaceOrDigit(before) && spaceOrDigit(after);
        }
        if (quote)
        {
            votes1252++;
            continue;
        }

        // cased letters next to an ASCII letter
        if (asciiLetter(before) || asciiLetter(after))
        {
            votes1252 += casedLetter(cp1252.toUTF8(byte)) ? 1 : 0;
            votes437 += casedLetter(cp437.toUTF8(byte)) ? 1 : 0;
            votes850 += casedLetter(cp850.toUTF8(byte)) ? 1 : 0;
        }
    }

    int most = std::max({ votes1252, votes437, votes850 });
    if (most == 0)
    {
        return boxRule;
    }
    if (votes1252 == most)
    {
        return eTextEncoding::LATIN1;
    }
    if (votes437 == most && votes850 == most)
    {
        return (boxRule == eTextEncoding::DOS_CP850) ? eTextEncoding::DOS_CP850 : eTextEncoding::DOS_CP437;
    }
    return (votes437 == most) ? eTextEncoding::DOS_CP437 : eTextEncoding::DOS_CP850;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] file data to analyze
/// @param  length [in] number of bytes to analyze
///
/// @return detected encoding
///
/// @brief
/// Heuristically detect encoding by analyzing byte patterns.
/// Checks for binary file signatures, UTF-16 null byte patterns,
/// valid UTF-8 sequences, and legacy code page indicators.
/// Falls back to GuessCodePage() when UTF-8 validation fails. UTF-8
/// validation and GuessCodePage() use the bytes before the first 0x1A.
///
/////////////////////////////////////////////////////////////////////////////
eTextEncoding cTextFile::DetectEncodingHeuristic(const std::vector<unsigned char>& buffer, size_t length)
{
    if (length < 2)
    {
        return eTextEncoding::UTF8;
    }

    // Check for binary files first
    if (IsBinaryFile(buffer, length))
    {
        return eTextEncoding::BINARY;
    }

    // Count null bytes (indicator of UTF-16)
    int nullCount = 0;
    int evenNulls = 0;  // Nulls at even positions
    int oddNulls = 0;   // Nulls at odd positions

    for (size_t i = 0; i < length; i++)
    {
        if (buffer[i] == 0x00)
        {
            nullCount++;
            if (i % 2 == 0)
            {
                evenNulls++;
            }
            else
            {
                oddNulls++;
            }
        }
    }

    // If we have many null bytes, likely UTF-16
    if (nullCount > static_cast<int>(length / 10))
    {
        // Check which byte position has more nulls
        if (oddNulls > evenNulls * 2)
        {
            return eTextEncoding::UTF16LE;  // Nulls at odd positions
        }
        if (evenNulls > oddNulls * 2)
        {
            return eTextEncoding::UTF16BE;  // Nulls at even positions
        }
    }

    size_t textLength = TextEnd(buffer, 0, length);

    // Try to validate as UTF-8
    if (IsValidUTF8(buffer.data(), textLength))
    {
        return eTextEncoding::UTF8;
    }

    // UTF-8 failed, guess legacy code page
    return GuessCodePage(buffer, textLength);
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] UTF-16 encoded data
/// @param  length [in] number of bytes in buffer
/// @param  littleEndian [in] true for UTF-16LE, false for UTF-16BE
///
/// @return UTF-8 encoded string
///
/// @brief
/// Convert UTF-16 byte buffer to UTF-8 string using cpp-unicodelib.
/// Handles byte order (LE/BE) and converts to char16_t for conversion.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::ConvertUTF16ToUTF8(const std::vector<unsigned char>& buffer, size_t length, bool littleEndian)
{
    // Convert bytes to char16_t array
    std::vector<char16_t> utf16chars;
    utf16chars.reserve(length / 2);

    for (size_t i = 0; i + 1 < length; i += 2)
    {
        char16_t ch;
        if (littleEndian)
        {
            ch = static_cast<char16_t>(buffer[i] | (buffer[i + 1] << 8));
        }
        else
        {
            ch = static_cast<char16_t>((buffer[i] << 8) | buffer[i + 1]);
        }
        utf16chars.push_back(ch);
    }

    // Convert to UTF-8 using cpp-unicodelib
    return unicode::to_utf8(utf16chars.data(), utf16chars.size());
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] UTF-32 encoded data
/// @param  length [in] number of bytes in buffer
/// @param  littleEndian [in] true for UTF-32LE, false for UTF-32BE
///
/// @return UTF-8 encoded string
///
/// @brief
/// Convert UTF-32 byte buffer to UTF-8 string. Each codepoint is stored
/// as 4 bytes in the specified byte order. Codepoints are read and
/// encoded as UTF-8.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::ConvertUTF32ToUTF8(const std::vector<unsigned char>& buffer, size_t length, bool littleEndian)
{
    std::string result;
    result.reserve(length);

    for (size_t i = 0; i + 3 < length; i += 4)
    {
        uint32_t codepoint;
        if (littleEndian)
        {
            codepoint = static_cast<uint32_t>(buffer[i])
                      | (static_cast<uint32_t>(buffer[i + 1]) << 8)
                      | (static_cast<uint32_t>(buffer[i + 2]) << 16)
                      | (static_cast<uint32_t>(buffer[i + 3]) << 24);
        }
        else
        {
            codepoint = (static_cast<uint32_t>(buffer[i]) << 24)
                      | (static_cast<uint32_t>(buffer[i + 1]) << 16)
                      | (static_cast<uint32_t>(buffer[i + 2]) << 8)
                      | static_cast<uint32_t>(buffer[i + 3]);
        }

        AppendCodepointAsUTF8(result, codepoint);
    }

    return result;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] file data containing Latin-1/CP1252 bytes
/// @param  offset [in] byte offset to start converting from
/// @param  length [in] number of bytes to convert
///
/// @return UTF-8 encoded string
///
/// @brief
/// Convert Latin-1/Windows-1252 encoded bytes to UTF-8. ASCII bytes
/// (0x00-0x7F) pass through unchanged. High bytes (0x80-0xFF) are
/// mapped to Unicode codepoints via the cCodePageWin1252 converter
/// and then encoded as UTF-8. Unmapped bytes become U+FFFD.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::ConvertLatin1ToUTF8(const std::vector<unsigned char>& buffer, size_t offset, size_t length)
{
    cCodePageWin1252 cp1252;
    std::string result;
    result.reserve(length * 2);

    for (size_t i = offset; i < offset + length; i++)
    {
        unsigned char byte = buffer[i];
        unsigned long codepoint = cp1252.toUTF8(byte);
        if (codepoint != UINT32_MAX)
        {
            AppendCodepointAsUTF8(result, static_cast<uint32_t>(codepoint));
        }
        else
        {
            // Unmapped byte - insert Unicode replacement character U+FFFD
            result += "\xEF\xBF\xBD";
        }
    }

    return result;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] file data containing CP437 bytes
/// @param  offset [in] byte offset to start converting from
/// @param  length [in] number of bytes to convert
///
/// @return UTF-8 encoded string
///
/// @brief
/// Convert DOS Code Page 437 encoded bytes to UTF-8. ASCII bytes
/// (0x00-0x7F) pass through unchanged. High bytes (0x80-0xFF) are
/// mapped to Unicode codepoints via the cCodePage437 converter
/// and then encoded as UTF-8. Unmapped bytes become U+FFFD.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::ConvertCP437ToUTF8(const std::vector<unsigned char>& buffer, size_t offset, size_t length)
{
    cCodePage437 cp437;
    std::string result;
    result.reserve(length * 2);

    for (size_t i = offset; i < offset + length; i++)
    {
        unsigned char byte = buffer[i];
        unsigned long codepoint = cp437.toUTF8(byte);
        if (codepoint != UINT32_MAX)
        {
            AppendCodepointAsUTF8(result, static_cast<uint32_t>(codepoint));
        }
        else
        {
            // Unmapped byte - insert Unicode replacement character U+FFFD
            result += "\xEF\xBF\xBD";
        }
    }

    return result;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  buffer [in] file data containing CP850 bytes
/// @param  offset [in] byte offset to start converting from
/// @param  length [in] number of bytes to convert
///
/// @return UTF-8 encoded string
///
/// @brief
/// Convert DOS Code Page 850 encoded bytes to UTF-8. ASCII bytes
/// (0x00-0x7F) pass through unchanged. High bytes (0x80-0xFF) are
/// mapped to Unicode codepoints via the cCodePage850 converter
/// and then encoded as UTF-8. Unmapped bytes become U+FFFD.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::ConvertCP850ToUTF8(const std::vector<unsigned char>& buffer, size_t offset, size_t length)
{
    cCodePage850 cp850;
    std::string result;
    result.reserve(length * 2);

    for (size_t i = offset; i < offset + length; i++)
    {
        unsigned char byte = buffer[i];
        unsigned long codepoint = cp850.toUTF8(byte);
        if (codepoint != UINT32_MAX)
        {
            AppendCodepointAsUTF8(result, static_cast<uint32_t>(codepoint));
        }
        else
        {
            // Unmapped byte - insert Unicode replacement character U+FFFD
            result += "\xEF\xBF\xBD";
        }
    }

    return result;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  content [in] text as loaded
///
/// @return the first line ending in content: CRLF, LFCR, CR or LF; LF if
///         there is none
///
/// @brief
/// Uses the same pairing as NormalizeLineEndings().
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::DetectLineEnding(const std::string& content)
{
    for (size_t i = 0; i < content.size(); i++)
    {
        char ch = content[i];
        if (ch == '\r' || ch == '\n')
        {
            char other = (ch == '\r') ? '\n' : '\r';
            if (i + 1 < content.size() && content[i + 1] == other)
            {
                return std::string(1, ch) + other;
            }
            return std::string(1, ch);
        }
    }

    return "\n";
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  content [in] text with mixed line endings
///
/// @return text with all line endings converted to HARD_RETURN
///
/// @brief
/// Normalize all line ending types (CR, LF, CRLF) to HARD_RETURN.
/// Handles Windows (CRLF), Unix (LF), and old Mac (CR) formats.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::NormalizeLineEndings(const std::string& content)
{
    std::string result;
    result.reserve(content.size());

    for (size_t i = 0; i < content.size(); i++)
    {
        char ch = content[i];

        if (ch == '\r')
        {
            // Check for CRLF or LFCR
            if (i + 1 < content.size() && (content[i + 1] == '\n'))
            {
                // CRLF - consume both, output one HARD_RETURN
                result += HARD_RETURN;
                i++;  // Skip the \n
            }
            else
            {
                // Standalone CR - output HARD_RETURN
                result += HARD_RETURN;
            }
        }
        else if (ch == '\n')
        {
            // Check for LFCR (rare)
            if (i + 1 < content.size() && (content[i + 1] == '\r'))
            {
                // LFCR - consume both, output one HARD_RETURN
                result += HARD_RETURN;
                i++;  // Skip the \r
            }
            else
            {
                // Standalone LF - output HARD_RETURN
                result += HARD_RETURN;
            }
        }
        else
        {
            // Normal character
            result += ch;
        }
    }

    return result;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file to load
///
/// @return true if file loaded successfully
///
/// @brief
/// Load plain text file with automatic encoding detection and line ending
/// normalization. Detects and rejects binary files. Supports UTF-8,
/// UTF-16LE, UTF-16BE, UTF-32LE, UTF-32BE with or without BOM, and
/// legacy encodings (Latin-1/CP1252, DOS CP437, DOS CP850). Handles
/// CR, LF, and CRLF line endings. A file that is not UTF-16 or UTF-32 ends
/// at its first 0x1A: the bytes from the 0x1A to the end are not loaded and
/// GetTextTail() returns them.
///
/////////////////////////////////////////////////////////////////////////////
bool cTextFile::LoadFile(std::string filename)
{
    // Open file in binary mode
    std::ifstream file(filename, std::ios::binary | std::ios::ate);
    if (!file.is_open())
    {
        return false;
    }

    // Get file size
    std::streamsize fileSize = file.tellg();
    file.seekg(0, std::ios::beg);

    // Reject failed tellg() (-1) and oversized files before allocating
    if (!IsAcceptableFileSize(fileSize))
    {
        if (mEditor != nullptr)
        {
            mEditor->ShowError("File Too Large",
                "This file is too large to load as text.");
        }
        return false;
    }

    if (fileSize == 0)
    {
        return true;  // Empty file is valid
    }

    // Read entire file into buffer
    std::vector<unsigned char> buffer(static_cast<size_t>(fileSize));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), fileSize))
    {
        return false;
    }
    file.close();

    // Detect BOM
    size_t bomSize = 0;
    eTextEncoding encoding = DetectBOM(buffer, bomSize);

    // If no BOM, analyze first 8192 bytes for heuristic detection
    if (encoding == eTextEncoding::SYSTEM_LOCALE)
    {
        size_t analyzeSize = std::min(static_cast<size_t>(8192), buffer.size());

        // Sample end moved back to the start of a UTF-8 character it cuts
        int backOff = 0;
        while ((analyzeSize < buffer.size()) && (backOff < 3) && ((buffer[analyzeSize] & 0xC0) == 0x80))
        {
            analyzeSize--;
            backOff++;
        }
        encoding = DetectEncodingHeuristic(buffer, analyzeSize);
    }

    // Reject binary files
    if (encoding == eTextEncoding::BINARY)
    {
        if (mEditor != nullptr)
        {
            mEditor->ShowError("Binary File",
                "This file appears to be a binary file and cannot be loaded as text.");
        }
        return false;
    }

    // A single-byte or UTF-8 file ends at its first 0x1A; the bytes from
    // there to the end are kept as the tail
    size_t textEnd = buffer.size();
    if (encoding != eTextEncoding::UTF16LE && encoding != eTextEncoding::UTF16BE &&
        encoding != eTextEncoding::UTF32LE && encoding != eTextEncoding::UTF32BE)
    {
        textEnd = TextEnd(buffer, bomSize, buffer.size());
    }
    mTextTail.assign(reinterpret_cast<char*>(buffer.data() + textEnd), buffer.size() - textEnd);

    // Convert to UTF-8 based on detected encoding
    std::string utf8Content;

    if (encoding == eTextEncoding::UTF32LE || encoding == eTextEncoding::UTF32BE)
    {
        // Convert UTF-32 after the BOM to UTF-8
        bool littleEndian = (encoding == eTextEncoding::UTF32LE);
        buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(bomSize));
        utf8Content = ConvertUTF32ToUTF8(buffer, buffer.size(), littleEndian);
    }
    else if (encoding == eTextEncoding::UTF16LE || encoding == eTextEncoding::UTF16BE)
    {
        // Convert UTF-16 after the BOM to UTF-8
        bool littleEndian = (encoding == eTextEncoding::UTF16LE);
        buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(bomSize));
        utf8Content = ConvertUTF16ToUTF8(buffer, buffer.size(), littleEndian);
    }
    else if (encoding == eTextEncoding::UTF8)
    {
        // Already UTF-8, just skip BOM if present
        utf8Content = std::string(reinterpret_cast<char*>(buffer.data() + bomSize),
                                   textEnd - bomSize);

        // Validate UTF-8
        if (!IsValidUTF8(reinterpret_cast<unsigned char*>(utf8Content.data()), utf8Content.size()))
        {
            // Invalid UTF-8, try Latin-1 conversion
            encoding = eTextEncoding::LATIN1;
        }
    }

    if (encoding == eTextEncoding::LATIN1)
    {
        // Convert Latin-1/CP1252 high bytes to proper UTF-8
        utf8Content = ConvertLatin1ToUTF8(buffer, bomSize, textEnd - bomSize);
    }
    else if (encoding == eTextEncoding::DOS_CP437)
    {
        // Convert DOS Code Page 437 high bytes to proper UTF-8
        utf8Content = ConvertCP437ToUTF8(buffer, bomSize, textEnd - bomSize);
    }
    else if (encoding == eTextEncoding::DOS_CP850)
    {
        // Convert DOS Code Page 850 high bytes to proper UTF-8
        utf8Content = ConvertCP850ToUTF8(buffer, bomSize, textEnd - bomSize);
    }
    else if (encoding == eTextEncoding::SYSTEM_LOCALE)
    {
        // Treat as plain ASCII/system locale
        utf8Content = std::string(reinterpret_cast<char*>(buffer.data() + bomSize),
                                   textEnd - bomSize);
    }

    // Normalize line endings (CR, LF, CRLF -> HARD_RETURN)
    mLineEnding = DetectLineEnding(utf8Content);
    std::string normalized = NormalizeLineEndings(utf8Content);

    // Insert content into document
    // Process character by character to handle line breaks
    std::string currentLine;
    auto InsertLine = [this](const std::string& line)
    {
        if (mRawBytes)
        {
            mDocument->InsertRaw(line);
        }
        else
        {
            mDocument->Insert(line);
        }
    };

    for (size_t i = 0; i < normalized.size(); i++)
    {
        if (normalized[i] == HARD_RETURN)
        {
            // Insert accumulated line content
            if (!currentLine.empty())
            {
                InsertLine(currentLine);
                currentLine.clear();
            }

            // Insert hard return (creates new paragraph)
            mDocument->Insert(HARD_RETURN);
        }
        else if (normalized[i] == '\t')
        {
            if (!currentLine.empty())
            {
                InsertLine(currentLine);
                currentLine.clear();
            }

            // A tab is a tab marker with its table entry
            sWSTab tab;
            tab.type = TAB_TAB;
            tab.tabsize = 0;
            tab.abstabsize = 0;
            tab.size = 0;
            mDocument->InsertTab(tab);
        }
        else
        {
            // Accumulate character
            currentLine += normalized[i];
        }
    }

    // Insert final line if any
    if (!currentLine.empty())
    {
        InsertLine(currentLine);
    }

    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  filename [in] file to save
/// @param  length [in] document length in graphemes
///
/// @return true if file saved successfully, false otherwise
///
/// @brief
/// Save document as UTF-8 plain text with the document's line ending.
/// Text, tabs and raw bytes as cDocument::GetPlainText() writes them; a line
/// feed marker is a line ending, a non-breaking space marker U+00A0 and a
/// variable its &X& text. Other markers and the end-of-file marker are not
/// written. The document's text tail (cDocument::GetTextTail) is written
/// after the text. Writes through safefile::Write().
///
/////////////////////////////////////////////////////////////////////////////
bool cTextFile::SaveFile(std::string filename, POSITION_T length)
{
    const std::string lineEnding = mDocument->GetLineEnding();
    std::string text;
    POSITION_T start = 0;
    for (POSITION_T pos = 0; pos < length; pos++)
    {
        std::string ch = mDocument->GetCharNoAdvance(pos);
        if (ch.length() != 1 || static_cast<unsigned char>(ch[0]) != MARKER_CHAR)
        {
            continue;
        }

        std::string code;
        switch (mDocument->GetControlChar(pos))
        {
            case STYLE_LINEFEED:
                code = lineEnding;
                break;

            case STYLE_NOBREAK_SPACE:
                code = "\xC2\xA0";
                break;

            case STYLE_VARIABLE:
                code = std::string("&") + VariableCharFromType(mDocument->GetVariable(pos)) + "&";
                break;

            default:
                continue;
        }

        text += mDocument->GetPlainText(start, pos, lineEnding) + code;
        start = pos + 1;
    }
    text += mDocument->GetPlainText(start, length, lineEnding);

    return safefile::Write(filename, text + mDocument->GetTextTail());
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  losses [out] what SaveFile() leaves out of the document: style
///                      and index codes, font and colour changes, notes,
///                      and paragraph numbers, index entries, paragraph
///                      styles and the style library kept from a WordStar
///                      file
///
/////////////////////////////////////////////////////////////////////////////
void cTextFile::CheckSave(std::vector<std::string> &losses)
{
    sContentCount count ;
    CountContent(count) ;
    AddLoss(losses, "Bold, italics, underline and other character formatting", count.formatting) ;
    AddLoss(losses, "Font changes", count.fonts) ;
    AddLoss(losses, "Colour changes", count.colours) ;
    AddLoss(losses, "Footnotes and endnotes", count.notes) ;
    AddLoss(losses, "Comments and annotations", count.comments) ;
    AddLoss(losses, "Index marks", count.index) ;
    AddLoss(losses, "Paragraph numbers and index entries", count.sequences) ;
    AddLoss(losses, "Paragraph styles", count.styles) ;
    AddLoss(losses, "Style library", count.styleLibrary) ;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @param  rawBytes [in] - true: LoadFile() inserts IsRawTextByte() bytes
///                         as raw bytes (default); false: as control codes
///                         (cDocument::Insert)
///
/////////////////////////////////////////////////////////////////////////////
void cTextFile::SetRawBytes(bool rawBytes)
{
    mRawBytes = rawBytes;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the first line ending of the loaded file
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::GetLineEnding(void) const
{
    return mLineEnding;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return the bytes of the loaded file from its first 0x1A to the end;
///         empty if it has none
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::GetTextTail(void) const
{
    return mTextTail;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return true
///
/// @brief
/// Check if this file handler can load files.
///
/////////////////////////////////////////////////////////////////////////////
bool cTextFile::CanLoad(void)
{
    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return true
///
/// @brief
/// Check if this file handler can save files.
///
/////////////////////////////////////////////////////////////////////////////
bool cTextFile::CanSave(void)
{
    return true;
}

/////////////////////////////////////////////////////////////////////////////
///
/// @return file extension filter string
///
/// @brief
/// Get file extensions supported by this handler.
///
/////////////////////////////////////////////////////////////////////////////
std::string cTextFile::GetExtensions(void)
{
    return "All Files (*.*)";
}

/// @}
