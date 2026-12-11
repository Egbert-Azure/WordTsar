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

#include "filelock.h"

#include <cerrno>
#include <utility>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace
{

constexpr int ACQUIRE_ATTEMPTS = 3;         // tries when the lock file is replaced while locking

} // namespace


cFileLock::cFileLock(void)
    : mFd(-1)
{
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief
/// Releases the lock when it is held; the lock file stays.
///
/////////////////////////////////////////////////////////////////////////////
cFileLock::~cFileLock(void)
{
    Release();
}


cFileLock::cFileLock(cFileLock&& other) noexcept
    : mFd(std::exchange(other.mFd, -1))
    , mPath(std::move(other.mPath))
{
}


cFileLock& cFileLock::operator=(cFileLock&& other) noexcept
{
    if (this != &other)
    {
        Release();
        mFd = std::exchange(other.mFd, -1);
        mPath = std::move(other.mPath);
    }
    return *this;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] the lock file (created with mode 0600 when missing)
///
/// @return true if the lock is now held; false if another open of the file
///         holds it or the file cannot be opened
///
/// @brief
/// A lock already held is released first. When the file at path is
/// replaced between the open and the lock, the lock is taken again, at
/// most three times.
///
/////////////////////////////////////////////////////////////////////////////
bool cFileLock::Acquire(const std::string& path)
{
    Release();

    for (int attempt = 0; attempt < ACQUIRE_ATTEMPTS; attempt++)
    {
        int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0)
        {
            return false;
        }
        if (flock(fd, LOCK_EX | LOCK_NB) != 0)
        {
            close(fd);
            return false;
        }

        struct stat opened;
        struct stat named;
        if ((fstat(fd, &opened) == 0) && (stat(path.c_str(), &named) == 0) &&
            (opened.st_dev == named.st_dev) && (opened.st_ino == named.st_ino))
        {
            mFd = fd;
            mPath = path;
            return true;
        }
        close(fd);
    }
    return false;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  files [in] the files the lock guards
///
/// @return true if every file is gone (one already gone counts as deleted)
///         and the lock file with it; false keeps the lock held
///
/// @brief
/// While holding the lock, deletes files, then the lock file, and releases
/// the lock.
///
/////////////////////////////////////////////////////////////////////////////
bool cFileLock::DeleteWith(const std::vector<std::string>& files)
{
    if (IsHeld() == false)
    {
        return false;
    }

    for (const std::string& file : files)
    {
        if ((unlink(file.c_str()) != 0) && (errno != ENOENT))
        {
            return false;
        }
    }

    unlink(mPath.c_str());
    Release();
    return true;
}


void cFileLock::Release(void)
{
    if (mFd >= 0)
    {
        close(mFd);
        mFd = -1;
    }
    mPath.clear();
}


bool cFileLock::IsHeld(void) const
{
    return mFd >= 0;
}


const std::string& cFileLock::GetPath(void) const
{
    return mPath;
}
