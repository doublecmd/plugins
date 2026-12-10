#include "GitProcess.h"
extern "C" {
#include "extension.h"
#include "wfxplugin.h"
}

#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::vector<WCHAR> toUtf16(const std::string& utf8) {
    std::vector<WCHAR> out;
    size_t i = 0;
    while (i < utf8.size()) {
        uint8_t b0 = static_cast<uint8_t>(utf8[i]);
        uint32_t cp = 0;
        if ((b0 & 0x80) == 0) {
            cp = b0;
            ++i;
        } else if ((b0 & 0xE0) == 0xC0) {
            cp = ((b0 & 0x1F) << 6) | (static_cast<uint8_t>(utf8[i + 1]) & 0x3F);
            i += 2;
        } else if ((b0 & 0xF0) == 0xE0) {
            cp = ((b0 & 0x0F) << 12) |
                 ((static_cast<uint8_t>(utf8[i + 1]) & 0x3F) << 6) |
                 (static_cast<uint8_t>(utf8[i + 2]) & 0x3F);
            i += 3;
        } else {
            cp = '?';
            ++i;
        }
        out.push_back(static_cast<WCHAR>(cp));
    }
    out.push_back(0);
    return out;
}

std::string fromUtf16(const WCHAR* u16) {
    std::string out;
    for (size_t i = 0; u16[i] != 0; ++i) {
        uint32_t cp = u16[i];
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

void verifyWfxModule(const std::string& wfxPath, const fs::path& repoDir, const fs::path& confDir) {
    void* handle = dlopen(wfxPath.c_str(), RTLD_NOW);
    if (!handle) {
        std::cerr << "dlopen failed for " << wfxPath << ": " << dlerror() << "\n";
        std::abort();
    }

    auto extInit = reinterpret_cast<void (*)(tExtensionStartupInfo*)>(dlsym(handle, "ExtensionInitialize"));
    auto fsInitW = reinterpret_cast<int (*)(int, tProgressProcW, tLogProcW, tRequestProcW)>(dlsym(handle, "FsInitW"));
    auto fsGetRoot = reinterpret_cast<void (*)(char*, int)>(dlsym(handle, "FsGetDefRootName"));
    auto fsFindFirstW = reinterpret_cast<HANDLE (*)(WCHAR*, WIN32_FIND_DATAW*)>(dlsym(handle, "FsFindFirstW"));
    auto fsFindNextW = reinterpret_cast<BOOL (*)(HANDLE, WIN32_FIND_DATAW*)>(dlsym(handle, "FsFindNextW"));
    auto fsFindClose = reinterpret_cast<int (*)(HANDLE)>(dlsym(handle, "FsFindClose"));
    auto fsMkDirW = reinterpret_cast<BOOL (*)(WCHAR*)>(dlsym(handle, "FsMkDirW"));
    auto fsRemoveDirW = reinterpret_cast<BOOL (*)(WCHAR*)>(dlsym(handle, "FsRemoveDirW"));
    auto fsLinksLocal = reinterpret_cast<BOOL (*)(void)>(dlsym(handle, "FsLinksToLocalFiles"));
    auto fsGetLocalW = reinterpret_cast<BOOL (*)(WCHAR*, int)>(dlsym(handle, "FsGetLocalNameW"));
    auto fsExecW = reinterpret_cast<int (*)(HWND, WCHAR*, WCHAR*)>(dlsym(handle, "FsExecuteFileW"));
    auto fsDefaultViewW = reinterpret_cast<BOOL (*)(WCHAR*, WCHAR*, WCHAR*, WCHAR*, int)>(dlsym(handle, "FsContentGetDefaultViewW"));
    auto fsContentValW = reinterpret_cast<int (*)(WCHAR*, int, int, void*, int, int)>(dlsym(handle, "FsContentGetValueW"));

    assert(extInit && fsInitW && fsGetRoot && fsFindFirstW && fsFindNextW && fsFindClose);
    assert(fsMkDirW && fsRemoveDirW && fsLinksLocal && fsGetLocalW && fsExecW && fsDefaultViewW && fsContentValW);

    tExtensionStartupInfo startup {};
    startup.StructSize = sizeof(tExtensionStartupInfo);
    std::strncpy(startup.PluginDir, fs::current_path().string().c_str(), EXT_MAX_PATH - 1);
    std::strncpy(startup.PluginConfDir, confDir.string().c_str(), EXT_MAX_PATH - 1);
    extInit(&startup);

    assert(fsInitW(1, nullptr, nullptr, nullptr) == 0);
    assert(fsLinksLocal() == 1);

    char rootName[64] = {0};
    fsGetRoot(rootName, sizeof(rootName));
    assert(std::string(rootName) == "Git");

    // Bookmark repo via FsMkDirW
    auto mkPath = toUtf16(repoDir.string());
    assert(fsMkDirW(mkPath.data()) == 1);

    // List root "/"
    auto slash = toUtf16("/");
    WIN32_FIND_DATAW fd {};
    HANDLE hRoot = fsFindFirstW(slash.data(), &fd);
    assert(hRoot != reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1)));
    assert(fromUtf16(fd.cFileName) == "sample_repo");
    assert((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    assert(fsFindNextW(hRoot, &fd) == 0);
    fsFindClose(hRoot);

    // Query WFX content column Branch on "/sample_repo"
    auto repoVPath = toUtf16("/sample_repo");
    WCHAR branchBuf[128] = {0};
    assert(fsContentValW(repoVPath.data(), 0, 0, branchBuf, sizeof(branchBuf), 0) == ft_stringw);
    assert(fromUtf16(branchBuf) == "main");

    // List "/sample_repo" -> [Open Repo in Panel] + dirty file
    std::vector<std::string> listedNames;
    HANDLE hRepo = fsFindFirstW(repoVPath.data(), &fd);
    assert(hRepo != reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1)));
    do {
        listedNames.push_back(fromUtf16(fd.cFileName));
    } while (fsFindNextW(hRepo, &fd) != 0);
    fsFindClose(hRepo);
    assert(listedNames.size() == 2);
    assert(listedNames[0] == "[Open Repo in Panel]");

    // Verify FS_EXEC_SYMLINK navigation on [Open Repo in Panel]
    WCHAR execBuf[MAX_PATH] = {0};
    auto openTarget = toUtf16("/sample_repo/[Open Repo in Panel]");
    std::memcpy(execBuf, openTarget.data(), openTarget.size() * sizeof(WCHAR));
    auto openVerb = toUtf16("open");
    assert(fsExecW(nullptr, execBuf, openVerb.data()) == FS_EXEC_SYMLINK);
    assert(fromUtf16(execBuf) == repoDir.string() + "/");

    // Verify FsGetLocalNameW resolves flat dirty entry back to real file on disk
    WCHAR localBuf[MAX_PATH] = {0};
    auto dirtyVirtual = toUtf16("/sample_repo/" + listedNames[1]);
    std::memcpy(localBuf, dirtyVirtual.data(), dirtyVirtual.size() * sizeof(WCHAR));
    assert(fsGetLocalW(localBuf, MAX_PATH) == 1);
    assert(fs::exists(fromUtf16(localBuf)));

    // Verify FsContentGetDefaultViewW
    WCHAR vc[512], vh[512], vw[512], vo[512];
    assert(fsDefaultViewW(vc, vh, vw, vo, 512) == 1);
    assert(fromUtf16(vc).find("[=<fs>.Branch]") != std::string::npos);

    // Unregister bookmark via FsRemoveDirW (and ensure real repo on disk is untouched!)
    assert(fsRemoveDirW(repoVPath.data()) == 1);
    assert(fs::exists(repoDir / "sub" / "edited.txt"));

    dlclose(handle);
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: test_dcgit_wfx <plugin1.wfx> [plugin2.wfx...]\n";
        return 1;
    }

    char tmpTemplate[] = "/tmp/dcgit_wfx_test_XXXXXX";
    char* tmpCreated = mkdtemp(tmpTemplate);
    assert(tmpCreated != nullptr);
    fs::path root(tmpCreated);
    fs::path repoDir = root / "sample_repo";
    fs::create_directories(repoDir / "sub");

    assert(dcgit::GitProcess::runGitCapture(repoDir.string(), {"init", "-b", "main"}).succeeded());
    assert(dcgit::GitProcess::runGitCapture(repoDir.string(), {"config", "user.email", "t@e.com"}).succeeded());
    assert(dcgit::GitProcess::runGitCapture(repoDir.string(), {"config", "user.name", "Tester"}).succeeded());
    assert(dcgit::GitProcess::runGitCapture(repoDir.string(), {"config", "commit.gpgsign", "false"}).succeeded());

    {
        std::ofstream f(repoDir / "sub" / "edited.txt");
        f << "v1\n";
    }
    assert(dcgit::GitProcess::runGitCapture(repoDir.string(), {"add", "."}).succeeded());
    assert(dcgit::GitProcess::runGitCapture(repoDir.string(), {"commit", "-m", "init"}).succeeded());
    {
        std::ofstream f(repoDir / "sub" / "edited.txt", std::ios::trunc);
        f << "v2 dirty\n";
    }

    for (int i = 1; i < argc; ++i) {
        fs::path confDir = root / ("conf_" + std::to_string(i));
        fs::create_directories(confDir);
        verifyWfxModule(argv[i], repoDir, confDir);
        std::cout << "Verified WFX ABI & lifecycle for: " << argv[i] << "\n";
    }

    fs::remove_all(root);
    std::cout << "All WFX tests passed!\n";
    return 0;
}
