#pragma once

#include "DcGitConfig.h"

#include <string>

namespace dcgit {

enum class BridgeInstallState {
    NotInstalled,
    DcGitBridgeInstalled,
    ConflictingRabbitVcsInstalled
};

class BridgeInstaller {
public:
    static std::string detectSystemSitePackagesDir();

    static BridgeInstallState inspectSystemBridgeState(std::string* sitePackagesOut = nullptr);

    static bool installUserHicolorEmblems(std::string* errorMessage = nullptr);

    static bool stageBridgePackageToDir(
        const std::string& parentSitePackagesDir,
        std::string* errorMessage = nullptr);

    static bool applyIntegration(
        DcGitConfig& config,
        const std::string& configFilePath,
        const std::string& helperBinaryPath,
        std::string* statusMessage = nullptr);

    static bool uninstallSystemBridgeWithPkexec(std::string* statusMessage = nullptr);

    static std::string describeCurrentIntegrationStatus(
        const DcGitConfig& config,
        const std::string& configFilePath);
};

} // namespace dcgit
