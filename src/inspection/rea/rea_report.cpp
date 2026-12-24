#include "rea_report.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <istream>
#include <mutex>
#include <streambuf>
#include <string>
#include <thread>
#include <vector>

namespace ludoris::inspection {

namespace {

using nlohmann::json;

// Carries the child's output from the thread that receives it to the thread that parses it, holding at most a few
// megabytes: a fast child waits for the parser.
class ChunkStream final : public std::streambuf {
public:
    bool push(std::string_view chunk) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return queued_ < kLimit || abandoned_; });
        if (abandoned_) return !failed_;   // a finished reader takes no more; only a failed one stops the child
        queued_ += chunk.size();
        chunks_.emplace_back(chunk);
        changed_.notify_all();
        return true;
    }
    void finish() {
        std::lock_guard lock(mutex_);
        finished_ = true;
        changed_.notify_all();
    }
    void abandon(bool failed) {
        std::lock_guard lock(mutex_);
        abandoned_ = true;
        failed_ = failed;
        changed_.notify_all();
    }

protected:
    int_type underflow() override {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return !chunks_.empty() || finished_; });
        if (chunks_.empty()) return traits_type::eof();
        current_ = std::move(chunks_.front());
        chunks_.pop_front();
        queued_ -= current_.size();
        changed_.notify_all();
        setg(current_.data(), current_.data(), current_.data() + current_.size());
        return traits_type::to_int_type(current_.front());
    }

private:
    static constexpr std::size_t kLimit = 4u << 20;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::string> chunks_;
    std::string current_;
    std::size_t queued_ = 0;
    bool finished_ = false, abandoned_ = false, failed_ = false;
};

struct Envelope {
    std::string operation, subjectSha256, binarySha256, coverage, category, message;
    std::int64_t evidenceFormat = 0;
    std::uint64_t types = 0, methods = 0;
};

class ReportSax final : public nlohmann::json_sax<json> {
public:
    ReportSax(std::span<const std::string_view> sections, const ReaEntryHandler& handler) : sections_(sections), handler_(handler) {}
    Envelope envelope;

    bool null() override { return value(nullptr); }
    bool boolean(bool v) override { return value(v); }
    bool number_integer(number_integer_t v) override { return value(v); }
    bool number_unsigned(number_unsigned_t v) override { return value(v); }
    bool number_float(number_float_t v, const string_t&) override { return value(v); }
    bool string(string_t& v) override { return value(std::move(v)); }
    bool binary(binary_t&) override { return false; }
    bool start_object(std::size_t) override { return open(json::object(), false); }
    bool start_array(std::size_t) override { return open(json::array(), true); }
    bool end_object() override { return close(); }
    bool end_array() override { return close(); }
    bool key(string_t& k) override {
        frames_.back().key = std::move(k);
        return true;
    }
    // A method's "body" lists every instruction in it; nothing here reads it, so it is never built.
    bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override { return false; }

private:
    struct Frame {
        bool isArray;
        std::string key;   // of the value being read, in an object
    };
    static constexpr std::size_t kMaxDepth = 64;
    static constexpr std::size_t kMaxEntryValues = 200'000;   // one list entry of an honest report has a few dozen

    bool inList() const { return frames_.size() == 3 && frames_[2].isArray && frames_[0].key == "normalized_result"; }

    // Puts a value into the entry being built and returns where it went.
    json* place(json v) {
        if (building_.empty()) {
            entry_ = std::move(v);
            return &entry_;
        }
        json& parent = *building_.back();
        if (parent.is_array()) {
            parent.push_back(std::move(v));
            return &parent.back();
        }
        return &(parent[frames_.back().key] = std::move(v));
    }

    void countEntry() {
        if (frames_[1].key == "types") ++envelope.types;
        if (frames_[1].key == "methods") ++envelope.methods;
    }

    bool value(json v) {
        if (skipped_) return true;
        if (!building_.empty()) {
            if (++entryValues_ > kMaxEntryValues) return false;
            place(std::move(v));
            return true;
        }
        if (inList()) {
            countEntry();
            return true;
        }
        keep(v);
        return true;
    }

    void keep(const json& v) {
        const auto at = [&](std::initializer_list<std::string_view> path) {
            return frames_.size() == path.size() &&
                   std::equal(path.begin(), path.end(), frames_.begin(),
                              [](std::string_view k, const Frame& f) { return !f.isArray && f.key == k; });
        };
        if (v.is_number_integer() && at({"evidence_format"})) envelope.evidenceFormat = v.get<std::int64_t>();
        if (!v.is_string()) return;
        const auto& s = v.get_ref<const std::string&>();
        if (at({"operation"})) envelope.operation = s;
        else if (at({"category"})) envelope.category = s;
        else if (at({"message"})) envelope.message = s.substr(0, 1000);
        else if (at({"error", "message"})) envelope.message = s.substr(0, 1000);
        else if (at({"subject", "identity", "sha256"})) envelope.subjectSha256 = s;
        else if (at({"normalized_result", "coverage", "state"})) envelope.coverage = s;
        else if (at({"normalized_result", "binary", "artifact", "sha256"})) envelope.binarySha256 = s;
    }

    bool open(json container, bool isArray) {
        if (frames_.size() >= kMaxDepth) return false;
        if (skipped_ || (building_.size() == 1 && frames_.back().key == "body")) {
            ++skipped_;
        } else if (!building_.empty()) {
            if (++entryValues_ > kMaxEntryValues) return false;
            building_.push_back(place(std::move(container)));
        } else if (inList()) {
            countEntry();
            if (std::find(sections_.begin(), sections_.end(), frames_[1].key) != sections_.end()) {
                entryValues_ = 0;
                building_.push_back(place(std::move(container)));
            }
        }
        frames_.push_back({isArray, {}});
        return true;
    }

    bool close() {
        frames_.pop_back();
        if (skipped_) {
            --skipped_;
        } else if (!building_.empty()) {
            building_.pop_back();
            if (building_.empty()) handler_(frames_[1].key, entry_);
        }
        return true;
    }

    std::span<const std::string_view> sections_;
    const ReaEntryHandler& handler_;
    std::vector<Frame> frames_;
    std::vector<json*> building_;   // the containers of the entry being built, outermost first
    json entry_;
    std::size_t entryValues_ = 0;
    std::size_t skipped_ = 0;   // depth inside a part that is being left out
};

Error failure(ErrorCode code, const char* message, std::string detail) {
    return makeError(code, Subsystem::Inspection, message, std::move(detail));
}

template <class Request>
Result<ReaReport> read(IReaRunner& runner, const Request& request, const char* operation, const std::string& sha256,
                       const std::string* binarySha256, std::span<const std::string_view> sections, const ReaEntryHandler& handler,
                       std::stop_token stop) {
    ChunkStream stream;
    ReportSax sax(sections, handler);
    bool parsed = false;
    std::string parserError;
    std::thread parser([&] {
        try {
            std::istream in(&stream);
            parsed = json::sax_parse(in, &sax);
        } catch (const std::exception& e) {
            parserError = e.what();
        }
        stream.abandon(!parsed);
    });
    Result<ReaRun> run = [&]() -> Result<ReaRun> {
        struct Join {
            ChunkStream& stream;
            std::thread& parser;
            ~Join() {
                stream.finish();
                parser.join();
            }
        } join{stream, parser};
        return runner.run(request, [&](std::string_view chunk) { return stream.push(chunk); }, stop);
    }();

    if (!run) {
        // A run stopped because its output could not be parsed is a parse failure, not a cancellation.
        if (run.error().code == ErrorCode::Canceled && !parsed && !stop.stop_requested())
            return failure(ErrorCode::ParseError, "The report about this file could not be read.", parserError);
        return run.error();
    }
    const Envelope& e = sax.envelope;
    const ReaRun& r = run.value();
    if (r.exitCode != 0) {
        if (r.stderrTail.find("Cannot find module") != std::string::npos ||
            r.stderrTail.find("ERR_MODULE_NOT_FOUND") != std::string::npos ||
            e.message.find("compiled runtime is missing") != std::string::npos)
            return makeError(ErrorCode::IntegrityError, Subsystem::Inspection,
                             "The files that read game code are incomplete in this copy of Ludoris.", r.stderrTail, false,
                             "Extract the whole Ludoris ZIP again.");
        if (e.category == "unsupported_target")
            return failure(ErrorCode::Unsupported, "This file's code cannot be read. It may be protected, or made by a version "
                                                   "of the engine that Ludoris does not know.", e.message);
        return failure(ErrorCode::ProviderFailure, "Reading this file's code failed.",
                       "exit " + std::to_string(r.exitCode) + ": " + (e.message.empty() ? r.stderrTail : e.message));
    }
    if (!parsed) return failure(ErrorCode::ParseError, "The report about this file could not be read.", parserError);
    if (e.evidenceFormat != 2 || e.operation != operation)
        return failure(ErrorCode::ParseError, "The report about this file is not one Ludoris understands.",
                       "evidence_format " + std::to_string(e.evidenceFormat) + ", operation " + e.operation);
    if (e.subjectSha256 != sha256 || (binarySha256 && e.binarySha256 != *binarySha256))
        return failure(ErrorCode::IntegrityError, "A game file changed while it was being read. Try again after the game has "
                                                  "finished updating.", "SHA-256 in the report differs");
    ReaReport report;
    report.outputBytes = r.outputBytes;
    report.peakMemoryBytes = r.peakMemoryBytes;
    // Only the managed report says how complete it is.
    report.incomplete = std::string_view(operation) == "inspect_managed_members" ? e.coverage != "complete" || e.types == 0
                                                                                 : e.methods == 0;
    return report;
}

}  // namespace

Result<ReaReport> readReaReport(IReaRunner& runner, const ManagedRequest& request, std::span<const std::string_view> sections,
                                const ReaEntryHandler& handler, std::stop_token stop) {
    return read(runner, request, "inspect_managed_members", request.sha256, nullptr, sections, handler, stop);
}

Result<ReaReport> readReaReport(IReaRunner& runner, const Il2cppRequest& request, std::span<const std::string_view> sections,
                                const ReaEntryHandler& handler, std::stop_token stop) {
    return read(runner, request, "inspect_il2cpp_metadata", request.metadataSha256, request.link ? &request.binarySha256 : nullptr,
                sections, handler, stop);
}

}  // namespace ludoris::inspection
