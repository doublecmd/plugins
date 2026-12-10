#pragma once

#include "GitProcess.h"

#include <string>
#include <vector>

namespace dcgit {

enum class FileGitState {
    Clean,
    Modified,
    Staged,
    StagedAndModified,
    Added,
    Deleted,
    Renamed,
    Untracked,
    Ignored,
    Conflicted
};

struct RepoFileEntry {
    std::string relativePath;
    std::string originalPath;
    std::string indexAndWorktreeCode; // 2-char XY or "??" / "!!"
    FileGitState state = FileGitState::Clean;

    std::string badgeTag() const;
};

struct RepoSummary {
    bool isValidRepo = false;
    std::string worktreeRoot;
    std::string gitDirectory;
    std::string headBranch;
    std::string headOid;
    std::string upstreamBranch;
    int aheadCount = 0;
    int behindCount = 0;
    bool isInitialCommitPending = false;
    bool isDetachedHead = false;
    bool isBisecting = false;
    bool isMerging = false;
    bool isRebasing = false;
    std::vector<RepoFileEntry> dirtyEntries;

    std::string repoDisplayName() const;
    std::string statusBadgeText() const;
};

struct SelectionContext {
    RepoSummary repo;
    std::vector<std::string> absolutePaths;
    std::vector<std::string> relativePaths;
    bool selectionTargetsRepoRoot = false;
    bool hasSingleItem = false;
    bool hasSingleFile = false;
    bool hasTwoFiles = false;
    bool allDirectories = false;

    bool hasUntracked = false;
    bool hasUnstagedChanges = false;
    bool hasStagedChanges = false;
    bool hasTrackedItems = false;
    bool hasConflictedItems = false;
    bool hasRevertableItems = false;
};

struct BranchEntry {
    std::string name;
    std::string upstream;
    std::string shortOid;
    std::string subject;
    bool isCurrent = false;
    bool isRemote = false;
    bool isTag = false;
};

struct StashEntry {
    std::string refName;     // e.g. stash@{0}
    std::string description; // e.g. On main: WIP
};

class GitRepo {
public:
    static RepoSummary inspectRepository(const std::string& pathInsideRepo);

    static SelectionContext analyzeSelection(
        const std::vector<std::string>& selectedPaths,
        const std::string& fallbackActivePanelDir);

    static ProcessResult stagePaths(
        const std::string& worktreeRoot,
        const std::vector<std::string>& relativePaths);

    static ProcessResult unstagePaths(
        const std::string& worktreeRoot,
        const std::vector<std::string>& relativePaths,
        bool isInitialCommitPending);

    static ProcessResult markConflictsResolved(
        const std::string& worktreeRoot,
        const std::vector<std::string>& relativePaths);

    static std::vector<RepoFileEntry> filterRevertableEntries(
        const RepoSummary& repo,
        const std::vector<std::string>& selectedRelativePaths);

    static ProcessResult revertPaths(
        const std::string& worktreeRoot,
        const std::vector<std::string>& relativePaths,
        bool isInitialCommitPending);

    static std::vector<std::string> previewCleanUntracked(
        const std::string& worktreeRoot,
        const std::vector<std::string>& relativePaths,
        bool includeIgnored = false);

    static ProcessResult cleanUntracked(
        const std::string& worktreeRoot,
        const std::vector<std::string>& relativePaths,
        bool includeIgnored = false);

    static ProcessResult removeTrackingKeepLocal(
        const std::string& worktreeRoot,
        const std::vector<std::string>& relativePaths);

    static bool appendIgnorePattern(
        const std::string& ignoreFilePath,
        const std::string& pattern,
        std::string* errorMessage = nullptr);

    static std::vector<BranchEntry> listBranchesAndTags(const std::string& worktreeRoot);

    static ProcessResult switchBranch(
        const std::string& worktreeRoot,
        const std::string& branchOrRef,
        bool createNewBranch,
        bool autoStash);

    static ProcessResult stashSave(
        const std::string& worktreeRoot,
        const std::string& message,
        bool includeUntracked);

    static std::vector<StashEntry> listStashes(const std::string& worktreeRoot);

    static ProcessResult applyOrDropStash(
        const std::string& worktreeRoot,
        const std::string& stashRef,
        const std::string& operation); // "apply", "pop", "drop"

    static ProcessResult bisectAction(
        const std::string& worktreeRoot,
        const std::string& subcommand,
        const std::vector<std::string>& extraArguments = {});

    static std::string extractRevisionToTempFile(
        const std::string& worktreeRoot,
        const std::string& revisionSpec,
        const std::string& relativePath,
        std::string* errorMessage = nullptr);

    static std::string resolveRemoteHttpsBaseUrl(
        const std::string& remoteUrl,
        const std::function<std::string(const std::string&)>& sshHostnameResolver = nullptr);

    static std::string buildWebPermalink(
        const RepoSummary& repo,
        const std::string& relativePath,
        std::string* errorMessage = nullptr);
};

} // namespace dcgit
