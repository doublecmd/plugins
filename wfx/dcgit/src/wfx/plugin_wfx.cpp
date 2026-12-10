#include "DcGitConfig.h"
#include "GitProcess.h"
#include "GitRepo.h"
#include "WfxEngine.h"

extern "C" {
#include "extension.h"
#include "wfxplugin.h"
}

#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#ifndef DCGIT_HELPER_BINARY
#define DCGIT_HELPER_BINARY "dcgit_qt6"
#endif

#define EXPORT __attribute__((visibility("default")))

namespace {

namespace fs = std::filesystem;
using namespace dcgit;

const HANDLE kInvalidHandle = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1));

std::mutex gStateMutex;
std::string gPluginDirectory;
std::string gConfigFilePath;
int gPluginNumber = 0;

std::string utf16ToUtf8(const WCHAR* utf16) {
    if (!utf16) {
        return {};
    }
    std::string out;
    for (size_t i = 0; utf16[i] != 0; ++i) {
        uint32_t codepoint = utf16[i];
        if (codepoint >= 0xD800 && codepoint <= 0xDBFF &&
            utf16[i + 1] >= 0xDC00 && utf16[i + 1] <= 0xDFFF) {
            uint32_t low = utf16[++i];
            codepoint = 0x10000 + (((codepoint - 0xD800) << 10) | (low - 0xDC00));
        }

        if (codepoint <= 0x7F) {
            out.push_back(static_cast<char>(codepoint));
        } else if (codepoint <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
            out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        } else if (codepoint <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
            out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
            out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
    }
    return out;
}

void utf8ToUtf16Buffer(const std::string& utf8, WCHAR* dest, size_t maxUnits) {
    if (!dest || maxUnits == 0) {
        return;
    }
    size_t outIdx = 0;
    size_t i = 0;
    while (i < utf8.size() && outIdx + 1 < maxUnits) {
        uint8_t b0 = static_cast<uint8_t>(utf8[i]);
        uint32_t codepoint = 0;
        if ((b0 & 0x80) == 0) {
            codepoint = b0;
            ++i;
        } else if ((b0 & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            codepoint = ((b0 & 0x1F) << 6) | (static_cast<uint8_t>(utf8[i + 1]) & 0x3F);
            i += 2;
        } else if ((b0 & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            codepoint = ((b0 & 0x0F) << 12) |
                        ((static_cast<uint8_t>(utf8[i + 1]) & 0x3F) << 6) |
                        (static_cast<uint8_t>(utf8[i + 2]) & 0x3F);
            i += 3;
        } else if ((b0 & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            codepoint = ((b0 & 0x07) << 18) |
                        ((static_cast<uint8_t>(utf8[i + 1]) & 0x3F) << 12) |
                        ((static_cast<uint8_t>(utf8[i + 2]) & 0x3F) << 6) |
                        (static_cast<uint8_t>(utf8[i + 3]) & 0x3F);
            i += 4;
        } else {
            codepoint = '?';
            ++i;
        }

        if (codepoint <= 0xFFFF) {
            dest[outIdx++] = static_cast<WCHAR>(codepoint);
        } else {
            if (outIdx + 2 >= maxUnits) {
                break;
            }
            codepoint -= 0x10000;
            dest[outIdx++] = static_cast<WCHAR>(0xD800 | (codepoint >> 10));
            dest[outIdx++] = static_cast<WCHAR>(0xDC00 | (codepoint & 0x3FF));
        }
    }
    dest[outIdx] = 0;
}

FILETIME unixTimeToFileTime(int64_t unixSeconds) {
    FILETIME ft{0, 0};
    if (unixSeconds <= 0) {
        return ft;
    }
    uint64_t ticks = static_cast<uint64_t>(unixSeconds) * 10000000ULL + 116444736000000000ULL;
    ft.dwLowDateTime = static_cast<DWORD>(ticks & 0xFFFFFFFFULL);
    ft.dwHighDateTime = static_cast<DWORD>(ticks >> 32);
    return ft;
}

std::string resolvePluginDirectoryLocked() {
    if (!gPluginDirectory.empty()) {
        return gPluginDirectory;
    }
    Dl_info info {};
    if (dladdr(reinterpret_cast<const void*>(&resolvePluginDirectoryLocked), &info) != 0 &&
        info.dli_fname) {
        gPluginDirectory = fs::path(info.dli_fname).parent_path().string();
    }
    return gPluginDirectory;
}

std::string resolveConfigPathLocked() {
    if (!gConfigFilePath.empty()) {
        return gConfigFilePath;
    }
    gConfigFilePath = DcGitConfig::defaultConfigFilePath();
    return gConfigFilePath;
}

std::string resolveHelperExecutablePath() {
    std::lock_guard<std::mutex> lock(gStateMutex);
    std::string dir = resolvePluginDirectoryLocked();
    if (!dir.empty()) {
        fs::path candidate = fs::path(dir) / DCGIT_HELPER_BINARY;
        std::error_code ec;
        if (fs::exists(candidate, ec)) {
            return candidate.string();
        }
    }
    std::string fromPath = GitProcess::findExecutableInPath(DCGIT_HELPER_BINARY);
    return fromPath.empty() ? std::string(DCGIT_HELPER_BINARY) : fromPath;
}

std::string currentConfigPath() {
    std::lock_guard<std::mutex> lock(gStateMutex);
    return resolveConfigPathLocked();
}

DcGitConfig loadCurrentConfig() {
    DcGitConfig cfg;
    cfg.loadFromFile(currentConfigPath());
    return cfg;
}

struct FindContext {
    std::vector<WfxVirtualEntry> entries;
    size_t nextIndex = 0;
};

void fillFindDataW(const WfxVirtualEntry& entry, WIN32_FIND_DATAW* outData) {
    std::memset(outData, 0, sizeof(WIN32_FIND_DATAW));
    if (entry.isDirectory) {
        outData->dwFileAttributes = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_UNIX_MODE;
        outData->dwReserved0 = 0040755;
    } else {
        outData->dwFileAttributes = FILE_ATTRIBUTE_UNIX_MODE;
        outData->dwReserved0 = 0100644;
        outData->nFileSizeLow = static_cast<DWORD>(entry.fileSize & 0xFFFFFFFFULL);
        outData->nFileSizeHigh = static_cast<DWORD>(entry.fileSize >> 32);
    }
    FILETIME ft = unixTimeToFileTime(entry.modifiedUnixTime);
    outData->ftLastWriteTime = ft;
    outData->ftCreationTime = ft;
    outData->ftLastAccessTime = ft;
    utf8ToUtf16Buffer(entry.displayName, outData->cFileName, MAX_PATH);
}

void fillFindDataA(const WfxVirtualEntry& entry, WIN32_FIND_DATAA* outData) {
    std::memset(outData, 0, sizeof(WIN32_FIND_DATAA));
    if (entry.isDirectory) {
        outData->dwFileAttributes = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_UNIX_MODE;
        outData->dwReserved0 = 0040755;
    } else {
        outData->dwFileAttributes = FILE_ATTRIBUTE_UNIX_MODE;
        outData->dwReserved0 = 0100644;
        outData->nFileSizeLow = static_cast<DWORD>(entry.fileSize & 0xFFFFFFFFULL);
        outData->nFileSizeHigh = static_cast<DWORD>(entry.fileSize >> 32);
    }
    FILETIME ft = unixTimeToFileTime(entry.modifiedUnixTime);
    outData->ftLastWriteTime = ft;
    outData->ftCreationTime = ft;
    outData->ftLastAccessTime = ft;
    std::strncpy(outData->cFileName, entry.displayName.c_str(), MAX_PATH - 1);
    outData->cFileName[MAX_PATH - 1] = '\0';
}

bool spawnHelperForPlan(const WfxExecPlan& plan) {
    std::string helper = resolveHelperExecutablePath();
    std::string cfgPath = currentConfigPath();

    std::vector<std::string> args = {helper, "--config", cfgPath};
    if (plan.action == WfxExecAction::OpenSettingsDialog) {
        args.push_back("--settings");
    } else if (plan.action == WfxExecAction::SpawnHelperPopup) {
        args.push_back("--popup");
        if (!plan.targetLocalPath.empty()) {
            args.push_back(plan.targetLocalPath);
        }
    } else if (plan.action == WfxExecAction::SpawnHelperExec) {
        args.push_back("--exec");
        args.push_back(plan.helperActionId);
        if (!plan.targetLocalPath.empty()) {
            args.push_back(plan.targetLocalPath);
        }
    } else {
        return false;
    }
    return GitProcess::spawnDetached("", args);
}

} // namespace

extern "C" {

EXPORT void DCPCALL ExtensionInitialize(tExtensionStartupInfo* StartupInfo) {
    if (!StartupInfo) {
        return;
    }
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (StartupInfo->PluginDir[0] != '\0') {
        gPluginDirectory = StartupInfo->PluginDir;
    }
    if (StartupInfo->PluginConfDir[0] != '\0') {
        gConfigFilePath = (fs::path(StartupInfo->PluginConfDir) / "dcgit.ini").string();
    }
}

EXPORT void DCPCALL ExtensionFinalize(void* Reserved) {
    (void)Reserved;
}

EXPORT void DCPCALL FsSetDefaultParams(FsDefaultParamStruct* dps) {
    if (!dps || dps->DefaultIniName[0] == '\0') {
        return;
    }
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (gConfigFilePath.empty()) {
        fs::path iniDir = fs::path(dps->DefaultIniName).parent_path();
        if (!iniDir.empty()) {
            gConfigFilePath = (iniDir / "dcgit.ini").string();
        }
    }
}

EXPORT void DCPCALL FsGetDefRootName(char* DefRootName, int maxlen) {
    if (!DefRootName || maxlen <= 0) {
        return;
    }
    std::strncpy(DefRootName, "Git", static_cast<size_t>(maxlen - 1));
    DefRootName[maxlen - 1] = '\0';
}

EXPORT int DCPCALL FsInitW(
    int PluginNr,
    tProgressProcW pProgressProcW,
    tLogProcW pLogProcW,
    tRequestProcW pRequestProcW) {
    (void)pProgressProcW;
    (void)pLogProcW;
    (void)pRequestProcW;
    gPluginNumber = PluginNr;
    return 0;
}

EXPORT int DCPCALL FsInit(
    int PluginNr,
    tProgressProc pProgressProc,
    tLogProc pLogProc,
    tRequestProc pRequestProc) {
    (void)pProgressProc;
    (void)pLogProc;
    (void)pRequestProc;
    gPluginNumber = PluginNr;
    return 0;
}

EXPORT HANDLE DCPCALL FsFindFirstW(WCHAR* Path, WIN32_FIND_DATAW* FindData) {
    if (!Path || !FindData) {
        return kInvalidHandle;
    }
    DcGitConfig cfg = loadCurrentConfig();
    auto entries = WfxEngine::listDirectory(utf16ToUtf8(Path), cfg);
    if (entries.empty()) {
        return kInvalidHandle;
    }

    auto* ctx = new FindContext();
    ctx->entries = std::move(entries);
    fillFindDataW(ctx->entries[0], FindData);
    ctx->nextIndex = 1;
    return reinterpret_cast<HANDLE>(ctx);
}

EXPORT BOOL DCPCALL FsFindNextW(HANDLE Hdl, WIN32_FIND_DATAW* FindData) {
    if (!Hdl || Hdl == kInvalidHandle || !FindData) {
        return 0;
    }
    auto* ctx = reinterpret_cast<FindContext*>(Hdl);
    if (ctx->nextIndex >= ctx->entries.size()) {
        return 0;
    }
    fillFindDataW(ctx->entries[ctx->nextIndex++], FindData);
    return 1;
}

EXPORT HANDLE DCPCALL FsFindFirst(char* Path, WIN32_FIND_DATAA* FindData) {
    if (!Path || !FindData) {
        return kInvalidHandle;
    }
    DcGitConfig cfg = loadCurrentConfig();
    auto entries = WfxEngine::listDirectory(Path, cfg);
    if (entries.empty()) {
        return kInvalidHandle;
    }
    auto* ctx = new FindContext();
    ctx->entries = std::move(entries);
    fillFindDataA(ctx->entries[0], FindData);
    ctx->nextIndex = 1;
    return reinterpret_cast<HANDLE>(ctx);
}

EXPORT BOOL DCPCALL FsFindNext(HANDLE Hdl, WIN32_FIND_DATAA* FindData) {
    if (!Hdl || Hdl == kInvalidHandle || !FindData) {
        return 0;
    }
    auto* ctx = reinterpret_cast<FindContext*>(Hdl);
    if (ctx->nextIndex >= ctx->entries.size()) {
        return 0;
    }
    fillFindDataA(ctx->entries[ctx->nextIndex++], FindData);
    return 1;
}

EXPORT int DCPCALL FsFindClose(HANDLE Hdl) {
    if (Hdl && Hdl != kInvalidHandle) {
        delete reinterpret_cast<FindContext*>(Hdl);
    }
    return 0;
}

EXPORT BOOL DCPCALL FsLinksToLocalFiles(void) {
    return 1;
}

EXPORT BOOL DCPCALL FsGetLocalNameW(WCHAR* RemoteName, int maxlen) {
    if (!RemoteName || maxlen <= 0) {
        return 0;
    }
    DcGitConfig cfg = loadCurrentConfig();
    std::string localFile;
    if (!WfxEngine::resolveLocalFileForVirtualPath(utf16ToUtf8(RemoteName), cfg, &localFile)) {
        return 0;
    }
    utf8ToUtf16Buffer(localFile, RemoteName, static_cast<size_t>(maxlen));
    return 1;
}

EXPORT int DCPCALL FsExecuteFileW(HWND MainWin, WCHAR* RemoteName, WCHAR* Verb) {
    (void)MainWin;
    if (!RemoteName || !Verb) {
        return FS_EXEC_ERROR;
    }

    DcGitConfig cfg = loadCurrentConfig();
    WfxExecPlan plan = WfxEngine::planExecute(utf16ToUtf8(RemoteName), utf16ToUtf8(Verb), cfg);
    if (plan.action == WfxExecAction::NavigateToLocalDirectory) {
        utf8ToUtf16Buffer(plan.targetLocalPath, RemoteName, MAX_PATH);
        return FS_EXEC_SYMLINK;
    }
    if (plan.action == WfxExecAction::None) {
        return FS_EXEC_OK;
    }
    return spawnHelperForPlan(plan) ? FS_EXEC_OK : FS_EXEC_ERROR;
}

EXPORT BOOL DCPCALL FsMkDirW(WCHAR* Path) {
    if (!Path) {
        return 0;
    }
    std::string virtualPath = utf16ToUtf8(Path);
    // Strip leading slash if user typed an absolute path like /home/user/repo into F7 at root
    DcGitConfig cfg = loadCurrentConfig();
    if (cfg.addRepository(virtualPath)) {
        return cfg.saveToFile(currentConfigPath()) ? 1 : 0;
    }

    // Otherwise open the GUI folder chooser via helper --add-repo
    std::string helper = resolveHelperExecutablePath();
    ProcessResult res = GitProcess::runCapture("", {helper, "--add-repo", "--config", currentConfigPath()});
    return res.succeeded() ? 1 : 0;
}

EXPORT BOOL DCPCALL FsRemoveDirW(WCHAR* RemoteName) {
    if (!RemoteName) {
        return 0;
    }
    DcGitConfig cfg = loadCurrentConfig();
    return WfxEngine::unregisterRepoAtVirtualPath(utf16ToUtf8(RemoteName), cfg, currentConfigPath()) ? 1 : 0;
}

EXPORT BOOL DCPCALL FsDeleteFileW(WCHAR* RemoteName) {
    if (!RemoteName) {
        return 0;
    }
    DcGitConfig cfg = loadCurrentConfig();
    WfxExecPlan plan = WfxEngine::planDeleteFile(utf16ToUtf8(RemoteName), cfg);
    if (plan.action == WfxExecAction::None) {
        return 0;
    }
    // Run synchronously so Double Commander refreshes the WFX listing after Revert/Clean dialog closes
    std::string helper = resolveHelperExecutablePath();
    ProcessResult res = GitProcess::runCapture(
        "",
        {helper, "--config", currentConfigPath(), "--exec", plan.helperActionId, plan.targetLocalPath});
    return res.succeeded() ? 1 : 0;
}

EXPORT int DCPCALL FsContentGetSupportedField(int FieldIndex, char* FieldName, char* Units, int maxlen) {
    if (!FieldName || !Units || maxlen <= 0) {
        return ft_nomorefields;
    }
    Units[0] = '\0';
    const char* name = nullptr;
    switch (FieldIndex) {
    case 0:
        name = "Branch";
        break;
    case 1:
        name = "Status";
        break;
    case 2:
        name = "LocalPath";
        break;
    default:
        return ft_nomorefields;
    }
    std::strncpy(FieldName, name, static_cast<size_t>(maxlen - 1));
    FieldName[maxlen - 1] = '\0';
    return ft_stringw;
}

EXPORT int DCPCALL FsContentGetValueW(
    WCHAR* FileName,
    int FieldIndex,
    int UnitIndex,
    void* FieldValue,
    int maxlen,
    int flags) {
    (void)UnitIndex;
    (void)flags;
    if (!FileName || !FieldValue || maxlen <= 0) {
        return ft_fieldempty;
    }

    std::string vpath = utf16ToUtf8(FileName);
    fs::path p(vpath);
    std::string parentDir = p.parent_path().generic_string();
    if (parentDir.empty()) {
        parentDir = "/";
    }
    std::string baseName = p.filename().string();

    DcGitConfig cfg = loadCurrentConfig();
    auto items = WfxEngine::listDirectory(parentDir, cfg);
    for (const auto& item : items) {
        if (item.displayName == baseName) {
            std::string value;
            if (FieldIndex == 0) value = item.branchText;
            else if (FieldIndex == 1) value = item.statusText;
            else if (FieldIndex == 2) value = item.localTargetPath;
            else return ft_nosuchfield;

            if (value.empty()) {
                return ft_fieldempty;
            }
            utf8ToUtf16Buffer(
                value,
                reinterpret_cast<WCHAR*>(FieldValue),
                static_cast<size_t>(maxlen) / sizeof(WCHAR));
            return ft_stringw;
        }
    }
    return ft_fieldempty;
}

EXPORT BOOL DCPCALL FsContentGetDefaultViewW(
    WCHAR* ViewContents,
    WCHAR* ViewHeaders,
    WCHAR* ViewWidths,
    WCHAR* ViewOptions,
    int maxlen) {
    if (!ViewContents || !ViewHeaders || !ViewWidths || !ViewOptions || maxlen <= 0) {
        return 0;
    }
    size_t maxUnits = static_cast<size_t>(maxlen);
    utf8ToUtf16Buffer("[=<fs>.Branch]\\n[=<fs>.Status]\\n[=<fs>.LocalPath]", ViewContents, maxUnits);
    utf8ToUtf16Buffer("Branch\\nStatus\\nPath", ViewHeaders, maxUnits);
    utf8ToUtf16Buffer("180,0,90,130,240", ViewWidths, maxUnits);
    utf8ToUtf16Buffer("-1|0", ViewOptions, maxUnits);
    return 1;
}

} // extern "C"
