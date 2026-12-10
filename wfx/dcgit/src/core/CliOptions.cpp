#include "CliOptions.h"

#include "DcGitConfig.h"

#include <fstream>
#include <sstream>

namespace dcgit {

namespace {

void appendPathsFromListFile(const std::string& listFilePath, std::vector<std::string>& outPaths) {
    std::ifstream input(listFilePath);
    if (!input) {
        return;
    }
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            outPaths.push_back(line);
        }
    }
}

} // namespace

CliOptions CliOptions::parse(int argc, char* argv[]) {
    CliOptions options;
    options.configFilePath = DcGitConfig::defaultConfigFilePath();

    for (int index = 1; index < argc; ++index) {
        std::string arg(argv[index]);
        if (arg == "--help" || arg == "-h") {
            options.mode = CliCommandMode::PrintHelp;
            return options;
        }
        if (arg == "--popup") {
            options.mode = CliCommandMode::PopupMenu;
            continue;
        }
        if (arg == "--settings") {
            options.mode = CliCommandMode::SettingsDialog;
            continue;
        }
        if (arg == "--add-repo") {
            options.mode = CliCommandMode::AddRepoDialog;
            continue;
        }
        if (arg == "--dump-menu-json") {
            options.mode = CliCommandMode::DumpMenuJson;
            continue;
        }
        if (arg == "--stage-bridge" && index + 1 < argc) {
            options.mode = CliCommandMode::StageBridgePackage;
            options.stageBridgeTargetDir = argv[++index];
            continue;
        }
        if (arg == "--exec" && index + 1 < argc) {
            options.mode = CliCommandMode::ExecuteAction;
            options.actionId = argv[++index];
            continue;
        }
        if (arg == "--config" && index + 1 < argc) {
            options.configFilePath = argv[++index];
            continue;
        }
        if (arg == "--active-panel" && index + 1 < argc) {
            options.activePanelDir = argv[++index];
            continue;
        }
        if (arg == "--target-panel" && index + 1 < argc) {
            options.targetPanelDir = argv[++index];
            continue;
        }
        if (arg == "--filelist" && index + 1 < argc) {
            appendPathsFromListFile(argv[++index], options.selectedPaths);
            continue;
        }
        if (arg == "--") {
            for (int rest = index + 1; rest < argc; ++rest) {
                options.selectedPaths.emplace_back(argv[rest]);
            }
            break;
        }
        options.selectedPaths.push_back(std::move(arg));
    }
    return options;
}

std::string CliOptions::usageText(const std::string& binaryName) {
    std::ostringstream out;
    out << "Usage: " << binaryName << " [MODE] [OPTIONS] [PATHS...]\n\n"
        << "Modes:\n"
        << "  --popup              Open searchable Git context menu popup (default)\n"
        << "  --settings           Open dcgit Settings & tool configuration dialog\n"
        << "  --add-repo           Prompt for a Git repository folder to bookmark in \\\\\\Git\\\n"
        << "  --exec <action_id>   Execute a specific menu action directly\n"
        << "  --dump-menu-json     Print context-filtered menu tree as JSON\n"
        << "  --help               Show this usage message\n\n"
        << "Options:\n"
        << "  --config <file>      Path to dcgit.ini (default: ~/.config/doublecmd/dcgit.ini)\n"
        << "  --active-panel <dir> Active Double Commander panel directory (%Ds)\n"
        << "  --target-panel <dir> Inactive Double Commander panel directory (%Dt)\n"
        << "  --filelist <file>    Newline-delimited UTF-8 file list (%LU)\n";
    return out.str();
}

} // namespace dcgit
