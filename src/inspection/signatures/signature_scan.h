#pragma once
// Looks for exact byte strings in a game's program files, and measures whether its code is stored encrypted or
// compressed. Read-only and bounded. Only rule ids, module names, section names and counts leave this file.
#include "../../domain/dto/inspection.h"
#include "../../domain/result.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <stop_token>
#include <string>
#include <vector>

namespace ludoris::inspection {

struct SignatureRule {
    std::string ruleId;
    EvidenceArea area = EvidenceArea::Runtime;
    std::string label;
    std::vector<std::string> patterns;   // each is matched as bytes and as UTF-16LE
};

struct SignatureRuleSet {
    std::string rulesetVersion;
    std::string conclusion;
    std::vector<std::string> skipModules;       // glob patterns over file names
    std::vector<std::string> typeNamePatterns;  // counted only, as a size measure
    std::vector<SignatureRule> rules;
};

Result<SignatureRuleSet> parseSignatureRules(const nlohmann::json& document);
const SignatureRuleSet& embeddedSignatureRules();

struct SignatureLimits {
    std::uint64_t maxBytes = 512ull * 1024 * 1024;
    std::chrono::milliseconds budget{60'000};
    std::size_t chunkBytes = 1024 * 1024;
};

struct SignatureModule {
    std::filesystem::path path;
    std::string name;   // the file name, as evidence shows it
};

struct SignatureHit {
    std::string ruleId;
    std::string module;
    std::string section;
    std::uint64_t count = 0;
};

struct SectionEntropy {
    std::string module;
    std::string section;
    std::uint64_t bytes = 0;          // bytes measured
    std::uint64_t chunks = 0;         // 64 KiB chunks measured
    std::uint64_t randomChunks = 0;   // above 7.9 bits per byte
    int importedLibraries = 0;        // of the module, for "unpacked at start"
    // Code stored encrypted or compressed: at least 95 % of the chunks look random, over 64 KiB or more.
    bool encrypted() const { return bytes >= 64 * 1024 && chunks > 0 && randomChunks * 100 >= chunks * 95; }
};

struct SignatureScanResult {
    std::vector<SignatureHit> hits;              // module order, then section order, then rule order
    std::vector<SectionEntropy> entropy;         // executable sections only
    std::uint64_t typeNames = 0;                 // compiler type names, a size measure
    std::uint64_t bytesRead = 0;
    int modulesScanned = 0;
    int modulesSkipped = 0;                      // unreadable or not programs
    bool byteLimitReached = false;
    bool timedOut = false;
    bool canceled = false;
};

// Scans `modules` in order; the first is the program itself. Its code sections are read first, because whether they are
// stored encrypted decides how much else can be learned. Runs at below-normal thread priority.
SignatureScanResult scanSignatures(const std::vector<SignatureModule>& modules, const SignatureRuleSet& rules,
                                   const SignatureLimits& limits, std::stop_token stop);

}  // namespace ludoris::inspection
