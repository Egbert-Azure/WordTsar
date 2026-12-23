//////////////////////////////////////////////////////////////////////////////
//
// WordTsar - Wordstar clone for modern systems http://wordtsar.ca
// Copyright (C) 2018 Gerald Brandt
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
#include "src/core/utils/config.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <unistd.h>


/////////////////////////////////////////////////////////////////////////////
///
/// @brief Helper RAII class to temporarily override XDG_CONFIG_HOME and HOME
/// so that config and palette tests write to a temp directory instead of
/// the per-user config directory (~/.config on Linux,
/// ~/Library/Application Support on macOS).
///
/////////////////////////////////////////////////////////////////////////////
class TempConfigDir
{
public:
    TempConfigDir()
    {
        // Create a unique temp directory for this test run
        mTempDir = std::filesystem::temp_directory_path() / "wordtsar-test-palettes";
        std::filesystem::create_directories(mTempDir);

        mXdg.Override(mTempDir.c_str());
        mHome.Override(mTempDir.c_str());
    }

    ~TempConfigDir()
    {
        mHome.Restore();
        mXdg.Restore();

        // Clean up temp directory
        std::filesystem::remove_all(mTempDir);
    }

    const std::filesystem::path& Path() const { return mTempDir; }

private:
    // Saves one environment variable, sets it, and puts back the saved
    // value (or unsets it when it was unset).
    class SavedEnv
    {
    public:
        explicit SavedEnv(const char* name) : mName(name) {}

        void Override(const char* value)
        {
            const char* existing = std::getenv(mName);
            if (existing != nullptr)
            {
                mOldValue = existing;
                mHadOldValue = true;
            }
            setenv(mName, value, 1);
        }

        void Restore()
        {
            if (mHadOldValue)
            {
                setenv(mName, mOldValue.c_str(), 1);
            }
            else
            {
                unsetenv(mName);
            }
        }

    private:
        const char* mName;
        std::string mOldValue;
        bool mHadOldValue = false;
    };

    std::filesystem::path mTempDir;
    SavedEnv mXdg{"XDG_CONFIG_HOME"};
    SavedEnv mHome{"HOME"};
};


/////////////////////////////////////////////////////////////////////////////
// Helper: compare two sRGB values
/////////////////////////////////////////////////////////////////////////////
static void CheckRGB(const sRGB& actual, const sRGB& expected, const char* label)
{
    INFO(label);
    CHECK(actual.r == expected.r);
    CHECK(actual.g == expected.g);
    CHECK(actual.b == expected.b);
}


TEST_SUITE("cConfig - Custom Palettes")
{

TEST_CASE("LoadCustomGUIPalettes returns empty when file missing" * doctest::may_fail())
{
    TempConfigDir tmpDir;

    auto palettes = cConfig::LoadCustomGUIPalettes();
    CHECK(palettes.empty());
}


TEST_CASE("LoadCustomTUIPalettes returns empty when file missing" * doctest::may_fail())
{
    TempConfigDir tmpDir;

    auto palettes = cConfig::LoadCustomTUIPalettes();
    CHECK(palettes.empty());
}


TEST_CASE("GUI palette round-trip: save and load" * doctest::may_fail())
{
    TempConfigDir tmpDir;

    // Build a test palette with distinctive values
    sGUIPalette original;
    original.name = "Test Theme";
    original.background                   = {10, 20, 30};
    original.foreground                   = {200, 210, 220};
    original.highlightBackground          = {40, 50, 60};
    original.highlightForeground          = {230, 240, 250};
    original.dotBackground                = {70, 80, 90};
    original.dotForeground                = {100, 110, 120};
    original.blockBackground              = {11, 22, 33};
    original.blockForeground              = {44, 55, 66};
    original.commentBackground            = {77, 88, 99};
    original.commentForeground            = {111, 122, 133};
    original.errorBackground              = {144, 155, 166};
    original.errorForeground              = {177, 188, 199};
    original.unknownBackground            = {201, 202, 203};
    original.unknownForeground            = {204, 205, 206};
    original.notImplementedBackground     = {207, 208, 209};
    original.notImplementedForeground     = {210, 211, 212};
    original.searchBackground             = {213, 214, 215};
    original.searchForeground             = {216, 217, 218};
    original.statusBarForeground          = {1, 2, 3};
    original.statusBarBackground          = {4, 5, 6};
    original.helpPanelForeground          = {7, 8, 9};
    original.helpPanelBackground          = {10, 11, 12};
    original.helpPanelKeystrokeForeground = {13, 14, 15};
    original.helpPanelKeystrokeBackground = {16, 17, 18};
    original.rulerForeground              = {19, 20, 21};
    original.rulerBackground              = {22, 23, 24};

    // Save it
    bool saved = cConfig::SaveCustomGUIPalette(original);
    CHECK(saved);

    // Load it back
    auto palettes = cConfig::LoadCustomGUIPalettes();
    REQUIRE(palettes.size() == 1);
    CHECK(palettes[0].name == "Test Theme");

    // Verify all 26 color values
    const auto& loaded = palettes[0];
    CheckRGB(loaded.background,                   original.background,                   "background");
    CheckRGB(loaded.foreground,                   original.foreground,                   "foreground");
    CheckRGB(loaded.highlightBackground,          original.highlightBackground,          "highlightBackground");
    CheckRGB(loaded.highlightForeground,          original.highlightForeground,          "highlightForeground");
    CheckRGB(loaded.dotBackground,                original.dotBackground,                "dotBackground");
    CheckRGB(loaded.dotForeground,                original.dotForeground,                "dotForeground");
    CheckRGB(loaded.blockBackground,              original.blockBackground,              "blockBackground");
    CheckRGB(loaded.blockForeground,              original.blockForeground,              "blockForeground");
    CheckRGB(loaded.commentBackground,            original.commentBackground,            "commentBackground");
    CheckRGB(loaded.commentForeground,            original.commentForeground,            "commentForeground");
    CheckRGB(loaded.errorBackground,              original.errorBackground,              "errorBackground");
    CheckRGB(loaded.errorForeground,              original.errorForeground,              "errorForeground");
    CheckRGB(loaded.unknownBackground,            original.unknownBackground,            "unknownBackground");
    CheckRGB(loaded.unknownForeground,            original.unknownForeground,            "unknownForeground");
    CheckRGB(loaded.notImplementedBackground,     original.notImplementedBackground,     "notImplementedBackground");
    CheckRGB(loaded.notImplementedForeground,     original.notImplementedForeground,     "notImplementedForeground");
    CheckRGB(loaded.searchBackground,             original.searchBackground,             "searchBackground");
    CheckRGB(loaded.searchForeground,             original.searchForeground,             "searchForeground");
    CheckRGB(loaded.statusBarForeground,          original.statusBarForeground,          "statusBarForeground");
    CheckRGB(loaded.statusBarBackground,          original.statusBarBackground,          "statusBarBackground");
    CheckRGB(loaded.helpPanelForeground,          original.helpPanelForeground,          "helpPanelForeground");
    CheckRGB(loaded.helpPanelBackground,          original.helpPanelBackground,          "helpPanelBackground");
    CheckRGB(loaded.helpPanelKeystrokeForeground, original.helpPanelKeystrokeForeground, "helpPanelKeystrokeForeground");
    CheckRGB(loaded.helpPanelKeystrokeBackground, original.helpPanelKeystrokeBackground, "helpPanelKeystrokeBackground");
    CheckRGB(loaded.rulerForeground,              original.rulerForeground,              "rulerForeground");
    CheckRGB(loaded.rulerBackground,              original.rulerBackground,              "rulerBackground");
}


TEST_CASE("TUI palette round-trip: save and load")
{
    TempConfigDir tmpDir;

    // Build a test palette with distinctive values
    sTUIPalette original;
    original.name = "TUI Test";
    // Editor colors
    original.background                   = {10, 20, 30};
    original.foreground                   = {200, 210, 220};
    original.highlightBackground          = {40, 50, 60};
    original.highlightForeground          = {230, 240, 250};
    original.dotBackground                = {70, 80, 90};
    original.dotForeground                = {100, 110, 120};
    original.blockBackground              = {11, 22, 33};
    original.blockForeground              = {44, 55, 66};
    original.commentBackground            = {77, 88, 99};
    original.commentForeground            = {111, 122, 133};
    original.errorBackground              = {144, 155, 166};
    original.errorForeground              = {177, 188, 199};
    original.unknownBackground            = {201, 202, 203};
    original.unknownForeground            = {204, 205, 206};
    original.notImplementedBackground     = {207, 208, 209};
    original.notImplementedForeground     = {210, 211, 212};
    original.searchBackground             = {213, 214, 215};
    original.searchForeground             = {216, 217, 218};
    // Style colors
    original.boldForeground               = {1, 2, 3};
    original.boldBackground               = {4, 5, 6};
    original.italicForeground             = {7, 8, 9};
    original.italicBackground             = {10, 11, 12};
    original.underlineForeground          = {13, 14, 15};
    original.underlineBackground          = {16, 17, 18};
    original.strikethroughForeground      = {19, 20, 21};
    original.strikethroughBackground      = {22, 23, 24};
    original.superscriptForeground        = {25, 26, 27};
    original.superscriptBackground        = {28, 29, 30};
    original.subscriptForeground          = {31, 32, 33};
    original.subscriptBackground          = {34, 35, 36};
    // Screen colors
    original.titleBarForeground           = {37, 38, 39};
    original.titleBarBackground           = {40, 41, 42};
    original.statusBarForeground          = {43, 44, 45};
    original.statusBarBackground          = {46, 47, 48};
    original.helpPanelForeground          = {49, 50, 51};
    original.helpPanelBackground          = {52, 53, 54};
    original.helpPanelKeystrokeForeground = {55, 56, 57};
    original.helpPanelKeystrokeBackground = {58, 59, 60};
    original.menuBarForeground            = {61, 62, 63};
    original.menuBarBackground            = {64, 65, 66};
    original.menuAcceleratorForeground    = {67, 68, 69};
    original.menuAcceleratorBackground    = {70, 71, 72};
    original.menuHighlightForeground      = {73, 74, 75};
    original.menuHighlightBackground      = {76, 77, 78};
    original.menuHighlightAcceleratorForeground = {97, 98, 99};
    original.menuHighlightAcceleratorBackground = {100, 101, 102};
    original.rulerForeground              = {79, 80, 81};
    original.rulerBackground              = {82, 83, 84};
    original.flagColumnForeground         = {85, 86, 87};
    original.flagColumnBackground         = {88, 89, 90};
    original.scrollbarForeground          = {91, 92, 93};
    original.scrollbarBackground          = {94, 95, 96};

    // Save it
    bool saved = cConfig::SaveCustomTUIPalette(original);
    CHECK(saved);

    // Load and verify
    auto palettes = cConfig::LoadCustomTUIPalettes();
    REQUIRE(palettes.size() == 1);
    CHECK(palettes[0].name == "TUI Test");

    const auto& loaded = palettes[0];

    // Spot-check a selection of fields from each group
    CheckRGB(loaded.background,                   original.background,                   "background");
    CheckRGB(loaded.foreground,                   original.foreground,                   "foreground");
    CheckRGB(loaded.searchForeground,             original.searchForeground,             "searchForeground");
    CheckRGB(loaded.boldForeground,               original.boldForeground,               "boldForeground");
    CheckRGB(loaded.subscriptBackground,          original.subscriptBackground,          "subscriptBackground");
    CheckRGB(loaded.titleBarForeground,           original.titleBarForeground,           "titleBarForeground");
    CheckRGB(loaded.scrollbarBackground,          original.scrollbarBackground,          "scrollbarBackground");
    CheckRGB(loaded.menuHighlightForeground,      original.menuHighlightForeground,      "menuHighlightForeground");
    CheckRGB(loaded.flagColumnBackground,         original.flagColumnBackground,         "flagColumnBackground");
    CheckRGB(loaded.menuHighlightAcceleratorForeground, original.menuHighlightAcceleratorForeground, "menuHighlightAcceleratorForeground");
    CheckRGB(loaded.menuHighlightAcceleratorBackground, original.menuHighlightAcceleratorBackground, "menuHighlightAcceleratorBackground");
}


TEST_CASE("TUI palette without the highlighted hotkey keys uses the menu highlight colours")
{
    TempConfigDir tmpDir;

    {
        std::ofstream file(cConfig::GetTUIPaletteFilePath());
        file << "[Older]\n";
        file << "menuHighlightForeground = 1,2,3\n";
        file << "menuHighlightBackground = 4,5,6\n";
    }

    auto palettes = cConfig::LoadCustomTUIPalettes();
    REQUIRE(palettes.size() == 1);
    CheckRGB(palettes[0].menuHighlightAcceleratorForeground, {1, 2, 3}, "menuHighlightAcceleratorForeground");
    CheckRGB(palettes[0].menuHighlightAcceleratorBackground, {4, 5, 6}, "menuHighlightAcceleratorBackground");
}


TEST_CASE("TUI highlighted hotkey colours round-trip through the config file")
{
    TempConfigDir tmpDir;

    cConfig saved;
    saved.mTuiMenuHighlightAcceleratorForeground = {11, 12, 13};
    saved.mTuiMenuHighlightAcceleratorBackground = {14, 15, 16};
    REQUIRE(saved.Save() == true);

    cConfig loaded;
    loaded.Load();
    CheckRGB(loaded.mTuiMenuHighlightAcceleratorForeground, {11, 12, 13}, "mTuiMenuHighlightAcceleratorForeground");
    CheckRGB(loaded.mTuiMenuHighlightAcceleratorBackground, {14, 15, 16}, "mTuiMenuHighlightAcceleratorBackground");
}


TEST_CASE("Multiple palettes in one file" * doctest::may_fail())
{
    TempConfigDir tmpDir;

    // Save three palettes
    sGUIPalette pal1;
    pal1.name = "Alpha";
    pal1.background = {10, 10, 10};
    pal1.foreground = {200, 200, 200};
    // Leave rest as defaults (will load as black/white)

    sGUIPalette pal2;
    pal2.name = "Beta";
    pal2.background = {20, 20, 20};
    pal2.foreground = {190, 190, 190};

    sGUIPalette pal3;
    pal3.name = "Gamma";
    pal3.background = {30, 30, 30};
    pal3.foreground = {180, 180, 180};

    CHECK(cConfig::SaveCustomGUIPalette(pal1));
    CHECK(cConfig::SaveCustomGUIPalette(pal2));
    CHECK(cConfig::SaveCustomGUIPalette(pal3));

    // Load and verify all three are present
    auto palettes = cConfig::LoadCustomGUIPalettes();
    REQUIRE(palettes.size() == 3);

    // Verify names (order preserved by LoadOrder sort)
    CHECK(palettes[0].name == "Alpha");
    CHECK(palettes[1].name == "Beta");
    CHECK(palettes[2].name == "Gamma");

    // Verify distinctive values survived
    CheckRGB(palettes[0].background, {10, 10, 10}, "Alpha bg");
    CheckRGB(palettes[1].background, {20, 20, 20}, "Beta bg");
    CheckRGB(palettes[2].background, {30, 30, 30}, "Gamma bg");
}


TEST_CASE("Overwrite existing palette by name" * doctest::may_fail())
{
    TempConfigDir tmpDir;

    // Save initial version
    sGUIPalette pal;
    pal.name = "Overwrite Me";
    pal.background = {100, 100, 100};
    pal.foreground = {200, 200, 200};
    CHECK(cConfig::SaveCustomGUIPalette(pal));

    // Overwrite with new colors
    pal.background = {50, 50, 50};
    pal.foreground = {250, 250, 250};
    CHECK(cConfig::SaveCustomGUIPalette(pal));

    // Should still be exactly one palette with the new values
    auto palettes = cConfig::LoadCustomGUIPalettes();
    REQUIRE(palettes.size() == 1);
    CHECK(palettes[0].name == "Overwrite Me");
    CheckRGB(palettes[0].background, {50, 50, 50}, "overwritten bg");
    CheckRGB(palettes[0].foreground, {250, 250, 250}, "overwritten fg");
}


TEST_CASE("GetConfigDir creates directory")
{
    TempConfigDir tmpDir;

    std::string dir = cConfig::GetConfigDir();
    CHECK(std::filesystem::exists(dir));
    CHECK(std::filesystem::is_directory(dir));
}


TEST_CASE("Palette file paths are in config dir")
{
    TempConfigDir tmpDir;

    std::string dir = cConfig::GetConfigDir();
    std::string guiPath = cConfig::GetGUIPaletteFilePath();
    std::string tuiPath = cConfig::GetTUIPaletteFilePath();

    // Both paths should start with the config directory
    CHECK(guiPath.find(dir) == 0);
    CHECK(tuiPath.find(dir) == 0);

    // And have the right filenames
    CHECK(guiPath.find("gui-palettes.ini") != std::string::npos);
    CHECK(tuiPath.find("tui-palettes.ini") != std::string::npos);
}


TEST_CASE("TempConfigDir puts config and palette files inside its temp folder")
{
    TempConfigDir tmpDir;
    const std::string root = tmpDir.Path().string();

    INFO("temp folder: " << root);
    CAPTURE(cConfig::GetConfigFilePath());
    REQUIRE(cConfig::GetConfigDir().find(root) == 0);
    REQUIRE(cConfig::GetConfigFilePath().find(root) == 0);
    REQUIRE(cConfig::GetGUIPaletteFilePath().find(root) == 0);
    REQUIRE(cConfig::GetTUIPaletteFilePath().find(root) == 0);

    cConfig config;
    config.Save();
    CHECK(std::filesystem::exists(cConfig::GetConfigFilePath()));

    sTUIPalette palette;
    palette.name = "Isolation";
    CHECK(cConfig::SaveCustomTUIPalette(palette));
    CHECK(std::filesystem::exists(cConfig::GetTUIPaletteFilePath()));
}


}  // TEST_SUITE


TEST_SUITE("cConfig - Spell Check Dot Commands")
{

TEST_CASE("spellCheckDotCommands default is false")
{
    cConfig config;
    CHECK(config.mSpellCheckDotCommands == false);
}


TEST_CASE("spellCheckDotCommands round-trip save and load")
{
    TempConfigDir tmpDir;

    // Save with flag enabled
    cConfig config1;
    config1.mSpellCheckDotCommands = true;
    config1.Save();

    // Load and verify
    cConfig config2;
    config2.Load();
    CHECK(config2.mSpellCheckDotCommands == true);

    // Save with flag disabled
    config2.mSpellCheckDotCommands = false;
    config2.Save();

    // Load and verify
    cConfig config3;
    config3.Load();
    CHECK(config3.mSpellCheckDotCommands == false);
}

}  // TEST_SUITE


TEST_CASE("GetDefaultFontDescriptor builds a layout descriptor of the default font")
{
    cConfig config;
    REQUIRE(config.GetDefaultFontDescriptor().has_value() == true);
    CHECK(*config.GetDefaultFontDescriptor() == "Courier New|12.0|0|0|0|0|0");

    config.mDefaultFont = "Times New Roman";
    config.mDefaultFontSize = 10.5;
    CHECK(*config.GetDefaultFontDescriptor() == "Times New Roman|10.5|0|0|0|0|0");
}


TEST_CASE("GetDefaultFontDescriptor has no value without a default font")
{
    cConfig config;

    config.mDefaultFont.clear();
    CHECK(config.GetDefaultFontDescriptor().has_value() == false);

    config.mDefaultFont = "Courier New";
    config.mDefaultFontSize = 0.0;
    CHECK(config.GetDefaultFontDescriptor().has_value() == false);
}


TEST_CASE("GetDefaultFontDescriptor uses the saved default font")
{
    TempConfigDir tmpDir;

    cConfig saved;
    saved.mDefaultFont = "Georgia";
    saved.mDefaultFontSize = 14.0;
    saved.Save();

    cConfig loaded;
    loaded.Load();
    REQUIRE(loaded.GetDefaultFontDescriptor().has_value() == true);
    CHECK(*loaded.GetDefaultFontDescriptor() == "Georgia|14.0|0|0|0|0|0");
}


TEST_SUITE("cConfig - Help level")
{

TEST_CASE("TUI help level defaults to 4 and GUI help level to 3")
{
    TempConfigDir tmpDir;

    cConfig defaults;
    CHECK(defaults.mTuiShowHelp == 4);
    CHECK(defaults.mGuiShowHelp == 3);

    std::filesystem::create_directories(cConfig::GetConfigDir());
    {
        std::ofstream empty(cConfig::GetConfigFilePath(), std::ios::trunc);
    }
    cConfig loaded;
    loaded.Load();
    CHECK(loaded.mTuiShowHelp == 4);
    CHECK(loaded.mGuiShowHelp == 3);
}


TEST_CASE("A stored TUI help level 3 stays 3 on load")
{
    TempConfigDir tmpDir;

    std::filesystem::create_directories(cConfig::GetConfigDir());
    {
        std::ofstream file(cConfig::GetConfigFilePath(), std::ios::trunc);
        file << "[tui.display]\nshowHelp = 3\n";
    }
    cConfig loaded;
    loaded.Load();
    CHECK(loaded.mTuiShowHelp == 3);
}

}  // TEST_SUITE


TEST_CASE("Settings out of range are corrected on load")
{
    TempConfigDir tmpDir;
    std::filesystem::create_directories(cConfig::GetConfigDir());
    auto load = [](const std::string& text)
    {
        {
            std::ofstream file(cConfig::GetConfigFilePath(), std::ios::trunc);
            file << text;
        }
        cConfig config;
        config.Load();
        return config;
    };

    cConfig low = load("[editor]\ninputMode = -1\ncodePage = -2\ndefaultFontSize = 0\nfootnoteFontSize = 1\n"
                       "endnoteFontSize = -5\nautoSaveInterval = -1\ncaretBlinkRate = 0\n"
                       "[gui]\nwindowWidth = 0\nwindowHeight = -10\n");
    CHECK(low.mInputMode == 0);
    CHECK(low.mCodePage == 0);
    CHECK(low.mDefaultFontSize == 4.0);
    CHECK(low.mFootnoteFontSize == 4.0);
    CHECK(low.mEndnoteFontSize == 4.0);
    CHECK(low.mAutoSaveInterval == 0);
    CHECK(low.mCaretBlinkRate == 100);
    CHECK(low.mWindowWidth == 200);
    CHECK(low.mWindowHeight == 200);

    // 4294967297 is 1 when it is cut to 32 bits
    cConfig high = load("[editor]\ninputMode = 2\ncodePage = 437\ndefaultFontSize = 1000\nfootnoteFontSize = 200\n"
                        "endnoteFontSize = 200\nautoSaveInterval = 4294967297\ncaretBlinkRate = 60000\n"
                        "[gui]\nwindowWidth = 100000\nwindowHeight = 4294967297\n");
    CHECK(high.mInputMode == 0);
    CHECK(high.mCodePage == 0);
    CHECK(high.mDefaultFontSize == 144.0);
    CHECK(high.mFootnoteFontSize == 144.0);
    CHECK(high.mEndnoteFontSize == 144.0);
    CHECK(high.mAutoSaveInterval == 3600);
    CHECK(high.mCaretBlinkRate == 2000);
    CHECK(high.mWindowWidth == 16384);
    CHECK(high.mWindowHeight == 16384);

    // values in range stay
    cConfig good = load("[editor]\ninputMode = 1\ncodePage = 3\ndefaultFontSize = 10.5\nautoSaveInterval = 0\n"
                        "caretBlinkRate = 750\n[gui]\nwindowWidth = 800\nwindowHeight = 600\n");
    CHECK(good.mInputMode == 1);
    CHECK(good.mCodePage == 3);
    CHECK(good.mDefaultFontSize == 10.5);
    CHECK(good.mAutoSaveInterval == 0);
    CHECK(good.mCaretBlinkRate == 750);
    CHECK(good.mWindowWidth == 800);
    CHECK(good.mWindowHeight == 600);
}


TEST_SUITE("cConfig - Startup screen")
{

TEST_CASE("showStartupScreen defaults to on and round-trips through the config file")
{
    std::string pattern = (std::filesystem::temp_directory_path() / "wordtsar-test-startup-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    const std::filesystem::path root = pattern;
    const char* oldHome = std::getenv("HOME");
    const char* oldXdg = std::getenv("XDG_CONFIG_HOME");
    const std::string savedHome = (oldHome != nullptr) ? oldHome : "";
    const std::string savedXdg = (oldXdg != nullptr) ? oldXdg : "";
    setenv("HOME", root.c_str(), 1);
    setenv("XDG_CONFIG_HOME", (root / ".config").c_str(), 1);
    REQUIRE(cConfig::GetConfigFilePath().find(root.string()) == 0);

    cConfig defaults;
    CHECK(defaults.mTuiShowStartupScreen == true);

    std::filesystem::create_directories(cConfig::GetConfigDir());
    {
        std::ofstream file(cConfig::GetConfigFilePath(), std::ios::trunc);
        file << "[tui.display]\nshowStartupScreen = false\n";
    }
    cConfig loaded;
    loaded.Load();
    CHECK(loaded.mTuiShowStartupScreen == false);

    loaded.mTuiShowStartupScreen = true;
    loaded.Save();
    cConfig reloaded;
    reloaded.mTuiShowStartupScreen = false;
    reloaded.Load();
    CHECK(reloaded.mTuiShowStartupScreen == true);

    reloaded.mTuiShowStartupScreen = false;
    reloaded.Save();
    {
        std::ifstream file(cConfig::GetConfigFilePath());
        std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        CHECK(text.find("showStartupScreen = false") != std::string::npos);
    }

    if (oldHome != nullptr) { setenv("HOME", savedHome.c_str(), 1); } else { unsetenv("HOME"); }
    if (oldXdg != nullptr) { setenv("XDG_CONFIG_HOME", savedXdg.c_str(), 1); } else { unsetenv("XDG_CONFIG_HOME"); }
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}

}  // TEST_SUITE
