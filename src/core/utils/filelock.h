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

#ifndef WORDTSAR_FILELOCK_H
#define WORDTSAR_FILELOCK_H

#include <string>
#include <vector>

/////////////////////////////////////////////////////////////////////////////
///
/// @class cFileLock
///
/// @brief
/// An flock() on one lock file, opened with mode 0600 and created when
/// missing. Another open of the same file, in this process or another one,
/// cannot take it while it is held. The system releases it when the
/// process ends.
///
/////////////////////////////////////////////////////////////////////////////
class cFileLock
{
public:
    cFileLock(void);
    ~cFileLock(void);

    cFileLock(const cFileLock&) = delete;
    cFileLock& operator=(const cFileLock&) = delete;
    cFileLock(cFileLock&& other) noexcept;
    cFileLock& operator=(cFileLock&& other) noexcept;

    bool Acquire(const std::string& path);                    // Take the lock without waiting
    bool DeleteWith(const std::vector<std::string>& files);   // Delete files, then the lock file, and release
    void Release(void);                                       // Release; the lock file stays
    bool IsHeld(void) const;
    const std::string& GetPath(void) const;

private:
    int mFd;                        // the open, locked lock file; -1 when nothing is held
    std::string mPath;              // the lock file; empty when nothing is held
};

#endif // WORDTSAR_FILELOCK_H
