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

/**
 * @file runprogram.cpp
 * @brief Runs other programs for the terminal UI (Linux and macOS).
 * @author Gerald Brandt
 * @copyright GNU Affero General Public License v3.0
 *
 * Programs (lp, the PDF viewer, the dictionary) are started with
 * posix_spawnp() and an argument list, never through a shell, so file names
 * and other text in the arguments are passed as they are. Standard input,
 * output and error are /dev/null unless a function says otherwise. The whole
 * file is compiled only on Linux and macOS.
 *
 * @see cWSEditorCtrl::Print
 * @see cWSEditorCtrl::Thesaurus
 * @see cTUIPrintout::LaunchPDFViewer
 */

#include "src/tui/editor/posix/runprogram.h"

#ifndef _WIN32

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <thread>

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace wsprogram
{

namespace
{

/////////////////////////////////////////////////////////////////////////////
///
/// @param  fds [out] the read end (fds[0]) and the write end (fds[1])
///
/// @return bool - true if the pipe was made
///
/// @brief
/// Makes a pipe whose ends are closed in started programs.
///
/////////////////////////////////////////////////////////////////////////////
bool MakePipe(int fds[2])
{
    if (pipe(fds) != 0)
    {
        return false;
    }
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  args [in] the program name, then its arguments
/// @param  input [in] the descriptor for the program's standard input; -1
///               for /dev/null
/// @param  output [in] the descriptor for its standard output; -1 for
///               /dev/null
/// @param  pid [out] the started program's process id
///
/// @return bool - true if the program was started
///
/// @brief
/// Starts a program found on the PATH with the arguments as given, its
/// standard error going to /dev/null.
///
/////////////////////////////////////////////////////////////////////////////
bool Spawn(const std::vector<std::string>& args, int input, int output, pid_t& pid)
{
    if (args.empty())
    {
        return false;
    }

    std::vector<char*> argv;
    std::for_each(args.begin(), args.end(), [&argv](const std::string& arg)
    {
        argv.push_back(const_cast<char*>(arg.c_str()));
    });
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    if (input >= 0)
    {
        posix_spawn_file_actions_adddup2(&actions, input, STDIN_FILENO);
    }
    else
    {
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    }
    if (output >= 0)
    {
        posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    }
    else
    {
        posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    }
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

    int result = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    return result == 0;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  pid [in] the program's process id
///
/// @return int - the program's exit status; -1 if it did not exit normally
///
/// @brief
/// Waits for a started program to finish.
///
/////////////////////////////////////////////////////////////////////////////
int Wait(pid_t pid)
{
    int status = 0;
    while (waitpid(pid, &status, 0) < 0)
    {
        if (errno != EINTR)
        {
            return -1;
        }
    }
    if (WIFEXITED(status))
    {
        return WEXITSTATUS(status);
    }
    return -1;
}

} // namespace


/////////////////////////////////////////////////////////////////////////////
///
/// @param  args [in] the program name, then its arguments
///
/// @return int - the program's exit status; -1 if it could not be run
///
/// @brief
/// Runs a program and waits for it to finish.
///
/////////////////////////////////////////////////////////////////////////////
int Run(const std::vector<std::string>& args)
{
    pid_t pid = 0;
    if (Spawn(args, -1, -1, pid) == false)
    {
        return -1;
    }
    return Wait(pid);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  args [in] the program name, then its arguments
///
/// @return bool - true if the program was started
///
/// @brief
/// Starts a program without waiting for it; it is reaped when it ends.
///
/////////////////////////////////////////////////////////////////////////////
bool Start(const std::vector<std::string>& args)
{
    pid_t pid = 0;
    if (Spawn(args, -1, -1, pid) == false)
    {
        return false;
    }
    std::thread([pid](void) { Wait(pid); }).detach();
    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  args [in] the program name, then its arguments
/// @param  pid [out] the started program's process id
/// @param  ended [in] called on another thread when the program has ended,
///               before it is reaped, so pid is still its own
///
/// @return bool - true if the program was started
///
/// @brief
/// Starts a program without waiting for it and tells when it ends.
///
/////////////////////////////////////////////////////////////////////////////
bool Start(const std::vector<std::string>& args, pid_t& pid, const std::function<void(pid_t)>& ended)
{
    if (Spawn(args, -1, -1, pid) == false)
    {
        return false;
    }
    std::thread([child = pid, ended](void)
    {
        siginfo_t info;
        while ((waitid(P_PID, static_cast<id_t>(child), &info, WEXITED | WNOWAIT) != 0) && (errno == EINTR))
        {
        }
        ended(child);
        Wait(child);
    }).detach();
    return true;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  args [in] the program name, then its arguments
/// @param  input [in] the bytes to give the program on its standard input
///
/// @return bool - true if the program ran and exited with status 0
///
/// @brief
/// Runs a program with the bytes on its standard input and waits for it.
///
/////////////////////////////////////////////////////////////////////////////
bool Write(const std::vector<std::string>& args, const std::string& input)
{
    int fds[2] = {-1, -1};
    if (MakePipe(fds) == false)
    {
        return false;
    }

    pid_t pid = 0;
    bool started = Spawn(args, fds[0], -1, pid);
    close(fds[0]);
    if (started == false)
    {
        close(fds[1]);
        return false;
    }

    // SIGPIPE ignored while writing
    void (*previous)(int) = std::signal(SIGPIPE, SIG_IGN);
    size_t done = 0;
    while (done < input.size())
    {
        ssize_t count = write(fds[1], input.data() + done, input.size() - done);
        if (count < 0 && errno == EINTR)
        {
            continue;
        }
        if (count <= 0)
        {
            break;
        }
        done += static_cast<size_t>(count);
    }
    close(fds[1]);
    std::signal(SIGPIPE, previous);

    return Wait(pid) == 0 && done == input.size();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  args [in] the program name, then its arguments
///
/// @return std::string - everything the program wrote on its standard output
///         (NUL bytes included); empty if it could not be run
///
/// @brief
/// Runs a program, reads its output and waits for it.
///
/////////////////////////////////////////////////////////////////////////////
std::string Read(const std::vector<std::string>& args)
{
    std::string output;
    int fds[2] = {-1, -1};
    if (MakePipe(fds) == false)
    {
        return output;
    }

    pid_t pid = 0;
    bool started = Spawn(args, -1, fds[1], pid);
    close(fds[1]);
    if (started == false)
    {
        close(fds[0]);
        return output;
    }

    char buf[4096];
    while (true)
    {
        ssize_t count = read(fds[0], buf, sizeof(buf));
        if (count < 0 && errno == EINTR)
        {
            continue;
        }
        if (count <= 0)
        {
            break;
        }
        output.append(buf, static_cast<size_t>(count));
    }
    close(fds[0]);
    Wait(pid);
    return output;
}


/////////////////////////////////////////////////////////////////////////////
///
/// @param  name [in] a program name, without a path
///
/// @return bool - true if a program of that name is on the PATH
///
/// @brief
/// Looks for an executable file of that name in each PATH directory.
///
/////////////////////////////////////////////////////////////////////////////
bool Exists(const std::string& name)
{
    const char* path = std::getenv("PATH");
    if (name.empty() || name.find('/') != std::string::npos || path == nullptr)
    {
        return false;
    }

    std::string dirs = path;
    size_t start = 0;
    while (start <= dirs.size())
    {
        size_t end = dirs.find(':', start);
        if (end == std::string::npos)
        {
            end = dirs.size();
        }
        std::string dir = dirs.substr(start, end - start);
        if (dir.empty())
        {
            dir = ".";
        }
        std::string file = dir + "/" + name;
        std::error_code error;
        if (std::filesystem::is_regular_file(file, error) && access(file.c_str(), X_OK) == 0)
        {
            return true;
        }
        start = end + 1;
    }
    return false;
}

} // namespace wsprogram

#endif // _WIN32
