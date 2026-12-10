#pragma once

#include "MenuModel.h"

#include <gtk/gtk.h>
#include <string>
#include <vector>

namespace dcgit::gtk3 {

std::string runPopupMenuGtk(
    const std::string& headerTitle,
    const std::vector<MenuNode>& menuNodes,
    GtkWindow* parent = nullptr,
    bool constructOnlySmokeTest = false);

} // namespace dcgit::gtk3
