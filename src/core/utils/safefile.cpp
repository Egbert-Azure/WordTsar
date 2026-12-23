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

#include "safefile.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

#include <copyfile.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace
{

std::atomic<long long> gFailAfter{-1};
std::atomic<bool> gChmodFail{false};
thread_local bool tFolderFailed = false;


/////////////////////////////////////////////////////////////////////////////
///
/// @param  path [in] path that may be a symbolic link
///
/// @return the path with every symbolic link in its last component
///         followed; path itself when it is not a link or a link cannot
///         be read
///
/////////////////////////////////////////////////////////////////////////////
std::filesystem::path FollowLinks(const std::filesystem::path &path)
{
    std::filesystem::path current = path;
    for (int loop = 0; loop < 40; loop++)
    {
        std::error_code ec;
        if (std::filesystem::is_symlink(std::filesystem::symlink_status(current, ec)) == false)
        {
            return current;
        }
        std::filesystem::path target = std::filesystem::read_symlink(current, ec);
        if (ec)
        {
            return current;
        }
        current = target.is_absolute() ? target : (current.parent_path() / target);
    }
    return current;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  target [in] file the temporary file replaces
/// @param  temp   [out] path of the created temporary file
///
/// @return descriptor open for writing, -1 on failure
///
/// @brief
/// Creates .NAME.XXXXXX in the folder of target, with mode 0666 less the
/// umask.
///
/////////////////////////////////////////////////////////////////////////////
int CreateTemp(const std::filesystem::path &target, std::string &temp)
{
    static const char letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    std::filesystem::path folder = target.parent_path();
    if (folder.empty())
    {
        folder = ".";
    }
    for (int attempt = 0; attempt < 100; attempt++)
    {
        std::string suffix;
        for (int loop = 0; loop < 6; loop++)
        {
            suffix += letters[arc4random_uniform(sizeof(letters) - 1)];
        }
        temp = (folder / ("." + target.filename().string() + "." + suffix)).string();
        int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if ((fd >= 0) || (errno != EEXIST))
        {
            return fd;
        }
    }
    errno = EEXIST;
    return -1;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  fd   [in] descriptor to write to
/// @param  data [in] bytes to write
///
/// @return true if every byte was written
///
/////////////////////////////////////////////////////////////////////////////
bool WriteAll(int fd, const std::string &data)
{
    long long failAfter = gFailAfter.load();
    size_t written = 0;
    while (written < data.size())
    {
        size_t count = data.size() - written;
        if (failAfter >= 0)
        {
            if (static_cast<long long>(written) >= failAfter)
            {
                errno = EIO;
                return false;
            }
            count = std::min(count, static_cast<size_t>(failAfter - static_cast<long long>(written)));
        }
        ssize_t result = write(fd, data.data() + written, count);
        if (result < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return false;
        }
        if (result == 0)
        {
            errno = EIO;
            return false;
        }
        written += static_cast<size_t>(result);
    }
    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  target [in] file in the folder
///
/// @return nothing
///
/// @brief
/// Writes the folder of target to disk, so a rename in it survives a power
/// loss. A folder that cannot be synced does not fail the write.
///
/////////////////////////////////////////////////////////////////////////////
void SyncFolder(const std::filesystem::path &target)
{
    std::filesystem::path folder = target.parent_path();
    if (folder.empty())
    {
        folder = ".";
    }
    int fd = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0)
    {
        fsync(fd);
        close(fd);
    }
}

} // namespace


namespace safefile
{

/////////////////////////////////////////////////////////////////////////////
bool Write(const std::string &path, const std::string &data,
           const std::function<bool(const std::string &tempPath)> &check)
{
    tFolderFailed = false;
    std::filesystem::path target = FollowLinks(std::filesystem::path(path));

    struct stat info;
    bool exists = (stat(target.c_str(), &info) == 0);
    if (exists && (access(target.c_str(), W_OK) != 0))
    {
        return false;
    }

    std::string temp;
    int fd = CreateTemp(target, temp);
    if (fd < 0)
    {
        tFolderFailed = (errno == EACCES) || (errno == EPERM) || (errno == EROFS);
        return false;
    }

    int error = 0;
    if ((WriteAll(fd, data) == false) || (fsync(fd) != 0))
    {
        error = errno;
    }
    if ((close(fd) != 0) && (error == 0))
    {
        error = errno;
    }

    if ((error == 0) && check && (check(temp) == false))
    {
        error = EIO;
    }

    if ((error == 0) && exists)
    {
        // Mode, ACL, extended attributes and Finder information; a volume
        // that keeps none of them does not fail the write
        if (gChmodFail.load() == false)
        {
            chmod(temp.c_str(), info.st_mode & 07777);
        }
        copyfile(target.c_str(), temp.c_str(), nullptr, COPYFILE_METADATA);
    }

    if ((error == 0) && (rename(temp.c_str(), target.c_str()) != 0))
    {
        error = errno;
    }

    if (error != 0)
    {
        unlink(temp.c_str());
        errno = error;
        return false;
    }
    SyncFolder(target);
    return true;
}


/////////////////////////////////////////////////////////////////////////////
bool FolderFailed(void)
{
    return tFolderFailed;
}


/////////////////////////////////////////////////////////////////////////////
void ClearFolderFailure(void)
{
    tFolderFailed = false;
}


/////////////////////////////////////////////////////////////////////////////
void SetFailAfterForTest(long long bytes)
{
    gFailAfter.store(bytes);
}


/////////////////////////////////////////////////////////////////////////////
void SetChmodFailForTest(bool fail)
{
    gChmodFail.store(fail);
}

}
