#pragma once

#include <string>
#include <vector>

namespace dcgit {

enum class CliCommandMode {
    PopupMenu,
    SettingsDialog,
    AddRepoDialog,
    ExecuteAction,
    DumpMenuJson,
    StageBridgePackage,
    PrintHelp
};

struct CliOptions {
    CliCommandMode mode = CliCommandMode::PopupMenu;
    std::string actionId;
    std::string stageBridgeTargetDir;
    std::string configFilePath;
    std::string activePanelDir;
    std::string targetPanelDir;
    std::vector<std::string> selectedPaths;

    static CliOptions parse(int argc, char* argv[]);
    static std::string usageText(const std::string& binaryName);
};

} // namespace dcgit
