#include "signature_scan.h"

#include "../byte_source.h"
#include "../pe_parser.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <set>

namespace ludoris::inspection {

extern const char* const kEmbeddedSignatureRulesJson;

namespace {

constexpr std::uint32_t kSectionExecute = 0x20000000;
constexpr std::uint32_t kSectionCode = 0x00000020;
constexpr std::size_t kEntropyChunk = 64 * 1024;
constexpr std::size_t kMinEntropyTail = 16 * 1024;   // a shorter last piece has too few bytes to judge
constexpr double kRandomBits = 7.9;

Error invalidRules(const std::string& why) {
    return makeError(ErrorCode::SchemaMismatch, Subsystem::Inspection, "The signature rule table is invalid.", why);
}

// Aho-Corasick over all patterns (and their UTF-16LE forms) as a full transition table, so scanning is one table lookup
// per byte and a match that crosses two reads is found by carrying the state.
class Matcher {
public:
    Matcher() { nodes_.emplace_back(); }

    void add(const std::string& pattern, std::uint32_t id) {
        std::uint32_t at = 0;
        for (const char c : pattern) {
            const auto b = static_cast<std::uint8_t>(c);
            if (nodes_[at].next[b] == 0) {
                nodes_[at].next[b] = static_cast<std::uint32_t>(nodes_.size());
                nodes_.emplace_back();
            }
            at = nodes_[at].next[b];
        }
        nodes_[at].out.push_back(id);
    }

    void build() {
        std::deque<std::uint32_t> queue;
        std::vector<std::uint32_t> fail(nodes_.size(), 0);
        for (int b = 0; b < 256; ++b)
            if (const auto child = nodes_[0].next[b]) queue.push_back(child);
        while (!queue.empty()) {
            const auto at = queue.front();
            queue.pop_front();
            const auto failAt = fail[at];
            nodes_[at].out.insert(nodes_[at].out.end(), nodes_[failAt].out.begin(), nodes_[failAt].out.end());
            for (int b = 0; b < 256; ++b) {
                const auto child = nodes_[at].next[b];
                if (child == 0) {
                    nodes_[at].next[b] = nodes_[failAt].next[b];
                    continue;
                }
                fail[child] = nodes_[failAt].next[b];
                queue.push_back(child);
            }
        }
        hasOutput_.resize(nodes_.size());
        for (std::size_t i = 0; i < nodes_.size(); ++i) hasOutput_[i] = !nodes_[i].out.empty();
    }

    void scan(const std::uint8_t* data, std::size_t size, std::uint32_t& state, std::vector<std::uint64_t>& counts) const {
        std::uint32_t at = state;
        for (std::size_t i = 0; i < size; ++i) {
            at = nodes_[at].next[data[i]];
            if (hasOutput_[at])
                for (const auto id : nodes_[at].out) ++counts[id];
        }
        state = at;
    }

private:
    struct Node {
        std::array<std::uint32_t, 256> next{};
        std::vector<std::uint32_t> out;
    };
    std::vector<Node> nodes_;
    std::vector<char> hasOutput_;
};

std::string wide(const std::string& s) {
    std::string out;
    out.reserve(s.size() * 2);
    for (const char c : s) {
        out.push_back(c);
        out.push_back('\0');
    }
    return out;
}

struct Region {
    std::string name;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    bool executable = false;
};

std::vector<Region> regionsOf(const PeInfo& pe) {
    std::vector<Region> out;
    for (const auto& s : pe.sections) {
        if (s.rawSize == 0 || s.rawPointer == 0 || s.rawPointer >= pe.fileSize) continue;
        Region r;
        r.name = s.name;
        r.offset = s.rawPointer;
        r.size = std::min<std::uint64_t>(s.rawSize, pe.fileSize - s.rawPointer);
        r.executable = (s.characteristics & (kSectionExecute | kSectionCode)) != 0;
        out.push_back(std::move(r));
    }
    return out;
}

class Scanner {
public:
    Scanner(const SignatureRuleSet& rules, const SignatureLimits& limits, std::stop_token stop, SignatureScanResult& out)
        : rules_(rules), limits_(limits), stop_(std::move(stop)), out_(out), deadline_(std::chrono::steady_clock::now() + limits.budget) {
        const auto typeId = static_cast<std::uint32_t>(rules.rules.size());
        for (std::size_t i = 0; i < rules.rules.size(); ++i)
            for (const auto& p : rules.rules[i].patterns) {
                matcher_.add(p, static_cast<std::uint32_t>(i));
                matcher_.add(wide(p), static_cast<std::uint32_t>(i));
            }
        for (const auto& p : rules.typeNamePatterns) matcher_.add(p, typeId);
        matcher_.build();
    }

    bool stopped() const { return out_.canceled || out_.timedOut || out_.byteLimitReached; }

    void region(const ByteSource& source, const std::string& module, const Region& r, int importedLibraries) {
        if (stopped()) return;
        std::vector<std::uint64_t> counts(rules_.rules.size() + 1, 0);
        std::uint32_t state = 0;
        SectionEntropy entropy{module, r.name};
        entropy.importedLibraries = importedLibraries;
        std::array<std::uint32_t, 256> histogram{};
        std::size_t inChunk = 0;
        const auto closeChunk = [&] {
            if (inChunk == 0) return;
            double bits = 0;
            for (const auto n : histogram)
                if (n) {
                    const double p = static_cast<double>(n) / static_cast<double>(inChunk);
                    bits -= p * std::log2(p);
                }
            ++entropy.chunks;
            entropy.bytes += inChunk;
            if (bits > kRandomBits) ++entropy.randomChunks;
            histogram.fill(0);
            inChunk = 0;
        };
        for (std::uint64_t done = 0; done < r.size;) {
            if (stop_.stop_requested()) {
                out_.canceled = true;
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline_) {
                out_.timedOut = true;
                break;
            }
            if (out_.bytesRead >= limits_.maxBytes) {
                out_.byteLimitReached = true;
                break;
            }
            const auto n = static_cast<std::size_t>(std::min<std::uint64_t>(
                {r.size - done, static_cast<std::uint64_t>(std::max<std::size_t>(limits_.chunkBytes, 1)), limits_.maxBytes - out_.bytesRead}));
            buffer_.resize(n);
            if (!source.read(r.offset + done, buffer_.data(), n)) break;
            out_.bytesRead += n;
            done += n;
            matcher_.scan(buffer_.data(), n, state, counts);
            if (r.executable)
                for (const auto b : buffer_) {
                    ++histogram[b];
                    if (++inChunk == kEntropyChunk) closeChunk();
                }
        }
        if (r.executable) {
            if (inChunk >= kMinEntropyTail || entropy.chunks == 0) closeChunk();
            const bool random = entropy.encrypted();
            out_.entropy.push_back(entropy);
            if (random) return;   // random bytes only match by chance
        }
        for (std::size_t i = 0; i < rules_.rules.size(); ++i)
            if (counts[i]) out_.hits.push_back({rules_.rules[i].ruleId, module, r.name, counts[i]});
        out_.typeNames += counts.back();
    }

private:
    const SignatureRuleSet& rules_;
    const SignatureLimits& limits_;
    std::stop_token stop_;
    SignatureScanResult& out_;
    std::chrono::steady_clock::time_point deadline_;
    Matcher matcher_;
    std::vector<std::uint8_t> buffer_;
};

class BelowNormalPriority {
public:
    BelowNormalPriority() : previous_(GetThreadPriority(GetCurrentThread())) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    }
    ~BelowNormalPriority() {
        if (previous_ != THREAD_PRIORITY_ERROR_RETURN) SetThreadPriority(GetCurrentThread(), previous_);
    }
    BelowNormalPriority(const BelowNormalPriority&) = delete;
    BelowNormalPriority& operator=(const BelowNormalPriority&) = delete;

private:
    int previous_;
};

}  // namespace

Result<SignatureRuleSet> parseSignatureRules(const nlohmann::json& doc) {
    if (!doc.is_object() || doc.value("schema", "") != "ludoris.signature_rules/1.0") return invalidRules("unsupported schema");
    SignatureRuleSet set;
    set.rulesetVersion = doc.value("rulesetVersion", "");
    set.conclusion = doc.value("conclusion", "");
    if (set.rulesetVersion.empty() || set.conclusion.empty()) return invalidRules("missing rulesetVersion or conclusion");
    const auto strings = [&doc](const char* key) {
        std::vector<std::string> out;
        if (const auto it = doc.find(key); it != doc.end() && it->is_array())
            for (const auto& v : *it)
                if (v.is_string()) out.push_back(v.get<std::string>());
        return out;
    };
    set.skipModules = strings("skipModules");
    set.typeNamePatterns = strings("typeNamePatterns");
    const auto it = doc.find("rules");
    if (it == doc.end() || !it->is_array() || it->empty()) return invalidRules("missing rules");
    std::set<std::string> ids;
    for (const auto& r : *it) {
        if (!r.is_object()) return invalidRules("a rule is not an object");
        SignatureRule rule;
        rule.ruleId = r.value("ruleId", "");
        rule.label = r.value("label", "");
        if (rule.ruleId.rfind("sig.", 0) != 0 || !ids.insert(rule.ruleId).second) return invalidRules("bad or duplicate ruleId " + rule.ruleId);
        if (rule.label.empty()) return invalidRules(rule.ruleId + " needs a label");
        const auto area = parseEnum<EvidenceArea>(r.value("area", ""));
        if (!area) return invalidRules(rule.ruleId + ": unknown area");
        rule.area = *area;
        const auto patterns = r.find("patterns");
        if (patterns == r.end() || !patterns->is_array() || patterns->empty()) return invalidRules(rule.ruleId + " has no patterns");
        for (const auto& p : *patterns) {
            if (!p.is_string() || p.get<std::string>().size() < 4) return invalidRules(rule.ruleId + ": a pattern shorter than 4 bytes");
            rule.patterns.push_back(p.get<std::string>());
        }
        set.rules.push_back(std::move(rule));
    }
    return set;
}

const SignatureRuleSet& embeddedSignatureRules() {
    static const SignatureRuleSet set = [] {
        auto parsed = parseSignatureRules(nlohmann::json::parse(kEmbeddedSignatureRulesJson, nullptr, false));
        return parsed ? std::move(parsed).value() : SignatureRuleSet{};   // compiled in and covered by tests
    }();
    return set;
}

SignatureScanResult scanSignatures(const std::vector<SignatureModule>& modules, const SignatureRuleSet& rules,
                                   const SignatureLimits& limits, std::stop_token stop) {
    SignatureScanResult out;
    const BelowNormalPriority priority;
    Scanner scanner(rules, limits, std::move(stop), out);
    for (std::size_t m = 0; m < modules.size() && !scanner.stopped(); ++m) {
        const auto& module = modules[m];
        auto reader = BoundedFileReader::open(module.path);
        if (!reader) {
            ++out.modulesSkipped;
            continue;
        }
        auto pe = parsePe(*reader.value());
        if (!pe) {
            ++out.modulesSkipped;
            continue;
        }
        ++out.modulesScanned;
        const int libraries = static_cast<int>(pe.value().imports.size() + pe.value().delayImports.size());
        auto regions = regionsOf(pe.value());
        // Data first, then code; for the program itself, code first (see the header).
        const bool codeFirst = m == 0;
        std::stable_sort(regions.begin(), regions.end(), [codeFirst](const Region& a, const Region& b) {
            return a.executable != b.executable && (codeFirst ? a.executable : b.executable);
        });
        for (const auto& r : regions) scanner.region(*reader.value(), module.name, r, libraries);
    }
    return out;
}

}  // namespace ludoris::inspection
