#include "GitProcess.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sstream>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace dcgit {

namespace {

bool setNonBlocking(int fileDescriptor) {
    int flags = fcntl(fileDescriptor, F_GETFL, 0);
    if (flags < 0) {
        return false;
    }
    return fcntl(fileDescriptor, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool isExecutableFile(const std::string& candidatePath) {
    struct stat fileStat {};
    if (stat(candidatePath.c_str(), &fileStat) != 0) {
        return false;
    }
    return S_ISREG(fileStat.st_mode) && access(candidatePath.c_str(), X_OK) == 0;
}

} // namespace

ProcessResult GitProcess::runCapture(
    const std::string& workingDirectory,
    const std::vector<std::string>& executableAndArguments) {
    ProcessResult result;
    if (executableAndArguments.empty()) {
        return result;
    }

    int stdoutPipe[2] = {-1, -1};
    int stderrPipe[2] = {-1, -1};
    if (pipe(stdoutPipe) != 0) {
        return result;
    }
    if (pipe(stderrPipe) != 0) {
        close(stdoutPipe[0]);
        close(stdoutPipe[1]);
        return result;
    }

    pid_t childPid = fork();
    if (childPid < 0) {
        close(stdoutPipe[0]);
        close(stdoutPipe[1]);
        close(stderrPipe[0]);
        close(stderrPipe[1]);
        return result;
    }

    if (childPid == 0) {
        close(stdoutPipe[0]);
        close(stderrPipe[0]);

        int devNull = open("/dev/null", O_RDONLY);
        if (devNull >= 0) {
            dup2(devNull, STDIN_FILENO);
            close(devNull);
        }
        dup2(stdoutPipe[1], STDOUT_FILENO);
        dup2(stderrPipe[1], STDERR_FILENO);
        close(stdoutPipe[1]);
        close(stderrPipe[1]);

        if (!workingDirectory.empty()) {
            if (chdir(workingDirectory.c_str()) != 0) {
                _exit(126);
            }
        }

        setenv("GIT_TERMINAL_PROMPT", "0", 1);
        setenv("LC_ALL", "C.UTF-8", 0);

        std::vector<char*> argvPointers;
        argvPointers.reserve(executableAndArguments.size() + 1);
        for (const auto& argument : executableAndArguments) {
            argvPointers.push_back(const_cast<char*>(argument.c_str()));
        }
        argvPointers.push_back(nullptr);

        execvp(argvPointers[0], argvPointers.data());
        _exit(127);
    }

    close(stdoutPipe[1]);
    close(stderrPipe[1]);
    setNonBlocking(stdoutPipe[0]);
    setNonBlocking(stderrPipe[0]);

    struct pollfd descriptors[2];
    descriptors[0].fd = stdoutPipe[0];
    descriptors[0].events = POLLIN;
    descriptors[1].fd = stderrPipe[0];
    descriptors[1].events = POLLIN;

    int openDescriptors = 2;
    char buffer[4096];
    while (openDescriptors > 0) {
        int ready = poll(descriptors, 2, -1);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        for (int index = 0; index < 2; ++index) {
            if (descriptors[index].fd < 0) {
                continue;
            }
            if (descriptors[index].revents & (POLLIN | POLLHUP | POLLERR)) {
                while (true) {
                    ssize_t bytesRead = read(descriptors[index].fd, buffer, sizeof(buffer));
                    if (bytesRead > 0) {
                        if (index == 0) {
                            result.standardOutput.append(buffer, static_cast<size_t>(bytesRead));
                        } else {
                            result.standardError.append(buffer, static_cast<size_t>(bytesRead));
                        }
                    } else if (bytesRead == 0) {
                        close(descriptors[index].fd);
                        descriptors[index].fd = -1;
                        --openDescriptors;
                        break;
                    } else {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            break;
                        }
                        close(descriptors[index].fd);
                        descriptors[index].fd = -1;
                        --openDescriptors;
                        break;
                    }
                }
            }
        }
    }

    if (descriptors[0].fd >= 0) {
        close(descriptors[0].fd);
    }
    if (descriptors[1].fd >= 0) {
        close(descriptors[1].fd);
    }

    int waitStatus = 0;
    while (waitpid(childPid, &waitStatus, 0) < 0) {
        if (errno != EINTR) {
            return result;
        }
    }

    if (WIFEXITED(waitStatus)) {
        result.exitCode = WEXITSTATUS(waitStatus);
        result.launched = (result.exitCode != 127);
    } else if (WIFSIGNALED(waitStatus)) {
        result.exitCode = 128 + WTERMSIG(waitStatus);
        result.launched = true;
    }
    return result;
}

ProcessResult GitProcess::runGitCapture(
    const std::string& workingDirectory,
    const std::vector<std::string>& gitArguments) {
    std::vector<std::string> fullArguments;
    fullArguments.reserve(gitArguments.size() + 1);
    fullArguments.push_back("git");
    fullArguments.insert(fullArguments.end(), gitArguments.begin(), gitArguments.end());
    return runCapture(workingDirectory, fullArguments);
}

int GitProcess::runGitStreaming(
    const std::string& workingDirectory,
    const std::vector<std::string>& gitArguments,
    const std::function<void(const std::string&)>& onOutputLine,
    std::atomic<bool>* cancelRequested) {
    int combinedPipe[2] = {-1, -1};
    if (pipe(combinedPipe) != 0) {
        return -1;
    }

    pid_t childPid = fork();
    if (childPid < 0) {
        close(combinedPipe[0]);
        close(combinedPipe[1]);
        return -1;
    }

    if (childPid == 0) {
        setpgid(0, 0);
        close(combinedPipe[0]);

        int devNull = open("/dev/null", O_RDONLY);
        if (devNull >= 0) {
            dup2(devNull, STDIN_FILENO);
            close(devNull);
        }
        dup2(combinedPipe[1], STDOUT_FILENO);
        dup2(combinedPipe[1], STDERR_FILENO);
        close(combinedPipe[1]);

        if (!workingDirectory.empty()) {
            if (chdir(workingDirectory.c_str()) != 0) {
                _exit(126);
            }
        }

        setenv("GIT_TERMINAL_PROMPT", "0", 1);

        std::vector<std::string> fullArguments;
        fullArguments.reserve(gitArguments.size() + 1);
        fullArguments.push_back("git");
        fullArguments.insert(fullArguments.end(), gitArguments.begin(), gitArguments.end());

        std::vector<char*> argvPointers;
        argvPointers.reserve(fullArguments.size() + 1);
        for (const auto& argument : fullArguments) {
            argvPointers.push_back(const_cast<char*>(argument.c_str()));
        }
        argvPointers.push_back(nullptr);

        execvp(argvPointers[0], argvPointers.data());
        _exit(127);
    }

    close(combinedPipe[1]);
    setNonBlocking(combinedPipe[0]);

    std::string pendingLine;
    bool sentTermination = false;
    char buffer[1024];

    auto flushLines = [&](bool flushTrailing) {
        size_t startPos = 0;
        while (startPos < pendingLine.size()) {
            size_t splitPos = pendingLine.find_first_of("\r\n", startPos);
            if (splitPos == std::string::npos) {
                break;
            }
            std::string line = pendingLine.substr(startPos, splitPos - startPos);
            if (onOutputLine && !line.empty()) {
                onOutputLine(line);
            }
            startPos = splitPos + 1;
            if (startPos < pendingLine.size() &&
                pendingLine[splitPos] == '\r' &&
                pendingLine[startPos] == '\n') {
                ++startPos;
            }
        }
        pendingLine.erase(0, startPos);
        if (flushTrailing && !pendingLine.empty()) {
            if (onOutputLine) {
                onOutputLine(pendingLine);
            }
            pendingLine.clear();
        }
    };

    struct pollfd pollDescriptor {};
    pollDescriptor.fd = combinedPipe[0];
    pollDescriptor.events = POLLIN;

    while (pollDescriptor.fd >= 0) {
        if (cancelRequested && cancelRequested->load() && !sentTermination) {
            kill(-childPid, SIGTERM);
            kill(childPid, SIGTERM);
            sentTermination = true;
        }

        int ready = poll(&pollDescriptor, 1, 100);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (ready == 0) {
            continue;
        }

        if (pollDescriptor.revents & (POLLIN | POLLHUP | POLLERR)) {
            while (true) {
                ssize_t bytesRead = read(pollDescriptor.fd, buffer, sizeof(buffer));
                if (bytesRead > 0) {
                    pendingLine.append(buffer, static_cast<size_t>(bytesRead));
                    flushLines(false);
                } else if (bytesRead == 0) {
                    close(pollDescriptor.fd);
                    pollDescriptor.fd = -1;
                    break;
                } else {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;
                    }
                    close(pollDescriptor.fd);
                    pollDescriptor.fd = -1;
                    break;
                }
            }
        }
    }

    if (pollDescriptor.fd >= 0) {
        close(pollDescriptor.fd);
    }
    flushLines(true);

    int waitStatus = 0;
    while (waitpid(childPid, &waitStatus, 0) < 0) {
        if (errno != EINTR) {
            return -1;
        }
    }

    if (WIFEXITED(waitStatus)) {
        return WEXITSTATUS(waitStatus);
    }
    if (WIFSIGNALED(waitStatus)) {
        return 128 + WTERMSIG(waitStatus);
    }
    return -1;
}

bool GitProcess::spawnDetached(
    const std::string& workingDirectory,
    const std::vector<std::string>& executableAndArguments,
    std::string* errorMessage) {
    if (executableAndArguments.empty()) {
        if (errorMessage) {
            *errorMessage = "Empty command";
        }
        return false;
    }

    int execErrorPipe[2] = {-1, -1};
    if (pipe(execErrorPipe) != 0) {
        if (errorMessage) {
            *errorMessage = std::strerror(errno);
        }
        return false;
    }
    fcntl(execErrorPipe[1], F_SETFD, FD_CLOEXEC);

    pid_t firstPid = fork();
    if (firstPid < 0) {
        if (errorMessage) {
            *errorMessage = std::strerror(errno);
        }
        close(execErrorPipe[0]);
        close(execErrorPipe[1]);
        return false;
    }

    if (firstPid == 0) {
        close(execErrorPipe[0]);
        setsid();

        pid_t grandchildPid = fork();
        if (grandchildPid < 0) {
            int err = errno;
            (void)write(execErrorPipe[1], &err, sizeof(err));
            _exit(1);
        }
        if (grandchildPid > 0) {
            _exit(0);
        }

        int devNull = open("/dev/null", O_RDWR);
        if (devNull >= 0) {
            dup2(devNull, STDIN_FILENO);
            dup2(devNull, STDOUT_FILENO);
            dup2(devNull, STDERR_FILENO);
            if (devNull > 2) {
                close(devNull);
            }
        }

        if (!workingDirectory.empty()) {
            if (chdir(workingDirectory.c_str()) != 0) {
                int err = errno;
                (void)write(execErrorPipe[1], &err, sizeof(err));
                _exit(126);
            }
        }

        std::vector<char*> argvPointers;
        argvPointers.reserve(executableAndArguments.size() + 1);
        for (const auto& argument : executableAndArguments) {
            argvPointers.push_back(const_cast<char*>(argument.c_str()));
        }
        argvPointers.push_back(nullptr);

        execvp(argvPointers[0], argvPointers.data());
        int err = errno;
        (void)write(execErrorPipe[1], &err, sizeof(err));
        _exit(127);
    }

    close(execErrorPipe[1]);
    int waitStatus = 0;
    while (waitpid(firstPid, &waitStatus, 0) < 0 && errno == EINTR) {
    }

    int childExecErrno = 0;
    ssize_t bytesRead = read(execErrorPipe[0], &childExecErrno, sizeof(childExecErrno));
    close(execErrorPipe[0]);

    if (bytesRead > 0 && childExecErrno != 0) {
        if (errorMessage) {
            *errorMessage = executableAndArguments[0] + ": " + std::strerror(childExecErrno);
        }
        return false;
    }
    return true;
}

std::string GitProcess::findExecutableInPath(const std::string& executableName) {
    if (executableName.empty()) {
        return {};
    }
    if (executableName.find('/') != std::string::npos) {
        return isExecutableFile(executableName) ? executableName : std::string{};
    }

    const char* pathEnvironment = std::getenv("PATH");
    if (!pathEnvironment) {
        return {};
    }

    std::stringstream pathStream(pathEnvironment);
    std::string directoryEntry;
    while (std::getline(pathStream, directoryEntry, ':')) {
        if (directoryEntry.empty()) {
            continue;
        }
        std::string candidate = directoryEntry;
        if (candidate.back() != '/') {
            candidate.push_back('/');
        }
        candidate += executableName;
        if (isExecutableFile(candidate)) {
            return candidate;
        }
    }
    return {};
}

std::vector<std::string> GitProcess::splitCommandTemplate(const std::string& commandLine) {
    std::vector<std::string> tokens;
    std::string current;
    bool inSingleQuotes = false;
    bool inDoubleQuotes = false;
    bool hasToken = false;

    for (size_t index = 0; index < commandLine.size(); ++index) {
        char ch = commandLine[index];
        if (ch == '\\' && !inSingleQuotes && index + 1 < commandLine.size()) {
            current.push_back(commandLine[++index]);
            hasToken = true;
            continue;
        }
        if (ch == '\'' && !inDoubleQuotes) {
            inSingleQuotes = !inSingleQuotes;
            hasToken = true;
            continue;
        }
        if (ch == '"' && !inSingleQuotes) {
            inDoubleQuotes = !inDoubleQuotes;
            hasToken = true;
            continue;
        }
        if (!inSingleQuotes && !inDoubleQuotes && (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r')) {
            if (hasToken) {
                tokens.push_back(current);
                current.clear();
                hasToken = false;
            }
            continue;
        }
        current.push_back(ch);
        hasToken = true;
    }

    if (hasToken) {
        tokens.push_back(current);
    }
    return tokens;
}

} // namespace dcgit
