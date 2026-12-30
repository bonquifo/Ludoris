#pragma once
// Game profiles (S1 entry point). Game folders are only ever READ; Ludoris never writes, renames or deletes them.
#include "repositories.h"
#include "store.h"

#include <filesystem>
#include <stop_token>
#include <string>
#include <vector>

namespace ludoris {

enum class FileCheck { Available, Missing, Changed, PathNotSaved };
LUDORIS_ENUM(FileCheck, {FileCheck::Available, "available"}, {FileCheck::Missing, "missing"},
             {FileCheck::Changed, "changed"}, {FileCheck::PathNotSaved, "path_not_saved"})
enum class Retention { KeepReports, DeleteAll };
LUDORIS_ENUM(Retention, {Retention::KeepReports, "keep_reports"}, {Retention::DeleteAll, "delete_all"})

}  // namespace ludoris

namespace ludoris::storage {

struct ExeCandidate {
    std::string path;                 // canonical path
    std::int64_t size = 0;
    bool likelyNotGame = false;       // launcher / crash reporter / installer / anti-cheat helper by name
    std::string reason;               // why it is flagged
};
void to_json(nlohmann::json& j, const ExeCandidate& c);

struct AddGameRequest {
    std::filesystem::path path;       // an executable, or a folder to search for candidates
    std::string title;                // optional (then "player"); defaults to the file or folder name
    bool consentToSavePath = false;   // the path is stored only with consent
    std::optional<std::filesystem::path> exe;   // required to choose among several candidates in a folder
};

struct AddGameResult {
    std::optional<GameProfile> profile;         // set when a game was added
    std::vector<ExeCandidate> candidates;       // set (and no profile) when the user must choose
    bool needsSelection = false;
    bool truncated = false;                     // the folder scan hit its entry limit
};
void to_json(nlohmann::json& j, const AddGameResult& r);


struct ValidateResult {
    FileCheck status = FileCheck::Available;
    std::string detail;
};
void to_json(nlohmann::json& j, const ValidateResult& r);

struct RelocateResult {
    GameProfile profile;
    bool buildChanged = false;        // a known build exists and the new file differs from it (flag build_changed)
    bool buildComparable = false;     // false when no build had been recorded yet
};
void to_json(nlohmann::json& j, const RelocateResult& r);


struct RemoveResult {
    Retention retention = Retention::KeepReports;
    std::int64_t sessionsDeleted = 0;
    std::int64_t artifactFilesDeleted = 0;
    std::int64_t bytesDeleted = 0;
    bool archived = false;
};
void to_json(nlohmann::json& j, const RemoveResult& r);

struct GameDetail {
    GameProfile profile;
    std::vector<GameBuild> builds;
    std::int64_t sessionCount = 0;
};
void to_json(nlohmann::json& j, const GameDetail& d);

class ProfileService {
public:
    explicit ProfileService(Store& store) : store_(store) {}

    Result<AddGameResult> add(const AddGameRequest& req, std::stop_token stop = {});
    Result<Page<GameListItem>> list(const GameListQuery& q);
    Result<GameDetail> get(const GameId& id);
    Result<GameProfile> rename(const GameId& id, const std::string& newName);
    Result<RelocateResult> relocate(const GameId& id, const std::filesystem::path& newPath, bool consentToSavePath,
                                    std::stop_token stop = {});
    Result<RemoveResult> remove(const GameId& id, Retention retention);
    // source "launcher" copies of a launcher's cached cover keep that file's stamp; the player's picture wins over them.
    Result<GameProfile> setArtwork(const GameId& id, const std::filesystem::path& image, const std::string& source = "player",
                                   const std::optional<std::string>& stamp = std::nullopt);
    Result<GameProfile> clearArtwork(const GameId& id);
    Result<ValidateResult> validate(const GameId& id);

    // Visible for tests and the inspection service.
    static Result<std::string> computePathIdentity(const std::string& fileIdString);

private:
    Store& store_;
};

}  // namespace ludoris::storage
