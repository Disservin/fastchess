#pragma once

#ifdef _WIN64

#    include <windows.h>

namespace fastchess::engine::process {

// A process and every process it starts, which are killed when the job is closed: by us, or by Windows when fastchess
// exits, even if it crashes or is killed.
class Job {
   public:
    Job() = default;
    ~Job() { close(); }

    Job(const Job&)            = delete;
    Job& operator=(const Job&) = delete;

    // Returns ERROR_SUCCESS, or the error if the process could not be put in a job.
    [[nodiscard]] DWORD assign(HANDLE process) {
        close();

        job_ = CreateJobObjectA(nullptr, nullptr);
        if (!job_) return GetLastError();

        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
        limits.BasicLimitInformation.LimitFlags     = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;

        if (SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
            AssignProcessToJobObject(job_, process)) {
            return ERROR_SUCCESS;
        }

        const DWORD error = GetLastError();
        close();
        return error;
    }

    // Returns false if there is no job or it could not be terminated.
    [[nodiscard]] bool terminate() { return job_ && TerminateJobObject(job_, 1); }

    void close() {
        if (job_) CloseHandle(job_);
        job_ = NULL;
    }

   private:
    HANDLE job_ = NULL;
};

}  // namespace fastchess::engine::process

#endif
