#include "MenuModel.h"

#include "GitProcess.h"

#include <filesystem>
#include <sstream>

namespace dcgit {

namespace {

namespace fs = std::filesystem;

std::string jsonEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char ch : text) {
        switch (ch) {
        case '\\':
            out += "\\\\";
            break;
        case '"':
            out += "\\\"";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out.push_back(ch);
            break;
        }
    }
    return out;
}

void serializeNodesJson(std::ostringstream& out, const std::vector<MenuNode>& nodes, int indentSpaces) {
    std::string indent(static_cast<size_t>(indentSpaces), ' ');
    std::string childIndent(static_cast<size_t>(indentSpaces + 2), ' ');
    out << "[\n";
    for (size_t index = 0; index < nodes.size(); ++index) {
        const MenuNode& node = nodes[index];
        out << childIndent << "{";
        out << "\"id\":\"" << jsonEscape(node.actionId) << "\",";
        out << "\"label\":\"" << jsonEscape(node.label) << "\",";
        out << "\"icon\":\"" << jsonEscape(node.iconName) << "\",";
        out << "\"separator\":" << (node.isSeparator ? "true" : "false");
        if (!node.children.empty()) {
            out << ",\"children\":";
            serializeNodesJson(out, node.children, indentSpaces + 2);
        }
        out << "}" << (index + 1 < nodes.size() ? "," : "") << "\n";
    }
    out << indent << "]";
}

std::vector<std::string> expandToolCommandTokens(
    const std::string& templateCommand,
    const DcGitConfig& config,
    const std::string& repoRoot,
    const std::string& absoluteFile1,
    const std::string& absoluteFile2,
    const std::string& relativePath,
    bool omitFollowForDirectory = false) {
    std::vector<std::string> rawTokens = GitProcess::splitCommandTemplate(templateCommand);
    std::vector<std::string> expanded;
    for (const auto& token : rawTokens) {
        if (token == "{terminal}") {
            std::vector<std::string> termTokens = GitProcess::splitCommandTemplate(config.terminalTool);
            expanded.insert(expanded.end(), termTokens.begin(), termTokens.end());
            continue;
        }
        if (omitFollowForDirectory && token == "--follow") {
            continue;
        }
        if (token == "{relpath}") {
            if (!relativePath.empty() && relativePath != ".") {
                expanded.push_back(relativePath);
            } else if (!expanded.empty() && expanded.back() == "--") {
                expanded.pop_back();
            }
            continue;
        }
        if (token == "{file}" || token == "{file1}") {
            if (!absoluteFile1.empty()) {
                expanded.push_back(absoluteFile1);
            }
            continue;
        }
        if (token == "{file2}") {
            if (!absoluteFile2.empty()) {
                expanded.push_back(absoluteFile2);
            }
            continue;
        }
        if (token == "{repo}") {
            if (!repoRoot.empty()) {
                expanded.push_back(repoRoot);
            }
            continue;
        }
        expanded.push_back(token);
    }
    return expanded;
}

std::string extractFirstBinaryFromTemplate(const std::string& cmdTemplate) {
    std::vector<std::string> tokens = GitProcess::splitCommandTemplate(cmdTemplate);
    return tokens.empty() ? std::string{} : tokens.front();
}

ActionResolution makeError(const std::string& title, const std::string& details) {
    ActionResolution res;
    res.kind = ActionUiKind::ShowError;
    res.title = title;
    res.message = details.empty() ? "Command failed." : details;
    return res;
}

std::vector<MenuNode> buildIgnoreSubmenu(const SelectionContext& context) {
    std::vector<MenuNode> items;
    if (context.relativePaths.empty() || context.selectionTargetsRepoRoot) {
        return items;
    }

    fs::path relPath(context.relativePaths.front());
    std::string fileName = relPath.filename().string();
    std::string extension = relPath.extension().string();
    std::string parentRel = relPath.parent_path().generic_string();

    std::vector<std::pair<std::string, std::string>> candidatePatterns;
    if (!fileName.empty()) {
        std::string exactPattern = context.allDirectories ? (fileName + "/") : fileName;
        candidatePatterns.emplace_back(exactPattern, exactPattern);
    }
    if (!context.allDirectories && !extension.empty() && extension != ".") {
        std::string wildcard = "*" + extension;
        candidatePatterns.emplace_back(wildcard, wildcard);
    }
    if (!parentRel.empty() && parentRel != ".") {
        std::string dirPattern = "/" + parentRel + "/";
        candidatePatterns.emplace_back(dirPattern, dirPattern);
    }

    for (const auto& [displayPattern, rulePattern] : candidatePatterns) {
        MenuNode rootItem;
        rootItem.actionId = "ignore:root:" + rulePattern;
        rootItem.label = "'" + displayPattern + "' in root .gitignore";
        rootItem.iconName = "list-remove";
        items.push_back(std::move(rootItem));

        if (!parentRel.empty() && parentRel != ".") {
            MenuNode localItem;
            localItem.actionId = "ignore:local:" + parentRel + ":" + rulePattern;
            localItem.label = "'" + displayPattern + "' in " + parentRel + "/.gitignore";
            localItem.iconName = "list-remove";
            items.push_back(std::move(localItem));
        }

        MenuNode excludeItem;
        excludeItem.actionId = "ignore:exclude:" + rulePattern;
        excludeItem.label = "'" + displayPattern + "' in .git/info/exclude (local only)";
        excludeItem.iconName = "list-remove";
        items.push_back(std::move(excludeItem));

        items.push_back(MenuNode::separator());
    }
    if (!items.empty() && items.back().isSeparator) {
        items.pop_back();
    }
    return items;
}

} // namespace

std::string MenuModel::headerTitleForContext(const SelectionContext& context) {
    if (!context.repo.isValidRepo) {
        return "dcgit (Not inside a Git repository)";
    }
    return context.repo.repoDisplayName() + " [" + context.repo.statusBadgeText() + "]";
}

std::vector<MenuNode> MenuModel::buildContextMenu(const SelectionContext& context) {
    std::vector<MenuNode> menu;

    if (!context.repo.isValidRepo) {
        if (context.hasTwoFiles) {
            MenuNode diffTwo;
            diffTwo.actionId = "diff_two";
            diffTwo.label = "Diff Selected Files";
            diffTwo.iconName = "document-properties";
            menu.push_back(std::move(diffTwo));
            menu.push_back(MenuNode::separator());
        }
        MenuNode settings;
        settings.actionId = "settings";
        settings.label = "Settings...";
        settings.iconName = "preferences-system";
        menu.push_back(std::move(settings));
        return menu;
    }

    // Bisect active banner actions at top (just like TortoiseGit)
    if (context.repo.isBisecting) {
        MenuNode good{"bisect:good", "Bisect Good", "dialog-ok-apply", false, false, {}};
        MenuNode bad{"bisect:bad", "Bisect Bad", "dialog-error", false, false, {}};
        MenuNode skip{"bisect:skip", "Bisect Skip", "media-skip-forward", false, false, {}};
        MenuNode reset{"bisect:reset", "Bisect Reset", "edit-undo", false, false, {}};
        menu.push_back(std::move(good));
        menu.push_back(std::move(bad));
        menu.push_back(std::move(skip));
        menu.push_back(std::move(reset));
        menu.push_back(MenuNode::separator());
    }

    // Diff & Conflict resolution section
    if (context.hasTwoFiles) {
        menu.push_back({"diff_two", "Diff Selected Files", "text-x-patch", false, false, {}});
    } else if (context.hasUnstagedChanges || context.hasStagedChanges || context.allDirectories) {
        menu.push_back({"diff", "Diff", "text-x-patch", false, false, {}});
    }

    if (context.hasTrackedItems && !context.repo.isInitialCommitPending) {
        menu.push_back({"diff_prev", "Diff with Previous Version (HEAD~1)", "text-x-patch", false, false, {}});
    }

    if (context.hasConflictedItems) {
        menu.push_back({"edit_conflicts", "Edit Conflicts...", "dialog-warning", false, false, {}});
        menu.push_back({"mark_resolved", "Mark as Resolved", "dialog-ok-apply", false, false, {}});
    }

    // Commit / History / Blame section
    if (!menu.empty() && !menu.back().isSeparator) {
        menu.push_back(MenuNode::separator());
    }

    menu.push_back({"commit", "Git Commit...", "vcs-commit", false, false, {}});
    menu.push_back({"log", "Show Log", "view-history", false, false, {}});
    menu.push_back({"graph", "Revision Graph", "network-wired", false, false, {}});
    if (context.hasSingleFile && context.hasTrackedItems) {
        menu.push_back({"blame", "Blame", "document-preview", false, false, {}});
    }

    // Working tree & index mutations
    menu.push_back(MenuNode::separator());

    if (context.hasUntracked || context.hasUnstagedChanges) {
        menu.push_back({"stage", "Add / Stage", "list-add", false, false, {}});
    }
    if (context.hasStagedChanges) {
        menu.push_back({"unstage", "Unstage", "edit-undo", false, false, {}});
    }
    if (context.hasRevertableItems) {
        menu.push_back({"revert", "Revert (Discard Changes)...", "document-revert", false, false, {}});
    }
    if (context.hasUntracked || context.allDirectories) {
        menu.push_back({"clean", "Clean Up (Untracked)...", "edit-clear", false, false, {}});
    }
    if (context.hasTrackedItems && !context.selectionTargetsRepoRoot) {
        menu.push_back({"rm_cached", "Delete (Keep Local)...", "edit-delete", false, false, {}});
    }

    std::vector<MenuNode> ignoreChildren = buildIgnoreSubmenu(context);
    if (!ignoreChildren.empty()) {
        MenuNode ignoreSub;
        ignoreSub.actionId = "submenu_ignore";
        ignoreSub.label = "Add to Ignore List";
        ignoreSub.iconName = "list-remove";
        ignoreSub.children = std::move(ignoreChildren);
        menu.push_back(std::move(ignoreSub));
    }

    // Branch / Stash / Remote synchronization
    menu.push_back(MenuNode::separator());

    menu.push_back({"switch_branch", "Switch / Create Branch...", "vcs-branch", false, false, {}});

    MenuNode stashMenu;
    stashMenu.actionId = "submenu_stash";
    stashMenu.label = "Stash";
    stashMenu.iconName = "folder-tar";
    stashMenu.children.push_back({"stash_save", "Stash Save...", "document-save", false, false, {}});
    stashMenu.children.push_back({"stash_list", "Stash List (Pop / Apply / Diff)...", "view-list-tree", false, false, {}});
    menu.push_back(std::move(stashMenu));

    menu.push_back({"pull", "Pull...", "vcs-pull", false, false, {}});
    menu.push_back({"push", "Push...", "vcs-push", false, false, {}});
    menu.push_back({"fetch", "Fetch...", "vcs-update-required", false, false, {}});

    // Copy info & Bisect start
    menu.push_back(MenuNode::separator());

    MenuNode copyMenu;
    copyMenu.actionId = "submenu_copy";
    copyMenu.label = "Copy Git Info";
    copyMenu.iconName = "edit-copy";
    if (!context.relativePaths.empty() && !context.selectionTargetsRepoRoot) {
        copyMenu.children.push_back({"copy_relpath", "Copy Repo-Relative Path", "edit-copy", false, false, {}});
    }
    if (!context.repo.isInitialCommitPending) {
        copyMenu.children.push_back({"copy_sha_short", "Copy Short HEAD SHA", "edit-copy", false, false, {}});
        copyMenu.children.push_back({"copy_sha_full", "Copy Full HEAD SHA", "edit-copy", false, false, {}});
        copyMenu.children.push_back({"copy_permalink", "Copy Web Permalink (GitHub / GitLab)", "insert-link", false, false, {}});
    }
    if (!copyMenu.children.empty()) {
        menu.push_back(std::move(copyMenu));
    }

    if (!context.repo.isBisecting && !context.repo.isInitialCommitPending) {
        MenuNode bisectSub;
        bisectSub.actionId = "submenu_bisect";
        bisectSub.label = "Bisect";
        bisectSub.iconName = "system-search";
        bisectSub.children.push_back({"bisect:start", "Bisect Start", "media-playback-start", false, false, {}});
        menu.push_back(std::move(bisectSub));
    }

    menu.push_back({"settings", "Settings...", "preferences-system", false, false, {}});
    return menu;
}

std::string MenuModel::serializeToJson(
    const SelectionContext& context,
    const std::vector<MenuNode>& menuTree) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"valid_repo\": " << (context.repo.isValidRepo ? "true" : "false") << ",\n";
    out << "  \"header\": \"" << jsonEscape(headerTitleForContext(context)) << "\",\n";
    out << "  \"worktree_root\": \"" << jsonEscape(context.repo.worktreeRoot) << "\",\n";
    out << "  \"branch\": \"" << jsonEscape(context.repo.headBranch) << "\",\n";
    out << "  \"items\": ";
    serializeNodesJson(out, menuTree, 2);
    out << "\n}\n";
    return out.str();
}

bool MenuModel::launchDiffForSingleFile(
    const std::string& worktreeRoot,
    const std::string& relativePath,
    const std::string& revisionSpec,
    const DcGitConfig& config,
    std::string* errorMessage) {
    if (config.diffTool.empty()) {
        if (errorMessage) {
            *errorMessage = "No Diff tool configured. Open Git -> Settings to select one (e.g. meld or kdiff3).";
        }
        return false;
    }

    std::string workingFile = (fs::path(worktreeRoot) / relativePath).string();
    std::string baseTempFile = GitRepo::extractRevisionToTempFile(worktreeRoot, revisionSpec, relativePath, errorMessage);
    if (baseTempFile.empty()) {
        return false;
    }

    std::vector<std::string> tokens = expandToolCommandTokens(
        config.diffTool,
        config,
        worktreeRoot,
        baseTempFile,
        workingFile,
        relativePath);
    if (tokens.size() == 1) {
        tokens.push_back(baseTempFile);
        tokens.push_back(workingFile);
    }
    return GitProcess::spawnDetached(worktreeRoot, tokens, errorMessage);
}

bool MenuModel::launchStashDiff(
    const std::string& worktreeRoot,
    const std::string& stashRef,
    const DcGitConfig& config,
    std::string* errorMessage) {
    std::string diffBinary = extractFirstBinaryFromTemplate(config.diffTool);
    if (diffBinary.empty()) {
        if (errorMessage) {
            *errorMessage = "No Diff tool configured.";
        }
        return false;
    }
    return GitProcess::spawnDetached(
        worktreeRoot,
        {"git", "difftool", "-y", "--dir-diff", "--tool=" + diffBinary, stashRef + "^1", stashRef},
        errorMessage);
}

ActionResolution MenuModel::executeOrRouteAction(
    const std::string& actionId,
    const SelectionContext& context,
    const DcGitConfig& config) {
    ActionResolution res;

    if (actionId == "settings") {
        res.kind = ActionUiKind::OpenSettingsDialog;
        return res;
    }
    if (actionId == "revert") {
        res.kind = ActionUiKind::OpenRevertDialog;
        return res;
    }
    if (actionId == "clean") {
        res.kind = ActionUiKind::OpenCleanDialog;
        return res;
    }
    if (actionId == "rm_cached") {
        res.kind = ActionUiKind::OpenRemoveTrackingDialog;
        return res;
    }
    if (actionId == "switch_branch") {
        res.kind = ActionUiKind::OpenSwitchBranchDialog;
        return res;
    }
    if (actionId == "stash_save") {
        res.kind = ActionUiKind::OpenStashSaveDialog;
        return res;
    }
    if (actionId == "stash_list") {
        res.kind = ActionUiKind::OpenStashListDialog;
        return res;
    }
    if (actionId == "pull") {
        res.kind = ActionUiKind::OpenStreamingGitDialog;
        res.title = "Git Pull";
        res.streamingGitArgs = {"pull", "--progress"};
        return res;
    }
    if (actionId == "push") {
        res.kind = ActionUiKind::OpenStreamingGitDialog;
        res.title = "Git Push";
        res.streamingGitArgs = {"push", "--progress"};
        return res;
    }
    if (actionId == "fetch") {
        res.kind = ActionUiKind::OpenStreamingGitDialog;
        res.title = "Git Fetch";
        res.streamingGitArgs = {"fetch", "--all", "--prune", "--progress"};
        return res;
    }

    if (actionId == "diff_two") {
        if (context.absolutePaths.size() < 2) {
            return makeError("Diff", "Select two files to compare.");
        }
        if (config.diffTool.empty()) {
            return makeError("Diff", "No Diff tool configured in Settings.");
        }
        std::vector<std::string> tokens = expandToolCommandTokens(
            config.diffTool,
            config,
            context.repo.worktreeRoot,
            context.absolutePaths[0],
            context.absolutePaths[1],
            "");
        if (tokens.size() == 1) {
            tokens.push_back(context.absolutePaths[0]);
            tokens.push_back(context.absolutePaths[1]);
        }
        std::string err;
        if (!GitProcess::spawnDetached("", tokens, &err)) {
            return makeError("Diff", err);
        }
        return res;
    }

    if (!context.repo.isValidRepo) {
        return makeError("dcgit", "Selected path is not inside a Git repository.");
    }

    const std::string& root = context.repo.worktreeRoot;
    const std::string primaryRel = context.relativePaths.empty() ? "." : context.relativePaths.front();
    const std::string primaryAbs = context.absolutePaths.empty() ? root : context.absolutePaths.front();

    if (actionId == "diff" || actionId == "diff_prev") {
        std::string rev = (actionId == "diff_prev") ? "HEAD~1" : "HEAD";
        std::string err;
        if (context.hasSingleFile && primaryRel != ".") {
            if (!launchDiffForSingleFile(root, primaryRel, rev, config, &err)) {
                return makeError("Diff", err);
            }
            return res;
        }
        std::string diffBin = extractFirstBinaryFromTemplate(config.diffTool);
        if (diffBin.empty()) {
            return makeError("Diff", "No Diff tool configured in Settings.");
        }
        std::vector<std::string> args = {"git", "difftool", "-y", "--dir-diff", "--tool=" + diffBin, rev, "--"};
        for (const auto& rel : context.relativePaths) {
            if (rel != ".") {
                args.push_back(rel);
            }
        }
        if (args.back() == "--") {
            args.pop_back();
        }
        if (!GitProcess::spawnDetached(root, args, &err)) {
            return makeError("Diff", err);
        }
        return res;
    }

    if (actionId == "edit_conflicts") {
        if (config.mergeTool.empty()) {
            return makeError("Edit Conflicts", "No Merge tool configured in Settings.");
        }
        std::vector<std::string> args = {"git", "mergetool", "-y", "--tool=" + config.mergeTool, "--"};
        for (const auto& rel : context.relativePaths) {
            if (rel != ".") {
                args.push_back(rel);
            }
        }
        std::string err;
        if (!GitProcess::spawnDetached(root, args, &err)) {
            return makeError("Edit Conflicts", err);
        }
        return res;
    }

    if (actionId == "commit" || actionId == "log" || actionId == "graph" || actionId == "blame") {
        std::string tmpl;
        std::string label;
        if (actionId == "commit") { tmpl = config.commitTool; label = "Commit"; }
        else if (actionId == "log") { tmpl = config.logTool; label = "Show Log"; }
        else if (actionId == "graph") { tmpl = config.graphTool; label = "Revision Graph"; }
        else { tmpl = config.blameTool; label = "Blame"; }

        if (tmpl.empty()) {
            return makeError(label, "No " + label + " tool configured. Open Git -> Settings to choose one.");
        }
        bool omitFollow = !context.hasSingleFile || primaryRel == ".";
        std::vector<std::string> tokens = expandToolCommandTokens(
            tmpl, config, root, primaryAbs, "", primaryRel, omitFollow);
        std::string err;
        if (!GitProcess::spawnDetached(root, tokens, &err)) {
            return makeError(label, err);
        }
        return res;
    }

    if (actionId == "stage") {
        ProcessResult stageRes = GitRepo::stagePaths(root, context.relativePaths);
        if (!stageRes.succeeded()) {
            return makeError("Git Add", stageRes.standardError);
        }
        return res;
    }

    if (actionId == "unstage") {
        ProcessResult unstageRes = GitRepo::unstagePaths(
            root, context.relativePaths, context.repo.isInitialCommitPending);
        if (!unstageRes.succeeded()) {
            return makeError("Git Unstage", unstageRes.standardError);
        }
        return res;
    }

    if (actionId == "mark_resolved") {
        ProcessResult resolveRes = GitRepo::markConflictsResolved(root, context.relativePaths);
        if (!resolveRes.succeeded()) {
            return makeError("Mark Resolved", resolveRes.standardError);
        }
        return res;
    }

    if (actionId.compare(0, 7, "ignore:") == 0) {
        std::string remainder = actionId.substr(7);
        std::string targetFile;
        std::string pattern;
        if (remainder.compare(0, 5, "root:") == 0) {
            targetFile = (fs::path(root) / ".gitignore").string();
            pattern = remainder.substr(5);
        } else if (remainder.compare(0, 8, "exclude:") == 0) {
            targetFile = (fs::path(context.repo.gitDirectory) / "info" / "exclude").string();
            pattern = remainder.substr(8);
        } else if (remainder.compare(0, 6, "local:") == 0) {
            std::string sub = remainder.substr(6);
            size_t colonPos = sub.find(':');
            if (colonPos != std::string::npos) {
                std::string parentRel = sub.substr(0, colonPos);
                pattern = sub.substr(colonPos + 1);
                targetFile = (fs::path(root) / parentRel / ".gitignore").string();
            }
        }
        std::string err;
        if (!GitRepo::appendIgnorePattern(targetFile, pattern, &err)) {
            return makeError("Add to Ignore List", err);
        }
        return res;
    }

    if (actionId.compare(0, 7, "bisect:") == 0) {
        std::string subcmd = actionId.substr(7);
        ProcessResult bisectRes = GitRepo::bisectAction(root, subcmd);
        if (!bisectRes.succeeded()) {
            return makeError("Git Bisect", bisectRes.standardError);
        }
        if (!bisectRes.standardOutput.empty()) {
            res.kind = ActionUiKind::ShowMessage;
            res.title = "Git Bisect";
            res.message = bisectRes.standardOutput;
        }
        return res;
    }

    if (actionId == "copy_relpath") {
        res.kind = ActionUiKind::CopyToClipboard;
        res.clipboardText = primaryRel;
        return res;
    }
    if (actionId == "copy_sha_short") {
        res.kind = ActionUiKind::CopyToClipboard;
        res.clipboardText = context.repo.headOid.size() > 8
            ? context.repo.headOid.substr(0, 8)
            : context.repo.headOid;
        return res;
    }
    if (actionId == "copy_sha_full") {
        res.kind = ActionUiKind::CopyToClipboard;
        res.clipboardText = context.repo.headOid;
        return res;
    }
    if (actionId == "copy_permalink") {
        std::string err;
        std::string url = GitRepo::buildWebPermalink(context.repo, primaryRel, &err);
        if (url.empty()) {
            return makeError("Copy Permalink", err);
        }
        res.kind = ActionUiKind::CopyToClipboard;
        res.clipboardText = url;
        return res;
    }

    return makeError("dcgit", "Unknown action: " + actionId);
}

} // namespace dcgit
