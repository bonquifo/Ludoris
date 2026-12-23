#include "owned_process.h"

#include "text.h"

#include <algorithm>
#include <cstring>

namespace ludoris {

namespace fs = std::filesystem;

std::wstring quoteCommandLineArgument(std::wstring_view arg) {
    // Rules of CommandLineToArgvW / the MSVC CRT: backslashes are literal unless they precede a double quote, where each
    // pair collapses to one backslash and an odd one escapes the quote.
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) return std::wstring(arg);
    std::wstring out;
    out.push_back(L'"');
    for (auto it = arg.begin();; ++it) {
        std::size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            out.append(backslashes * 2, L'\\');   // before the closing quote every backslash must be doubled
            break;
        }
        if (*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'"');
    return out;
}

std::wstring buildCommandLine(const fs::path& executable, const std::vector<std::wstring>& arguments) {
    // argv[0] is parsed without escape processing, so it is wrapped in plain quotes (a path cannot contain a quote).
    std::wstring line = L"\"" + executable.wstring() + L"\"";
    for (const auto& a : arguments) {
        line.push_back(L' ');
        line += quoteCommandLineArgument(a);
    }
    return line;
}

std::string decodeProcessText(std::string_view bytes) {
    const auto u = [&](std::size_t i) { return static_cast<unsigned char>(bytes[i]); };
    if (bytes.size() >= 2 && u(0) == 0xFF && u(1) == 0xFE) {
        std::wstring wide(reinterpret_cast<const wchar_t*>(bytes.data() + 2), (bytes.size() - 2) / 2);
        return toUtf8(wide);
    }
    if (bytes.size() >= 4 && u(0) != 0 && u(1) == 0 && u(2) != 0 && u(3) == 0) {
        std::wstring wide(reinterpret_cast<const wchar_t*>(bytes.data()), bytes.size() / 2);
        return toUtf8(wide);
    }
    if (bytes.size() >= 3 && u(0) == 0xEF && u(1) == 0xBB && u(2) == 0xBF) bytes.remove_prefix(3);
    return std::string(bytes);
}

void ByteRingBuffer::append(const char* bytes, std::size_t count) {
    total_ += count;
    const std::size_t cap = data_.size();
    if (count >= cap) {
        std::memcpy(data_.data(), bytes + (count - cap), cap);
        head_ = 0;
        size_ = cap;
        return;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t tail = (head_ + size_) % cap;
        data_[tail] = bytes[i];
        if (size_ == cap) {
            head_ = (head_ + 1) % cap;
        } else {
            ++size_;
        }
    }
}

std::string ByteRingBuffer::snapshot() const {
    std::string out;
    out.reserve(size_);
    for (std::size_t i = 0; i < size_; ++i) out.push_back(data_[(head_ + i) % data_.size()]);
    return out;
}

namespace {

std::mutex& creationMutex() {
    static std::mutex m;
    return m;
}

Error winError(ErrorCode code, const std::string& message, DWORD lastError, const std::string& what) {
    return makeError(code, Subsystem::Capture, message, what + " failed with Win32 error " + std::to_string(lastError));
}

// The block CreateProcess takes: sorted by name without regard to case, each entry and the block end with a null.
std::wstring environmentBlock(std::vector<std::wstring> variables) {
    std::sort(variables.begin(), variables.end(), [](const std::wstring& a, const std::wstring& b) {
        const std::size_t na = a.find(L'=');
        const std::size_t nb = b.find(L'=');
        return CompareStringOrdinal(a.data(), static_cast<int>(na == std::wstring::npos ? a.size() : na), b.data(),
                                    static_cast<int>(nb == std::wstring::npos ? b.size() : nb), TRUE) == CSTR_LESS_THAN;
    });
    std::wstring block;
    for (const auto& v : variables) {
        block += v;
        block.push_back(L'\0');
    }
    if (variables.empty()) block.push_back(L'\0');
    block.push_back(L'\0');
    return block;
}

struct AttributeList {
    std::vector<unsigned char> storage;
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
    bool initialized = false;
    ~AttributeList() {
        if (initialized) DeleteProcThreadAttributeList(list);
    }
};

}  // namespace

Result<std::unique_ptr<OwnedProcess>> OwnedProcess::start(const OwnedProcessOptions& options) {
    if (!options.executable.is_absolute())
        return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "An owned process needs a full executable path.",
                         pathToUtf8(options.executable));
    std::error_code ec;
    if (!fs::is_regular_file(options.executable, ec))
        return makeError(ErrorCode::NotFound, Subsystem::Capture, "The helper executable was not found.", pathToUtf8(options.executable));

    std::unique_ptr<OwnedProcess> self(new OwnedProcess());
    self->stderrRing_ = ByteRingBuffer(std::clamp<std::size_t>(options.stderrCapacity, 1, kMaxStderrBytes));

    UniqueHandle job(CreateJobObjectW(nullptr, nullptr));
    if (!job) return winError(ErrorCode::IoError, "Could not create the job object for the helper process.", GetLastError(), "CreateJobObjectW");
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            return winError(ErrorCode::IoError, "Could not configure the job object for the helper process.", GetLastError(), "SetInformationJobObject");
    }

    // The whole create sequence is serialized so no other OwnedProcess::start can inherit these handles by accident.
    std::lock_guard<std::mutex> lock(creationMutex());

    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    UniqueHandle outRead, outWrite, errRead, errWrite, nulIn;
    {
        HANDLE r = nullptr, w = nullptr;
        if (!CreatePipe(&r, &w, &inheritable, 64 * 1024)) return winError(ErrorCode::IoError, "Could not create the stdout pipe.", GetLastError(), "CreatePipe");
        outRead.reset(r);
        outWrite.reset(w);
        if (!CreatePipe(&r, &w, &inheritable, 64 * 1024)) return winError(ErrorCode::IoError, "Could not create the stderr pipe.", GetLastError(), "CreatePipe");
        errRead.reset(r);
        errWrite.reset(w);
        // The parent's read ends must not leak into the child.
        SetHandleInformation(outRead.get(), HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(errRead.get(), HANDLE_FLAG_INHERIT, 0);
        nulIn.reset(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!nulIn) return winError(ErrorCode::IoError, "Could not open NUL for the helper's stdin.", GetLastError(), "CreateFileW(NUL)");
    }

    HANDLE inherited[3] = {nulIn.get(), outWrite.get(), errWrite.get()};
    AttributeList attributes;
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    attributes.storage.resize(attrSize);
    attributes.list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.storage.data());
    if (!InitializeProcThreadAttributeList(attributes.list, 1, 0, &attrSize))
        return winError(ErrorCode::IoError, "Could not prepare the helper's handle list.", GetLastError(), "InitializeProcThreadAttributeList");
    attributes.initialized = true;
    if (!UpdateProcThreadAttribute(attributes.list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr))
        return winError(ErrorCode::IoError, "Could not restrict the helper's inherited handles.", GetLastError(), "UpdateProcThreadAttribute");

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = nulIn.get();
    startup.StartupInfo.hStdOutput = outWrite.get();
    startup.StartupInfo.hStdError = errWrite.get();
    startup.lpAttributeList = attributes.list;

    std::wstring commandLine = buildCommandLine(options.executable, options.arguments);
    commandLine.push_back(L'\0');
    const wchar_t* cwd = options.workingDirectory.empty() ? nullptr : options.workingDirectory.c_str();
    const DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_NEW_PROCESS_GROUP |
                        CREATE_UNICODE_ENVIRONMENT | options.priorityClass;
    std::wstring environment = options.environment ? environmentBlock(*options.environment) : std::wstring();
    void* environmentPointer = options.environment ? environment.data() : nullptr;
    PROCESS_INFORMATION pi{};
    BOOL created = FALSE;
    if (options.primaryToken) {
        created = CreateProcessAsUserW(options.primaryToken, options.executable.c_str(), commandLine.data(), nullptr, nullptr, TRUE, flags,
                                       environmentPointer, cwd, &startup.StartupInfo, &pi);
    } else {
        created = CreateProcessW(options.executable.c_str(), commandLine.data(), nullptr, nullptr, TRUE, flags,
                                 environmentPointer, cwd, &startup.StartupInfo, &pi);
    }
    if (!created) {
        const DWORD err = GetLastError();
        return winError(err == ERROR_ACCESS_DENIED ? ErrorCode::Denied : ErrorCode::IoError, "The helper process could not be started.", err,
                        "CreateProcess");
    }
    UniqueHandle process(pi.hProcess);
    UniqueHandle thread(pi.hThread);

    if (!AssignProcessToJobObject(job.get(), process.get())) {
        const DWORD err = GetLastError();
        TerminateProcess(process.get(), 1);
        return winError(ErrorCode::IoError, "The helper process could not be placed in its job object.", err, "AssignProcessToJobObject");
    }
    if (ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
        const DWORD err = GetLastError();
        TerminateProcess(process.get(), 1);
        return winError(ErrorCode::IoError, "The helper process could not be resumed.", err, "ResumeThread");
    }

    // The child owns its copies now; closing ours is what lets the parent see end-of-stream.
    outWrite.reset();
    errWrite.reset();
    nulIn.reset();

    self->pid_ = pi.dwProcessId;
    self->process_ = std::move(process);
    self->job_ = std::move(job);
    self->stdoutRead_ = std::move(outRead);
    self->stderrRead_ = std::move(errRead);
    self->stderrDone_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    self->stderrThread_ = std::thread([p = self.get()] { p->stderrLoop(); });
    return self;
}

void OwnedProcess::stderrLoop() {
    char chunk[4096];
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(stderrRead_.get(), chunk, sizeof(chunk), &got, nullptr) || got == 0) break;
        std::lock_guard<std::mutex> lock(stderrMutex_);
        stderrRing_.append(chunk, got);
    }
    if (stderrDone_) SetEvent(stderrDone_.get());
}

bool OwnedProcess::waitStderrDrained(std::chrono::milliseconds timeout) {
    if (!stderrDone_) return false;
    const auto ms = static_cast<DWORD>(std::clamp<long long>(timeout.count(), 0, INFINITE - 1));
    return WaitForSingleObject(stderrDone_.get(), ms) == WAIT_OBJECT_0;
}

OwnedProcess::~OwnedProcess() {
    if (job_) TerminateJobObject(job_.get(), 1);   // KILL_ON_JOB_CLOSE would do it too; this makes the pipes close before the joins
    if (process_) WaitForSingleObject(process_.get(), 5000);
    if (stderrThread_.joinable()) stderrThread_.join();
    if (stdoutPump_.joinable()) stdoutPump_.join();
}

Result<std::size_t> OwnedProcess::readStdout(void* buffer, std::size_t capacity) {
    DWORD got = 0;
    const DWORD want = static_cast<DWORD>(std::min<std::size_t>(capacity, 1u << 20));
    if (!ReadFile(stdoutRead_.get(), buffer, want, &got, nullptr)) {
        const DWORD err = GetLastError();
        if (err == ERROR_BROKEN_PIPE || err == ERROR_HANDLE_EOF) return std::size_t{0};
        return winError(ErrorCode::IoError, "Reading the helper's output failed.", err, "ReadFile");
    }
    return static_cast<std::size_t>(got);
}

Status OwnedProcess::startStdoutPump(std::function<void(std::string_view)> onData, std::function<void()> onEnd) {
    if (stdoutPump_.joinable()) return makeError(ErrorCode::InvalidState, Subsystem::Capture, "The output pump is already running.");
    stdoutPump_ = std::thread([this, onData = std::move(onData), onEnd = std::move(onEnd)] {
        std::vector<char> buf(64 * 1024);
        for (;;) {
            auto n = readStdout(buf.data(), buf.size());
            if (!n || n.value() == 0) break;
            onData(std::string_view(buf.data(), n.value()));
        }
        if (onEnd) onEnd();
    });
    return Ok();
}

Result<std::uint32_t> OwnedProcess::wait(std::chrono::milliseconds timeout) {
    const auto ms = static_cast<DWORD>(std::clamp<long long>(timeout.count(), 0, INFINITE - 1));
    const DWORD r = WaitForSingleObject(process_.get(), ms);
    if (r == WAIT_TIMEOUT) return makeError(ErrorCode::Timeout, Subsystem::Capture, "The helper process is still running.");
    if (r != WAIT_OBJECT_0) return winError(ErrorCode::IoError, "Waiting for the helper process failed.", GetLastError(), "WaitForSingleObject");
    DWORD code = 0;
    if (!GetExitCodeProcess(process_.get(), &code)) return winError(ErrorCode::IoError, "The helper's exit code could not be read.", GetLastError(), "GetExitCodeProcess");
    return static_cast<std::uint32_t>(code);
}

std::optional<std::uint32_t> OwnedProcess::exitCode() {
    if (WaitForSingleObject(process_.get(), 0) != WAIT_OBJECT_0) return std::nullopt;
    DWORD code = 0;
    if (!GetExitCodeProcess(process_.get(), &code)) return std::nullopt;
    return static_cast<std::uint32_t>(code);
}

Status OwnedProcess::terminate(std::uint32_t exitCodeValue) {
    if (!running()) return Ok();
    if (!TerminateProcess(process_.get(), exitCodeValue)) {
        const DWORD err = GetLastError();
        if (!running()) return Ok();   // it exited between the check and the call
        return winError(ErrorCode::IoError, "The helper process could not be terminated.", err, "TerminateProcess");
    }
    return Ok();
}

Status OwnedProcess::killJob(std::uint32_t exitCodeValue) {
    if (!TerminateJobObject(job_.get(), exitCodeValue)) {
        const DWORD err = GetLastError();
        if (!running()) return Ok();
        return winError(ErrorCode::IoError, "The helper's job object could not be terminated.", err, "TerminateJobObject");
    }
    return Ok();
}

std::uint64_t OwnedProcess::peakMemoryBytes() const {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    if (!QueryInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &info, sizeof(info), nullptr)) return 0;
    return info.PeakProcessMemoryUsed;
}

std::string OwnedProcess::stderrTail() const {
    std::lock_guard<std::mutex> lock(stderrMutex_);
    return decodeProcessText(stderrRing_.snapshot());
}

std::uint64_t OwnedProcess::stderrBytesDiscarded() const {
    std::lock_guard<std::mutex> lock(stderrMutex_);
    return stderrRing_.discarded();
}

std::uint64_t OwnedProcess::stderrBytesTotal() const {
    std::lock_guard<std::mutex> lock(stderrMutex_);
    return stderrRing_.totalAppended();
}

}  // namespace ludoris
