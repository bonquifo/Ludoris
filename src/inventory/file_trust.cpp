#include "file_trust.h"

#include "../platform/win_handle.h"
#include "text_util.h"

#include <windows.h>
#include <bcrypt.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>

#include <algorithm>
#include <cctype>
#include <vector>

#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace ludoris::inventory {

namespace {
std::string describeTrustResult(LONG rc) {
    switch (static_cast<unsigned long>(rc)) {
        case 0: return "signature valid";
        case static_cast<unsigned long>(TRUST_E_NOSIGNATURE): return "file has no embedded signature";
        case static_cast<unsigned long>(TRUST_E_EXPLICIT_DISTRUST): return "signer is explicitly distrusted";
        case static_cast<unsigned long>(TRUST_E_SUBJECT_NOT_TRUSTED): return "signature is not trusted";
        case static_cast<unsigned long>(CRYPT_E_SECURITY_SETTINGS): return "blocked by security settings";
        case static_cast<unsigned long>(TRUST_E_BAD_DIGEST): return "file contents do not match the signed digest";
        case static_cast<unsigned long>(CERT_E_EXPIRED): return "signing certificate is expired";
        case static_cast<unsigned long>(CERT_E_UNTRUSTEDROOT): return "certificate chain ends in an untrusted root";
        case static_cast<unsigned long>(TRUST_E_PROVIDER_UNKNOWN): return "trust provider unavailable";
        default: return "WinVerifyTrust result 0x" + [&] {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%08lx", static_cast<unsigned long>(rc));
            return std::string(buf);
        }();
    }
}
}  // namespace

Result<SignatureInfo> verifyEmbeddedSignature(const std::wstring& path) {
    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = path.c_str();

    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &fileInfo;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;

    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG rc = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);

    SignatureInfo info;
    info.trustResult = rc;
    info.trusted = rc == 0;
    info.detail = describeTrustResult(rc);

    if (data.hWVTStateData) {
        if (CRYPT_PROVIDER_DATA* provider = WTHelperProvDataFromStateData(data.hWVTStateData)) {
            if (CRYPT_PROVIDER_SGNR* signer = WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0)) {
                if (CRYPT_PROVIDER_CERT* cert = WTHelperGetProvCertFromChain(signer, 0)) {
                    if (cert->pCert) {
                        wchar_t name[256]{};
                        if (CertGetNameStringW(cert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name, 256) > 1)
                            info.signer = wideToUtf8(name);
                    }
                }
            }
        }
    }

    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    return info;
}

bool signerMatches(const std::string& signer, const std::string& prefix) {
    if (prefix.empty() || signer.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(signer[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    }
    return true;
}

Result<std::string> sha256FileHex(const std::wstring& path) {
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file)
        return makeError(ErrorCode::NotFound, Subsystem::Inventory, "The file could not be opened for hashing.",
                         "CreateFileW failed: " + std::to_string(GetLastError()));

    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return makeError(ErrorCode::Internal, Subsystem::Inventory, "SHA-256 is unavailable.", "BCryptOpenAlgorithmProvider failed");
    struct AlgCloser {
        BCRYPT_ALG_HANDLE h;
        ~AlgCloser() { BCryptCloseAlgorithmProvider(h, 0); }
    } algCloser{alg};

    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) < 0)
        return makeError(ErrorCode::Internal, Subsystem::Inventory, "SHA-256 is unavailable.", "BCryptCreateHash failed");
    struct HashCloser {
        BCRYPT_HASH_HANDLE h;
        ~HashCloser() { BCryptDestroyHash(h); }
    } hashCloser{hash};

    std::vector<unsigned char> buffer(1 << 20);
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(file.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
            return makeError(ErrorCode::IoError, Subsystem::Inventory, "The file could not be read for hashing.",
                             "ReadFile failed: " + std::to_string(GetLastError()));
        if (read == 0) break;
        if (BCryptHashData(hash, buffer.data(), read, 0) < 0)
            return makeError(ErrorCode::Internal, Subsystem::Inventory, "Hashing failed.", "BCryptHashData failed");
    }
    unsigned char digest[32];
    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0)
        return makeError(ErrorCode::Internal, Subsystem::Inventory, "Hashing failed.", "BCryptFinishHash failed");
    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (unsigned char b : digest) {
        hex.push_back(kHex[b >> 4]);
        hex.push_back(kHex[b & 15]);
    }
    return hex;
}

}  // namespace ludoris::inventory
