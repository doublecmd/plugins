#include "DcGitConfig.h"

#include "GitProcess.h"
#include "GitRepo.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace dcgit {

namespace {

namespace fs = std::filesystem;

std::string trim(const std::string& input) {
    size_t start = 0;
    while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start]))) {
        ++start;
    }
    size_t end = input.size();
    while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1]))) {
        --end;
    }
    return input.substr(start, end - start);
}

bool hasBinary(const std::string& name) {
    return !GitProcess::findExecutableInPath(name).empty();
}

std::string xmlEscape(const std::string& raw) {
    std::string escaped;
    escaped.reserve(raw.size());
    for (char ch : raw) {
        switch (ch) {
        case '&':
            escaped += "&amp;";
            break;
        case '<':
            escaped += "&lt;";
            break;
        case '>':
            escaped += "&gt;";
            break;
        case '"':
            escaped += "&quot;";
            break;
        default:
            escaped.push_back(ch);
            break;
        }
    }
    return escaped;
}

std::string buildExtAssocFileTypeXml(const std::string& helperBinaryPath, ContextMenuMode mode) {
    const std::string escapedCmd = xmlEscape(helperBinaryPath);
    std::ostringstream actions;

    auto addAction = [&](const std::string& caption, const std::string& params) {
        actions << "        <Action>\n"
                << "          <Name>" << xmlEscape(caption) << "</Name>\n";
        if (!params.empty()) {
            actions << "          <Command>" << escapedCmd << "</Command>\n"
                    << "          <Params>" << xmlEscape(params) << "</Params>\n";
        }
        actions << "        </Action>\n";
    };

    if (mode == ContextMenuMode::ActionsPopup) {
        addAction("Git...", "--popup --active-panel %Ds --target-panel %Dt --filelist %LU");
    } else if (mode == ContextMenuMode::ActionsSubitems) {
        const std::string tail = " --active-panel %Ds --target-panel %Dt --filelist %LU";
        addAction("Git Diff", "--exec diff" + tail);
        addAction("Git Commit...", "--exec commit" + tail);
        addAction("Git Show Log", "--exec log" + tail);
        addAction("Git Revision Graph", "--exec graph" + tail);
        addAction("Git Blame", "--exec blame" + tail);
        addAction("-", "");
        addAction("Git Add / Stage", "--exec stage" + tail);
        addAction("Git Unstage", "--exec unstage" + tail);
        addAction("Git Revert...", "--exec revert" + tail);
        addAction("Git Clean Up...", "--exec clean" + tail);
        addAction("-", "");
        addAction("Git Switch / Create Branch...", "--exec switch_branch" + tail);
        addAction("Git Stash Save...", "--exec stash_save" + tail);
        addAction("Git Stash List...", "--exec stash_list" + tail);
        addAction("Git Pull...", "--exec pull" + tail);
        addAction("Git Push...", "--exec push" + tail);
        addAction("Git Fetch...", "--exec fetch" + tail);
        addAction("-", "");
        addAction("Git Settings...", "--settings");
    }

    return "    <FileType>\n"
           "      <Name>Git (dcgit)</Name>\n"
           "      <IconFile>git</IconFile>\n"
           "      <ExtensionList>folder|file</ExtensionList>\n"
           "      <Actions>\n" +
           actions.str() +
           "      </Actions>\n"
           "    </FileType>\n";
}

bool removeDcGitBlockFromXml(std::string& xmlContent) {
    size_t markerPos = xmlContent.find("<Name>Git (dcgit)</Name>");
    if (markerPos == std::string::npos) {
        return false;
    }
    size_t blockStart = xmlContent.rfind("<FileType>", markerPos);
    size_t blockEnd = xmlContent.find("</FileType>", markerPos);
    if (blockStart == std::string::npos || blockEnd == std::string::npos) {
        return false;
    }
    while (blockStart > 0 && (xmlContent[blockStart - 1] == ' ' || xmlContent[blockStart - 1] == '\t')) {
        --blockStart;
    }
    blockEnd += std::string("</FileType>").size();
    if (blockEnd < xmlContent.size() && xmlContent[blockEnd] == '\r') {
        ++blockEnd;
    }
    if (blockEnd < xmlContent.size() && xmlContent[blockEnd] == '\n') {
        ++blockEnd;
    }
    xmlContent.erase(blockStart, blockEnd - blockStart);
    return true;
}

} // namespace

std::string DcGitConfig::modeToString(ContextMenuMode mode) {
    switch (mode) {
    case ContextMenuMode::None:
        return "none";
    case ContextMenuMode::ActionsPopup:
        return "actions_popup";
    case ContextMenuMode::ActionsSubitems:
        return "actions_subitems";
    case ContextMenuMode::InlineRabbitVcs:
        return "inline_rabbitvcs";
    }
    return "actions_popup";
}

ContextMenuMode DcGitConfig::modeFromString(const std::string& value) {
    if (value == "none") return ContextMenuMode::None;
    if (value == "actions_subitems") return ContextMenuMode::ActionsSubitems;
    if (value == "inline_rabbitvcs") return ContextMenuMode::InlineRabbitVcs;
    return ContextMenuMode::ActionsPopup;
}

std::string DcGitConfig::defaultConfigDir() {
    const char* xdgConfig = std::getenv("XDG_CONFIG_HOME");
    if (xdgConfig && *xdgConfig != '\0') {
        return std::string(xdgConfig) + "/doublecmd";
    }
    const char* homeDir = std::getenv("HOME");
    if (homeDir && *homeDir != '\0') {
        return std::string(homeDir) + "/.config/doublecmd";
    }
    return "/tmp";
}

std::string DcGitConfig::defaultConfigFilePath() {
    return defaultConfigDir() + "/dcgit.ini";
}

bool DcGitConfig::loadFromFile(const std::string& iniFilePath) {
    std::ifstream input(iniFilePath);
    if (!input) {
        autoDetectTools(false);
        return false;
    }

    repositories.clear();
    std::string currentSection;
    std::string line;
    while (std::getline(input, line)) {
        std::string cleaned = trim(line);
        if (cleaned.empty() || cleaned[0] == ';' || cleaned[0] == '#') {
            continue;
        }
        if (cleaned.front() == '[' && cleaned.back() == ']') {
            currentSection = trim(cleaned.substr(1, cleaned.size() - 2));
            continue;
        }
        size_t equalsPos = cleaned.find('=');
        if (equalsPos == std::string::npos) {
            continue;
        }
        std::string key = trim(cleaned.substr(0, equalsPos));
        std::string value = trim(cleaned.substr(equalsPos + 1));

        if (currentSection == "Tools") {
            if (key == "diff") diffTool = value;
            else if (key == "merge") mergeTool = value;
            else if (key == "log") logTool = value;
            else if (key == "graph") graphTool = value;
            else if (key == "commit") commitTool = value;
            else if (key == "blame") blameTool = value;
            else if (key == "terminal") terminalTool = value;
        } else if (currentSection == "Integration") {
            if (key == "menu_mode") contextMenuMode = modeFromString(value);
            else if (key == "enable_emblems") enableIconEmblems = (value == "1" || value == "true");
            else if (key == "helper_binary") helperBinaryPath = value;
        } else if (currentSection == "Repositories") {
            if (!value.empty() &&
                std::find(repositories.begin(), repositories.end(), value) == repositories.end()) {
                repositories.push_back(value);
            }
        }
    }

    autoDetectTools(false);
    return true;
}

bool DcGitConfig::saveToFile(const std::string& iniFilePath, std::string* errorMessage) const {
    std::error_code ec;
    fs::path targetPath(iniFilePath);
    if (targetPath.has_parent_path()) {
        fs::create_directories(targetPath.parent_path(), ec);
    }

    std::ofstream output(iniFilePath, std::ios::trunc);
    if (!output) {
        if (errorMessage) {
            *errorMessage = "Failed to open config file for writing: " + iniFilePath;
        }
        return false;
    }

    output << "[Tools]\n";
    output << "diff=" << diffTool << "\n";
    output << "merge=" << mergeTool << "\n";
    output << "log=" << logTool << "\n";
    output << "graph=" << graphTool << "\n";
    output << "commit=" << commitTool << "\n";
    output << "blame=" << blameTool << "\n";
    output << "terminal=" << terminalTool << "\n\n";

    output << "[Integration]\n";
    output << "menu_mode=" << modeToString(contextMenuMode) << "\n";
    output << "enable_emblems=" << (enableIconEmblems ? "true" : "false") << "\n";
    output << "helper_binary=" << helperBinaryPath << "\n\n";

    output << "[Repositories]\n";
    for (size_t index = 0; index < repositories.size(); ++index) {
        output << "repo" << index << "=" << repositories[index] << "\n";
    }
    return output.good();
}

ToolPresets DcGitConfig::discoverToolPresets() {
    ToolPresets presets;

    auto addCandidate = [](std::vector<std::string>& list, bool installed, const std::string& cmd) {
        if (installed) {
            list.insert(list.begin(), cmd);
        } else {
            list.push_back(cmd);
        }
    };

    addCandidate(presets.terminalPresets, hasBinary("xterm"), "xterm -e");
    addCandidate(presets.terminalPresets, hasBinary("gnome-terminal"), "gnome-terminal --");
    addCandidate(presets.terminalPresets, hasBinary("xfce4-terminal"), "xfce4-terminal -x");
    addCandidate(presets.terminalPresets, hasBinary("alacritty"), "alacritty -e");
    addCandidate(presets.terminalPresets, hasBinary("kitty"), "kitty");
    addCandidate(presets.terminalPresets, hasBinary("konsole"), "konsole -e");

    addCandidate(presets.diffPresets, hasBinary("doublecmd"), "doublecmd -C {file1} {file2}");
    addCandidate(presets.diffPresets, hasBinary("kompare"), "kompare {file1} {file2}");
    addCandidate(presets.diffPresets, hasBinary("kdiff3"), "kdiff3 {file1} {file2}");
    addCandidate(presets.diffPresets, hasBinary("meld"), "meld {file1} {file2}");

    addCandidate(presets.mergePresets, hasBinary("kdiff3"), "kdiff3");
    addCandidate(presets.mergePresets, hasBinary("meld"), "meld");

    addCandidate(presets.logPresets, hasBinary("tig"), "{terminal} tig -- {relpath}");
    addCandidate(presets.logPresets, hasBinary("lazygit"), "{terminal} lazygit log");
    addCandidate(presets.logPresets, hasBinary("gitg"), "gitg -- {relpath}");
    addCandidate(presets.logPresets, hasBinary("qgit"), "qgit -- {relpath}");
    addCandidate(presets.logPresets, hasBinary("gitk"), "gitk --follow -- {relpath}");

    addCandidate(presets.graphPresets, hasBinary("gitg"), "gitg --all");
    addCandidate(presets.graphPresets, hasBinary("qgit"), "qgit --all");
    addCandidate(presets.graphPresets, hasBinary("gitk"), "gitk --all --simplify-by-decoration");

    addCandidate(presets.commitPresets, hasBinary("lazygit"), "{terminal} lazygit");
    addCandidate(presets.commitPresets, hasBinary("gitg"), "gitg --commit");
    addCandidate(presets.commitPresets, hasBinary("git-cola"), "git-cola");
    addCandidate(presets.commitPresets, hasBinary("git"), "git gui");

    addCandidate(presets.blamePresets, hasBinary("tig"), "{terminal} tig blame {relpath}");
    addCandidate(presets.blamePresets, hasBinary("qgit"), "qgit {relpath}");
    addCandidate(presets.blamePresets, hasBinary("git"), "git gui blame {relpath}");

    return presets;
}

void DcGitConfig::autoDetectTools(bool overwriteExisting) {
    if (overwriteExisting || terminalTool.empty()) {
        if (hasBinary("konsole")) terminalTool = "konsole -e";
        else if (hasBinary("kitty")) terminalTool = "kitty";
        else if (hasBinary("alacritty")) terminalTool = "alacritty -e";
        else if (hasBinary("xfce4-terminal")) terminalTool = "xfce4-terminal -x";
        else if (hasBinary("gnome-terminal")) terminalTool = "gnome-terminal --";
        else if (hasBinary("xterm")) terminalTool = "xterm -e";
    }

    if (overwriteExisting || diffTool.empty()) {
        if (hasBinary("meld")) diffTool = "meld {file1} {file2}";
        else if (hasBinary("kdiff3")) diffTool = "kdiff3 {file1} {file2}";
        else if (hasBinary("kompare")) diffTool = "kompare {file1} {file2}";
        else if (hasBinary("doublecmd")) diffTool = "doublecmd -C {file1} {file2}";
    }

    if (overwriteExisting || mergeTool.empty()) {
        if (hasBinary("meld")) mergeTool = "meld";
        else if (hasBinary("kdiff3")) mergeTool = "kdiff3";
    }

    if (overwriteExisting || logTool.empty()) {
        if (hasBinary("gitk")) logTool = "gitk --follow -- {relpath}";
        else if (hasBinary("qgit")) logTool = "qgit -- {relpath}";
        else if (hasBinary("gitg")) logTool = "gitg -- {relpath}";
        else if (hasBinary("lazygit") && !terminalTool.empty()) logTool = "{terminal} lazygit log";
        else if (hasBinary("tig") && !terminalTool.empty()) logTool = "{terminal} tig -- {relpath}";
    }

    if (overwriteExisting || graphTool.empty()) {
        if (hasBinary("gitk")) graphTool = "gitk --all --simplify-by-decoration";
        else if (hasBinary("qgit")) graphTool = "qgit --all";
        else if (hasBinary("gitg")) graphTool = "gitg --all";
    }

    if (overwriteExisting || commitTool.empty()) {
        if (hasBinary("git-cola")) commitTool = "git-cola";
        else if (hasBinary("gitg")) commitTool = "gitg --commit";
        else if (hasBinary("lazygit") && !terminalTool.empty()) commitTool = "{terminal} lazygit";
        else {
            ProcessResult guiCheck = GitProcess::runGitCapture("", {"gui", "--version"});
            if (guiCheck.succeeded()) {
                commitTool = "git gui";
            }
        }
    }

    if (overwriteExisting || blameTool.empty()) {
        ProcessResult guiCheck = GitProcess::runGitCapture("", {"gui", "--version"});
        if (guiCheck.succeeded()) blameTool = "git gui blame {relpath}";
        else if (hasBinary("qgit")) blameTool = "qgit {relpath}";
        else if (hasBinary("tig") && !terminalTool.empty()) blameTool = "{terminal} tig blame {relpath}";
    }
}

bool DcGitConfig::addRepository(const std::string& repoOrChildPath) {
    RepoSummary summary = GitRepo::inspectRepository(repoOrChildPath);
    if (!summary.isValidRepo) {
        return false;
    }
    if (std::find(repositories.begin(), repositories.end(), summary.worktreeRoot) == repositories.end()) {
        repositories.push_back(summary.worktreeRoot);
    }
    return true;
}

bool DcGitConfig::removeRepository(const std::string& repoRootPath) {
    auto it = std::remove(repositories.begin(), repositories.end(), repoRootPath);
    if (it == repositories.end()) {
        return false;
    }
    repositories.erase(it, repositories.end());
    return true;
}

bool DcGitConfig::applyExtAssocMode(
    const std::string& doubleCmdConfigDir,
    const std::string& helperBinaryPath,
    ContextMenuMode mode,
    std::string* statusMessage) {
    if (doubleCmdConfigDir.empty()) {
        if (statusMessage) {
            *statusMessage = "Missing Double Commander config directory.";
        }
        return false;
    }

    std::error_code ec;
    fs::create_directories(doubleCmdConfigDir, ec);
    fs::path extAssocPath = fs::path(doubleCmdConfigDir) / "extassoc.xml";
    fs::path writableTarget = extAssocPath;
    if (fs::is_symlink(extAssocPath, ec)) {
        fs::path resolved = fs::canonical(extAssocPath, ec);
        if (!ec && !resolved.empty()) {
            writableTarget = resolved;
        }
    }

    bool wantsExtAssoc = (mode == ContextMenuMode::ActionsPopup ||
                          mode == ContextMenuMode::ActionsSubitems);

    if (!wantsExtAssoc && !fs::exists(writableTarget, ec)) {
        if (statusMessage) {
            *statusMessage = "Removed dcgit entries from extassoc.xml.";
        }
        return true;
    }

    std::string xmlContent;
    if (fs::exists(writableTarget, ec)) {
        std::ifstream input(writableTarget);
        std::ostringstream buffer;
        buffer << input.rdbuf();
        xmlContent = buffer.str();

        fs::path backupPath = fs::path(doubleCmdConfigDir) / "extassoc.xml.dcgit.bak";
        std::ofstream backupOut(backupPath, std::ios::trunc);
        if (backupOut) {
            backupOut << xmlContent;
        }
    }

    if (!wantsExtAssoc) {
        bool removed = removeDcGitBlockFromXml(xmlContent);
        if (removed) {
            std::ofstream output(writableTarget, std::ios::trunc);
            if (!output) {
                if (statusMessage) {
                    *statusMessage = "Could not write to " + writableTarget.string();
                }
                return false;
            }
            output << xmlContent;
        }
        if (statusMessage) {
            *statusMessage = removed
                ? "Removed dcgit entries from " + writableTarget.string() + "."
                : "No dcgit entries were present in extassoc.xml.";
        }
        return true;
    }

    if (helperBinaryPath.empty()) {
        if (statusMessage) {
            *statusMessage = "Missing helper binary path.";
        }
        return false;
    }

    const std::string fileTypeBlock = buildExtAssocFileTypeXml(helperBinaryPath, mode);
    if (xmlContent.empty()) {
        xmlContent =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<doublecmd>\n"
            "  <ExtensionAssociation>\n" +
            fileTypeBlock +
            "  </ExtensionAssociation>\n"
            "</doublecmd>\n";
    } else {
        removeDcGitBlockFromXml(xmlContent);
        size_t closeTag = xmlContent.find("</ExtensionAssociation>");
        if (closeTag != std::string::npos) {
            xmlContent.insert(closeTag, fileTypeBlock);
        } else {
            size_t emptyTag = xmlContent.find("<ExtensionAssociation/>");
            if (emptyTag != std::string::npos) {
                xmlContent.replace(
                    emptyTag,
                    std::string("<ExtensionAssociation/>").size(),
                    "<ExtensionAssociation>\n" + fileTypeBlock + "  </ExtensionAssociation>");
            } else {
                if (statusMessage) {
                    *statusMessage = "Unrecognized extassoc.xml structure.";
                }
                return false;
            }
        }
    }

    std::ofstream output(writableTarget, std::ios::trunc);
    if (!output) {
        if (statusMessage) {
            *statusMessage = "Could not write to " + writableTarget.string();
        }
        return false;
    }
    output << xmlContent;
    if (statusMessage) {
        std::string modeDesc = (mode == ContextMenuMode::ActionsPopup)
            ? "'Actions -> Git...' popup entry"
            : "'Actions -> Git ...' flat subitems";
        *statusMessage = "Installed " + modeDesc + " into " + writableTarget.string() +
                         " (restart Double Commander to reload extassoc.xml).";
    }
    return output.good();
}

} // namespace dcgit
