#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace dcgit {

struct ProcessResult {
    int exitCode = -1;
    std::string standardOutput;
    std::string standardError;
    bool launched = false;

    bool succeeded() const { return launched && exitCode == 0; }
};

class GitProcess {
public:
    static ProcessResult runCapture(
        const std::string& workingDirectory,
        const std::vector<std::string>& executableAndArguments);

    static ProcessResult runGitCapture(
        const std::string& workingDirectory,
        const std::vector<std::string>& gitArguments);

    static int runGitStreaming(
        const std::string& workingDirectory,
        const std::vector<std::string>& gitArguments,
        const std::function<void(const std::string&)>& onOutputLine,
        std::atomic<bool>* cancelRequested = nullptr);

    static bool spawnDetached(
        const std::string& workingDirectory,
        const std::vector<std::string>& executableAndArguments,
        std::string* errorMessage = nullptr);

    static std::string findExecutableInPath(const std::string& executableName);

    static std::vector<std::string> splitCommandTemplate(const std::string& commandLine);
};

} // namespace dcgit
