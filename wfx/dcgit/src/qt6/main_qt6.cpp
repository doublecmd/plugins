#include "BridgeInstaller.h"
#include "CliOptions.h"
#include "DcGitConfig.h"
#include "GitRepo.h"
#include "MenuModel.h"
#include "MicroDialogs.h"
#include "PopupMenuDialog.h"
#include "SettingsDialog.h"

#include <QApplication>
#include <QFileDialog>
#include <QMessageBox>
#include <iostream>

using namespace dcgit;

int main(int argc, char* argv[]) {
    bool smokeTest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--smoke-test") {
            smokeTest = true;
        }
    }

    CliOptions options = CliOptions::parse(argc, argv);

    if (options.mode == CliCommandMode::PrintHelp) {
        std::cout << CliOptions::usageText(argv[0]);
        return 0;
    }

    if (options.mode == CliCommandMode::DumpMenuJson) {
        SelectionContext context = GitRepo::analyzeSelection(
            options.selectedPaths, options.activePanelDir);
        auto menu = MenuModel::buildContextMenu(context);
        std::cout << MenuModel::serializeToJson(context, menu);
        return 0;
    }

    if (options.mode == CliCommandMode::StageBridgePackage) {
        std::string err;
        if (!BridgeInstaller::stageBridgePackageToDir(options.stageBridgeTargetDir, &err)) {
            std::cerr << err << "\n";
            return 1;
        }
        return 0;
    }

    QApplication app(argc, argv);
    app.setApplicationName("dcgit");

    std::string helperBinaryPath = QCoreApplication::applicationFilePath().toUtf8().toStdString();
    DcGitConfig config;
    config.loadFromFile(options.configFilePath);

    if (smokeTest) {
        SelectionContext ctx = GitRepo::analyzeSelection(options.selectedPaths, options.activePanelDir);
        auto menu = MenuModel::buildContextMenu(ctx);
        qt6::PopupMenuDialog popup(MenuModel::headerTitleForContext(ctx), menu);
        qt6::SettingsDialog settings(config, options.configFilePath, helperBinaryPath);
        return 0;
    }

    if (options.mode == CliCommandMode::SettingsDialog) {
        qt6::SettingsDialog dialog(config, options.configFilePath, helperBinaryPath);
        dialog.exec();
        return 0;
    }

    if (options.mode == CliCommandMode::AddRepoDialog) {
        QString selectedDir = QFileDialog::getExistingDirectory(nullptr, "Select Git Repository to Bookmark");
        if (selectedDir.isEmpty()) {
            return 0;
        }
        if (!config.addRepository(selectedDir.toUtf8().toStdString())) {
            QMessageBox::warning(nullptr, "Not a Git Repository",
                                 "The selected folder is not inside a valid Git repository.");
            return 1;
        }
        std::string err;
        if (!config.saveToFile(options.configFilePath, &err)) {
            QMessageBox::critical(nullptr, "Save Failed", QString::fromUtf8(err.c_str()));
            return 1;
        }
        return 0;
    }

    SelectionContext context = GitRepo::analyzeSelection(
        options.selectedPaths, options.activePanelDir);

    if (options.mode == CliCommandMode::ExecuteAction) {
        qt6::dispatchActionAndDialogs(
            options.actionId, context, config, options.configFilePath, helperBinaryPath);
        return 0;
    }

    auto menuNodes = MenuModel::buildContextMenu(context);
    qt6::PopupMenuDialog popup(MenuModel::headerTitleForContext(context), menuNodes);
    if (popup.exec() == QDialog::Accepted && !popup.selectedActionId().empty()) {
        qt6::dispatchActionAndDialogs(
            popup.selectedActionId(), context, config, options.configFilePath, helperBinaryPath);
    }
    return 0;
}
