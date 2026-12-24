// Runs another program hidden and waits for it: Blender, or a command-line AI tool.
#pragma once
#include <atomic>
#include <string>

namespace px {

struct ProcessResult {
    bool started = false;    // false: the program could not be launched at all
    bool finished = false;   // it ended by itself, `code` is its exit code
    bool timedOut = false, cancelled = false;
    int code = -1;
};

// Runs `commandLine` with no window, in `workDir` (empty = the app's own). Standard input is
// read from `inputFile` (empty = none). Standard output goes to `outputFile` and errors to
// `errorFile`; give the same path twice to get both in one file. On cancel or timeout the
// program is ended together with everything it started.
ProcessResult runProcess(const std::string& commandLine, const std::string& workDir, const std::string& inputFile,
                         const std::string& outputFile, const std::string& errorFile, int timeoutSeconds,
                         const std::atomic<bool>* cancel);

}  // namespace px
