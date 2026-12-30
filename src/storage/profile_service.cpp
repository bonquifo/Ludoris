#include "profile_service.h"

#include "../platform/file_identity.h"
#include "../platform/qpc.h"
#include "../platform/sha256.h"
#include "../platform/text.h"
#include "../platform/uuid_gen.h"
#include "../platform/win_handle.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <fstream>

namespace ludoris::storage {

void to_json(nlohmann::json& j, const ExeCandidate& c) {
    j = nlohmann::json{{"path", c.path}, {"size", c.size}, {"likelyNotGame", c.likelyNotGame}, {"reason", c.reason}};
}
void to_json(nlohmann::json& j, const AddGameResult& r) {
    j = nlohmann::json::object();
    j["profile"] = r.profile ? nlohmann::json(*r.profile) : nlohmann::json(nullptr);
    j["candidates"] = r.candidates;
    j["needsSelection"] = r.needsSelection;
    j["truncated"] = r.truncated;
}
void to_json(nlohmann::json& j, const ValidateResult& r) { j = nlohmann::json{{"status", r.status}, {"detail", r.detail}}; }
void to_json(nlohmann::json& j, const RelocateResult& r) {
    j = nlohmann::json{{"profile", r.profile}, {"buildChanged", r.buildChanged}, {"buildComparable", r.buildComparable}};
}
void to_json(nlohmann::json& j, const RemoveResult& r) {
    j = nlohmann::json{{"retention", r.retention}, {"sessionsDeleted", r.sessionsDeleted},
                       {"artifactFilesDeleted", r.artifactFilesDeleted}, {"bytesDeleted", r.bytesDeleted},
                       {"archived", r.archived}};
}
void to_json(nlohmann::json& j, const GameDetail& d) {
    j = nlohmann::json{{"profile", d.profile}, {"builds", d.builds}, {"sessionCount", d.sessionCount}};
}

namespace {

constexpr std::int64_t kMaxArtworkBytes = 10LL * 1024 * 1024;
constexpr int kMaxFolderDepth = 3;
constexpr int kMaxFolderEntries = 2000;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

Result<std::string> validateTitle(const std::string& raw) {
    std::size_t b = 0;
    std::size_t e = raw.size();
    while (b < e && std::isspace(static_cast<unsigned char>(raw[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(raw[e - 1]))) --e;
    std::string t = raw.substr(b, e - b);
    if (t.empty()) return makeError(ErrorCode::ValidationFailed, Subsystem::Storage, "The game name cannot be empty.");
    if (fromUtf8(t).size() > 256) return makeError(ErrorCode::ValidationFailed, Subsystem::Storage, "The game name is too long (256 characters at most).");
    if (std::any_of(t.begin(), t.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; }))
        return makeError(ErrorCode::ValidationFailed, Subsystem::Storage, "The game name contains control characters.");
    if (toUtf8(fromUtf8(t)) != t) return makeError(ErrorCode::ValidationFailed, Subsystem::Storage, "The game name is not valid text.");
    return t;
}

// Reads at most 4 KiB and checks the DOS header and "PE\0\0" signature.
Status checkPeSignature(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return makeError(ErrorCode::Denied, Subsystem::Storage, "The file could not be opened for reading.", pathToUtf8(file));
    unsigned char buf[4096] = {};
    in.read(reinterpret_cast<char*>(buf), sizeof buf);
    const std::streamsize n = in.gcount();
    if (n < 64 || buf[0] != 'M' || buf[1] != 'Z')
        return makeError(ErrorCode::UnsupportedFormat, Subsystem::Storage, "That file is not a Windows program.", "missing MZ header");
    const std::uint32_t peOffset = static_cast<std::uint32_t>(buf[0x3C]) | (static_cast<std::uint32_t>(buf[0x3D]) << 8) |
                                   (static_cast<std::uint32_t>(buf[0x3E]) << 16) | (static_cast<std::uint32_t>(buf[0x3F]) << 24);
    if (peOffset < 64 || peOffset + 4 > static_cast<std::uint32_t>(n))
        return makeError(ErrorCode::UnsupportedFormat, Subsystem::Storage, "That file is not a valid Windows program.", "PE header offset out of range");
    if (buf[peOffset] != 'P' || buf[peOffset + 1] != 'E' || buf[peOffset + 2] != 0 || buf[peOffset + 3] != 0)
        return makeError(ErrorCode::UnsupportedFormat, Subsystem::Storage, "That file is not a valid Windows program.", "missing PE signature");
    return Ok();
}

bool hasExeExtension(const std::filesystem::path& p) { return lower(pathToUtf8(p.extension())) == ".exe"; }

struct ValidatedExe {
    std::filesystem::path canonical;
    FileIdentity identity;
};

Result<ValidatedExe> validateExecutable(const std::filesystem::path& p) {
    if (!hasExeExtension(p)) return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "Choose a program file (.exe).", pathToUtf8(p));
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec))
        return makeError(ec ? ErrorCode::NotFound : ErrorCode::InvalidArgument, Subsystem::Storage, "That path is not a file.", pathToUtf8(p));
    LUDORIS_TRY(canon, canonicalPath(p));
    LUDORIS_CHECK(checkPeSignature(canon.value()));
    LUDORIS_TRY(id, queryFileIdentity(canon.value()));
    return ValidatedExe{canon.value(), id.value()};
}

struct NameFlag {
    const char* needle;
    const char* reason;
};
constexpr NameFlag kHelperNames[] = {
    {"unins", "uninstaller"},        {"uninstall", "uninstaller"},     {"setup", "installer"},
    {"install", "installer"},        {"crash", "crash reporter"},      {"report", "crash/error reporter"},
    {"redist", "redistributable installer"}, {"vcredist", "redistributable installer"}, {"dxsetup", "DirectX installer"},
    {"dotnet", "runtime installer"}, {"launcher", "launcher"},         {"updater", "updater"},
    {"patch", "updater"},            {"easyanticheat", "anti-cheat helper"}, {"eac", "anti-cheat helper"},
    {"battleye", "anti-cheat helper"}, {"beservice", "anti-cheat helper"}, {"beclient", "anti-cheat helper"},
    {"helper", "helper process"},    {"webhelper", "web helper"},      {"cef", "browser helper"},
    {"prereq", "prerequisite installer"}, {"bootstrap", "bootstrapper"}, {"config", "configuration tool"},
    {"register", "registration tool"}, {"notification", "helper process"},
};

void flagCandidate(ExeCandidate& c, const std::string& stemLower) {
    for (const auto& f : kHelperNames) {
        if (stemLower.find(f.needle) != std::string::npos) {
            c.likelyNotGame = true;
            c.reason = f.reason;
            return;
        }
    }
}

std::string pathIdentityHash(const std::string& fileId) {
    auto h = sha256Hex("ludoris.path_identity/1:" + fileId);
    return h ? h.value() : std::string();
}

bool isReparse(const std::filesystem::path& p) { return isReparsePoint(p); }

Result<std::vector<ExeCandidate>> scanFolder(const std::filesystem::path& root, bool& truncated) {
    std::vector<ExeCandidate> out;
    int visited = 0;
    struct Item {
        std::filesystem::path dir;
        int depth;
    };
    std::vector<Item> stack{{root, 0}};
    while (!stack.empty()) {
        Item cur = stack.back();
        stack.pop_back();
        std::error_code ec;
        std::filesystem::directory_iterator it(cur.dir, std::filesystem::directory_options::skip_permission_denied, ec);
        if (ec) continue;
        for (const auto& entry : it) {
            if (++visited > kMaxFolderEntries) {
                truncated = true;
                return out;
            }
            const auto& p = entry.path();
            if (isReparse(p)) continue;   // never follow or list links
            std::error_code e2;
            if (entry.is_directory(e2)) {
                if (cur.depth + 1 <= kMaxFolderDepth) stack.push_back({p, cur.depth + 1});
            } else if (entry.is_regular_file(e2) && hasExeExtension(p)) {
                ExeCandidate c;
                c.path = pathToUtf8(p);
                c.size = static_cast<std::int64_t>(entry.file_size(e2));
                flagCandidate(c, lower(pathToUtf8(p.stem())));
                out.push_back(std::move(c));
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const ExeCandidate& a, const ExeCandidate& b) {
        if (a.likelyNotGame != b.likelyNotGame) return !a.likelyNotGame;
        if (a.size != b.size) return a.size > b.size;
        return a.path < b.path;
    });
    return out;
}

bool sniffImage(const std::vector<unsigned char>& d, std::string& ext) {
    static const unsigned char png[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    auto be32 = [&](std::size_t o) {
        return (static_cast<std::uint32_t>(d[o]) << 24) | (static_cast<std::uint32_t>(d[o + 1]) << 16) |
               (static_cast<std::uint32_t>(d[o + 2]) << 8) | d[o + 3];
    };
    if (d.size() >= 33 && std::equal(png, png + 8, d.begin())) {
        if (be32(8) != 13 || d[12] != 'I' || d[13] != 'H' || d[14] != 'D' || d[15] != 'R') return false;
        const auto w = be32(16);
        const auto h = be32(20);
        if (w == 0 || h == 0 || w > 16384 || h > 16384) return false;
        ext = "png";
        return true;
    }
    if (d.size() >= 4 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) {
        std::size_t i = 2;
        while (i + 9 < d.size()) {
            if (d[i] != 0xFF) { ++i; continue; }
            const unsigned char m = d[i + 1];
            if (m == 0xFF) { ++i; continue; }
            if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) { i += 2; continue; }
            const std::size_t len = (static_cast<std::size_t>(d[i + 2]) << 8) | d[i + 3];
            const bool sof = (m >= 0xC0 && m <= 0xCF) && m != 0xC4 && m != 0xC8 && m != 0xCC;
            if (sof) {
                const std::uint32_t h = (static_cast<std::uint32_t>(d[i + 5]) << 8) | d[i + 6];
                const std::uint32_t w = (static_cast<std::uint32_t>(d[i + 7]) << 8) | d[i + 8];
                if (w == 0 || h == 0 || w > 16384 || h > 16384) return false;
                ext = "jpg";
                return true;
            }
            if (len < 2) return false;
            i += 2 + len;
        }
    }
    return false;
}

UtcMicros now() { return UtcMicros(utcNowMicros()); }

}  // namespace

Result<std::string> ProfileService::computePathIdentity(const std::string& fileIdString) {
    auto h = sha256Hex("ludoris.path_identity/1:" + fileIdString);
    if (!h) return h.error();
    return h.value();
}

Result<AddGameResult> ProfileService::add(const AddGameRequest& req, std::stop_token stop) {
    if (stop.stop_requested()) return makeError(ErrorCode::Canceled, Subsystem::Storage, "Adding the game was canceled.");
    std::error_code ec;
    if (req.path.empty() || !std::filesystem::exists(req.path, ec))
        return makeError(ErrorCode::NotFound, Subsystem::Storage, "That path does not exist.", pathToUtf8(req.path));

    std::filesystem::path exe = req.path;
    AddGameResult result;
    std::string defaultTitle;
    if (std::filesystem::is_directory(req.path, ec)) {
        LUDORIS_TRY(canonDir, canonicalPath(req.path));
        bool truncated = false;
        if (req.exe) {
            // The chosen executable must live inside the chosen folder.
            LUDORIS_TRY(canonExe, canonicalPath(*req.exe));
            auto rel = canonExe.value().lexically_relative(canonDir.value());
            if (rel.empty() || *rel.begin() == L"..")
                return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "The chosen program is not inside the chosen folder.");
            exe = canonExe.value();
        } else {
            LUDORIS_TRY(cands, scanFolder(canonDir.value(), truncated));
            result.truncated = truncated;
            if (cands.value().empty())
                return makeError(ErrorCode::NotFound, Subsystem::Storage, "No program (.exe) was found in that folder.", pathToUtf8(canonDir.value()));
            if (cands.value().size() == 1 && !cands.value().front().likelyNotGame) {
                exe = pathFromUtf8(cands.value().front().path);
            } else {
                result.candidates = std::move(cands).value();
                result.needsSelection = true;
                return result;
            }
        }
        defaultTitle = pathToUtf8(canonDir.value().filename());
    } else {
        defaultTitle = pathToUtf8(req.path.stem());
    }

    LUDORIS_TRY(title, validateTitle(req.title.empty() ? defaultTitle : req.title));
    LUDORIS_TRY(valid, validateExecutable(exe));
    const std::string fileId = valid.value().identity.idString();
    const std::string identity = pathIdentityHash(fileId);

    GameRow row;
    row.profile.id = newId<GameTag>();
    row.profile.displayName = title.value();
    row.profile.titleSource = req.title.empty() ? TitleSource::Folder : TitleSource::Player;
    row.profile.rememberPath = req.consentToSavePath;
    if (req.consentToSavePath) row.profile.selectedPath = pathToUtf8(valid.value().canonical);
    row.profile.selectedFileId = fileId;
    row.profile.availability = req.consentToSavePath ? Availability::Available : Availability::PathNotSaved;
    row.profile.createdUtc = row.profile.updatedUtc = now();
    row.pathIdentity = identity;
    row.lastActivityUtc = row.profile.createdUtc;

    auto g = store_.lock();
    auto tx = Transaction::begin(g.db());
    if (!tx) return tx.error();
    LUDORIS_TRY(existing, games::findByIdentity(g.db(), identity));
    if (existing.value())
        return makeError(ErrorCode::AlreadyExists, Subsystem::Storage,
                         "That program is already in your library as \"" + existing.value()->profile.displayName + "\".",
                         existing.value()->profile.id.toString());
    LUDORIS_CHECK(games::insert(g.db(), row));
    LUDORIS_CHECK(tx.value().commit());
    result.profile = row.profile;
    return result;
}

Result<Page<GameListItem>> ProfileService::list(const GameListQuery& q) {
    auto g = store_.lock();
    return games::list(g.db(), q);
}

Result<GameDetail> ProfileService::get(const GameId& id) {
    auto g = store_.lock();
    LUDORIS_TRY(row, games::get(g.db(), id));
    GameDetail d;
    d.profile = row.value().profile;
    LUDORIS_TRY(b, builds::forGame(g.db(), id));
    d.builds = std::move(b).value();
    LUDORIS_TRY(n, sessions::countForGame(g.db(), id));
    d.sessionCount = n.value();
    return d;
}

Result<GameProfile> ProfileService::rename(const GameId& id, const std::string& newName) {
    LUDORIS_TRY(title, validateTitle(newName));
    auto g = store_.lock();
    LUDORIS_CHECK(games::rename(g.db(), id, title.value(), TitleSource::Player, now()));
    LUDORIS_TRY(row, games::get(g.db(), id));
    return row.value().profile;
}

Result<ValidateResult> ProfileService::validate(const GameId& id) {
    std::optional<std::string> path;
    std::optional<std::string> storedFileId;
    std::optional<GameBuild> build;
    Availability current;
    {
        auto g = store_.lock();
        LUDORIS_TRY(row, games::get(g.db(), id));
        path = row.value().profile.selectedPath;
        storedFileId = row.value().profile.selectedFileId;
        current = row.value().profile.availability;
        LUDORIS_TRY(b, builds::latestForGame(g.db(), id));
        build = b.value();
    }
    if (current == Availability::Archived)
        return ValidateResult{FileCheck::PathNotSaved, "This game was archived; its program file is no longer tracked."};
    if (!path) return ValidateResult{FileCheck::PathNotSaved, "No file path was saved for this game."};

    const auto fsPath = pathFromUtf8(*path);
    auto ident = queryFileIdentity(fsPath);
    if (!ident) {
        if (ident.error().code == ErrorCode::NotFound) {
            auto g = store_.lock();
            LUDORIS_CHECK(games::setAvailability(g.db(), id, Availability::Missing, now()));
            return ValidateResult{FileCheck::Missing, "The saved program file was not found."};
        }
        return ident.error();
    }
    ValidateResult out{FileCheck::Available, "The saved program file is present and unchanged."};
    if (storedFileId && *storedFileId != ident.value().idString()) {
        out = {FileCheck::Changed, "A different file now exists at the saved path."};
    } else if (build && (build.value().fileSize.value != ident.value().size ||
                         build.value().modifiedUtc.value != filetimeToUnixMicros(ident.value().lastWriteFiletime))) {
        out = {FileCheck::Changed, "The program file's size or modified time differs from the last inspected build."};
    }
    if (out.status == FileCheck::Available && current == Availability::Missing) {
        auto g = store_.lock();
        LUDORIS_CHECK(games::setAvailability(g.db(), id, Availability::Available, now()));
    }
    return out;
}

Result<RelocateResult> ProfileService::relocate(const GameId& id, const std::filesystem::path& newPath, bool consentToSavePath,
                                                std::stop_token stop) {
    LUDORIS_TRY(valid, validateExecutable(newPath));
    const std::string fileId = valid.value().identity.idString();
    const std::string identity = pathIdentityHash(fileId);

    std::optional<GameBuild> build;
    bool remember = false;
    {
        auto g = store_.lock();
        LUDORIS_TRY(row, games::get(g.db(), id));
        remember = row.value().profile.rememberPath;
        LUDORIS_TRY(existing, games::findByIdentity(g.db(), identity));
        if (existing.value() && existing.value()->profile.id != id)
            return makeError(ErrorCode::AlreadyExists, Subsystem::Storage,
                             "That program is already in your library as \"" + existing.value()->profile.displayName + "\".");
        LUDORIS_TRY(b, builds::latestForGame(g.db(), id));
        build = b.value();
    }

    RelocateResult out;
    if (build) {
        out.buildComparable = true;
        if (build->fileSize.value != valid.value().identity.size) {
            out.buildChanged = true;
        } else if (build->sha256) {
            LUDORIS_TRY(hash, sha256FileHex(valid.value().canonical, stop));
            out.buildChanged = hash.value() != *build->sha256;
        } else {   // the earlier inspection did not hash the file: compare what was recorded
            out.buildChanged = build->modifiedUtc.value != filetimeToUnixMicros(valid.value().identity.lastWriteFiletime);
        }
    }

    const bool save = consentToSavePath || remember;
    auto g = store_.lock();
    LUDORIS_CHECK(games::setLocation(g.db(), id, save ? std::optional<std::string>(pathToUtf8(valid.value().canonical)) : std::nullopt,
                                     fileId, identity, save, save ? Availability::Available : Availability::PathNotSaved, now()));
    LUDORIS_TRY(row, games::get(g.db(), id));
    out.profile = row.value().profile;
    return out;
}

Result<RemoveResult> ProfileService::remove(const GameId& id, Retention retention) {
    RemoveResult result;
    result.retention = retention;
    if (retention == Retention::KeepReports) {
        auto g = store_.lock();
        LUDORIS_CHECK(games::archive(g.db(), id, now()));
        result.archived = true;
        return result;
    }

    std::vector<std::string> relpaths;
    std::vector<SessionId> sessionIds;
    std::optional<std::string> artwork;
    {
        auto g = store_.lock();
        auto tx = Transaction::begin(g.db());
        if (!tx) return tx.error();
        LUDORIS_TRY(row, games::get(g.db(), id));
        artwork = row.value().profile.artworkRelpath;
        LUDORIS_TRY(rows, sessions::forGame(g.db(), id));
        for (const auto& s : rows.value()) {
            if (s.state == CaptureState::Preflight || s.state == CaptureState::Armed || s.state == CaptureState::Recording ||
                s.state == CaptureState::Stopping || s.state == CaptureState::Finalizing)
                return makeError(ErrorCode::SessionConflict, Subsystem::Storage, "A capture for this game is in progress.",
                                 s.id.toString(), false, "Stop or discard the capture first.");
        }
        for (const auto& s : rows.value()) {
            LUDORIS_TRY(paths, sessions::deleteWithDependents(g.db(), s.id));
            for (auto& p : paths.value()) relpaths.push_back(std::move(p));
            sessionIds.push_back(s.id);
        }
        LUDORIS_CHECK(games::remove(g.db(), id));
        LUDORIS_CHECK(tx.value().commit());
    }
    result.sessionsDeleted = static_cast<std::int64_t>(sessionIds.size());

    // File cleanup after the database commit; leftovers are found by maintenance recoverOrphans.
    const DataRoot& root = store_.root();
    auto removeRel = [&](const std::string& rel, bool tree) -> Status {
        auto owned = root.resolveUtf8(rel);
        if (!owned) return owned.error();
        auto removed = tree ? root.removeTree(owned.value()) : root.removeFile(owned.value());
        if (!removed) return removed.error();
        result.artifactFilesDeleted += removed.value().files;
        result.bytesDeleted += removed.value().bytes;
        return Ok();
    };
    for (const auto& rel : relpaths) LUDORIS_CHECK(removeRel(rel, false));
    for (const auto& sid : sessionIds) {
        LUDORIS_CHECK(removeRel("sessions/committed/" + sid.toString(), true));
        LUDORIS_CHECK(removeRel("sessions/staging/" + sid.toString(), true));
    }
    if (artwork) LUDORIS_CHECK(removeRel(*artwork, false));
    return result;
}

Result<GameProfile> ProfileService::clearArtwork(const GameId& id) {
    std::optional<std::string> old;
    {
        auto g = store_.lock();
        LUDORIS_TRY(row, games::get(g.db(), id));
        old = row.value().profile.artworkRelpath;
        LUDORIS_CHECK(games::setArtwork(g.db(), id, std::nullopt, std::nullopt, std::nullopt, now()));
    }
    if (old)
        if (auto owned = store_.root().resolveUtf8(*old)) (void)store_.root().removeFile(owned.value());
    auto g = store_.lock();
    LUDORIS_TRY(row, games::get(g.db(), id));
    return row.value().profile;
}

Result<GameProfile> ProfileService::setArtwork(const GameId& id, const std::filesystem::path& image, const std::string& source,
                                               const std::optional<std::string>& stamp) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(image, ec))
        return makeError(ErrorCode::NotFound, Subsystem::Storage, "The image file was not found.", pathToUtf8(image));
    const auto size = std::filesystem::file_size(image, ec);
    if (ec) return makeError(ErrorCode::IoError, Subsystem::Storage, "The image file could not be read.", ec.message());
    if (static_cast<std::int64_t>(size) > kMaxArtworkBytes)
        return makeError(ErrorCode::LimitExceeded, Subsystem::Storage, "That image is larger than 10 MiB.");
    std::vector<unsigned char> data(static_cast<std::size_t>(size));
    {
        std::ifstream in(image, std::ios::binary);
        if (!in) return makeError(ErrorCode::Denied, Subsystem::Storage, "The image file could not be opened.", pathToUtf8(image));
        in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (in.gcount() != static_cast<std::streamsize>(data.size()))
            return makeError(ErrorCode::IoError, Subsystem::Storage, "The image file could not be read completely.");
    }
    std::string ext;
    if (!sniffImage(data, ext))
        return makeError(ErrorCode::UnsupportedFormat, Subsystem::Storage, "Choose a PNG or JPEG image.", "image header check failed");

    {
        auto g = store_.lock();
        LUDORIS_TRY(row, games::get(g.db(), id));   // fail early if the game does not exist
        (void)row;
    }

    const DataRoot& root = store_.root();
    const std::string rel = "artwork/" + id.toString() + "." + ext;
    LUDORIS_TRY(target, root.resolveUtf8(rel));
    LUDORIS_TRY(tmp, root.resolveUtf8("artwork/" + id.toString() + "." + ext + ".tmp"));
    {
        std::ofstream out(tmp.value().path(), std::ios::binary | std::ios::trunc);
        if (!out) return makeError(ErrorCode::IoError, Subsystem::Storage, "The artwork could not be saved.");
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        out.flush();
        if (!out) return makeError(ErrorCode::DiskFull, Subsystem::Storage, "The artwork could not be written (disk full?).");
    }
    if (!MoveFileExW(tmp.value().path().c_str(), target.value().path().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        (void)root.removeFile(tmp.value());
        return makeError(ErrorCode::IoError, Subsystem::Storage, "The artwork could not be saved.", "MoveFileExW error " + std::to_string(GetLastError()));
    }
    // Remove an older file with the other extension.
    const std::string otherExt = ext == "png" ? "jpg" : "png";
    if (auto old = root.resolveUtf8("artwork/" + id.toString() + "." + otherExt)) (void)root.removeFile(old.value());

    auto g = store_.lock();
    LUDORIS_CHECK(games::setArtwork(g.db(), id, rel, source, stamp, now()));
    LUDORIS_TRY(row, games::get(g.db(), id));
    return row.value().profile;
}

}  // namespace ludoris::storage
