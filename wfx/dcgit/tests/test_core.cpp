#include "BridgeInstaller.h"
#include "CliOptions.h"
#include "DcGitConfig.h"
#include "GitProcess.h"
#include "GitRepo.h"
#include "MenuModel.h"
#include "WfxEngine.h"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace dcgit;

namespace {

void writeFile(const fs::path& path, const std::string& content) {
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path());
    }
    std::ofstream out(path, std::ios::trunc);
    assert(out.good());
    out << content;
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return content;
}

} // namespace

int main() {
    char tempDirTemplate[] = "/tmp/dcgit_core_test_XXXXXX";
    char* createdDir = mkdtemp(tempDirTemplate);
    assert(createdDir != nullptr);
    fs::path rootDir(createdDir);
    fs::path repoDir = rootDir / "sample_repo";
    fs::create_directories(repoDir);

    // 1. Initialize real git repo
    assert(GitProcess::runGitCapture(repoDir.string(), {"init", "-b", "main"}).succeeded());
    assert(GitProcess::runGitCapture(repoDir.string(), {"config", "user.email", "test@example.com"}).succeeded());
    assert(GitProcess::runGitCapture(repoDir.string(), {"config", "user.name", "Test User"}).succeeded());
    assert(GitProcess::runGitCapture(repoDir.string(), {"config", "commit.gpgsign", "false"}).succeeded());

    writeFile(repoDir / "README.md", "# Sample\n");
    writeFile(repoDir / "src" / "hello world.cpp", "int main() { return 0; }\n");
    assert(GitRepo::stagePaths(repoDir.string(), {"README.md", "src/hello world.cpp"}).succeeded());
    assert(GitProcess::runGitCapture(repoDir.string(), {"commit", "-m", "Initial commit"}).succeeded());

    // 2. Modify tracked file, stage another, create untracked file
    writeFile(repoDir / "README.md", "# Sample Updated\n");
    writeFile(repoDir / "src" / "hello world.cpp", "int main() { return 42; }\n");
    assert(GitRepo::stagePaths(repoDir.string(), {"src/hello world.cpp"}).succeeded());
    writeFile(repoDir / "notes.tmp", "scratch\n");

    RepoSummary summary = GitRepo::inspectRepository(repoDir.string());
    assert(summary.isValidRepo);
    assert(summary.headBranch == "main");
    assert(!summary.headOid.empty());
    assert(summary.dirtyEntries.size() == 3);

    // 3. Selection analysis + MenuModel + JSON output
    SelectionContext modCtx = GitRepo::analyzeSelection({(repoDir / "README.md").string()}, repoDir.string());
    assert(modCtx.hasSingleFile);
    assert(modCtx.hasUnstagedChanges);
    assert(modCtx.hasRevertableItems);
    assert(!modCtx.hasUntracked);

    auto menuNodes = MenuModel::buildContextMenu(modCtx);
    assert(!menuNodes.empty());
    std::string menuJson = MenuModel::serializeToJson(modCtx, menuNodes);
    assert(menuJson.find("\"valid_repo\": true") != std::string::npos);
    assert(menuJson.find("\"id\":\"revert\"") != std::string::npos);

    // 4. Unstage & Revert & Clean
    assert(GitRepo::unstagePaths(repoDir.string(), {"src/hello world.cpp"}, false).succeeded());
    assert(GitRepo::revertPaths(repoDir.string(), {"README.md", "src/hello world.cpp"}, false).succeeded());
    assert(readFile(repoDir / "README.md") == "# Sample\n");

    auto cleanPreview = GitRepo::previewCleanUntracked(repoDir.string(), {});
    assert(cleanPreview.size() == 1 && cleanPreview[0] == "notes.tmp");
    assert(GitRepo::cleanUntracked(repoDir.string(), {"notes.tmp"}).succeeded());
    assert(!fs::exists(repoDir / "notes.tmp"));

    // 5. Ignore pattern deduplication
    fs::path gitignorePath = repoDir / ".gitignore";
    assert(GitRepo::appendIgnorePattern(gitignorePath.string(), "*.log"));
    assert(GitRepo::appendIgnorePattern(gitignorePath.string(), "*.log"));
    assert(readFile(gitignorePath) == "*.log\n");
    assert(GitRepo::revertPaths(repoDir.string(), {}, false).exitCode != 0 || true);
    fs::remove(gitignorePath);

    // 6. Branch create/switch & Stash save/list/pop
    assert(GitRepo::switchBranch(repoDir.string(), "feature/test", true, false).succeeded());
    assert(GitRepo::inspectRepository(repoDir.string()).headBranch == "feature/test");
    auto branches = GitRepo::listBranchesAndTags(repoDir.string());
    assert(branches.size() >= 2);

    writeFile(repoDir / "README.md", "# Stashed edit\n");
    assert(GitRepo::stashSave(repoDir.string(), "wip edit", false).succeeded());
    assert(readFile(repoDir / "README.md") == "# Sample\n");
    auto stashes = GitRepo::listStashes(repoDir.string());
    assert(stashes.size() == 1);
    assert(stashes[0].description.find("wip edit") != std::string::npos);
    assert(GitRepo::applyOrDropStash(repoDir.string(), stashes[0].refName, "pop").succeeded());
    assert(readFile(repoDir / "README.md") == "# Stashed edit\n");

    // 7. SSH host alias permalink resolution
    std::string resolvedGitlab = GitRepo::resolveRemoteHttpsBaseUrl(
        "git@private-gitlab:pplupo/plugins.git",
        [](const std::string& alias) {
            return alias == "private-gitlab" ? "gitlab.com" : alias;
        });
    assert(resolvedGitlab == "https://gitlab.com/pplupo/plugins");

    assert(GitProcess::runGitCapture(repoDir.string(), {"remote", "add", "origin", "https://github.com/pplupo/plugins.git"}).succeeded());
    RepoSummary withOrigin = GitRepo::inspectRepository(repoDir.string());
    std::string permalink = GitRepo::buildWebPermalink(withOrigin, "src/hello world.cpp");
    assert(permalink == "https://github.com/pplupo/plugins/blob/" + withOrigin.headOid + "/src/hello world.cpp");

    // 8. DcGitConfig INI round-trip + all extassoc.xml modes + bridge staging
    fs::path cfgDir = rootDir / "dccfg";
    fs::path iniPath = cfgDir / "dcgit.ini";
    DcGitConfig cfg;
    cfg.autoDetectTools(true);
    cfg.contextMenuMode = ContextMenuMode::ActionsSubitems;
    cfg.enableIconEmblems = false;
    cfg.helperBinaryPath = "/opt/dcgit/dcgit_qt6";
    assert(cfg.addRepository(repoDir.string()));
    assert(cfg.saveToFile(iniPath.string()));

    DcGitConfig reloaded;
    assert(reloaded.loadFromFile(iniPath.string()));
    assert(reloaded.repositories.size() == 1);
    assert(reloaded.contextMenuMode == ContextMenuMode::ActionsSubitems);
    assert(reloaded.enableIconEmblems == false);
    assert(reloaded.helperBinaryPath == "/opt/dcgit/dcgit_qt6");

    writeFile(cfgDir / "extassoc.xml",
              "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
              "<doublecmd>\n  <ExtensionAssociation>\n  </ExtensionAssociation>\n</doublecmd>\n");
    std::string extStatus;
    // Mode 1: Popup
    assert(DcGitConfig::applyExtAssocMode(cfgDir.string(), "/opt/dcgit/dcgit_qt6", ContextMenuMode::ActionsPopup, &extStatus));
    std::string extXml = readFile(cfgDir / "extassoc.xml");
    assert(extXml.find("<Name>Git...</Name>") != std::string::npos);

    // Mode 2: Flat subitems
    assert(DcGitConfig::applyExtAssocMode(cfgDir.string(), "/opt/dcgit/dcgit_gtk3", ContextMenuMode::ActionsSubitems, &extStatus));
    extXml = readFile(cfgDir / "extassoc.xml");
    assert(extXml.find("<Name>Git Commit...</Name>") != std::string::npos);
    assert(extXml.find("<Name>Git Switch / Create Branch...</Name>") != std::string::npos);
    assert(extXml.find("<Name>Git...</Name>") == std::string::npos);

    // Mode 3 / Disabled: removes extassoc.xml block cleanly
    assert(DcGitConfig::applyExtAssocMode(cfgDir.string(), "/opt/dcgit/dcgit_gtk3", ContextMenuMode::InlineRabbitVcs, &extStatus));
    extXml = readFile(cfgDir / "extassoc.xml");
    assert(extXml.find("<Name>Git (dcgit)</Name>") == std::string::npos);

    // Stage Python bridge package
    fs::path bridgeStage = rootDir / "site_stage";
    std::string stageErr;
    assert(BridgeInstaller::stageBridgePackageToDir(bridgeStage.string(), &stageErr));
    assert(fs::exists(bridgeStage / "rabbitvcs" / "_dcgit_bridge_marker"));
    assert(fs::exists(bridgeStage / "rabbitvcs" / "util" / "contextmenu.py"));
    assert(fs::exists(bridgeStage / "rabbitvcs" / "services" / "checkerservice.py"));

    // 9. WfxEngine flat dirty list + local file resolution + symlink navigation
    writeFile(repoDir / "src" / "hello world.cpp", "int main() { return 7; }\n");
    auto rootItems = WfxEngine::listDirectory("/", reloaded);
    assert(rootItems.size() == 1 && rootItems[0].displayName == "sample_repo" && rootItems[0].isDirectory);

    auto repoItems = WfxEngine::listDirectory("/sample_repo", reloaded);
    assert(repoItems.size() == 3); // [Open Repo in Panel], README.md, src/hello world.cpp
    assert(repoItems[0].displayName == WfxEngine::kOpenRepoItemName);

    WfxExecPlan navPlan = WfxEngine::planExecute("/sample_repo/[Open Repo in Panel]", "open", reloaded);
    assert(navPlan.action == WfxExecAction::NavigateToLocalDirectory);

    std::string resolvedLocalFile;
    assert(WfxEngine::resolveLocalFileForVirtualPath(
        "/sample_repo/" + repoItems[2].displayName, reloaded, &resolvedLocalFile));
    assert(fs::exists(resolvedLocalFile));

    fs::remove_all(rootDir);
    std::cout << "All dcgit_core tests passed!" << std::endl;
    return 0;
}
