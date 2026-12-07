//////////////////////////////////////////////////////////////////////////////
//
// WordTsar - Wordstar clone for modern systems http://wordtsar.ca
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

#ifndef WORDTSAR_SAFEFILE_H
#define WORDTSAR_SAFEFILE_H

#include <functional>
#include <string>

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Writes a whole file so that the file is either replaced completely or
/// left as it was.
///
/////////////////////////////////////////////////////////////////////////////
namespace safefile
{

/////////////////////////////////////////////////////////////////////////////
///
/// @param  path  [in] file to write
/// @param  data  [in] the file's new content
/// @param  check [in] optional: called with the temporary file's path after
///                    it is written and closed; false fails the write
///
/// @return true if path now holds data, false otherwise
///
/// @brief
/// A symbolic link is followed: the file it points to is replaced and the
/// link stays. An existing file that is not writable fails. Writes data to
/// a new temporary file in the folder of the file, checking every write,
/// fsync and the close, runs check, gives the temporary file the mode, ACL,
/// extended attributes and Finder information of an existing file where
/// the volume keeps them, and renames it over the file. A new file gets
/// mode 0666 less the umask. On failure the temporary file is removed, the
/// file is not changed and errno tells why.
///
/////////////////////////////////////////////////////////////////////////////
bool Write(const std::string &path, const std::string &data,
           const std::function<bool(const std::string &tempPath)> &check = nullptr);

/////////////////////////////////////////////////////////////////////////////
///
/// @return true when the last Write() on this thread since
///         ClearFolderFailure() failed because it could not create its
///         temporary file in a folder that is not writable
///
/////////////////////////////////////////////////////////////////////////////
bool FolderFailed(void);

/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Makes FolderFailed() false until the next Write() on this thread.
///
/////////////////////////////////////////////////////////////////////////////
void ClearFolderFailure(void);

/////////////////////////////////////////////////////////////////////////////
///
/// @param  bytes [in] number of bytes Write() puts into its temporary file
///                    before a write fails with EIO; negative turns this
///                    off
///
/// @brief
/// Test hook. Applies to every following Write() until turned off.
///
/////////////////////////////////////////////////////////////////////////////
void SetFailAfterForTest(long long bytes);

/////////////////////////////////////////////////////////////////////////////
///
/// @param  fail [in] true leaves out the chmod of the temporary file, as a
///                   volume that refuses it does
///
/// @brief
/// Test hook. Applies to every following Write() until turned off.
///
/////////////////////////////////////////////////////////////////////////////
void SetChmodFailForTest(bool fail);

}

#endif // WORDTSAR_SAFEFILE_H
