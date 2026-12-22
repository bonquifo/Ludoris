#pragma once
// Read-only version-resource and Authenticode facts for a file. No network access, no UI.
#include "../domain/dto/inspection.h"
#include "../domain/result.h"

#include <filesystem>
#include <optional>
#include <string>

namespace ludoris::inspection {

struct VersionInfo {
    std::optional<std::string> fileVersion;       // from the resource strings
    std::optional<std::string> productVersion;
    std::optional<std::string> originalFilename;
    std::optional<std::string> productName;
    std::optional<std::string> companyName;
    std::optional<std::string> fixedFileVersion;  // from VS_FIXEDFILEINFO ("a.b.c.d")
    bool hasVersionResource = false;
};

// A file without a version resource yields hasVersionResource=false (not an error).
Result<VersionInfo> readVersionInfo(const std::filesystem::path& file);

struct SigningInfo {
    SigningStatus status = SigningStatus::Unknown;
    std::optional<std::string> publisher;         // signer common name when a signature exists
    long trustResult = 0;                         // raw WinVerifyTrust result (for diagnostics)
};

// Embedded Authenticode only; verification is local (WTD_REVOKE_NONE, cache-only URL retrieval, no UI).
SigningInfo verifySigning(const std::filesystem::path& file);

}  // namespace ludoris::inspection
