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

#include "doctest.h"
#include "src/core/recovery/recoveryfile.h"
#include "src/core/utils/config.h"

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>

#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <objc/runtime.h>
#include <pwd.h>
#include <unistd.h>

#ifndef WORDTSAR_NO_QT
#include <QDir>
#include <QStandardPaths>
#endif

// Foundation, declared here because this file is not Objective-C++
extern "C" CFStringRef NSHomeDirectory(void);


namespace
{

bool StartsWith(const std::string& text, const std::string& prefix)
{
    return !prefix.empty() && text.compare(0, prefix.size(), prefix) == 0;
}

std::string PasswdHome()
{
    const passwd* pw = getpwuid(getuid());
    return (pw != nullptr && pw->pw_dir != nullptr) ? std::string(pw->pw_dir) : std::string();
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief The words learned in this process. The real ones are kept by a
/// system service in the user's home folder, whatever HOME says.
///
/////////////////////////////////////////////////////////////////////////////
std::set<std::string>& LearnedWords()
{
    static std::set<std::string> words;
    return words;
}

std::string Text(CFStringRef string)
{
    char text[256] = "";
    CFStringGetCString(string, text, sizeof(text), kCFStringEncodingUTF8);
    return text;
}

void LearnWord(id, SEL, CFStringRef word)
{
    LearnedWords().insert(Text(word));
}

void UnlearnWord(id, SEL, CFStringRef word)
{
    LearnedWords().erase(Text(word));
}

BOOL HasLearnedWord(id, SEL, CFStringRef word)
{
    return LearnedWords().count(Text(word)) != 0;
}

void Replace(const char* name, IMP implementation)
{
    Method method = class_getInstanceMethod(objc_getClass("NSSpellChecker"), sel_registerName(name));
    if (method == nullptr)
    {
        std::fprintf(stderr, "wordtsar test: NSSpellChecker has no %s\n", name);
        std::abort();
    }
    method_setImplementation(method, implementation);
}


/////////////////////////////////////////////////////////////////////////////
///
/// @brief Points HOME, XDG_CONFIG_HOME and CFFIXED_USER_HOME, the home folder
/// of Foundation, AppKit and QStandardPaths, at a fresh temporary folder for
/// the whole test process and removes that folder when the process exits.
/// The HOME in effect at startup is kept in WORDTSAR_TEST_REAL_HOME. Words
/// learned by NSSpellChecker stay in the process.
///
/////////////////////////////////////////////////////////////////////////////
class TestHomeIsolation
{
public:
    TestHomeIsolation()
    {
        const char* home = std::getenv("HOME");
        setenv("WORDTSAR_TEST_REAL_HOME", home != nullptr ? home : PasswdHome().c_str(), 1);

        std::string pattern =
            (std::filesystem::temp_directory_path() / "wordtsar-test-home-XXXXXX").string();
        if (mkdtemp(pattern.data()) == nullptr)
        {
            std::perror("wordtsar test: mkdtemp failed");
            std::abort();
        }
        mDir = pattern;

        const std::filesystem::path xdg = mDir / ".config";
        std::filesystem::create_directories(xdg);

        setenv("HOME", mDir.c_str(), 1);
        setenv("XDG_CONFIG_HOME", xdg.c_str(), 1);
        setenv("CFFIXED_USER_HOME", mDir.c_str(), 1);
        unsetenv("WORDTSAR_RECOVERY_DIR");

        Replace("learnWord:", reinterpret_cast<IMP>(LearnWord));
        Replace("unlearnWord:", reinterpret_cast<IMP>(UnlearnWord));
        Replace("hasLearnedWord:", reinterpret_cast<IMP>(HasLearnedWord));
    }

    ~TestHomeIsolation()
    {
        std::error_code ec;
        std::filesystem::remove_all(mDir, ec);
    }

    TestHomeIsolation(const TestHomeIsolation&) = delete;
    TestHomeIsolation& operator=(const TestHomeIsolation&) = delete;

private:
    std::filesystem::path mDir;
};

const TestHomeIsolation gTestHomeIsolation;

} // namespace


bool TestHasLearnedWord(const std::string& word)
{
    return LearnedWords().count(word) != 0;
}


TEST_CASE("Test process config directory is isolated from the real HOME")
{
    const char* realHomeEnv = std::getenv("WORDTSAR_TEST_REAL_HOME");
    CHECK(realHomeEnv != nullptr);

    const std::string realHome = realHomeEnv != nullptr ? std::string(realHomeEnv) : PasswdHome();
    const std::string tempRoot = std::filesystem::temp_directory_path().string();
    const std::string configDir = cConfig::GetConfigDir();
    const std::string configFile = cConfig::GetConfigFilePath();

    INFO("real HOME: " << realHome);
    INFO("temp root: " << tempRoot);
    INFO("config dir: " << configDir);
    INFO("config file: " << configFile);

    CHECK_FALSE(StartsWith(configDir, realHome));
    CHECK_FALSE(StartsWith(configFile, realHome));
    CHECK_FALSE(StartsWith(configFile, PasswdHome()));
    CHECK(StartsWith(configDir, tempRoot));
    CHECK(StartsWith(configFile, tempRoot));
}


TEST_CASE("Test process home and data and log paths are isolated from the real HOME")
{
    const std::string home = std::getenv("HOME");
    const std::string realHome = PasswdHome();
    REQUIRE_FALSE(StartsWith(home, realHome));

    CHECK(StartsWith(cConfig::GetLogDir(), home));
    CHECK(StartsWith(recoveryfile::Directory(), home));

    // the home folder of Foundation and AppKit, also used by QStandardPaths
    char path[PATH_MAX] = "";
    REQUIRE(CFStringGetFileSystemRepresentation(NSHomeDirectory(), path, sizeof(path)));
    INFO("macOS home: " << path);
    CHECK(std::filesystem::equivalent(path, home));

#ifndef WORDTSAR_NO_QT
    CHECK(QDir::homePath().toStdString() == home);
    for (QStandardPaths::StandardLocation location :
         { QStandardPaths::HomeLocation, QStandardPaths::ConfigLocation, QStandardPaths::AppDataLocation,
           QStandardPaths::GenericDataLocation, QStandardPaths::CacheLocation, QStandardPaths::DocumentsLocation,
           QStandardPaths::DesktopLocation })
    {
        const std::string resolved = QStandardPaths::writableLocation(location).toStdString();
        INFO("location " << static_cast<int>(location) << ": " << resolved);
        CHECK_FALSE(StartsWith(resolved, realHome));
    }
#endif

    // a word learned in a test stays out of the user's spelling dictionary
    Class checker = objc_getClass("NSSpellChecker");
    REQUIRE(checker != nullptr);
    for (const char* name : { "learnWord:", "unlearnWord:", "hasLearnedWord:" })
    {
        Dl_info info;
        REQUIRE(dladdr(reinterpret_cast<void*>(class_getMethodImplementation(checker, sel_registerName(name))), &info) != 0);
        INFO(name << " in " << info.dli_fname);
        CHECK(std::string(info.dli_fname).find("AppKit") == std::string::npos);
    }
}
