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

#ifndef WORDTSAR_WSTUI_RUNPROGRAM_H
#define WORDTSAR_WSTUI_RUNPROGRAM_H

#ifndef _WIN32

#include <functional>
#include <string>
#include <vector>

#include <sys/types.h>

namespace wsprogram
{

int Run(const std::vector<std::string>& args);
bool Start(const std::vector<std::string>& args);
bool Start(const std::vector<std::string>& args, pid_t& pid, const std::function<void(pid_t)>& ended);
bool Write(const std::vector<std::string>& args, const std::string& input);
std::string Read(const std::vector<std::string>& args);
bool Exists(const std::string& name);

} // namespace wsprogram

#endif // _WIN32

#endif // WORDTSAR_WSTUI_RUNPROGRAM_H
