#include "SettingsDialogGtk.h"

#include "BridgeInstaller.h"

#include <filesystem>

namespace dcgit::gtk3 {

namespace {

struct SettingsGtkState {
    DcGitConfig* config = nullptr;
    std::string configFilePath;
    std::string helperBinaryPath;
    GtkWidget* dialog = nullptr;
    GtkWidget* diffCombo = nullptr;
    GtkWidget* mergeCombo = nullptr;
    GtkWidget* logCombo = nullptr;
    GtkWidget* graphCombo = nullptr;
    GtkWidget* commitCombo = nullptr;
    GtkWidget* blameCombo = nullptr;
    GtkWidget* terminalCombo = nullptr;

    GtkComboBox* modeCombo = nullptr;
    GtkWidget* emblemsCheck = nullptr;
    GtkLabel* statusLabel = nullptr;
    GtkWidget* uninstallBridgeBtn = nullptr;

    GtkListStore* repoStore = nullptr;
    GtkTreeView* repoView = nullptr;
};

GtkWidget* createPresetComboGtk(const std::vector<std::string>& presets) {
    GtkWidget* combo = gtk_combo_box_text_new_with_entry();
    gtk_widget_set_hexpand(combo, TRUE);
    for (const auto& item : presets) {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), item.c_str());
    }
    return combo;
}

void setComboEntryText(GtkWidget* combo, const std::string& value) {
    GtkWidget* entry = gtk_bin_get_child(GTK_BIN(combo));
    if (GTK_IS_ENTRY(entry)) {
        gtk_entry_set_text(GTK_ENTRY(entry), value.c_str());
    }
}

std::string getComboEntryText(GtkWidget* combo) {
    GtkWidget* entry = gtk_bin_get_child(GTK_BIN(combo));
    if (GTK_IS_ENTRY(entry)) {
        const char* txt = gtk_entry_get_text(GTK_ENTRY(entry));
        return txt ? std::string(txt) : std::string{};
    }
    return {};
}

ContextMenuMode selectedModeGtk(SettingsGtkState* state) {
    int active = gtk_combo_box_get_active(state->modeCombo);
    if (active < 0 || active > 3) {
        return ContextMenuMode::ActionsPopup;
    }
    return static_cast<ContextMenuMode>(active);
}

void refreshIntegrationUiGtk(SettingsGtkState* state) {
    ContextMenuMode mode = selectedModeGtk(state);
    gtk_widget_set_sensitive(state->emblemsCheck, mode == ContextMenuMode::InlineRabbitVcs);

    BridgeInstallState bState = BridgeInstaller::inspectSystemBridgeState();
    gtk_widget_set_sensitive(state->uninstallBridgeBtn, bState == BridgeInstallState::DcGitBridgeInstalled);

    std::string desc = BridgeInstaller::describeCurrentIntegrationStatus(*state->config, state->configFilePath);
    gtk_label_set_text(state->statusLabel, desc.c_str());
}

void populateFromConfig(SettingsGtkState* state) {
    setComboEntryText(state->diffCombo, state->config->diffTool);
    setComboEntryText(state->mergeCombo, state->config->mergeTool);
    setComboEntryText(state->logCombo, state->config->logTool);
    setComboEntryText(state->graphCombo, state->config->graphTool);
    setComboEntryText(state->commitCombo, state->config->commitTool);
    setComboEntryText(state->blameCombo, state->config->blameTool);
    setComboEntryText(state->terminalCombo, state->config->terminalTool);

    gtk_combo_box_set_active(state->modeCombo, static_cast<int>(state->config->contextMenuMode));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state->emblemsCheck), state->config->enableIconEmblems);

    gtk_list_store_clear(state->repoStore);
    for (const auto& repo : state->config->repositories) {
        GtkTreeIter iter;
        gtk_list_store_append(state->repoStore, &iter);
        gtk_list_store_set(state->repoStore, &iter, 0, repo.c_str(), -1);
    }
    refreshIntegrationUiGtk(state);
}

void applyToConfig(SettingsGtkState* state) {
    state->config->diffTool = getComboEntryText(state->diffCombo);
    state->config->mergeTool = getComboEntryText(state->mergeCombo);
    state->config->logTool = getComboEntryText(state->logCombo);
    state->config->graphTool = getComboEntryText(state->graphCombo);
    state->config->commitTool = getComboEntryText(state->commitCombo);
    state->config->blameTool = getComboEntryText(state->blameCombo);
    state->config->terminalTool = getComboEntryText(state->terminalCombo);

    state->config->contextMenuMode = selectedModeGtk(state);
    state->config->enableIconEmblems = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state->emblemsCheck));
    state->config->helperBinaryPath = state->helperBinaryPath;

    state->config->repositories.clear();
    GtkTreeIter iter;
    gboolean valid = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(state->repoStore), &iter);
    while (valid) {
        gchar* val = nullptr;
        gtk_tree_model_get(GTK_TREE_MODEL(state->repoStore), &iter, 0, &val, -1);
        if (val) {
            state->config->repositories.emplace_back(val);
            g_free(val);
        }
        valid = gtk_tree_model_iter_next(GTK_TREE_MODEL(state->repoStore), &iter);
    }
}

void showGtkMessage(GtkWindow* parent, GtkMessageType type, const char* title, const std::string& body) {
    GtkWidget* msg = gtk_message_dialog_new(
        parent,
        GTK_DIALOG_MODAL,
        type,
        GTK_BUTTONS_OK,
        "%s",
        title);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(msg), "%s", body.c_str());
    gtk_dialog_run(GTK_DIALOG(msg));
    gtk_widget_destroy(msg);
}

void onAutoDetectGtk(GtkButton*, gpointer userData) {
    auto* state = static_cast<SettingsGtkState*>(userData);
    applyToConfig(state);
    state->config->autoDetectTools(true);
    populateFromConfig(state);
}

void onAddRepoGtk(GtkButton*, gpointer userData) {
    auto* state = static_cast<SettingsGtkState*>(userData);
    GtkWidget* chooser = gtk_file_chooser_dialog_new(
        "Select Git Repository",
        GTK_WINDOW(state->dialog),
        GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
        "_Cancel", GTK_RESPONSE_CANCEL,
        "_Select", GTK_RESPONSE_ACCEPT,
        nullptr);
    if (gtk_dialog_run(GTK_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT) {
        char* folder = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
        if (folder) {
            applyToConfig(state);
            if (!state->config->addRepository(folder)) {
                showGtkMessage(GTK_WINDOW(state->dialog), GTK_MESSAGE_WARNING,
                               "Not a Git Repository",
                               "The selected folder is not inside a valid Git worktree.");
            } else {
                populateFromConfig(state);
            }
            g_free(folder);
        }
    }
    gtk_widget_destroy(chooser);
}

void onRemoveRepoGtk(GtkButton*, gpointer userData) {
    auto* state = static_cast<SettingsGtkState*>(userData);
    GtkTreeSelection* sel = gtk_tree_view_get_selection(state->repoView);
    GtkTreeIter iter;
    if (gtk_tree_selection_get_selected(sel, nullptr, &iter)) {
        gtk_list_store_remove(state->repoStore, &iter);
    }
}

void onModeComboChangedGtk(GtkComboBox*, gpointer userData) {
    refreshIntegrationUiGtk(static_cast<SettingsGtkState*>(userData));
}

void onApplyIntegrationGtk(GtkButton*, gpointer userData) {
    auto* state = static_cast<SettingsGtkState*>(userData);
    applyToConfig(state);
    std::string statusMsg;
    bool ok = BridgeInstaller::applyIntegration(
        *state->config, state->configFilePath, state->helperBinaryPath, &statusMsg);
    refreshIntegrationUiGtk(state);
    showGtkMessage(GTK_WINDOW(state->dialog),
                   ok ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING,
                   "Context Menu Integration",
                   statusMsg);
}

void onUninstallBridgeGtk(GtkButton*, gpointer userData) {
    auto* state = static_cast<SettingsGtkState*>(userData);
    std::string statusMsg;
    bool ok = BridgeInstaller::uninstallSystemBridgeWithPkexec(&statusMsg);
    if (ok && state->config->contextMenuMode == ContextMenuMode::InlineRabbitVcs) {
        state->config->contextMenuMode = ContextMenuMode::None;
        state->config->saveToFile(state->configFilePath);
        populateFromConfig(state);
    } else {
        refreshIntegrationUiGtk(state);
    }
    showGtkMessage(GTK_WINDOW(state->dialog),
                   ok ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING,
                   "System Bridge Removal",
                   statusMsg);
}

void attachFormRow(GtkWidget* grid, int row, const char* labelText, GtkWidget* control) {
    GtkWidget* lbl = gtk_label_new(labelText);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), lbl, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), control, 1, row, 1, 1);
}

} // namespace

void runSettingsDialogGtk(
    DcGitConfig& config,
    const std::string& configFilePath,
    const std::string& helperBinaryPath,
    GtkWindow* parent,
    bool constructOnlySmokeTest) {
    SettingsGtkState state;
    state.config = &config;
    state.configFilePath = configFilePath;
    state.helperBinaryPath = helperBinaryPath;

    state.dialog = gtk_dialog_new_with_buttons(
        "dcgit Settings",
        parent,
        GTK_DIALOG_MODAL,
        "_Cancel", GTK_RESPONSE_CANCEL,
        "_Save", GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(state.dialog), 650, 520);

    GtkWidget* contentArea = gtk_dialog_get_content_area(GTK_DIALOG(state.dialog));
    GtkWidget* notebook = gtk_notebook_new();
    gtk_container_set_border_width(GTK_CONTAINER(notebook), 8);
    gtk_box_pack_start(GTK_BOX(contentArea), notebook, TRUE, TRUE, 0);

    // Tab 1: External Tools
    GtkWidget* toolsBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(toolsBox), 10);

    ToolPresets presets = DcGitConfig::discoverToolPresets();
    GtkWidget* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);

    state.diffCombo = createPresetComboGtk(presets.diffPresets);
    state.mergeCombo = createPresetComboGtk(presets.mergePresets);
    state.logCombo = createPresetComboGtk(presets.logPresets);
    state.graphCombo = createPresetComboGtk(presets.graphPresets);
    state.commitCombo = createPresetComboGtk(presets.commitPresets);
    state.blameCombo = createPresetComboGtk(presets.blamePresets);
    state.terminalCombo = createPresetComboGtk(presets.terminalPresets);

    int row = 0;
    attachFormRow(grid, row++, "Diff Tool ({file1}, {file2}):", state.diffCombo);
    attachFormRow(grid, row++, "Merge Tool (git mergetool):", state.mergeCombo);
    attachFormRow(grid, row++, "Log Viewer ({relpath}):", state.logCombo);
    attachFormRow(grid, row++, "Revision Graph:", state.graphCombo);
    attachFormRow(grid, row++, "Commit GUI:", state.commitCombo);
    attachFormRow(grid, row++, "Blame Viewer ({relpath}):", state.blameCombo);
    attachFormRow(grid, row++, "Terminal ({terminal}):", state.terminalCombo);
    gtk_box_pack_start(GTK_BOX(toolsBox), grid, FALSE, FALSE, 0);

    GtkWidget* hintLbl = gtk_label_new("Placeholders: {file1}, {file2}, {file}, {relpath}, {repo}, {terminal}");
    gtk_widget_set_halign(hintLbl, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(toolsBox), hintLbl, FALSE, FALSE, 4);

    GtkWidget* detectBtn = gtk_button_new_with_label("Auto-Detect Installed Tools");
    gtk_widget_set_halign(detectBtn, GTK_ALIGN_START);
    g_signal_connect(detectBtn, "clicked", G_CALLBACK(onAutoDetectGtk), &state);
    gtk_box_pack_start(GTK_BOX(toolsBox), detectBtn, FALSE, FALSE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), toolsBox, gtk_label_new("External Tools"));

    // Tab 2: Integration & Repositories
    GtkWidget* reposBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(reposBox), 10);

    GtkWidget* modeHeader = gtk_label_new("Double Commander Context Menu Mode:");
    gtk_widget_set_halign(modeHeader, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(reposBox), modeHeader, FALSE, FALSE, 0);

    GtkWidget* modeComboWidget = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(modeComboWidget),
                                   "Disabled / Manual (Hotkey, Toolbar, or \\\\\\Git\\ only)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(modeComboWidget),
                                   "Mode 1: Actions -> Git... (Searchable Popup Window)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(modeComboWidget),
                                   "Mode 2: Actions -> Git <Action> (Flat Subitems in Actions Menu)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(modeComboWidget),
                                   "Mode 3: Main Right-Click Menu Nested Submenus (uRabbitVCS Bridge)");
    state.modeCombo = GTK_COMBO_BOX(modeComboWidget);
    gtk_box_pack_start(GTK_BOX(reposBox), modeComboWidget, FALSE, FALSE, 0);

    state.emblemsCheck = gtk_check_button_new_with_label(
        "Enable Git status icon emblems on files and folders (Mode 3)");
    gtk_box_pack_start(GTK_BOX(reposBox), state.emblemsCheck, FALSE, FALSE, 0);

    GtkWidget* statusLbl = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(statusLbl), TRUE);
    gtk_widget_set_halign(statusLbl, GTK_ALIGN_START);
    state.statusLabel = GTK_LABEL(statusLbl);
    gtk_box_pack_start(GTK_BOX(reposBox), statusLbl, FALSE, FALSE, 0);

    GtkWidget* modeBtnRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* applyModeBtn = gtk_button_new_with_label("Apply Integration Now");
    state.uninstallBridgeBtn = gtk_button_new_with_label("Remove System Bridge (pkexec)");
    g_signal_connect(applyModeBtn, "clicked", G_CALLBACK(onApplyIntegrationGtk), &state);
    g_signal_connect(state.uninstallBridgeBtn, "clicked", G_CALLBACK(onUninstallBridgeGtk), &state);
    g_signal_connect(modeComboWidget, "changed", G_CALLBACK(onModeComboChangedGtk), &state);
    gtk_box_pack_start(GTK_BOX(modeBtnRow), applyModeBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(modeBtnRow), state.uninstallBridgeBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(reposBox), modeBtnRow, FALSE, FALSE, 4);

    GtkWidget* repoLbl = gtk_label_new("Bookmarked Repositories (shown in \\\\\\Git\\):");
    gtk_widget_set_halign(repoLbl, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(reposBox), repoLbl, FALSE, FALSE, 4);

    state.repoStore = gtk_list_store_new(1, G_TYPE_STRING);
    GtkWidget* treeWidget = gtk_tree_view_new_with_model(GTK_TREE_MODEL(state.repoStore));
    g_object_unref(state.repoStore);
    state.repoView = GTK_TREE_VIEW(treeWidget);
    gtk_tree_view_set_headers_visible(state.repoView, FALSE);

    GtkCellRenderer* renderer = gtk_cell_renderer_text_new();
    GtkTreeViewColumn* column = gtk_tree_view_column_new_with_attributes("Path", renderer, "text", 0, nullptr);
    gtk_tree_view_append_column(state.repoView, column);

    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), treeWidget);
    gtk_box_pack_start(GTK_BOX(reposBox), scroll, TRUE, TRUE, 0);

    GtkWidget* repoBtnRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* addBtn = gtk_button_new_with_label("Add Repository...");
    GtkWidget* removeBtn = gtk_button_new_with_label("Remove Selected");
    g_signal_connect(addBtn, "clicked", G_CALLBACK(onAddRepoGtk), &state);
    g_signal_connect(removeBtn, "clicked", G_CALLBACK(onRemoveRepoGtk), &state);
    gtk_box_pack_start(GTK_BOX(repoBtnRow), addBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(repoBtnRow), removeBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(reposBox), repoBtnRow, FALSE, FALSE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), reposBox, gtk_label_new("Integration & Repositories"));

    populateFromConfig(&state);
    gtk_widget_show_all(contentArea);

    if (!constructOnlySmokeTest && gtk_dialog_run(GTK_DIALOG(state.dialog)) == GTK_RESPONSE_ACCEPT) {
        ContextMenuMode prevMode = config.contextMenuMode;
        applyToConfig(&state);
        std::string statusMsg;
        if (config.contextMenuMode != prevMode ||
            config.contextMenuMode == ContextMenuMode::InlineRabbitVcs) {
            if (!BridgeInstaller::applyIntegration(config, configFilePath, helperBinaryPath, &statusMsg)) {
                showGtkMessage(GTK_WINDOW(state.dialog), GTK_MESSAGE_WARNING, "Integration Error", statusMsg);
            }
        } else {
            std::string err;
            if (!config.saveToFile(configFilePath, &err)) {
                showGtkMessage(GTK_WINDOW(state.dialog), GTK_MESSAGE_ERROR, "Save Failed", err);
            }
        }
    }
    gtk_widget_destroy(state.dialog);
}

} // namespace dcgit::gtk3
