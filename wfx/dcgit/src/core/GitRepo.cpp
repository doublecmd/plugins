#include "GitRepo.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace dcgit {

namespace {

namespace fs = std::filesystem;

std::string trimWhitespace(const std::string& text) {
    size_t first = 0;
    while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) {
        ++first;
    }
    size_t last = text.size();
    while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1]))) {
        --last;
    }
    return text.substr(first, last - first);
}

std::string stripTrailingGitSuffix(std::string urlPath) {
    while (!urlPath.empty() && urlPath.back() == '/') {
        urlPath.pop_back();
    }
    if (urlPath.size() > 4 && urlPath.compare(urlPath.size() - 4, 4, ".git") == 0) {
        urlPath.erase(urlPath.size() - 4);
    }
    return urlPath;
}

std::string skipSpaceSeparatedFields(const std::string& record, int spaceCount) {
    size_t position = 0;
    int seenSpaces = 0;
    while (position < record.size() && seenSpaces < spaceCount) {
        if (record[position] == ' ') {
            ++seenSpaces;
        }
        ++position;
    }
    return (seenSpaces == spaceCount) ? record.substr(position) : std::string{};
}

FileGitState classifyPorcelainXY(char indexStatus, char worktreeStatus, bool isUnmerged) {
    if (isUnmerged || indexStatus == 'U' || worktreeStatus == 'U' ||
        (indexStatus == 'A' && worktreeStatus == 'A') ||
        (indexStatus == 'D' && worktreeStatus == 'D')) {
        return FileGitState::Conflicted;
    }
    if (indexStatus == '?' && worktreeStatus == '?') {
        return FileGitState::Untracked;
    }
    if (indexStatus == '!' && worktreeStatus == '!') {
        return FileGitState::Ignored;
    }
    if (indexStatus != '.' && worktreeStatus != '.') {
        return FileGitState::StagedAndModified;
    }
    if (indexStatus == 'R' || indexStatus == 'C') {
        return FileGitState::Renamed;
    }
    if (indexStatus == 'A') {
        return FileGitState::Added;
    }
    if (indexStatus == 'D' || worktreeStatus == 'D') {
        return FileGitState::Deleted;
    }
    if (indexStatus != '.') {
        return FileGitState::Staged;
    }
    if (worktreeStatus != '.') {
        return FileGitState::Modified;
    }
    return FileGitState::Clean;
}

bool pathMatchesOrIsUnderPrefix(const std::string& entryRelativePath, const std::string& selectedRelativePath) {
    if (selectedRelativePath.empty() || selectedRelativePath == ".") {
        return true;
    }
    if (entryRelativePath == selectedRelativePath) {
        return true;
    }
    if (entryRelativePath.size() > selectedRelativePath.size() &&
        entryRelativePath.compare(0, selectedRelativePath.size(), selectedRelativePath) == 0 &&
        entryRelativePath[selectedRelativePath.size()] == '/') {
        return true;
    }
    return false;
}

std::string querySshConfiguredHostname(const std::string& sshAlias) {
    ProcessResult sshConfig = GitProcess::runCapture("", {"ssh", "-G", sshAlias});
    if (!sshConfig.succeeded()) {
        return sshAlias;
    }
    std::istringstream stream(sshConfig.standardOutput);
    std::string line;
    while (std::getline(stream, line)) {
        if (line.compare(0, 9, "hostname ") == 0) {
            std::string resolved = trimWhitespace(line.substr(9));
            if (!resolved.empty()) {
                return resolved;
            }
        }
    }
    return sshAlias;
}

} // namespace

std::string RepoFileEntry::badgeTag() const {
    switch (state) {
    case FileGitState::Conflicted:
        return "[U]";
    case FileGitState::Untracked:
        return "[?]";
    case FileGitState::Ignored:
        return "[!]";
    case FileGitState::StagedAndModified:
        return "[MM]";
    case FileGitState::Added:
        return "[A]";
    case FileGitState::Deleted:
        return "[D]";
    case FileGitState::Renamed:
        return "[R]";
    case FileGitState::Staged:
        return "[S]";
    case FileGitState::Modified:
        return "[M]";
    case FileGitState::Clean:
        break;
    }
    return "[ ]";
}

std::string RepoSummary::repoDisplayName() const {
    if (worktreeRoot.empty()) {
        return {};
    }
    std::error_code ec;
    fs::path rootPath(worktreeRoot);
    std::string baseName = rootPath.filename().string();
    if (baseName.empty()) {
        baseName = rootPath.parent_path().filename().string();
    }
    return baseName.empty() ? worktreeRoot : baseName;
}

std::string RepoSummary::statusBadgeText() const {
    if (!isValidRepo) {
        return "not a git repo";
    }
    std::string label = isDetachedHead
        ? ("HEAD@" + (headOid.size() >= 7 ? headOid.substr(0, 7) : std::string("detached")))
        : (headBranch.empty() ? "HEAD" : headBranch);

    if (!dirtyEntries.empty()) {
        label += " *" + std::to_string(dirtyEntries.size());
    }
    if (aheadCount > 0) {
        label += " +" + std::to_string(aheadCount);
    }
    if (behindCount > 0) {
        label += " -" + std::to_string(behindCount);
    }
    if (isBisecting) {
        label += " [BISECT]";
    } else if (isMerging) {
        label += " [MERGE]";
    } else if (isRebasing) {
        label += " [REBASE]";
    }
    return label;
}

RepoSummary GitRepo::inspectRepository(const std::string& pathInsideRepo) {
    RepoSummary summary;
    if (pathInsideRepo.empty()) {
        return summary;
    }

    std::error_code ec;
    fs::path probePath(pathInsideRepo);
    if (!fs::exists(probePath, ec)) {
        probePath = probePath.parent_path();
    }
    if (!fs::is_directory(probePath, ec)) {
        probePath = probePath.parent_path();
    }
    if (probePath.empty() || !fs::exists(probePath, ec)) {
        return summary;
    }

    ProcessResult revParse = GitProcess::runGitCapture(
        probePath.string(),
        {"rev-parse", "--show-toplevel", "--absolute-git-dir"});
    if (!revParse.succeeded()) {
        return summary;
    }

    std::istringstream lines(revParse.standardOutput);
    std::string topLevelLine;
    std::string gitDirLine;
    if (!std::getline(lines, topLevelLine) || !std::getline(lines, gitDirLine)) {
        return summary;
    }

    fs::path canonicalRoot = fs::weakly_canonical(fs::path(trimWhitespace(topLevelLine)), ec);
    summary.worktreeRoot = ec ? trimWhitespace(topLevelLine) : canonicalRoot.string();
    summary.gitDirectory = trimWhitespace(gitDirLine);
    summary.isValidRepo = !summary.worktreeRoot.empty();
    if (!summary.isValidRepo) {
        return summary;
    }

    fs::path gitDirPath(summary.gitDirectory);
    summary.isBisecting = fs::exists(gitDirPath / "BISECT_START", ec);
    summary.isMerging = fs::exists(gitDirPath / "MERGE_HEAD", ec);
    summary.isRebasing =
        fs::exists(gitDirPath / "rebase-merge", ec) ||
        fs::exists(gitDirPath / "rebase-apply", ec);

    ProcessResult statusResult = GitProcess::runGitCapture(
        summary.worktreeRoot,
        {"--no-optional-locks", "status", "--porcelain=v2", "--branch", "-z", "--untracked-files=normal"});
    if (!statusResult.succeeded()) {
        return summary;
    }

    const std::string& raw = statusResult.standardOutput;
    size_t offset = 0;
    auto readNextToken = [&](std::string& tokenOut) -> bool {
        if (offset >= raw.size()) {
            return false;
        }
        size_t nulPos = raw.find('\0', offset);
        if (nulPos == std::string::npos) {
            tokenOut = raw.substr(offset);
            offset = raw.size();
        } else {
            tokenOut = raw.substr(offset, nulPos - offset);
            offset = nulPos + 1;
        }
        return true;
    };

    std::string token;
    while (readNextToken(token)) {
        if (token.empty()) {
            continue;
        }
        if (token.compare(0, 2, "# ") == 0) {
            if (token.compare(2, 11, "branch.oid ") == 0) {
                summary.headOid = token.substr(13);
                summary.isInitialCommitPending = (summary.headOid == "(initial)");
            } else if (token.compare(2, 12, "branch.head ") == 0) {
                summary.headBranch = token.substr(14);
                summary.isDetachedHead = (summary.headBranch == "(detached)");
            } else if (token.compare(2, 16, "branch.upstream ") == 0) {
                summary.upstreamBranch = token.substr(18);
            } else if (token.compare(2, 10, "branch.ab ") == 0) {
                std::istringstream abStream(token.substr(12));
                std::string plusPart;
                std::string minusPart;
                if (abStream >> plusPart >> minusPart) {
                    summary.aheadCount = std::atoi(plusPart.c_str());
                    summary.behindCount = std::abs(std::atoi(minusPart.c_str()));
                }
            }
            continue;
        }

        if (token.size() >= 4 && token[0] == '1' && token[1] == ' ') {
            RepoFileEntry entry;
            entry.indexAndWorktreeCode = token.substr(2, 2);
            entry.relativePath = skipSpaceSeparatedFields(token, 8);
            entry.state = classifyPorcelainXY(entry.indexAndWorktreeCode[0], entry.indexAndWorktreeCode[1], false);
            summary.dirtyEntries.push_back(std::move(entry));
        } else if (token.size() >= 4 && token[0] == '2' && token[1] == ' ') {
            RepoFileEntry entry;
            entry.indexAndWorktreeCode = token.substr(2, 2);
            entry.relativePath = skipSpaceSeparatedFields(token, 9);
            readNextToken(entry.originalPath);
            entry.state = classifyPorcelainXY(entry.indexAndWorktreeCode[0], entry.indexAndWorktreeCode[1], false);
            summary.dirtyEntries.push_back(std::move(entry));
        } else if (token.size() >= 4 && token[0] == 'u' && token[1] == ' ') {
            RepoFileEntry entry;
            entry.indexAndWorktreeCode = token.substr(2, 2);
            entry.relativePath = skipSpaceSeparatedFields(token, 10);
            entry.state = FileGitState::Conflicted;
            summary.dirtyEntries.push_back(std::move(entry));
        } else if (token.size() > 2 && token[0] == '?' && token[1] == ' ') {
            RepoFileEntry entry;
            entry.indexAndWorktreeCode = "??";
            entry.relativePath = token.substr(2);
            entry.state = FileGitState::Untracked;
            summary.dirtyEntries.push_back(std::move(entry));
        }
    }

    return summary;
}

SelectionContext GitRepo::analyzeSelection(
    const std::vector<std::string>& selectedPaths,
    const std::string& fallbackActivePanelDir) {
    SelectionContext context;
    std::vector<std::string> effectiveInputs;
    for (const auto& pathItem : selectedPaths) {
        std::string trimmed = trimWhitespace(pathItem);
        if (!trimmed.empty()) {
            effectiveInputs.push_back(trimmed);
        }
    }
    if (effectiveInputs.empty() && !fallbackActivePanelDir.empty()) {
        effectiveInputs.push_back(fallbackActivePanelDir);
    }
    if (effectiveInputs.empty()) {
        return context;
    }

    std::error_code ec;
    int regularFileCount = 0;
    int directoryCount = 0;
    for (const auto& input : effectiveInputs) {
        fs::path canonicalPath = fs::weakly_canonical(fs::path(input), ec);
        std::string normalized = ec ? input : canonicalPath.string();
        context.absolutePaths.push_back(normalized);
        if (fs::is_directory(normalized, ec)) {
            ++directoryCount;
        } else {
            ++regularFileCount;
        }
    }

    context.hasSingleItem = (context.absolutePaths.size() == 1);
    context.hasSingleFile = (context.absolutePaths.size() == 1 && regularFileCount == 1);
    context.hasTwoFiles = (context.absolutePaths.size() == 2 && regularFileCount == 2);
    context.allDirectories = (directoryCount > 0 && regularFileCount == 0);

    context.repo = inspectRepository(context.absolutePaths.front());
    if (!context.repo.isValidRepo) {
        return context;
    }

    fs::path rootPath(context.repo.worktreeRoot);
    for (const auto& absolute : context.absolutePaths) {
        fs::path relPath = fs::relative(fs::path(absolute), rootPath, ec);
        std::string relString = ec ? std::string{} : relPath.generic_string();
        if (relString.empty() || relString == ".") {
            context.selectionTargetsRepoRoot = true;
            context.relativePaths.push_back(".");
        } else if (relString.compare(0, 2, "..") != 0) {
            context.relativePaths.push_back(relString);
        }
    }

    if (context.relativePaths.empty()) {
        return context;
    }

    bool anyCleanOrTrackedCandidate = false;
    for (const auto& selectedRel : context.relativePaths) {
        bool matchedDirtyFileExactly = false;
        for (const auto& dirty : context.repo.dirtyEntries) {
            std::string dirtyClean = dirty.relativePath;
            bool dirtyIsUntrackedDir = (!dirtyClean.empty() && dirtyClean.back() == '/');
            if (dirtyIsUntrackedDir) {
                dirtyClean.pop_back();
            }
            bool underSelected = pathMatchesOrIsUnderPrefix(dirtyClean, selectedRel);
            bool insideUntrackedDir = dirtyIsUntrackedDir && pathMatchesOrIsUnderPrefix(selectedRel, dirtyClean);
            if (!underSelected && !insideUntrackedDir) {
                continue;
            }
            if (dirtyClean == selectedRel || insideUntrackedDir) {
                matchedDirtyFileExactly = true;
            }
            if (dirty.state == FileGitState::Untracked) {
                context.hasUntracked = true;
            } else if (dirty.state == FileGitState::Conflicted) {
                context.hasConflictedItems = true;
                context.hasTrackedItems = true;
                context.hasRevertableItems = true;
            } else {
                context.hasTrackedItems = true;
                context.hasRevertableItems = true;
                if (dirty.indexAndWorktreeCode.size() == 2) {
                    if (dirty.indexAndWorktreeCode[0] != '.') {
                        context.hasStagedChanges = true;
                    }
                    if (dirty.indexAndWorktreeCode[1] != '.') {
                        context.hasUnstagedChanges = true;
                    }
                }
            }
        }
        if (!matchedDirtyFileExactly) {
            anyCleanOrTrackedCandidate = true;
        }
    }

    if (anyCleanOrTrackedCandidate && !context.repo.isInitialCommitPending) {
        if (context.selectionTargetsRepoRoot) {
            context.hasTrackedItems = true;
        } else {
            std::vector<std::string> lsArgs = {"ls-files", "--error-unmatch", "--"};
            lsArgs.push_back(context.relativePaths.front());
            ProcessResult trackedProbe = GitProcess::runGitCapture(context.repo.worktreeRoot, lsArgs);
            if (trackedProbe.succeeded()) {
                context.hasTrackedItems = true;
            } else if (context.allDirectories) {
                ProcessResult dirProbe = GitProcess::runGitCapture(
                    context.repo.worktreeRoot,
                    {"ls-files", "--", context.relativePaths.front()});
                if (dirProbe.succeeded() && !trimWhitespace(dirProbe.standardOutput).empty()) {
                    context.hasTrackedItems = true;
                }
            }
        }
    }

    return context;
}

ProcessResult GitRepo::stagePaths(
    const std::string& worktreeRoot,
    const std::vector<std::string>& relativePaths) {
    std::vector<std::string> args = {"add", "--"};
    if (relativePaths.empty()) {
        args.push_back(".");
    } else {
        args.insert(args.end(), relativePaths.begin(), relativePaths.end());
    }
    return GitProcess::runGitCapture(worktreeRoot, args);
}

ProcessResult GitRepo::unstagePaths(
    const std::string& worktreeRoot,
    const std::vector<std::string>& relativePaths,
    bool isInitialCommitPending) {
    std::vector<std::string> args;
    if (isInitialCommitPending) {
        args = {"rm", "-r", "--cached", "--"};
    } else {
        args = {"restore", "--staged", "--"};
    }
    if (relativePaths.empty()) {
        args.push_back(".");
    } else {
        args.insert(args.end(), relativePaths.begin(), relativePaths.end());
    }
    return GitProcess::runGitCapture(worktreeRoot, args);
}

ProcessResult GitRepo::markConflictsResolved(
    const std::string& worktreeRoot,
    const std::vector<std::string>& relativePaths) {
    return stagePaths(worktreeRoot, relativePaths);
}

std::vector<RepoFileEntry> GitRepo::filterRevertableEntries(
    const RepoSummary& repo,
    const std::vector<std::string>& selectedRelativePaths) {
    std::vector<RepoFileEntry> matches;
    for (const auto& entry : repo.dirtyEntries) {
        if (entry.state == FileGitState::Untracked || entry.state == FileGitState::Ignored) {
            continue;
        }
        bool matched = selectedRelativePaths.empty();
        for (const auto& sel : selectedRelativePaths) {
            if (pathMatchesOrIsUnderPrefix(entry.relativePath, sel)) {
                matched = true;
                break;
            }
        }
        if (matched) {
            matches.push_back(entry);
        }
    }
    return matches;
}

ProcessResult GitRepo::revertPaths(
    const std::string& worktreeRoot,
    const std::vector<std::string>& relativePaths,
    bool isInitialCommitPending) {
    if (relativePaths.empty()) {
        return {};
    }
    if (isInitialCommitPending) {
        return unstagePaths(worktreeRoot, relativePaths, true);
    }
    std::vector<std::string> args = {"restore", "--source=HEAD", "--staged", "--worktree", "--"};
    args.insert(args.end(), relativePaths.begin(), relativePaths.end());
    return GitProcess::runGitCapture(worktreeRoot, args);
}

std::vector<std::string> GitRepo::previewCleanUntracked(
    const std::string& worktreeRoot,
    const std::vector<std::string>& relativePaths,
    bool includeIgnored) {
    std::vector<std::string> args = {"clean", "-nd"};
    if (includeIgnored) {
        args.push_back("-x");
    }
    if (!relativePaths.empty()) {
        args.push_back("--");
        args.insert(args.end(), relativePaths.begin(), relativePaths.end());
    }

    ProcessResult preview = GitProcess::runGitCapture(worktreeRoot, args);
    std::vector<std::string> candidates;
    if (!preview.succeeded()) {
        return candidates;
    }

    const std::string prefix = "Would remove ";
    std::istringstream stream(preview.standardOutput);
    std::string line;
    while (std::getline(stream, line)) {
        if (line.compare(0, prefix.size(), prefix) == 0) {
            std::string item = trimWhitespace(line.substr(prefix.size()));
            if (!item.empty()) {
                candidates.push_back(item);
            }
        }
    }
    return candidates;
}

ProcessResult GitRepo::cleanUntracked(
    const std::string& worktreeRoot,
    const std::vector<std::string>& relativePaths,
    bool includeIgnored) {
    std::vector<std::string> args = {"clean", "-fd"};
    if (includeIgnored) {
        args.push_back("-x");
    }
    if (!relativePaths.empty()) {
        args.push_back("--");
        args.insert(args.end(), relativePaths.begin(), relativePaths.end());
    }
    return GitProcess::runGitCapture(worktreeRoot, args);
}

ProcessResult GitRepo::removeTrackingKeepLocal(
    const std::string& worktreeRoot,
    const std::vector<std::string>& relativePaths) {
    std::vector<std::string> args = {"rm", "--cached", "-r", "--"};
    args.insert(args.end(), relativePaths.begin(), relativePaths.end());
    return GitProcess::runGitCapture(worktreeRoot, args);
}

bool GitRepo::appendIgnorePattern(
    const std::string& ignoreFilePath,
    const std::string& pattern,
    std::string* errorMessage) {
    if (ignoreFilePath.empty() || pattern.empty()) {
        if (errorMessage) {
            *errorMessage = "Empty ignore path or pattern";
        }
        return false;
    }

    std::error_code ec;
    fs::path filePath(ignoreFilePath);
    if (filePath.has_parent_path()) {
        fs::create_directories(filePath.parent_path(), ec);
    }

    bool endsWithNewline = true;
    if (fs::exists(filePath, ec)) {
        std::ifstream existing(ignoreFilePath);
        std::string line;
        while (std::getline(existing, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line == pattern) {
                return true; // Already present
            }
        }

        std::ifstream rawIn(ignoreFilePath, std::ios::binary | std::ios::ate);
        if (rawIn && rawIn.tellg() > 0) {
            rawIn.seekg(-1, std::ios::end);
            char lastChar = '\n';
            rawIn.get(lastChar);
            endsWithNewline = (lastChar == '\n');
        }
    }

    std::ofstream output(ignoreFilePath, std::ios::app);
    if (!output) {
        if (errorMessage) {
            *errorMessage = "Cannot write to " + ignoreFilePath;
        }
        return false;
    }
    if (!endsWithNewline) {
        output << '\n';
    }
    output << pattern << '\n';
    return output.good();
}

std::vector<BranchEntry> GitRepo::listBranchesAndTags(const std::string& worktreeRoot) {
    std::vector<BranchEntry> items;
    ProcessResult refs = GitProcess::runGitCapture(
        worktreeRoot,
        {"for-each-ref",
         "--sort=-HEAD",
         "--sort=refname",
         "--format=%(HEAD)\t%(refname)\t%(refname:short)\t%(upstream:short)\t%(objectname:short)\t%(contents:subject)",
         "refs/heads",
         "refs/remotes",
         "refs/tags"});
    if (!refs.succeeded()) {
        return items;
    }

    std::istringstream stream(refs.standardOutput);
    std::string line;
    while (std::getline(stream, line)) {
        if (line.empty()) {
            continue;
        }
        std::vector<std::string> columns;
        std::stringstream rowStream(line);
        std::string col;
        while (std::getline(rowStream, col, '\t')) {
            columns.push_back(col);
        }
        if (columns.size() < 5) {
            continue;
        }
        const std::string& fullRef = columns[1];
        const std::string& shortName = columns[2];
        if (shortName.size() >= 5 && shortName.compare(shortName.size() - 5, 5, "/HEAD") == 0) {
            continue;
        }

        BranchEntry entry;
        entry.isCurrent = (columns[0] == "*");
        entry.name = shortName;
        entry.upstream = columns[3];
        entry.shortOid = columns[4];
        if (columns.size() >= 6) {
            entry.subject = columns[5];
        }
        entry.isRemote = (fullRef.compare(0, 13, "refs/remotes/") == 0);
        entry.isTag = (fullRef.compare(0, 10, "refs/tags/") == 0);
        items.push_back(std::move(entry));
    }
    return items;
}

ProcessResult GitRepo::switchBranch(
    const std::string& worktreeRoot,
    const std::string& branchOrRef,
    bool createNewBranch,
    bool autoStash) {
    std::vector<std::string> args = {"checkout"};
    if (autoStash) {
        // git checkout/switch supports --autostash on rebase/merge, for branch switching we run stash/pop or checkout -b
    }
    bool stashed = false;
    if (autoStash) {
        RepoSummary before = inspectRepository(worktreeRoot);
        bool hasTrackedDirty = false;
        for (const auto& entry : before.dirtyEntries) {
            if (entry.state != FileGitState::Untracked && entry.state != FileGitState::Ignored) {
                hasTrackedDirty = true;
                break;
            }
        }
        if (hasTrackedDirty) {
            ProcessResult stashRes = stashSave(worktreeRoot, "dcgit autostash before switch", false);
            stashed = stashRes.succeeded();
        }
    }

    if (createNewBranch) {
        args.push_back("-b");
    }
    args.push_back(branchOrRef);
    ProcessResult switchRes = GitProcess::runGitCapture(worktreeRoot, args);

    if (stashed) {
        ProcessResult popRes = applyOrDropStash(worktreeRoot, "stash@{0}", "pop");
        if (!popRes.succeeded()) {
            switchRes.standardError += "\n(Note: autostash remained in stash@{0}: " + popRes.standardError + ")";
        }
    }
    return switchRes;
}

ProcessResult GitRepo::stashSave(
    const std::string& worktreeRoot,
    const std::string& message,
    bool includeUntracked) {
    std::vector<std::string> args = {"stash", "push"};
    if (includeUntracked) {
        args.push_back("--include-untracked");
    }
    if (!trimWhitespace(message).empty()) {
        args.push_back("-m");
        args.push_back(trimWhitespace(message));
    }
    return GitProcess::runGitCapture(worktreeRoot, args);
}

std::vector<StashEntry> GitRepo::listStashes(const std::string& worktreeRoot) {
    std::vector<StashEntry> stashes;
    ProcessResult res = GitProcess::runGitCapture(
        worktreeRoot,
        {"stash", "list", "--format=%gd\t%gs"});
    if (!res.succeeded()) {
        return stashes;
    }

    std::istringstream stream(res.standardOutput);
    std::string line;
    while (std::getline(stream, line)) {
        size_t tabPos = line.find('\t');
        if (tabPos == std::string::npos) {
            continue;
        }
        StashEntry entry;
        entry.refName = line.substr(0, tabPos);
        entry.description = line.substr(tabPos + 1);
        stashes.push_back(std::move(entry));
    }
    return stashes;
}

ProcessResult GitRepo::applyOrDropStash(
    const std::string& worktreeRoot,
    const std::string& stashRef,
    const std::string& operation) {
    return GitProcess::runGitCapture(worktreeRoot, {"stash", operation, stashRef});
}

ProcessResult GitRepo::bisectAction(
    const std::string& worktreeRoot,
    const std::string& subcommand,
    const std::vector<std::string>& extraArguments) {
    std::vector<std::string> args = {"bisect", subcommand};
    args.insert(args.end(), extraArguments.begin(), extraArguments.end());
    return GitProcess::runGitCapture(worktreeRoot, args);
}

std::string GitRepo::extractRevisionToTempFile(
    const std::string& worktreeRoot,
    const std::string& revisionSpec,
    const std::string& relativePath,
    std::string* errorMessage) {
    ProcessResult blob = GitProcess::runGitCapture(
        worktreeRoot,
        {"show", revisionSpec + ":" + relativePath});
    if (!blob.succeeded()) {
        if (errorMessage) {
            *errorMessage = trimWhitespace(blob.standardError);
        }
        return {};
    }

    fs::path relPath(relativePath);
    std::string safeLabel = revisionSpec;
    std::replace(safeLabel.begin(), safeLabel.end(), '/', '_');
    std::replace(safeLabel.begin(), safeLabel.end(), '~', '_');
    std::replace(safeLabel.begin(), safeLabel.end(), '^', '_');

    std::string fileName = relPath.filename().string();
    std::string templateStr = "/tmp/dcgit_" + safeLabel + "_XXXXXX_" + fileName;
    std::vector<char> mutableTemplate(templateStr.begin(), templateStr.end());
    mutableTemplate.push_back('\0');

    int suffixLen = static_cast<int>(fileName.size() + 1);
    int tempFd = mkstemps(mutableTemplate.data(), suffixLen);
    if (tempFd < 0) {
        if (errorMessage) {
            *errorMessage = "Failed to create temporary file in /tmp";
        }
        return {};
    }

    const char* dataPtr = blob.standardOutput.data();
    size_t remaining = blob.standardOutput.size();
    while (remaining > 0) {
        ssize_t written = write(tempFd, dataPtr, remaining);
        if (written <= 0) {
            close(tempFd);
            unlink(mutableTemplate.data());
            if (errorMessage) {
                *errorMessage = "Failed to write temporary revision file";
            }
            return {};
        }
        dataPtr += written;
        remaining -= static_cast<size_t>(written);
    }
    close(tempFd);
    return std::string(mutableTemplate.data());
}

std::string GitRepo::resolveRemoteHttpsBaseUrl(
    const std::string& remoteUrl,
    const std::function<std::string(const std::string&)>& sshHostnameResolver) {
    std::string trimmed = trimWhitespace(remoteUrl);
    if (trimmed.empty()) {
        return {};
    }

    auto resolveHost = [&](const std::string& host) -> std::string {
        if (sshHostnameResolver) {
            return sshHostnameResolver(host);
        }
        return querySshConfiguredHostname(host);
    };

    if (trimmed.compare(0, 8, "https://") == 0 || trimmed.compare(0, 7, "http://") == 0) {
        size_t schemeEnd = trimmed.find("://") + 3;
        size_t slashPos = trimmed.find('/', schemeEnd);
        if (slashPos == std::string::npos) {
            return {};
        }
        std::string hostPart = trimmed.substr(schemeEnd, slashPos - schemeEnd);
        size_t atPos = hostPart.rfind('@');
        if (atPos != std::string::npos) {
            hostPart = hostPart.substr(atPos + 1);
        }
        std::string repoPath = stripTrailingGitSuffix(trimmed.substr(slashPos + 1));
        return trimmed.substr(0, schemeEnd) + hostPart + "/" + repoPath;
    }

    if (trimmed.compare(0, 6, "ssh://") == 0) {
        std::string remainder = trimmed.substr(6);
        size_t slashPos = remainder.find('/');
        if (slashPos == std::string::npos) {
            return {};
        }
        std::string authority = remainder.substr(0, slashPos);
        size_t atPos = authority.rfind('@');
        if (atPos != std::string::npos) {
            authority = authority.substr(atPos + 1);
        }
        size_t colonPort = authority.find(':');
        if (colonPort != std::string::npos) {
            authority = authority.substr(0, colonPort);
        }
        std::string resolvedHost = resolveHost(authority);
        std::string repoPath = stripTrailingGitSuffix(remainder.substr(slashPos + 1));
        return "https://" + resolvedHost + "/" + repoPath;
    }

    // SCP-like SSH syntax: [user@]host:namespace/project[.git]
    size_t colonPos = trimmed.find(':');
    size_t firstSlash = trimmed.find('/');
    if (colonPos != std::string::npos && (firstSlash == std::string::npos || colonPos < firstSlash)) {
        std::string hostPart = trimmed.substr(0, colonPos);
        size_t atPos = hostPart.rfind('@');
        if (atPos != std::string::npos) {
            hostPart = hostPart.substr(atPos + 1);
        }
        std::string resolvedHost = resolveHost(hostPart);
        std::string repoPath = stripTrailingGitSuffix(trimmed.substr(colonPos + 1));
        while (!repoPath.empty() && repoPath.front() == '/') {
            repoPath.erase(repoPath.begin());
        }
        if (!resolvedHost.empty() && !repoPath.empty()) {
            return "https://" + resolvedHost + "/" + repoPath;
        }
    }

    return {};
}

std::string GitRepo::buildWebPermalink(
    const RepoSummary& repo,
    const std::string& relativePath,
    std::string* errorMessage) {
    if (!repo.isValidRepo || repo.isInitialCommitPending || repo.headOid.empty()) {
        if (errorMessage) {
            *errorMessage = "Repository does not have a committed HEAD revision yet";
        }
        return {};
    }

    ProcessResult remoteRes = GitProcess::runGitCapture(
        repo.worktreeRoot,
        {"remote", "get-url", "origin"});
    std::string remoteUrl;
    if (remoteRes.succeeded()) {
        remoteUrl = trimWhitespace(remoteRes.standardOutput);
    } else {
        ProcessResult listRemotes = GitProcess::runGitCapture(repo.worktreeRoot, {"remote"});
        if (listRemotes.succeeded()) {
            std::istringstream stream(listRemotes.standardOutput);
            std::string firstRemote;
            if (std::getline(stream, firstRemote) && !trimWhitespace(firstRemote).empty()) {
                ProcessResult fallbackUrl = GitProcess::runGitCapture(
                    repo.worktreeRoot,
                    {"remote", "get-url", trimWhitespace(firstRemote)});
                if (fallbackUrl.succeeded()) {
                    remoteUrl = trimWhitespace(fallbackUrl.standardOutput);
                }
            }
        }
    }

    if (remoteUrl.empty()) {
        if (errorMessage) {
            *errorMessage = "No git remote URL configured for this repository";
        }
        return {};
    }

    std::string baseHttps = resolveRemoteHttpsBaseUrl(remoteUrl);
    if (baseHttps.empty()) {
        if (errorMessage) {
            *errorMessage = "Could not map remote URL to HTTPS: " + remoteUrl;
        }
        return {};
    }

    bool isGitLabHost = (baseHttps.find("gitlab") != std::string::npos);
    std::string treePrefix = isGitLabHost ? "/-/tree/" : "/tree/";
    std::string blobPrefix = isGitLabHost ? "/-/blob/" : "/blob/";

    if (relativePath.empty() || relativePath == ".") {
        return baseHttps + treePrefix + repo.headOid;
    }

    std::error_code ec;
    bool isDir = fs::is_directory(fs::path(repo.worktreeRoot) / relativePath, ec);
    return baseHttps + (isDir ? treePrefix : blobPrefix) + repo.headOid + "/" + relativePath;
}

} // namespace dcgit
