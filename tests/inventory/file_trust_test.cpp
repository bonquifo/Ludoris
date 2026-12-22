#include "inventory/file_trust.h"
#include "inventory/text_util.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <filesystem>
#include <fstream>

using namespace ludoris;
using namespace ludoris::inventory;

namespace {
struct TempFile {
    std::filesystem::path path;
    explicit TempFile(const std::string& content) {
        wchar_t dir[MAX_PATH];
        GetTempPathW(MAX_PATH, dir);
        wchar_t name[MAX_PATH];
        GetTempFileNameW(dir, L"lti", 0, name);
        path = name;
        std::ofstream out(path, std::ios::binary);
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
    ~TempFile() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};
}  // namespace

TEST(FileTrust, Sha256MatchesKnownVectors) {
    TempFile abc("abc");
    auto h = sha256FileHex(abc.path.wstring());
    ASSERT_TRUE(h);
    EXPECT_EQ(h.value(), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    TempFile empty("");
    auto e = sha256FileHex(empty.path.wstring());
    ASSERT_TRUE(e);
    EXPECT_EQ(e.value(), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST(FileTrust, Sha256OfALargerThanChunkFileIsStable) {
    TempFile big(std::string(3 * 1024 * 1024 + 17, 'x'));
    auto a = sha256FileHex(big.path.wstring());
    auto b = sha256FileHex(big.path.wstring());
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    EXPECT_EQ(a.value(), b.value());
    EXPECT_EQ(a.value().size(), 64u);
}

TEST(FileTrust, MissingFileCannotBeHashed) {
    auto h = sha256FileHex(L"C:\\this\\path\\does\\not\\exist.bin");
    ASSERT_FALSE(h);
    EXPECT_EQ(h.error().code, ErrorCode::NotFound);
}

TEST(FileTrust, UnsignedFileIsNotTrustedAndHasNoSigner) {
    TempFile plain("MZ not a real executable");
    auto s = verifyEmbeddedSignature(plain.path.wstring());
    ASSERT_TRUE(s);
    EXPECT_FALSE(s.value().trusted);
    EXPECT_TRUE(s.value().signer.empty());
    EXPECT_NE(s.value().trustResult, 0);
}

TEST(FileTrust, SignerMatchingIsAPrefixMatchOnTheCertificateName) {
    EXPECT_TRUE(signerMatches("NVIDIA Corporation", "NVIDIA"));
    EXPECT_TRUE(signerMatches("nvidia corporation", "NVIDIA"));
    EXPECT_TRUE(signerMatches("Intel Corporation", "Intel"));
    EXPECT_FALSE(signerMatches("Not NVIDIA Corporation", "NVIDIA"));
    EXPECT_FALSE(signerMatches("NVID", "NVIDIA"));
    EXPECT_FALSE(signerMatches("", "NVIDIA"));
    EXPECT_FALSE(signerMatches("NVIDIA Corporation", ""));
}
