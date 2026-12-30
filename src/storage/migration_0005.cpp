// Schema version 5: official titles and launchers, anti-cheat products per game, hardware facts for the PC model, and
// which recordings count towards a game's analysis.
namespace ludoris::storage::migrations_sql {

extern const char* const kGamePage0005;

// games.title_source says who chose the name: 'player' (typed), 'launcher' (the launcher's own list), 'uninstall'
// (Windows' installed programs), 'version' (the program's ProductName) or 'folder' (folder or file name).
// launcher_source: 'found', 'player', 'none' = looked and found nothing; NULL = not looked yet.
// A title is taken to be folder-derived when the saved path holds it as a folder or as the program's name.
const char* const kGamePage0005 =
    R"SQL(
ALTER TABLE games ADD COLUMN title_source TEXT NOT NULL DEFAULT 'folder'
  CHECK(title_source IN ('player','launcher','uninstall','version','folder'));
ALTER TABLE games ADD COLUMN launcher TEXT;
ALTER TABLE games ADD COLUMN launcher_app_id TEXT;
ALTER TABLE games ADD COLUMN launcher_source TEXT CHECK(launcher_source IS NULL OR launcher_source IN ('found','player','none'));
ALTER TABLE games ADD COLUMN artwork_source TEXT CHECK(artwork_source IS NULL OR artwork_source IN ('player','launcher'));
ALTER TABLE games ADD COLUMN artwork_stamp TEXT;
ALTER TABLE games ADD COLUMN readout_in_careful INTEGER NOT NULL DEFAULT 0 CHECK(readout_in_careful IN (0,1));

UPDATE games SET title_source = CASE
    WHEN selected_path IS NULL THEN 'player'
    WHEN instr(lower(selected_path), lower('\' || display_name || '\')) > 0 THEN 'folder'
    WHEN lower(substr(selected_path, -(length(display_name) + 5))) = lower('\' || display_name || '.exe') THEN 'folder'
    ELSE 'player' END;
UPDATE games SET artwork_source = 'player' WHERE artwork_relpath IS NOT NULL;

CREATE TABLE game_protection (
  game_id TEXT NOT NULL REFERENCES games(id) ON DELETE CASCADE,
  product_id TEXT NOT NULL CHECK(length(product_id) BETWEEN 1 AND 64),
  source TEXT NOT NULL CHECK(source IN ('install_folder','launch_parent')),
  first_seen_utc INTEGER NOT NULL,
  last_seen_utc INTEGER NOT NULL,
  PRIMARY KEY (game_id, product_id, source)
) WITHOUT ROWID;

ALTER TABLE hardware_snapshots ADD COLUMN platform_json TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(platform_json));

ALTER TABLE sessions ADD COLUMN excluded_from_analysis INTEGER NOT NULL DEFAULT 0 CHECK(excluded_from_analysis IN (0,1));
)SQL";

}  // namespace ludoris::storage::migrations_sql
