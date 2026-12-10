#pragma once

#include "DcGitConfig.h"
#include "GitRepo.h"

#include <string>
#include <vector>

namespace dcgit {

struct MenuNode {
    std::string actionId;
    std::string label;
    std::string iconName;
    bool isSeparator = false;
    bool isHeader = false;
    std::vector<MenuNode> children;

    static MenuNode separator() {
        MenuNode node;
        node.isSeparator = true;
        node.label = "-";
        return node;
    }
};

enum class ActionUiKind {
    Completed,
    CopyToClipboard,
    ShowMessage,
    ShowError,
    OpenSettingsDialog,
    OpenRevertDialog,
    OpenCleanDialog,
    OpenRemoveTrackingDialog,
    OpenSwitchBranchDialog,
    OpenStashSaveDialog,
    OpenStashListDialog,
    OpenStreamingGitDialog
};

struct ActionResolution {
    ActionUiKind kind = ActionUiKind::Completed;
    std::string title;
    std::string message;
    std::string clipboardText;
    std::vector<std::string> streamingGitArgs;
};

class MenuModel {
public:
    static std::string headerTitleForContext(const SelectionContext& context);

    static std::vector<MenuNode> buildContextMenu(const SelectionContext& context);

    static std::string serializeToJson(
        const SelectionContext& context,
        const std::vector<MenuNode>& menuTree);

    static ActionResolution executeOrRouteAction(
        const std::string& actionId,
        const SelectionContext& context,
        const DcGitConfig& config);

    static bool launchDiffForSingleFile(
        const std::string& worktreeRoot,
        const std::string& relativePath,
        const std::string& revisionSpec,
        const DcGitConfig& config,
        std::string* errorMessage = nullptr);

    static bool launchStashDiff(
        const std::string& worktreeRoot,
        const std::string& stashRef,
        const DcGitConfig& config,
        std::string* errorMessage = nullptr);
};

} // namespace dcgit
