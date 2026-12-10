#pragma once

#include "DcGitConfig.h"
#include "GitRepo.h"

#include <gtk/gtk.h>
#include <string>
#include <vector>

namespace dcgit::gtk3 {

void dispatchActionAndDialogsGtk(
    const std::string& actionId,
    const SelectionContext& context,
    DcGitConfig& config,
    const std::string& configFilePath,
    const std::string& helperBinaryPath,
    GtkWindow* parent = nullptr);

} // namespace dcgit::gtk3
