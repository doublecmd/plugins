#pragma once

#include <string>
#include <vector>

namespace dcgit {

enum class ContextMenuMode {
    None = 0,
    ActionsPopup = 1,
    ActionsSubitems = 2,
    InlineRabbitVcs = 3
};

struct ToolPresets {
    std::vector<std::string> diffPresets;
    std::vector<std::string> mergePresets;
    std::vector<std::string> logPresets;
    std::vector<std::string> graphPresets;
    std::vector<std::string> commitPresets;
    std::vector<std::string> blamePresets;
    std::vector<std::string> terminalPresets;
};

struct DcGitConfig {
    std::string diffTool;
    std::string mergeTool;
    std::string logTool;
    std::string graphTool;
    std::string commitTool;
    std::string blameTool;
    std::string terminalTool;

    ContextMenuMode contextMenuMode = ContextMenuMode::ActionsPopup;
    bool enableIconEmblems = true;
    std::string helperBinaryPath;

    std::vector<std::string> repositories;

    static std::string modeToString(ContextMenuMode mode);
    static ContextMenuMode modeFromString(const std::string& value);

    static std::string defaultConfigDir();
    static std::string defaultConfigFilePath();

    bool loadFromFile(const std::string& iniFilePath);
    bool saveToFile(const std::string& iniFilePath, std::string* errorMessage = nullptr) const;

    void autoDetectTools(bool overwriteExisting);
    static ToolPresets discoverToolPresets();

    bool addRepository(const std::string& repoOrChildPath);
    bool removeRepository(const std::string& repoRootPath);

    static bool applyExtAssocMode(
        const std::string& doubleCmdConfigDir,
        const std::string& helperBinaryPath,
        ContextMenuMode mode,
        std::string* statusMessage = nullptr);

    static bool installDoubleCmdExtAssoc(
        const std::string& doubleCmdConfigDir,
        const std::string& helperBinaryPath,
        std::string* statusMessage = nullptr) {
        return applyExtAssocMode(doubleCmdConfigDir, helperBinaryPath, ContextMenuMode::ActionsPopup, statusMessage);
    }
};

} // namespace dcgit
