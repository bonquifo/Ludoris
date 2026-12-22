#pragma once
// File integrity and publisher checks used before trusting an external binary (NVML, PresentMon).
// Nothing here executes the file. Signature checks never use the network and never show UI.
#include "../domain/result.h"

#include <string>

namespace ludoris::inventory {

struct SignatureInfo {
    bool trusted = false;        // WinVerifyTrust returned success for the embedded signature
    std::string signer;          // simple display name of the leaf certificate (empty when unsigned)
    long trustResult = 0;        // raw WinVerifyTrust result (0 = success)
    std::string detail;          // human-readable explanation of the result
};

// Verifies the embedded Authenticode signature with revocation checking disabled and cache-only retrieval.
Result<SignatureInfo> verifyEmbeddedSignature(const std::wstring& path);

// True when `signer` names the expected publisher: case-insensitive prefix match on the certificate common name.
bool signerMatches(const std::string& signer, const std::string& expectedPublisherPrefix);

// Lower-case hex SHA-256 of a file (BCrypt). Reads in bounded chunks.
Result<std::string> sha256FileHex(const std::wstring& path);

}  // namespace ludoris::inventory
