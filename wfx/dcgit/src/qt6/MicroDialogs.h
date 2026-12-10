#pragma once

#include "DcGitConfig.h"
#include "GitRepo.h"
#include "MenuModel.h"

#include <QWidget>
#include <string>
#include <vector>

namespace dcgit::qt6 {

void runRevertDialog(const SelectionContext& context, QWidget* parent = nullptr);
void runCleanDialog(const SelectionContext& context, QWidget* parent = nullptr);
void runRemoveTrackingDialog(const SelectionContext& context, QWidget* parent = nullptr);
void runSwitchBranchDialog(const SelectionContext& context, QWidget* parent = nullptr);
void runStashSaveDialog(const SelectionContext& context, QWidget* parent = nullptr);
void runStashListDialog(const SelectionContext& context, const DcGitConfig& config, QWidget* parent = nullptr);
void runStreamingGitDialog(
    const std::string& worktreeRoot,
    const std::string& title,
    const std::vector<std::string>& gitArguments,
    QWidget* parent = nullptr);

void dispatchActionAndDialogs(
    const std::string& actionId,
    const SelectionContext& context,
    DcGitConfig& config,
    const std::string& configFilePath,
    const std::string& helperBinaryPath,
    QWidget* parent = nullptr);

} // namespace dcgit::qt6
