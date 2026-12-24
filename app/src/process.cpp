#include "process.h"
#include <windows.h>
#include "http.h"

namespace px {

ProcessResult runProcess(const std::string& commandLine, const std::string& workDir, const std::string& inputFile,
                         const std::string& outputFile, const std::string& errorFile, int timeoutSeconds,
                         const std::atomic<bool>* cancel) {
    ProcessResult result;
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};  // the child inherits these handles
    HANDLE in = inputFile.empty() ? INVALID_HANDLE_VALUE
                                  : CreateFileW(widen(inputFile).c_str(), GENERIC_READ, FILE_SHARE_READ, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE out = CreateFileW(widen(outputFile).c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE err = errorFile == outputFile ? out
                                         : CreateFileW(widen(errorFile).c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    auto closeFiles = [&] {
        if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
        if (err != INVALID_HANDLE_VALUE && err != out) CloseHandle(err);
        if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    };
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in == INVALID_HANDLE_VALUE ? nullptr : in;
    si.hStdOutput = out; si.hStdError = err;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = widen(commandLine), dir = widen(workDir);
    // Started suspended so it can be put in a job first: ending the job ends the whole tree,
    // which matters for tools that are launched through cmd.exe or start helpers of their own.
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, dir.empty() ? nullptr : dir.c_str(), &si, &pi)) {
        closeFiles();
        return result;
    }
    result.started = true;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
        if (!AssignProcessToJobObject(job, pi.hProcess)) { CloseHandle(job); job = nullptr; }  // not allowed here: carry on without
    }
    ResumeThread(pi.hThread);
    for (int waited = 0; waited < timeoutSeconds * 10; ++waited) {
        if (WaitForSingleObject(pi.hProcess, 100) == WAIT_OBJECT_0) {
            DWORD code = 0;
            GetExitCodeProcess(pi.hProcess, &code);
            result.code = (int)code;
            result.finished = true;
            break;
        }
        if (cancel && cancel->load()) { result.cancelled = true; break; }
    }
    if (!result.finished) {
        result.timedOut = !result.cancelled;
        if (job) TerminateJobObject(job, 1);
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);  // let go of the output files before they are read
    }
    if (job) CloseHandle(job);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    closeFiles();
    return result;
}

}  // namespace px
