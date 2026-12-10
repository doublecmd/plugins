#include "WfxEngine.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <sys/stat.h>

namespace dcgit {

namespace {

namespace fs = std::filesystem;

std::string normalizeVirtualPath(std::string virtualPath) {
    std::replace(virtualPath.begin(), virtualPath.end(), '\\', '/');
    while (virtualPath.size() > 1 && virtualPath.back() == '/') {
        virtualPath.pop_back();
    }
    if (virtualPath.empty() || virtualPath[0] != '/') {
        virtualPath.insert(virtualPath.begin(), '/');
    }
    return virtualPath;
}

void splitVirtualPath(
    const std::string& rawVirtualPath,
    std::string* repoSegmentOut,
    std::string* itemSegmentOut) {
    std::string clean = normalizeVirtualPath(rawVirtualPath);
    if (clean == "/") {
        if (repoSegmentOut) repoSegmentOut->clear();
        if (itemSegmentOut) itemSegmentOut->clear();
        return;
    }

    size_t secondSlash = clean.find('/', 1);
    if (secondSlash == std::string::npos) {
        if (repoSegmentOut) *repoSegmentOut = clean.substr(1);
        if (itemSegmentOut) itemSegmentOut->clear();
    } else {
        if (repoSegmentOut) *repoSegmentOut = clean.substr(1, secondSlash - 1);
        if (itemSegmentOut) *itemSegmentOut = clean.substr(secondSlash + 1);
    }
}

std::vector<std::pair<std::string, std::string>> buildUniqueRepoVirtualNames(
    const std::vector<std::string>& repositories) {
    std::map<std::string, int> baseCounts;
    for (const auto& repoRoot : repositories) {
        fs::path pathObj(repoRoot);
        std::string base = pathObj.filename().string();
        if (base.empty()) {
            base = pathObj.parent_path().filename().string();
        }
        if (base.empty()) {
            base = "repo";
        }
        ++baseCounts[base];
    }

    std::vector<std::pair<std::string, std::string>> mapping;
    mapping.reserve(repositories.size());
    for (const auto& repoRoot : repositories) {
        fs::path pathObj(repoRoot);
        std::string base = pathObj.filename().string();
        if (base.empty()) {
            base = pathObj.parent_path().filename().string();
        }
        if (base.empty()) {
            base = "repo";
        }

        std::string virtualName = base;
        if (baseCounts[base] > 1) {
            std::string parentName = pathObj.parent_path().filename().string();
            if (!parentName.empty()) {
                virtualName = base + " (" + parentName + ")";
            }
        }
        mapping.emplace_back(virtualName, repoRoot);
    }
    return mapping;
}

void populateStatFields(const std::string& realPath, WfxVirtualEntry& entry) {
    struct stat st {};
    if (stat(realPath.c_str(), &st) == 0) {
        if (S_ISREG(st.st_mode)) {
            entry.fileSize = static_cast<uint64_t>(st.st_size);
        }
        entry.modifiedUnixTime = static_cast<int64_t>(st.st_mtime);
    }
}

} // namespace

std::string WfxEngine::encodeFlatDirtyEntryName(const RepoFileEntry& entry) {
    std::string flattened = entry.badgeTag() + " ";
    std::string rel = entry.relativePath;
    while (rel.size() > 1 && rel.back() == '/') {
        rel.pop_back();
    }
    for (size_t index = 0; index < rel.size(); ++index) {
        if (rel[index] == '/') {
            flattened += kFlatPathSeparator;
        } else {
            flattened.push_back(rel[index]);
        }
    }
    return flattened;
}

bool WfxEngine::decodeFlatDirtyEntryName(
    const std::string& virtualItemName,
    std::string* badgeOut,
    std::string* relativePathOut) {
    if (virtualItemName.empty() || virtualItemName.front() != '[') {
        return false;
    }
    size_t closeBracket = virtualItemName.find("] ");
    if (closeBracket == std::string::npos) {
        return false;
    }

    std::string badge = virtualItemName.substr(0, closeBracket + 1);
    std::string encodedPath = virtualItemName.substr(closeBracket + 2);
    if (encodedPath.empty()) {
        return false;
    }

    const std::string sep(kFlatPathSeparator);
    std::string decoded;
    size_t pos = 0;
    while (pos < encodedPath.size()) {
        size_t found = encodedPath.find(sep, pos);
        if (found == std::string::npos) {
            decoded += encodedPath.substr(pos);
            break;
        }
        decoded += encodedPath.substr(pos, found - pos);
        decoded.push_back('/');
        pos = found + sep.size();
    }

    if (badgeOut) *badgeOut = badge;
    if (relativePathOut) *relativePathOut = decoded;
    return !decoded.empty();
}

bool WfxEngine::resolveRepoRootByVirtualName(
    const std::string& repoVirtualName,
    const DcGitConfig& config,
    std::string* repoRootOut) {
    auto mapping = buildUniqueRepoVirtualNames(config.repositories);
    for (const auto& [virtualName, repoRoot] : mapping) {
        if (virtualName == repoVirtualName) {
            if (repoRootOut) {
                *repoRootOut = repoRoot;
            }
            return true;
        }
    }
    return false;
}

std::vector<WfxVirtualEntry> WfxEngine::listDirectory(
    const std::string& virtualDirPath,
    const DcGitConfig& config) {
    std::vector<WfxVirtualEntry> items;
    std::string repoSegment;
    std::string itemSegment;
    splitVirtualPath(virtualDirPath, &repoSegment, &itemSegment);

    if (repoSegment.empty()) {
        auto mapping = buildUniqueRepoVirtualNames(config.repositories);
        if (mapping.empty()) {
            WfxVirtualEntry placeholder;
            placeholder.displayName = kConfigurePlaceholderName;
            placeholder.statusText = "Press Enter or Configure to add repositories";
            placeholder.isDirectory = false;
            items.push_back(std::move(placeholder));
            return items;
        }

        for (const auto& [virtualName, repoRoot] : mapping) {
            RepoSummary summary = GitRepo::inspectRepository(repoRoot);
            WfxVirtualEntry entry;
            entry.displayName = virtualName;
            entry.localTargetPath = repoRoot;
            entry.isDirectory = true;
            entry.branchText = summary.isValidRepo ? summary.headBranch : "missing";
            entry.statusText = summary.isValidRepo ? summary.statusBadgeText() : "invalid repo path";
            populateStatFields(repoRoot, entry);
            items.push_back(std::move(entry));
        }
        return items;
    }

    if (!itemSegment.empty()) {
        return items;
    }

    std::string repoRoot;
    if (!resolveRepoRootByVirtualName(repoSegment, config, &repoRoot)) {
        return items;
    }

    RepoSummary summary = GitRepo::inspectRepository(repoRoot);
    WfxVirtualEntry openRepoItem;
    openRepoItem.displayName = kOpenRepoItemName;
    openRepoItem.localTargetPath = repoRoot;
    openRepoItem.branchText = summary.headBranch;
    openRepoItem.statusText = "Jump active panel to " + repoRoot;
    openRepoItem.isDirectory = false;
    populateStatFields(repoRoot, openRepoItem);
    items.push_back(std::move(openRepoItem));

    for (const auto& dirty : summary.dirtyEntries) {
        WfxVirtualEntry fileEntry;
        fileEntry.displayName = encodeFlatDirtyEntryName(dirty);
        fileEntry.relativePath = dirty.relativePath;
        fileEntry.localTargetPath = (fs::path(repoRoot) / dirty.relativePath).string();
        fileEntry.branchText = summary.headBranch;
        fileEntry.statusText = dirty.badgeTag();
        fileEntry.isDirectory = false;
        populateStatFields(fileEntry.localTargetPath, fileEntry);
        items.push_back(std::move(fileEntry));
    }

    return items;
}

bool WfxEngine::resolveLocalFileForVirtualPath(
    const std::string& virtualPath,
    const DcGitConfig& config,
    std::string* localFilePathOut) {
    std::string repoSegment;
    std::string itemSegment;
    splitVirtualPath(virtualPath, &repoSegment, &itemSegment);
    if (repoSegment.empty() || itemSegment.empty() || itemSegment == kOpenRepoItemName) {
        return false;
    }

    std::string repoRoot;
    if (!resolveRepoRootByVirtualName(repoSegment, config, &repoRoot)) {
        return false;
    }

    std::string badge;
    std::string relPath;
    if (!decodeFlatDirtyEntryName(itemSegment, &badge, &relPath)) {
        return false;
    }

    fs::path realFile = fs::path(repoRoot) / relPath;
    std::error_code ec;
    if (!fs::exists(realFile, ec) || fs::is_directory(realFile, ec)) {
        return false;
    }

    if (localFilePathOut) {
        *localFilePathOut = realFile.string();
    }
    return true;
}

WfxExecPlan WfxEngine::planExecute(
    const std::string& virtualPath,
    const std::string& verb,
    const DcGitConfig& config) {
    WfxExecPlan plan;
    std::string repoSegment;
    std::string itemSegment;
    splitVirtualPath(virtualPath, &repoSegment, &itemSegment);

    if (verb == "properties") {
        if (repoSegment.empty()) {
            plan.action = WfxExecAction::OpenSettingsDialog;
            return plan;
        }
        std::string repoRoot;
        if (!resolveRepoRootByVirtualName(repoSegment, config, &repoRoot)) {
            plan.action = WfxExecAction::OpenSettingsDialog;
            return plan;
        }
        if (itemSegment.empty() || itemSegment == kOpenRepoItemName) {
            plan.action = WfxExecAction::SpawnHelperPopup;
            plan.targetLocalPath = repoRoot;
            return plan;
        }
        std::string badge;
        std::string relPath;
        if (decodeFlatDirtyEntryName(itemSegment, &badge, &relPath)) {
            plan.action = WfxExecAction::SpawnHelperPopup;
            plan.targetLocalPath = (fs::path(repoRoot) / relPath).string();
            return plan;
        }
        return plan;
    }

    if (verb == "open") {
        if (repoSegment == kConfigurePlaceholderName) {
            plan.action = WfxExecAction::OpenSettingsDialog;
            return plan;
        }
        std::string repoRoot;
        if (!resolveRepoRootByVirtualName(repoSegment, config, &repoRoot)) {
            return plan;
        }
        if (itemSegment == kOpenRepoItemName) {
            plan.action = WfxExecAction::NavigateToLocalDirectory;
            plan.targetLocalPath = repoRoot;
            if (!plan.targetLocalPath.empty() && plan.targetLocalPath.back() != '/') {
                plan.targetLocalPath.push_back('/');
            }
            return plan;
        }

        std::string badge;
        std::string relPath;
        if (decodeFlatDirtyEntryName(itemSegment, &badge, &relPath)) {
            plan.targetLocalPath = (fs::path(repoRoot) / relPath).string();
            if (badge == "[U]") {
                plan.action = WfxExecAction::SpawnHelperExec;
                plan.helperActionId = "edit_conflicts";
            } else if (badge == "[?]") {
                plan.action = WfxExecAction::SpawnHelperPopup;
            } else {
                plan.action = WfxExecAction::SpawnHelperExec;
                plan.helperActionId = "diff";
            }
            return plan;
        }
    }

    return plan;
}

WfxExecPlan WfxEngine::planDeleteFile(
    const std::string& virtualPath,
    const DcGitConfig& config) {
    WfxExecPlan plan;
    std::string repoSegment;
    std::string itemSegment;
    splitVirtualPath(virtualPath, &repoSegment, &itemSegment);
    if (repoSegment.empty() || itemSegment.empty() || itemSegment == kOpenRepoItemName) {
        return plan;
    }

    std::string repoRoot;
    if (!resolveRepoRootByVirtualName(repoSegment, config, &repoRoot)) {
        return plan;
    }

    std::string badge;
    std::string relPath;
    if (!decodeFlatDirtyEntryName(itemSegment, &badge, &relPath)) {
        return plan;
    }

    plan.action = WfxExecAction::SpawnHelperExec;
    plan.targetLocalPath = (fs::path(repoRoot) / relPath).string();
    plan.helperActionId = (badge == "[?]") ? "clean" : "revert";
    return plan;
}

bool WfxEngine::unregisterRepoAtVirtualPath(
    const std::string& virtualPath,
    DcGitConfig& config,
    const std::string& configFilePath) {
    std::string repoSegment;
    std::string itemSegment;
    splitVirtualPath(virtualPath, &repoSegment, &itemSegment);
    if (repoSegment.empty() || !itemSegment.empty()) {
        return false;
    }
    std::string repoRoot;
    if (!resolveRepoRootByVirtualName(repoSegment, config, &repoRoot)) {
        return false;
    }
    if (!config.removeRepository(repoRoot)) {
        return false;
    }
    return config.saveToFile(configFilePath);
}

} // namespace dcgit
