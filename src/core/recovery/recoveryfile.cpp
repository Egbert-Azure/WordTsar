//////////////////////////////////////////////////////////////////////////////
//
// WordTsar - Wordstar clone for modern systems http://wordtsar.ca
// Copyright (C) 2026 Gerald Brandt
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

#include "recoveryfile.h"

#include "src/core/utils/config.h"
#include "src/core/utils/safefile.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

#include <sys/stat.h>

namespace
{

const char* const TRAILER = "\x1AWordTsar-Recovery 1\n";
const char* const TRAILER_END = "end\n";
const char* const PREFIX = "recovery-";
const char* const EXTENSION = ".wtrecovery";
const char* const LOCK_EXTENSION = ".wtlock";


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] a field value
///
/// @return text with %, CR, LF and 0x1A written as %XX
///
/////////////////////////////////////////////////////////////////////////////
std::string Escape(const std::string& text)
{
    std::string out;
    for (char c : text)
    {
        if ((c == '%') || (c == '\n') || (c == '\r') || (c == '\x1A'))
        {
            char hex[4];
            snprintf(hex, sizeof(hex), "%%%02X", static_cast<unsigned char>(c));
            out += hex;
        }
        else
        {
            out += c;
        }
    }
    return out;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  text [in] an escaped field value
///
/// @return the value with every %XX turned back into its byte
///
/////////////////////////////////////////////////////////////////////////////
std::string Unescape(const std::string& text)
{
    std::string out;
    for (size_t loop = 0; loop < text.size(); loop++)
    {
        if ((text[loop] == '%') && (loop + 2 < text.size()) &&
            (std::isxdigit(static_cast<unsigned char>(text[loop + 1])) != 0) &&
            (std::isxdigit(static_cast<unsigned char>(text[loop + 2])) != 0))
        {
            out += static_cast<char>(std::stoi(text.substr(loop + 1, 2), nullptr, 16));
            loop += 2;
            continue;
        }
        out += text[loop];
    }
    return out;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] a file
/// @param  data [out] its bytes
///
/// @return true if the file was read
///
/////////////////////////////////////////////////////////////////////////////
bool ReadAll(const std::string& path, std::string& data)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        return false;
    }
    data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

} // namespace


namespace recoveryfile
{

/////////////////////////////////////////////////////////////////////////////
///
/// @return the folder of the recovery files: WORDTSAR_RECOVERY_DIR when it
///         is set and not empty, otherwise cConfig::GetConfigDir()
///
/////////////////////////////////////////////////////////////////////////////
std::string Directory(void)
{
    const char* redirect = std::getenv("WORDTSAR_RECOVERY_DIR");
    if ((redirect != nullptr) && (redirect[0] != '\0'))
    {
        return redirect;
    }
    return cConfig::GetConfigDir();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  id [in] the document's identifier
///
/// @return the document's recovery file in Directory()
///
/////////////////////////////////////////////////////////////////////////////
std::string PathFor(const std::string& id)
{
    return (std::filesystem::path(Directory()) / (std::string(PREFIX) + id + EXTENSION)).string();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] a recovery file
///
/// @return its lock file: the same name with .wtlock
///
/////////////////////////////////////////////////////////////////////////////
std::string LockPathFor(const std::string& path)
{
    std::filesystem::path lock(path);
    lock.replace_extension(LOCK_EXTENSION);
    return lock.string();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path     [in] the recovery file
/// @param  wordstar [in] the document as a WordStar file
/// @param  fields   [in] the trailer's fields
///
/// @return true if path now holds the document and the trailer
///
/// @brief
/// Creates the folder when it is missing and writes through
/// safefile::Write(). A new file gets mode 0600.
///
/////////////////////////////////////////////////////////////////////////////
bool Write(const std::string& path, const std::string& wordstar, const tFields& fields)
{
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);

    std::string data = wordstar;
    data += TRAILER;
    for (const auto& [key, value] : fields)
    {
        data += key + "=" + Escape(value) + "\n";
    }
    data += TRAILER_END;

    return safefile::Write(path, data, [](const std::string& tempPath)
    {
        return chmod(tempPath.c_str(), S_IRUSR | S_IWUSR) == 0;
    });
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path   [in]  a recovery file
/// @param  fields [out] the trailer's fields
///
/// @return true if the file has a complete trailer
///
/////////////////////////////////////////////////////////////////////////////
bool ReadFields(const std::string& path, tFields& fields)
{
    fields.clear();
    std::string data;
    if (ReadAll(path, data) == false)
    {
        return false;
    }

    size_t start = data.rfind(TRAILER);
    if (start == std::string::npos)
    {
        return false;
    }

    std::istringstream lines(data.substr(start + std::char_traits<char>::length(TRAILER)));
    std::string line;
    while (std::getline(lines, line))
    {
        if (line == "end")
        {
            return true;
        }
        size_t equals = line.find('=');
        if (equals != std::string::npos)
        {
            fields[line.substr(0, equals)] = Unescape(line.substr(equals + 1));
        }
    }
    fields.clear();
    return false;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  data [in] the end of a recovery file
///
/// @return data up to the last trailer in it, all of data without one
///
/////////////////////////////////////////////////////////////////////////////
std::string StripTrailer(const std::string& data)
{
    return data.substr(0, data.rfind(TRAILER));
}


/////////////////////////////////////////////////////////////////////////////
///
/// @return the recovery files in Directory() whose lock this call could
///         take, newest first; each entry holds its lock
///
/// @brief
/// A file whose lock another open holds belongs to a running instance and
/// is left out.
///
/////////////////////////////////////////////////////////////////////////////
std::vector<sEntry> List(void)
{
    std::vector<sEntry> entries;
    std::error_code ec;
    std::filesystem::directory_iterator files(Directory(), ec);
    if (ec)
    {
        return entries;
    }

    for (const std::filesystem::directory_entry& file : files)
    {
        std::string name = file.path().filename().string();
        if ((name.rfind(PREFIX, 0) != 0) || (file.path().extension() != EXTENSION) ||
            (file.is_regular_file(ec) == false))
        {
            continue;
        }

        sEntry entry;
        entry.path = file.path().string();
        if (entry.lock.Acquire(LockPathFor(entry.path)) == false)
        {
            continue;
        }
        if (std::filesystem::exists(entry.path, ec) == false)
        {
            entry.lock.DeleteWith({});
            continue;
        }

        tFields fields;
        ReadFields(entry.path, fields);
        entry.original = fields["original"];

        struct stat info;
        if (stat(entry.path.c_str(), &info) == 0)
        {
            entry.saved = info.st_mtime;
        }
        entries.push_back(std::move(entry));
    }

    std::sort(entries.begin(), entries.end(), [](const sEntry& a, const sEntry& b)
    {
        return a.saved > b.saved;
    });
    return entries;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  entry [in,out] an entry of List(); its lock is released
///
/// @return true if the file and its lock file are gone
///
/////////////////////////////////////////////////////////////////////////////
bool Discard(sEntry& entry)
{
    return entry.lock.DeleteWith({ entry.path });
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  entry [in] an entry of List()
///
/// @return "NAME in FOLDER, saved YYYY-MM-DD HH:MM", or "Untitled document,
///         saved ..." for a document without a file
///
/////////////////////////////////////////////////////////////////////////////
std::string Describe(const sEntry& entry)
{
    std::string text;
    if (entry.original.empty() == true)
    {
        text = "Untitled document";
    }
    else
    {
        std::filesystem::path original(entry.original);
        text = original.filename().string() + " in " + original.parent_path().string();
    }

    struct tm local;
    localtime_r(&entry.saved, &local);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M", &local);
    return text + ", saved " + stamp;
}

}
