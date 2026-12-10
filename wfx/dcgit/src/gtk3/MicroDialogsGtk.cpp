#include "MicroDialogsGtk.h"

#include "GitProcess.h"
#include "MenuModel.h"
#include "SettingsDialogGtk.h"

#include <atomic>
#include <cstring>
#include <thread>

namespace dcgit::gtk3 {

namespace {

void showMessageGtk(GtkWindow* parent, GtkMessageType type, const std::string& title, const std::string& text) {
    GtkWidget* dlg = gtk_message_dialog_new(
        parent, GTK_DIALOG_MODAL, type, GTK_BUTTONS_OK, "%s", title.c_str());
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dlg), "%s", text.c_str());
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

gboolean quitClipboardLoop(gpointer userData) {
    auto* loop = static_cast<GMainLoop*>(userData);
    g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

void copyTextGtkClipboard(const std::string& text) {
    GtkClipboard* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    if (clipboard) {
        gtk_clipboard_set_text(clipboard, text.c_str(), static_cast<gint>(text.size()));
        gtk_clipboard_store(clipboard);
    }
    GtkClipboard* primary = gtk_clipboard_get(GDK_SELECTION_PRIMARY);
    if (primary) {
        gtk_clipboard_set_text(primary, text.c_str(), static_cast<gint>(text.size()));
    }
    GMainLoop* loop = g_main_loop_new(nullptr, FALSE);
    g_timeout_add(200, quitClipboardLoop, loop);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);
}

void onChecklistCellToggled(GtkCellRendererToggle*, gchar* pathStr, gpointer userData) {
    auto* store = static_cast<GtkListStore*>(userData);
    GtkTreeIter iter;
    if (gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(store), &iter, pathStr)) {
        gboolean active = FALSE;
        gtk_tree_model_get(GTK_TREE_MODEL(store), &iter, 0, &active, -1);
        gtk_list_store_set(store, &iter, 0, !active, -1);
    }
}

void setAllChecksGtk(GtkListStore* store, gboolean checked) {
    GtkTreeIter iter;
    gboolean valid = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &iter);
    while (valid) {
        gtk_list_store_set(store, &iter, 0, checked, -1);
        valid = gtk_tree_model_iter_next(GTK_TREE_MODEL(store), &iter);
    }
}

void onSelectAllGtk(GtkButton*, gpointer userData) {
    setAllChecksGtk(static_cast<GtkListStore*>(userData), TRUE);
}

void onSelectNoneGtk(GtkButton*, gpointer userData) {
    setAllChecksGtk(static_cast<GtkListStore*>(userData), FALSE);
}

std::vector<std::string> runChecklistDialogGtk(
    GtkWindow* parent,
    const char* title,
    const char* prompt,
    const char* acceptLabel,
    const std::vector<std::pair<std::string, std::string>>& items) {
    GtkWidget* dlg = gtk_dialog_new_with_buttons(
        title,
        parent,
        GTK_DIALOG_MODAL,
        "_Cancel", GTK_RESPONSE_CANCEL,
        acceptLabel, GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 520, 380);

    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(content), box, TRUE, TRUE, 0);

    GtkWidget* lbl = gtk_label_new(prompt);
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);

    GtkListStore* store = gtk_list_store_new(3, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING);
    for (const auto& [displayText, relPath] : items) {
        GtkTreeIter iter;
        gtk_list_store_append(store, &iter);
        gtk_list_store_set(store, &iter,
                           0, TRUE,
                           1, displayText.c_str(),
                           2, relPath.c_str(),
                           -1);
    }

    GtkWidget* view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(view), FALSE);

    GtkCellRenderer* toggleRenderer = gtk_cell_renderer_toggle_new();
    g_signal_connect(toggleRenderer, "toggled", G_CALLBACK(onChecklistCellToggled), store);
    gtk_tree_view_append_column(
        GTK_TREE_VIEW(view),
        gtk_tree_view_column_new_with_attributes("", toggleRenderer, "active", 0, nullptr));

    GtkCellRenderer* textRenderer = gtk_cell_renderer_text_new();
    gtk_tree_view_append_column(
        GTK_TREE_VIEW(view),
        gtk_tree_view_column_new_with_attributes("File", textRenderer, "text", 1, nullptr));

    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);

    GtkWidget* btnRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* allBtn = gtk_button_new_with_label("Select All");
    GtkWidget* noneBtn = gtk_button_new_with_label("Select None");
    g_signal_connect(allBtn, "clicked", G_CALLBACK(onSelectAllGtk), store);
    g_signal_connect(noneBtn, "clicked", G_CALLBACK(onSelectNoneGtk), store);
    gtk_box_pack_start(GTK_BOX(btnRow), allBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(btnRow), noneBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), btnRow, FALSE, FALSE, 0);

    gtk_widget_show_all(content);
    std::vector<std::string> selected;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        GtkTreeIter iter;
        gboolean valid = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &iter);
        while (valid) {
            gboolean checked = FALSE;
            gchar* rel = nullptr;
            gtk_tree_model_get(GTK_TREE_MODEL(store), &iter, 0, &checked, 2, &rel, -1);
            if (checked && rel) {
                selected.emplace_back(rel);
            }
            g_free(rel);
            valid = gtk_tree_model_iter_next(GTK_TREE_MODEL(store), &iter);
        }
    }
    g_object_unref(store);
    gtk_widget_destroy(dlg);
    return selected;
}

void runRevertGtk(const SelectionContext& context, GtkWindow* parent) {
    auto entries = GitRepo::filterRevertableEntries(context.repo, context.relativePaths);
    if (entries.empty()) {
        showMessageGtk(parent, GTK_MESSAGE_INFO, "Git Revert", "No modified tracked files to revert.");
        return;
    }
    std::vector<std::pair<std::string, std::string>> items;
    for (const auto& entry : entries) {
        items.emplace_back(entry.badgeTag() + " " + entry.relativePath, entry.relativePath);
    }
    auto chosen = runChecklistDialogGtk(
        parent,
        "Git Revert (Discard Changes)",
        "Discard uncommitted changes in the selected files? This cannot be undone.",
        "Revert Selected",
        items);
    if (chosen.empty()) return;

    ProcessResult res = GitRepo::revertPaths(
        context.repo.worktreeRoot, chosen, context.repo.isInitialCommitPending);
    if (!res.succeeded()) {
        showMessageGtk(parent, GTK_MESSAGE_ERROR, "Git Revert Failed", res.standardError);
    }
}

struct CleanGtkContext {
    const SelectionContext* sel = nullptr;
    GtkListStore* store = nullptr;
    GtkToggleButton* ignoredCheck = nullptr;
};

void reloadCleanPreviewGtk(CleanGtkContext* ctx) {
    gtk_list_store_clear(ctx->store);
    std::vector<std::string> relFilter;
    if (!ctx->sel->selectionTargetsRepoRoot) {
        relFilter = ctx->sel->relativePaths;
    }
    bool incIgnored = gtk_toggle_button_get_active(ctx->ignoredCheck);
    auto candidates = GitRepo::previewCleanUntracked(ctx->sel->repo.worktreeRoot, relFilter, incIgnored);
    for (const auto& item : candidates) {
        GtkTreeIter iter;
        gtk_list_store_append(ctx->store, &iter);
        gtk_list_store_set(ctx->store, &iter, 0, TRUE, 1, item.c_str(), -1);
    }
}

void onCleanIgnoredToggled(GtkToggleButton*, gpointer userData) {
    reloadCleanPreviewGtk(static_cast<CleanGtkContext*>(userData));
}

void runCleanGtk(const SelectionContext& context, GtkWindow* parent) {
    GtkWidget* dlg = gtk_dialog_new_with_buttons(
        "Git Clean Up (Untracked Files)",
        parent,
        GTK_DIALOG_MODAL,
        "_Cancel", GTK_RESPONSE_CANCEL,
        "Delete Untracked", GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 520, 400);

    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(content), box, TRUE, TRUE, 0);

    GtkWidget* lbl = gtk_label_new("Permanently delete the selected untracked files/directories from disk?");
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);

    GtkWidget* ignoredCheck = gtk_check_button_new_with_label("Also include ignored files (-x)");
    gtk_box_pack_start(GTK_BOX(box), ignoredCheck, FALSE, FALSE, 0);

    GtkListStore* store = gtk_list_store_new(2, G_TYPE_BOOLEAN, G_TYPE_STRING);
    GtkWidget* view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(view), FALSE);

    GtkCellRenderer* toggle = gtk_cell_renderer_toggle_new();
    g_signal_connect(toggle, "toggled", G_CALLBACK(onChecklistCellToggled), store);
    gtk_tree_view_append_column(
        GTK_TREE_VIEW(view),
        gtk_tree_view_column_new_with_attributes("", toggle, "active", 0, nullptr));
    gtk_tree_view_append_column(
        GTK_TREE_VIEW(view),
        gtk_tree_view_column_new_with_attributes("Path", gtk_cell_renderer_text_new(), "text", 1, nullptr));

    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);

    CleanGtkContext cleanCtx{&context, store, GTK_TOGGLE_BUTTON(ignoredCheck)};
    g_signal_connect(ignoredCheck, "toggled", G_CALLBACK(onCleanIgnoredToggled), &cleanCtx);
    reloadCleanPreviewGtk(&cleanCtx);

    gtk_widget_show_all(content);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        std::vector<std::string> targets;
        GtkTreeIter iter;
        gboolean valid = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &iter);
        while (valid) {
            gboolean checked = FALSE;
            gchar* pathTxt = nullptr;
            gtk_tree_model_get(GTK_TREE_MODEL(store), &iter, 0, &checked, 1, &pathTxt, -1);
            if (checked && pathTxt) {
                targets.emplace_back(pathTxt);
            }
            g_free(pathTxt);
            valid = gtk_tree_model_iter_next(GTK_TREE_MODEL(store), &iter);
        }
        if (!targets.empty()) {
            ProcessResult res = GitRepo::cleanUntracked(
                context.repo.worktreeRoot,
                targets,
                gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ignoredCheck)));
            if (!res.succeeded()) {
                showMessageGtk(parent, GTK_MESSAGE_ERROR, "Git Clean Failed", res.standardError);
            }
        }
    }
    g_object_unref(store);
    gtk_widget_destroy(dlg);
}

void runRemoveTrackingGtk(const SelectionContext& context, GtkWindow* parent) {
    std::vector<std::pair<std::string, std::string>> items;
    for (const auto& rel : context.relativePaths) {
        if (rel != ".") {
            items.emplace_back(rel, rel);
        }
    }
    if (items.empty()) return;

    auto chosen = runChecklistDialogGtk(
        parent,
        "Delete (Keep Local)",
        "Stop tracking the selected paths in Git while keeping local files on disk (git rm --cached):",
        "Untrack Selected",
        items);
    if (chosen.empty()) return;

    ProcessResult res = GitRepo::removeTrackingKeepLocal(context.repo.worktreeRoot, chosen);
    if (!res.succeeded()) {
        showMessageGtk(parent, GTK_MESSAGE_ERROR, "Untrack Failed", res.standardError);
    }
}

struct BranchFilterGtkState {
    GtkEntry* filterEntry = nullptr;
    GtkTreeModelFilter* filterModel = nullptr;
    GtkWidget* newBranchEntry = nullptr;
    GtkDialog* dialog = nullptr;
};

gboolean branchRowVisibleFunc(GtkTreeModel* model, GtkTreeIter* iter, gpointer userData) {
    auto* state = static_cast<BranchFilterGtkState*>(userData);
    const char* query = gtk_entry_get_text(state->filterEntry);
    if (!query || *query == '\0') {
        return TRUE;
    }
    gchar* refName = nullptr;
    gchar* subject = nullptr;
    gtk_tree_model_get(model, iter, 0, &refName, 3, &subject, -1);
    gchar* lowerNeedle = g_utf8_casefold(query, -1);
    gchar* lowerRef = g_utf8_casefold(refName ? refName : "", -1);
    gchar* lowerSub = g_utf8_casefold(subject ? subject : "", -1);
    bool visible = (std::strstr(lowerRef, lowerNeedle) != nullptr) ||
                   (std::strstr(lowerSub, lowerNeedle) != nullptr);
    g_free(lowerNeedle);
    g_free(lowerRef);
    g_free(lowerSub);
    g_free(refName);
    g_free(subject);
    return visible ? TRUE : FALSE;
}

void onBranchSearchChanged(GtkEditable*, gpointer userData) {
    auto* state = static_cast<BranchFilterGtkState*>(userData);
    gtk_tree_model_filter_refilter(state->filterModel);
}

void onCreateNewBranchToggled(GtkToggleButton* btn, gpointer userData) {
    auto* state = static_cast<BranchFilterGtkState*>(userData);
    gtk_widget_set_sensitive(state->newBranchEntry, gtk_toggle_button_get_active(btn));
}

void onBranchRowActivated(GtkTreeView*, GtkTreePath*, GtkTreeViewColumn*, gpointer userData) {
    auto* state = static_cast<BranchFilterGtkState*>(userData);
    gtk_dialog_response(state->dialog, GTK_RESPONSE_ACCEPT);
}

void runSwitchBranchGtk(const SelectionContext& context, GtkWindow* parent) {
    GtkWidget* dlg = gtk_dialog_new_with_buttons(
        "Switch / Checkout or Create Branch",
        parent,
        GTK_DIALOG_MODAL,
        "_Cancel", GTK_RESPONSE_CANCEL,
        "_Switch", GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 620, 440);

    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(content), box, TRUE, TRUE, 0);

    GtkWidget* searchEntry = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(searchEntry), "Filter branches or tags...");
    gtk_box_pack_start(GTK_BOX(box), searchEntry, FALSE, FALSE, 0);

    GtkListStore* store = gtk_list_store_new(
        5, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    auto refs = GitRepo::listBranchesAndTags(context.repo.worktreeRoot);
    for (const auto& ref : refs) {
        std::string display = (ref.isCurrent ? "* " : "") + ref.name;
        const char* kind = ref.isTag ? "tag" : (ref.isRemote ? "remote" : "branch");
        GtkTreeIter iter;
        gtk_list_store_append(store, &iter);
        gtk_list_store_set(store, &iter,
                           0, display.c_str(),
                           1, kind,
                           2, ref.shortOid.c_str(),
                           3, ref.subject.c_str(),
                           4, ref.name.c_str(),
                           -1);
    }

    GtkTreeModel* filterModel = gtk_tree_model_filter_new(GTK_TREE_MODEL(store), nullptr);
    BranchFilterGtkState filterState;
    filterState.filterEntry = GTK_ENTRY(searchEntry);
    filterState.filterModel = GTK_TREE_MODEL_FILTER(filterModel);
    filterState.dialog = GTK_DIALOG(dlg);
    gtk_tree_model_filter_set_visible_func(
        filterState.filterModel, branchRowVisibleFunc, &filterState, nullptr);
    g_signal_connect(searchEntry, "changed", G_CALLBACK(onBranchSearchChanged), &filterState);

    GtkWidget* view = gtk_tree_view_new_with_model(filterModel);
    g_signal_connect(view, "row-activated", G_CALLBACK(onBranchRowActivated), &filterState);
    const char* titles[] = {"Ref", "Type", "Commit", "Subject"};
    for (int col = 0; col < 4; ++col) {
        gtk_tree_view_append_column(
            GTK_TREE_VIEW(view),
            gtk_tree_view_column_new_with_attributes(titles[col], gtk_cell_renderer_text_new(), "text", col, nullptr));
    }

    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);

    GtkWidget* createRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* createCheck = gtk_check_button_new_with_label("Create new branch:");
    GtkWidget* newBranchEntry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(newBranchEntry), "new-branch-name");
    gtk_widget_set_sensitive(newBranchEntry, FALSE);
    filterState.newBranchEntry = newBranchEntry;
    g_signal_connect(createCheck, "toggled", G_CALLBACK(onCreateNewBranchToggled), &filterState);
    gtk_box_pack_start(GTK_BOX(createRow), createCheck, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(createRow), newBranchEntry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), createRow, FALSE, FALSE, 0);

    GtkWidget* autoStashCheck = gtk_check_button_new_with_label("Auto-stash uncommitted tracked changes");
    gtk_box_pack_start(GTK_BOX(box), autoStashCheck, FALSE, FALSE, 0);

    gtk_widget_show_all(content);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        bool createNew = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(createCheck));
        std::string targetBranch;
        if (createNew) {
            const char* txt = gtk_entry_get_text(GTK_ENTRY(newBranchEntry));
            if (txt) targetBranch = txt;
        } else {
            GtkTreeSelection* sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(view));
            GtkTreeIter iter;
            if (gtk_tree_selection_get_selected(sel, nullptr, &iter)) {
                gchar* rawName = nullptr;
                gchar* rawKind = nullptr;
                gtk_tree_model_get(filterModel, &iter, 1, &rawKind, 4, &rawName, -1);
                if (rawName) targetBranch = rawName;
                if (rawKind && std::string(rawKind) == "remote") {
                    size_t slashPos = targetBranch.find('/');
                    if (slashPos != std::string::npos) {
                        std::string localCandidate = targetBranch.substr(slashPos + 1);
                        bool existsLocal = false;
                        for (const auto& r : refs) {
                            if (!r.isRemote && !r.isTag && r.name == localCandidate) {
                                existsLocal = true;
                                break;
                            }
                        }
                        if (!existsLocal) targetBranch = localCandidate;
                    }
                }
                g_free(rawName);
                g_free(rawKind);
            }
        }
        if (!targetBranch.empty()) {
            ProcessResult res = GitRepo::switchBranch(
                context.repo.worktreeRoot,
                targetBranch,
                createNew,
                gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(autoStashCheck)));
            if (!res.succeeded()) {
                showMessageGtk(parent, GTK_MESSAGE_ERROR, "Switch Branch Failed", res.standardError);
            }
        }
    }
    g_object_unref(filterModel);
    g_object_unref(store);
    gtk_widget_destroy(dlg);
}

void runStashSaveGtk(const SelectionContext& context, GtkWindow* parent) {
    GtkWidget* dlg = gtk_dialog_new_with_buttons(
        "Git Stash Save",
        parent,
        GTK_DIALOG_MODAL,
        "_Cancel", GTK_RESPONSE_CANCEL,
        "_Save", GTK_RESPONSE_ACCEPT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 440, 170);

    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(content), box, TRUE, TRUE, 0);

    GtkWidget* lbl = gtk_label_new("Optional stash description:");
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);

    GtkWidget* msgEntry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(msgEntry), "WIP description...");
    gtk_box_pack_start(GTK_BOX(box), msgEntry, FALSE, FALSE, 0);

    GtkWidget* untrackedCheck = gtk_check_button_new_with_label("Include untracked files (--include-untracked)");
    gtk_box_pack_start(GTK_BOX(box), untrackedCheck, FALSE, FALSE, 0);

    gtk_widget_show_all(content);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        const char* txt = gtk_entry_get_text(GTK_ENTRY(msgEntry));
        ProcessResult res = GitRepo::stashSave(
            context.repo.worktreeRoot,
            txt ? std::string(txt) : std::string{},
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(untrackedCheck)));
        if (!res.succeeded()) {
            showMessageGtk(parent, GTK_MESSAGE_ERROR, "Stash Save Failed", res.standardError);
        }
    }
    gtk_widget_destroy(dlg);
}

struct StashListGtkState {
    const SelectionContext* context = nullptr;
    const DcGitConfig* config = nullptr;
    GtkWidget* dialog = nullptr;
    GtkListStore* store = nullptr;
    GtkTreeView* view = nullptr;
};

void reloadStashesGtk(StashListGtkState* state) {
    gtk_list_store_clear(state->store);
    auto stashes = GitRepo::listStashes(state->context->repo.worktreeRoot);
    for (const auto& s : stashes) {
        GtkTreeIter iter;
        gtk_list_store_append(state->store, &iter);
        gtk_list_store_set(state->store, &iter, 0, s.refName.c_str(), 1, s.description.c_str(), -1);
    }
}

std::string getSelectedStashGtk(StashListGtkState* state) {
    GtkTreeSelection* sel = gtk_tree_view_get_selection(state->view);
    GtkTreeIter iter;
    if (!gtk_tree_selection_get_selected(sel, nullptr, &iter)) {
        return {};
    }
    gchar* ref = nullptr;
    gtk_tree_model_get(GTK_TREE_MODEL(state->store), &iter, 0, &ref, -1);
    std::string result = ref ? std::string(ref) : std::string{};
    g_free(ref);
    return result;
}

void onStashPopGtk(GtkButton*, gpointer userData) {
    auto* state = static_cast<StashListGtkState*>(userData);
    std::string ref = getSelectedStashGtk(state);
    if (ref.empty()) return;
    ProcessResult res = GitRepo::applyOrDropStash(state->context->repo.worktreeRoot, ref, "pop");
    if (!res.succeeded()) {
        showMessageGtk(GTK_WINDOW(state->dialog), GTK_MESSAGE_ERROR, "Stash Pop Failed", res.standardError);
    }
    reloadStashesGtk(state);
}

void onStashApplyGtk(GtkButton*, gpointer userData) {
    auto* state = static_cast<StashListGtkState*>(userData);
    std::string ref = getSelectedStashGtk(state);
    if (ref.empty()) return;
    ProcessResult res = GitRepo::applyOrDropStash(state->context->repo.worktreeRoot, ref, "apply");
    if (!res.succeeded()) {
        showMessageGtk(GTK_WINDOW(state->dialog), GTK_MESSAGE_ERROR, "Stash Apply Failed", res.standardError);
    } else {
        gtk_dialog_response(GTK_DIALOG(state->dialog), GTK_RESPONSE_CLOSE);
    }
}

void onStashDiffGtk(GtkButton*, gpointer userData) {
    auto* state = static_cast<StashListGtkState*>(userData);
    std::string ref = getSelectedStashGtk(state);
    if (ref.empty()) return;
    std::string err;
    if (!MenuModel::launchStashDiff(state->context->repo.worktreeRoot, ref, *state->config, &err)) {
        showMessageGtk(GTK_WINDOW(state->dialog), GTK_MESSAGE_WARNING, "Stash Diff", err);
    }
}

void onStashDropGtk(GtkButton*, gpointer userData) {
    auto* state = static_cast<StashListGtkState*>(userData);
    std::string ref = getSelectedStashGtk(state);
    if (ref.empty()) return;
    ProcessResult res = GitRepo::applyOrDropStash(state->context->repo.worktreeRoot, ref, "drop");
    if (!res.succeeded()) {
        showMessageGtk(GTK_WINDOW(state->dialog), GTK_MESSAGE_ERROR, "Stash Drop Failed", res.standardError);
    }
    reloadStashesGtk(state);
}

void runStashListGtk(const SelectionContext& context, const DcGitConfig& config, GtkWindow* parent) {
    GtkWidget* dlg = gtk_dialog_new_with_buttons(
        "Git Stash List",
        parent,
        GTK_DIALOG_MODAL,
        "_Close", GTK_RESPONSE_CLOSE,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 600, 360);

    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(content), box, TRUE, TRUE, 0);

    GtkListStore* store = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    GtkWidget* view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    gtk_tree_view_append_column(
        GTK_TREE_VIEW(view),
        gtk_tree_view_column_new_with_attributes("Stash", gtk_cell_renderer_text_new(), "text", 0, nullptr));
    gtk_tree_view_append_column(
        GTK_TREE_VIEW(view),
        gtk_tree_view_column_new_with_attributes("Description", gtk_cell_renderer_text_new(), "text", 1, nullptr));

    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);

    StashListGtkState state{&context, &config, dlg, store, GTK_TREE_VIEW(view)};
    reloadStashesGtk(&state);

    GtkWidget* btnRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* popBtn = gtk_button_new_with_label("Pop");
    GtkWidget* applyBtn = gtk_button_new_with_label("Apply");
    GtkWidget* diffBtn = gtk_button_new_with_label("Diff...");
    GtkWidget* dropBtn = gtk_button_new_with_label("Drop");
    g_signal_connect(popBtn, "clicked", G_CALLBACK(onStashPopGtk), &state);
    g_signal_connect(applyBtn, "clicked", G_CALLBACK(onStashApplyGtk), &state);
    g_signal_connect(diffBtn, "clicked", G_CALLBACK(onStashDiffGtk), &state);
    g_signal_connect(dropBtn, "clicked", G_CALLBACK(onStashDropGtk), &state);
    gtk_box_pack_start(GTK_BOX(btnRow), popBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(btnRow), applyBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(btnRow), diffBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(btnRow), dropBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), btnRow, FALSE, FALSE, 0);

    gtk_widget_show_all(content);
    gtk_dialog_run(GTK_DIALOG(dlg));
    g_object_unref(store);
    gtk_widget_destroy(dlg);
}

struct StreamingGtkState {
    GtkWidget* dialog = nullptr;
    GtkLabel* statusLabel = nullptr;
    GtkTextBuffer* buffer = nullptr;
    GtkWidget* button = nullptr;
    std::atomic<bool> cancelRequested{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> alive{true};
};

struct LinePayload {
    StreamingGtkState* state = nullptr;
    std::string line;
    bool isCompletion = false;
    int exitCode = 0;
};

gboolean applyStreamingPayloadIdle(gpointer rawPayload) {
    auto* payload = static_cast<LinePayload*>(rawPayload);
    StreamingGtkState* st = payload->state;
    if (st->alive.load()) {
        if (!payload->isCompletion) {
            GtkTextIter endIter;
            gtk_text_buffer_get_end_iter(st->buffer, &endIter);
            std::string withNl = payload->line + "\n";
            gtk_text_buffer_insert(st->buffer, &endIter, withNl.c_str(), -1);
        } else {
            gtk_widget_set_sensitive(st->button, TRUE);
            gtk_button_set_label(GTK_BUTTON(st->button), "Close");
            if (st->cancelRequested.load()) {
                gtk_label_set_text(st->statusLabel, "Cancelled.");
            } else if (payload->exitCode == 0) {
                gtk_label_set_text(st->statusLabel, "Completed successfully (exit code 0).");
            } else {
                std::string msg = "Failed (exit code " + std::to_string(payload->exitCode) + ").";
                gtk_label_set_text(st->statusLabel, msg.c_str());
            }
        }
    }
    delete payload;
    return G_SOURCE_REMOVE;
}

void onStreamingButtonGtk(GtkButton*, gpointer userData) {
    auto* st = static_cast<StreamingGtkState*>(userData);
    if (!st->finished.load()) {
        st->cancelRequested.store(true);
        gtk_widget_set_sensitive(st->button, FALSE);
        gtk_label_set_text(st->statusLabel, "Cancelling...");
    } else {
        gtk_dialog_response(GTK_DIALOG(st->dialog), GTK_RESPONSE_CLOSE);
    }
}

void runStreamingGitGtk(
    const std::string& worktreeRoot,
    const std::string& title,
    const std::vector<std::string>& gitArgs,
    GtkWindow* parent) {
    StreamingGtkState state;
    state.dialog = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(state.dialog), title.c_str());
    if (parent) {
        gtk_window_set_transient_for(GTK_WINDOW(state.dialog), parent);
    }
    gtk_window_set_modal(GTK_WINDOW(state.dialog), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(state.dialog), 620, 380);

    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(state.dialog));
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(content), box, TRUE, TRUE, 0);

    GtkWidget* statusLbl = gtk_label_new("Running git command...");
    gtk_widget_set_halign(statusLbl, GTK_ALIGN_START);
    state.statusLabel = GTK_LABEL(statusLbl);
    gtk_box_pack_start(GTK_BOX(box), statusLbl, FALSE, FALSE, 0);

    GtkWidget* textView = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(textView), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(textView), TRUE);
    state.buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(textView));

    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), textView);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);

    state.button = gtk_button_new_with_label("Cancel");
    gtk_widget_set_halign(state.button, GTK_ALIGN_END);
    g_signal_connect(state.button, "clicked", G_CALLBACK(onStreamingButtonGtk), &state);
    gtk_box_pack_start(GTK_BOX(box), state.button, FALSE, FALSE, 0);

    gtk_widget_show_all(content);

    std::thread worker([&]() {
        int code = GitProcess::runGitStreaming(
            worktreeRoot,
            gitArgs,
            [&](const std::string& line) {
                auto* payload = new LinePayload{&state, line, false, 0};
                g_idle_add(applyStreamingPayloadIdle, payload);
            },
            &state.cancelRequested);
        state.finished.store(true);
        auto* donePayload = new LinePayload{&state, {}, true, code};
        g_idle_add(applyStreamingPayloadIdle, donePayload);
    });

    gtk_dialog_run(GTK_DIALOG(state.dialog));
    state.alive.store(false);
    if (!state.finished.load()) {
        state.cancelRequested.store(true);
    }
    if (worker.joinable()) {
        worker.join();
    }
    gtk_widget_destroy(state.dialog);
}

} // namespace

void dispatchActionAndDialogsGtk(
    const std::string& actionId,
    const SelectionContext& context,
    DcGitConfig& config,
    const std::string& configFilePath,
    const std::string& helperBinaryPath,
    GtkWindow* parent) {
    ActionResolution res = MenuModel::executeOrRouteAction(actionId, context, config);
    switch (res.kind) {
    case ActionUiKind::Completed:
        break;
    case ActionUiKind::CopyToClipboard:
        copyTextGtkClipboard(res.clipboardText);
        break;
    case ActionUiKind::ShowMessage:
        showMessageGtk(parent, GTK_MESSAGE_INFO, res.title, res.message);
        break;
    case ActionUiKind::ShowError:
        showMessageGtk(parent, GTK_MESSAGE_ERROR, res.title, res.message);
        break;
    case ActionUiKind::OpenSettingsDialog:
        runSettingsDialogGtk(config, configFilePath, helperBinaryPath, parent);
        break;
    case ActionUiKind::OpenRevertDialog:
        runRevertGtk(context, parent);
        break;
    case ActionUiKind::OpenCleanDialog:
        runCleanGtk(context, parent);
        break;
    case ActionUiKind::OpenRemoveTrackingDialog:
        runRemoveTrackingGtk(context, parent);
        break;
    case ActionUiKind::OpenSwitchBranchDialog:
        runSwitchBranchGtk(context, parent);
        break;
    case ActionUiKind::OpenStashSaveDialog:
        runStashSaveGtk(context, parent);
        break;
    case ActionUiKind::OpenStashListDialog:
        runStashListGtk(context, config, parent);
        break;
    case ActionUiKind::OpenStreamingGitDialog:
        runStreamingGitGtk(context.repo.worktreeRoot, res.title, res.streamingGitArgs, parent);
        break;
    }
}

} // namespace dcgit::gtk3
