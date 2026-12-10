#include "PopupMenuGtk.h"

#include <cstring>

namespace dcgit::gtk3 {

namespace {

enum {
    COL_ICON_NAME = 0,
    COL_LABEL = 1,
    COL_ACTION_ID = 2,
    COL_IS_SEPARATOR = 3,
    NUM_POPUP_COLS
};

struct PopupGtkState {
    GtkWidget* dialog = nullptr;
    GtkEntry* searchEntry = nullptr;
    GtkTreeStore* treeStore = nullptr;
    GtkTreeModelFilter* filterModel = nullptr;
    GtkTreeView* treeView = nullptr;
    std::string chosenActionId;
};

void appendMenuNodesGtk(GtkTreeStore* store, GtkTreeIter* parentIter, const std::vector<MenuNode>& nodes) {
    for (const auto& node : nodes) {
        GtkTreeIter iter;
        gtk_tree_store_append(store, &iter, parentIter);
        if (node.isSeparator) {
            gtk_tree_store_set(store, &iter,
                               COL_ICON_NAME, "",
                               COL_LABEL, "────────────────────────",
                               COL_ACTION_ID, "",
                               COL_IS_SEPARATOR, TRUE,
                               -1);
            continue;
        }
        gtk_tree_store_set(store, &iter,
                           COL_ICON_NAME, node.iconName.c_str(),
                           COL_LABEL, node.label.c_str(),
                           COL_ACTION_ID, node.actionId.c_str(),
                           COL_IS_SEPARATOR, FALSE,
                           -1);
        if (!node.children.empty()) {
            appendMenuNodesGtk(store, &iter, node.children);
        }
    }
}

bool iterOrDescendantMatchesGtk(GtkTreeModel* model, GtkTreeIter* iter, const char* foldedQuery) {
    gboolean isSep = FALSE;
    gchar* label = nullptr;
    gtk_tree_model_get(model, iter, COL_LABEL, &label, COL_IS_SEPARATOR, &isSep, -1);
    if (isSep) {
        g_free(label);
        return false;
    }

    gchar* foldedLabel = g_utf8_casefold(label ? label : "", -1);
    bool match = (std::strstr(foldedLabel, foldedQuery) != nullptr);
    g_free(foldedLabel);
    g_free(label);
    if (match) {
        return true;
    }

    GtkTreeIter child;
    if (gtk_tree_model_iter_children(model, &child, iter)) {
        do {
            if (iterOrDescendantMatchesGtk(model, &child, foldedQuery)) {
                return true;
            }
        } while (gtk_tree_model_iter_next(model, &child));
    }
    return false;
}

gboolean popupRowVisibleFunc(GtkTreeModel* model, GtkTreeIter* iter, gpointer userData) {
    auto* state = static_cast<PopupGtkState*>(userData);
    const char* query = gtk_entry_get_text(state->searchEntry);
    if (!query || *query == '\0') {
        return TRUE;
    }
    gchar* folded = g_utf8_casefold(query, -1);
    bool visible = iterOrDescendantMatchesGtk(model, iter, folded);
    g_free(folded);
    return visible ? TRUE : FALSE;
}

void activatePathGtk(PopupGtkState* state, GtkTreePath* path) {
    GtkTreeModel* model = GTK_TREE_MODEL(state->filterModel);
    GtkTreeIter iter;
    if (!gtk_tree_model_get_iter(model, &iter, path)) {
        return;
    }
    gboolean isSep = FALSE;
    gchar* actionId = nullptr;
    gtk_tree_model_get(model, &iter, COL_ACTION_ID, &actionId, COL_IS_SEPARATOR, &isSep, -1);
    if (isSep) {
        g_free(actionId);
        return;
    }
    if (gtk_tree_model_iter_has_child(model, &iter)) {
        if (gtk_tree_view_row_expanded(state->treeView, path)) {
            gtk_tree_view_collapse_row(state->treeView, path);
        } else {
            gtk_tree_view_expand_row(state->treeView, path, FALSE);
        }
        g_free(actionId);
        return;
    }
    if (actionId && *actionId != '\0') {
        state->chosenActionId = actionId;
        g_free(actionId);
        gtk_dialog_response(GTK_DIALOG(state->dialog), GTK_RESPONSE_ACCEPT);
        return;
    }
    g_free(actionId);
}

void onPopupRowActivated(GtkTreeView*, GtkTreePath* path, GtkTreeViewColumn*, gpointer userData) {
    activatePathGtk(static_cast<PopupGtkState*>(userData), path);
}

void onPopupSearchChanged(GtkEditable*, gpointer userData) {
    auto* state = static_cast<PopupGtkState*>(userData);
    gtk_tree_model_filter_refilter(state->filterModel);
    const char* txt = gtk_entry_get_text(state->searchEntry);
    if (txt && *txt != '\0') {
        gtk_tree_view_expand_all(state->treeView);
    } else {
        gtk_tree_view_collapse_all(state->treeView);
    }
}

gboolean onSearchKeyPressGtk(GtkWidget*, GdkEventKey* event, gpointer userData) {
    auto* state = static_cast<PopupGtkState*>(userData);
    if (event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter) {
        GtkTreeSelection* sel = gtk_tree_view_get_selection(state->treeView);
        GtkTreeModel* model = nullptr;
        GtkTreeIter iter;
        if (gtk_tree_selection_get_selected(sel, &model, &iter)) {
            GtkTreePath* path = gtk_tree_model_get_path(model, &iter);
            activatePathGtk(state, path);
            gtk_tree_path_free(path);
            return TRUE;
        }
    }
    if (event->keyval == GDK_KEY_Down) {
        gtk_widget_grab_focus(GTK_WIDGET(state->treeView));
        return FALSE;
    }
    return FALSE;
}

} // namespace

std::string runPopupMenuGtk(
    const std::string& headerTitle,
    const std::vector<MenuNode>& menuNodes,
    GtkWindow* parent,
    bool constructOnlySmokeTest) {
    PopupGtkState state;
    state.dialog = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(state.dialog), "Git Actions");
    if (parent) {
        gtk_window_set_transient_for(GTK_WINDOW(state.dialog), parent);
    }
    gtk_window_set_default_size(GTK_WINDOW(state.dialog), 420, 480);

    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(state.dialog));
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(content), box, TRUE, TRUE, 0);

    GtkWidget* headerLbl = gtk_label_new(headerTitle.c_str());
    gtk_widget_set_halign(headerLbl, GTK_ALIGN_START);
    PangoAttrList* attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    gtk_label_set_attributes(GTK_LABEL(headerLbl), attrs);
    pango_attr_list_unref(attrs);
    gtk_box_pack_start(GTK_BOX(box), headerLbl, FALSE, FALSE, 0);

    GtkWidget* search = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(search), "Type to filter Git actions (Esc to close)...");
    state.searchEntry = GTK_ENTRY(search);
    gtk_box_pack_start(GTK_BOX(box), search, FALSE, FALSE, 0);

    state.treeStore = gtk_tree_store_new(
        NUM_POPUP_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN);
    appendMenuNodesGtk(state.treeStore, nullptr, menuNodes);

    GtkTreeModel* filterModel = gtk_tree_model_filter_new(GTK_TREE_MODEL(state.treeStore), nullptr);
    state.filterModel = GTK_TREE_MODEL_FILTER(filterModel);
    gtk_tree_model_filter_set_visible_func(state.filterModel, popupRowVisibleFunc, &state, nullptr);

    GtkWidget* tree = gtk_tree_view_new_with_model(filterModel);
    state.treeView = GTK_TREE_VIEW(tree);
    gtk_tree_view_set_headers_visible(state.treeView, FALSE);
    gtk_tree_view_set_activate_on_single_click(state.treeView, TRUE);

    GtkTreeViewColumn* col = gtk_tree_view_column_new();
    GtkCellRenderer* pixRenderer = gtk_cell_renderer_pixbuf_new();
    GtkCellRenderer* txtRenderer = gtk_cell_renderer_text_new();
    gtk_tree_view_column_pack_start(col, pixRenderer, FALSE);
    gtk_tree_view_column_pack_start(col, txtRenderer, TRUE);
    gtk_tree_view_column_add_attribute(col, pixRenderer, "icon-name", COL_ICON_NAME);
    gtk_tree_view_column_add_attribute(col, txtRenderer, "text", COL_LABEL);
    gtk_tree_view_append_column(state.treeView, col);

    g_signal_connect(tree, "row-activated", G_CALLBACK(onPopupRowActivated), &state);
    g_signal_connect(search, "changed", G_CALLBACK(onPopupSearchChanged), &state);
    g_signal_connect(search, "key-press-event", G_CALLBACK(onSearchKeyPressGtk), &state);

    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), tree);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);

    GtkTreeIter firstIter;
    if (gtk_tree_model_get_iter_first(filterModel, &firstIter)) {
        gtk_tree_selection_select_iter(gtk_tree_view_get_selection(state.treeView), &firstIter);
    }

    gtk_widget_show_all(content);
    gtk_widget_grab_focus(search);

    if (!constructOnlySmokeTest) {
        gtk_dialog_run(GTK_DIALOG(state.dialog));
    }

    g_object_unref(filterModel);
    g_object_unref(state.treeStore);
    gtk_widget_destroy(state.dialog);
    return state.chosenActionId;
}

} // namespace dcgit::gtk3
