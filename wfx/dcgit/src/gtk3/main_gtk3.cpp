#include "BridgeInstaller.h"
#include "CliOptions.h"
#include "DcGitConfig.h"
#include "GitRepo.h"
#include "MenuModel.h"
#include "MicroDialogsGtk.h"
#include "PopupMenuGtk.h"
#include "SettingsDialogGtk.h"

#include <gtk/gtk.h>
#include <iostream>
#include <limits.h>
#include <unistd.h>

using namespace dcgit;

namespace {

std::string resolveSelfExecutablePath(const char* argv0) {
    char buffer[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (len > 0) {
        buffer[len] = '\0';
        return std::string(buffer);
    }
    return argv0 ? std::string(argv0) : std::string("dcgit_gtk3");
}

} // namespace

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

    if (!gtk_init_check(&argc, &argv)) {
        std::cerr << "dcgit_gtk3: Failed to initialize GTK3 display.\n";
        return 1;
    }

    std::string helperBinaryPath = resolveSelfExecutablePath(argv[0]);
    DcGitConfig config;
    config.loadFromFile(options.configFilePath);

    if (smokeTest) {
        SelectionContext ctx = GitRepo::analyzeSelection(options.selectedPaths, options.activePanelDir);
        auto menu = MenuModel::buildContextMenu(ctx);
        gtk3::runPopupMenuGtk(MenuModel::headerTitleForContext(ctx), menu, nullptr, true);
        gtk3::runSettingsDialogGtk(config, options.configFilePath, helperBinaryPath, nullptr, true);
        return 0;
    }

    if (options.mode == CliCommandMode::SettingsDialog) {
        gtk3::runSettingsDialogGtk(config, options.configFilePath, helperBinaryPath);
        return 0;
    }

    if (options.mode == CliCommandMode::AddRepoDialog) {
        GtkWidget* chooser = gtk_file_chooser_dialog_new(
            "Select Git Repository to Bookmark",
            nullptr,
            GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
            "_Cancel", GTK_RESPONSE_CANCEL,
            "_Select", GTK_RESPONSE_ACCEPT,
            nullptr);
        int rc = 0;
        if (gtk_dialog_run(GTK_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT) {
            char* folder = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
            if (folder) {
                if (!config.addRepository(folder)) {
                    GtkWidget* msg = gtk_message_dialog_new(
                        nullptr, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
                        "%s", "The selected folder is not inside a valid Git repository.");
                    gtk_dialog_run(GTK_DIALOG(msg));
                    gtk_widget_destroy(msg);
                    rc = 1;
                } else {
                    std::string err;
                    if (!config.saveToFile(options.configFilePath, &err)) {
                        rc = 1;
                    }
                }
                g_free(folder);
            }
        }
        gtk_widget_destroy(chooser);
        return rc;
    }

    SelectionContext context = GitRepo::analyzeSelection(
        options.selectedPaths, options.activePanelDir);

    if (options.mode == CliCommandMode::ExecuteAction) {
        gtk3::dispatchActionAndDialogsGtk(
            options.actionId, context, config, options.configFilePath, helperBinaryPath);
        return 0;
    }

    auto menuNodes = MenuModel::buildContextMenu(context);
    std::string chosen = gtk3::runPopupMenuGtk(MenuModel::headerTitleForContext(context), menuNodes);
    if (!chosen.empty()) {
        gtk3::dispatchActionAndDialogsGtk(
            chosen, context, config, options.configFilePath, helperBinaryPath);
    }
    return 0;
}
