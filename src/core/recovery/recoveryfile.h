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

#ifndef WORDTSAR_RECOVERYFILE_H
#define WORDTSAR_RECOVERYFILE_H

#include "src/core/utils/filelock.h"

#include <ctime>
#include <map>
#include <string>
#include <utility>
#include <vector>

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Recovery files: one per open document, in Directory(), named
/// recovery-ID.wtrecovery with the lock file recovery-ID.wtlock beside it.
/// The file is the document as a WordStar file, with its style library, followed
/// by a trailer: the line "WordTsar-Recovery 1", one key=value line per
/// field and the line "end". The WordStar reader stops at the first 0x1A,
/// so the file loads as a WordStar file; StripTrailer() takes the trailer off
/// the style library. Files are owner-only (0600).
///
/////////////////////////////////////////////////////////////////////////////
namespace recoveryfile
{

using tFields = std::map<std::string, std::string>;

enum eAction
{
    ACTION_LATER,               // keep every file for the next start
    ACTION_RECOVER,             // open the chosen file
    ACTION_DISCARD              // delete the chosen file
};

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// A recovery file left by an instance that no longer runs. Holds the
/// file's lock while it exists, so no other instance offers or removes it.
///
/////////////////////////////////////////////////////////////////////////////
struct sEntry
{
    std::string path;           // the .wtrecovery file
    std::string original;       // the document's file; empty when it was untitled
    std::time_t saved = 0;      // the file's modification time
    cFileLock lock;             // the file's lock, held
};

std::string Directory(void);                                  // WORDTSAR_RECOVERY_DIR, else the configuration folder
std::string PathFor(const std::string& id);                   // Directory()/recovery-ID.wtrecovery
std::string LockPathFor(const std::string& path);             // The lock file of a recovery file

bool Write(const std::string& path, const std::string& wordstar, const tFields& fields);
bool ReadFields(const std::string& path, tFields& fields);    // The trailer; false when there is none
std::string StripTrailer(const std::string& data);            // data without the trailer at its end

std::vector<sEntry> List(void);                               // Files no running instance holds, newest first
bool Discard(sEntry& entry);                                  // Delete the file and its lock file
std::string Describe(const sEntry& entry);                    // One line naming the document and the time

}

#endif // WORDTSAR_RECOVERYFILE_H
