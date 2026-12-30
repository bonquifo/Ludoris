// Schema version 4: how a game's settings file came to be known.
namespace ludoris::storage::migrations_sql {

extern const char* const kSettingsSource0004;

// 'player' = chosen by the player; 'found' = located by Ludoris when the game was first seen; 'declined' = one it
// located and the player told it to stop reading, kept so it is not picked up again.
const char* const kSettingsSource0004 =
    R"SQL(
ALTER TABLE game_settings_files ADD COLUMN source TEXT NOT NULL DEFAULT 'player' CHECK(source IN ('player', 'found', 'declined'));
)SQL";

}  // namespace ludoris::storage::migrations_sql
