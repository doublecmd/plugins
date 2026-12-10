#pragma once

#include "DcGitConfig.h"
#include "GitRepo.h"

#include <cstdint>
#include <string>
#include <vector>

namespace dcgit {

struct WfxVirtualEntry {
    std::string displayName;
    std::string localTargetPath;
    std::string relativePath;
    std::string statusText;
    std::string branchText;
    bool isDirectory = false;
    uint64_t fileSize = 0;
    int64_t modifiedUnixTime = 0;
};

enum class WfxExecAction {
    None,
    NavigateToLocalDirectory,
    OpenSettingsDialog,
    SpawnHelperPopup,
    SpawnHelperExec
};

struct WfxExecPlan {
    WfxExecAction action = WfxExecAction::None;
    std::string targetLocalPath;
    std::string helperActionId;
};

class WfxEngine {
public:
    static constexpr const char* kOpenRepoItemName = "[Open Repo in Panel]";
    static constexpr const char* kConfigurePlaceholderName = "[Configure & Add Repositories...]";
    static constexpr const char* kFlatPathSeparator = " \xE2\x94\x80\xE2\x94\x80 "; // " ── "

    static std::string encodeFlatDirtyEntryName(const RepoFileEntry& entry);
    static bool decodeFlatDirtyEntryName(
        const std::string& virtualItemName,
        std::string* badgeOut,
        std::string* relativePathOut);

    static std::vector<WfxVirtualEntry> listDirectory(
        const std::string& virtualDirPath,
        const DcGitConfig& config);

    static bool resolveRepoRootByVirtualName(
        const std::string& repoVirtualName,
        const DcGitConfig& config,
        std::string* repoRootOut);

    static bool resolveLocalFileForVirtualPath(
        const std::string& virtualPath,
        const DcGitConfig& config,
        std::string* localFilePathOut);

    static WfxExecPlan planExecute(
        const std::string& virtualPath,
        const std::string& verb,
        const DcGitConfig& config);

    static WfxExecPlan planDeleteFile(
        const std::string& virtualPath,
        const DcGitConfig& config);

    static bool unregisterRepoAtVirtualPath(
        const std::string& virtualPath,
        DcGitConfig& config,
        const std::string& configFilePath);
};

} // namespace dcgit
