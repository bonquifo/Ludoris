#include "version_info.h"

#include "../platform/text.h"

#include <windows.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <winver.h>

#include <vector>

#pragma comment(lib, "version.lib")
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")

namespace ludoris::inspection {

namespace {

std::optional<std::string> queryString(const void* block, const std::wstring& langCodepage, const wchar_t* name) {
    const std::wstring key = L"\\StringFileInfo\\" + langCodepage + L"\\" + name;
    void* value = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(block, key.c_str(), &value, &len) || !value || len == 0) return std::nullopt;
    std::wstring w(static_cast<const wchar_t*>(value), wcsnlen(static_cast<const wchar_t*>(value), len));
    while (!w.empty() && (w.back() == L'\0' || w.back() == L' ')) w.pop_back();
    if (w.empty()) return std::nullopt;
    if (w.size() > 256) w.resize(256);
    return toUtf8(w);
}

std::wstring hex4(WORD v) {
    wchar_t buf[5];
    swprintf_s(buf, L"%04X", v);
    return buf;
}

}  // namespace

Result<VersionInfo> readVersionInfo(const std::filesystem::path& file) {
    VersionInfo info;
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL, file.c_str(), &handle);
    if (size == 0) {
        const DWORD err = GetLastError();
        if (err == ERROR_RESOURCE_DATA_NOT_FOUND || err == ERROR_RESOURCE_TYPE_NOT_FOUND || err == ERROR_RESOURCE_NAME_NOT_FOUND ||
            err == ERROR_RESOURCE_LANG_NOT_FOUND || err == ERROR_BAD_EXE_FORMAT || err == ERROR_SUCCESS)
            return info;   // no version resource
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            return makeError(ErrorCode::NotFound, Subsystem::Inspection, "The program file was not found.");
        if (err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION)
            return makeError(ErrorCode::Denied, Subsystem::Inspection, "Windows denied access to the program file.");
        return info;   // unreadable resources are reported as "no version resource", never as a guess
    }
    if (size > 4u * 1024 * 1024) return info;   // implausible; ignore rather than allocate
    std::vector<std::uint8_t> block(size);
    if (!GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL, file.c_str(), 0, size, block.data())) return info;
    info.hasVersionResource = true;

    VS_FIXEDFILEINFO* fixed = nullptr;
    UINT fixedLen = 0;
    if (VerQueryValueW(block.data(), L"\\", reinterpret_cast<void**>(&fixed), &fixedLen) && fixed && fixedLen >= sizeof(VS_FIXEDFILEINFO) &&
        fixed->dwSignature == 0xFEEF04BD) {
        info.fixedFileVersion = std::to_string(HIWORD(fixed->dwFileVersionMS)) + "." + std::to_string(LOWORD(fixed->dwFileVersionMS)) + "." +
                                std::to_string(HIWORD(fixed->dwFileVersionLS)) + "." + std::to_string(LOWORD(fixed->dwFileVersionLS));
    }

    struct LangCodePage {
        WORD language;
        WORD codePage;
    };
    LangCodePage* translations = nullptr;
    UINT translationBytes = 0;
    std::vector<std::wstring> candidates;
    if (VerQueryValueW(block.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &translationBytes) && translations) {
        const UINT n = translationBytes / sizeof(LangCodePage);
        for (UINT i = 0; i < n && i < 4; ++i) candidates.push_back(hex4(translations[i].language) + hex4(translations[i].codePage));
    }
    candidates.push_back(L"040904B0");   // en-US, Unicode
    candidates.push_back(L"040904E4");   // en-US, Windows-1252
    candidates.push_back(L"000004B0");   // language neutral
    for (const auto& lc : candidates) {
        auto fv = queryString(block.data(), lc, L"FileVersion");
        auto pv = queryString(block.data(), lc, L"ProductVersion");
        auto on = queryString(block.data(), lc, L"OriginalFilename");
        auto pn = queryString(block.data(), lc, L"ProductName");
        auto cn = queryString(block.data(), lc, L"CompanyName");
        if (fv || pv || on || pn || cn) {
            info.fileVersion = fv;
            info.productVersion = pv;
            info.originalFilename = on;
            info.productName = pn;
            info.companyName = cn;
            break;
        }
    }
    return info;
}

SigningInfo verifySigning(const std::filesystem::path& file) {
    SigningInfo out;
    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = file.c_str();

    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &fileInfo;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;

    const LONG rc = WinVerifyTrust(nullptr, &action, &data);
    out.trustResult = rc;
    switch (static_cast<std::uint32_t>(rc)) {
        case 0: out.status = SigningStatus::SignedValid; break;
        case static_cast<std::uint32_t>(TRUST_E_NOSIGNATURE):
        case static_cast<std::uint32_t>(TRUST_E_PROVIDER_UNKNOWN):
        case static_cast<std::uint32_t>(TRUST_E_SUBJECT_FORM_UNKNOWN): {
            const DWORD last = GetLastError();
            // TRUST_E_NOSIGNATURE is also returned for unreadable files; those are not "unsigned".
            out.status = (last == ERROR_FILE_NOT_FOUND || last == ERROR_PATH_NOT_FOUND || last == ERROR_ACCESS_DENIED) ? SigningStatus::Unknown
                                                                                                                      : SigningStatus::Unsigned;
            break;
        }
        case static_cast<std::uint32_t>(CERT_E_UNTRUSTEDROOT): out.status = SigningStatus::UntrustedRoot; break;
        case static_cast<std::uint32_t>(TRUST_E_BAD_DIGEST):
        case static_cast<std::uint32_t>(CERT_E_EXPIRED):
        case static_cast<std::uint32_t>(CERT_E_CHAINING):
        case static_cast<std::uint32_t>(CERT_E_REVOKED):
        case static_cast<std::uint32_t>(TRUST_E_EXPLICIT_DISTRUST):
        case static_cast<std::uint32_t>(CRYPT_E_SECURITY_SETTINGS):
        case static_cast<std::uint32_t>(TRUST_E_COUNTER_SIGNER):
        case static_cast<std::uint32_t>(TRUST_E_CERT_SIGNATURE):
        case static_cast<std::uint32_t>(CERT_E_UNTRUSTEDTESTROOT):
        case static_cast<std::uint32_t>(CERT_E_WRONG_USAGE):
        case static_cast<std::uint32_t>(CERT_E_PURPOSE):
        case static_cast<std::uint32_t>(CERT_E_CN_NO_MATCH):
            out.status = SigningStatus::Invalid;
            break;
        default: out.status = SigningStatus::Unknown; break;
    }

    // The publisher is reported whenever a signature could be parsed, valid or not.
    if (out.status != SigningStatus::Unsigned && out.status != SigningStatus::Unknown) {
        CRYPT_PROVIDER_DATA* provider = WTHelperProvDataFromStateData(data.hWVTStateData);
        if (provider) {
            CRYPT_PROVIDER_SGNR* signer = WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0);
            if (signer) {
                CRYPT_PROVIDER_CERT* cert = WTHelperGetProvCertFromChain(signer, 0);
                if (cert && cert->pCert) {
                    wchar_t name[256] = {};
                    const DWORD n = CertGetNameStringW(cert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name, 256);
                    if (n > 1) out.publisher = toUtf8(name);
                }
            }
        }
    }

    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &data);
    return out;
}

}  // namespace ludoris::inspection
