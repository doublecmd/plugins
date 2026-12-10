#pragma once

#include "DcGitConfig.h"

#include <gtk/gtk.h>
#include <string>

namespace dcgit::gtk3 {

void runSettingsDialogGtk(
    DcGitConfig& config,
    const std::string& configFilePath,
    const std::string& helperBinaryPath,
    GtkWindow* parent = nullptr,
    bool constructOnlySmokeTest = false);

} // namespace dcgit::gtk3
