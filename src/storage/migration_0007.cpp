// Schema version 7: the upscaler of recordings whose game called it "Ultra Quality" DLSS.
namespace ludoris::storage::migrations_sql {

extern const char* const kDlssUltraQuality0007;

// These recordings kept the game's settings but not the upscaler, because no mode had that name. An upscaler left unknown
// agrees with any setting, so a later change of it would not have been told apart from them. The value is taken from
// what each recording itself stored.
const char* const kDlssUltraQuality0007 =
    R"SQL(
WITH items(session_id, meaning, key, value) AS (
  SELECT f.session_id,
         json_extract(i.value, '$.meaning'),
         lower(json_extract(i.value, '$.key')),
         replace(replace(replace(lower(json_extract(i.value, '$.value')), ' ', ''), '_', ''), '-', '')
  FROM session_facts f, json_each(f.value_json, '$.items') i
  WHERE f.kind = 'settings_game'
),
ultra(session_id) AS (
  SELECT u.session_id FROM items u
  WHERE u.meaning = 'upscaler' AND (u.value LIKE '%dlss%' OR u.key LIKE '%dlss%')
    AND (u.value LIKE '%ultraquality%' OR EXISTS(SELECT 1 FROM items q WHERE q.session_id = u.session_id
                                                   AND q.meaning = 'upscaler_quality' AND q.value LIKE '%ultraquality%'))
)
UPDATE sessions
SET conditions_json = json_set(conditions_json, '$.upscaler',
                               json_object('value', 'dlss_ultra_quality', 'source', 'detected', 'detail', 'game settings file'))
WHERE json_extract(conditions_json, '$.upscaler.source') = 'unknown' AND id IN (SELECT session_id FROM ultra);
)SQL";

}  // namespace ludoris::storage::migrations_sql
