#pragma once
#include "../enum_traits.h"
#include "../units.h"
#include "../uuid.h"

#include <optional>
#include <string>

namespace ludoris {

enum class Availability { Available, Missing, PathNotSaved, Archived };
LUDORIS_ENUM(Availability, {Availability::Available, "available"}, {Availability::Missing, "missing"},
             {Availability::PathNotSaved, "path_not_saved"}, {Availability::Archived, "archived"})

// Who chose a game's name.
enum class TitleSource { Player, Launcher, Uninstall, Version, Folder };
LUDORIS_ENUM(TitleSource, {TitleSource::Player, "player"}, {TitleSource::Launcher, "launcher"},
             {TitleSource::Uninstall, "uninstall"}, {TitleSource::Version, "version"}, {TitleSource::Folder, "folder"})

// A game the player added. The selected path is stored only with consent (rememberPath).
struct GameProfile {
    GameId id;
    std::string displayName;
    std::optional<std::string> selectedPath;     // canonical path; absent when the user did not consent to saving it
    std::optional<std::string> selectedFileId;   // file identity (volume serial + file id), hex
    bool rememberPath = false;
    Availability availability = Availability::Available;
    std::optional<std::string> artworkRelpath;   // locally chosen artwork, relative to the data root
    UtcMicros createdUtc;
    UtcMicros updatedUtc;
    TitleSource titleSource = TitleSource::Folder;
    std::optional<std::string> launcher;         // launcher id ("steam", ..., "none" = standalone); absent = not identified
    std::optional<std::string> launcherAppId;    // the store's id, when the launcher's list names one
    std::optional<std::string> launcherSource;   // found | player | none (looked, found nothing); absent = not looked yet
    std::optional<std::string> artworkSource;    // player | launcher
    std::optional<std::string> artworkStamp;     // of the launcher's cached file the artwork was copied from
    bool readoutInCareful = false;               // the player allowed the in-game readout for this anti-cheat game
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GameProfile, id, displayName, selectedPath, selectedFileId, rememberPath,
                                                availability, artworkRelpath, createdUtc, updatedUtc, titleSource, launcher,
                                                launcherAppId, launcherSource, artworkSource, artworkStamp, readoutInCareful)

// One specific executable (identified by content hash) of a game.
struct GameBuild {
    BuildId id;
    GameId gameId;
    std::optional<std::string> sha256;            // lowercase hex of the selected executable's content; absent = not hashed
    ByteCount fileSize;
    UtcMicros modifiedUtc;
    std::optional<std::string> fileVersion;
    std::optional<std::string> architecture;      // x64 | x86 | arm64 | other
    std::optional<std::string> inspectedPath;
    std::optional<std::string> buildLabel;        // optional user label
    int inspectionRevision = 0;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GameBuild, id, gameId, sha256, fileSize, modifiedUtc, fileVersion,
                                                architecture, inspectedPath, buildLabel, inspectionRevision)

}  // namespace ludoris
