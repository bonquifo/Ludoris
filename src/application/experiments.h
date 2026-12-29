#pragma once
// Guided experiments, "Find out" (GAME_INSIGHT_PLAN WP7). The player records, changes one thing, records again; Ludoris
// checks that only the named thing changed and says what the two recordings show. Ludoris never changes a setting.
#include "../domain/uuid.h"
#include "../storage/store.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris::application {

enum class ExperimentMeasure { AverageRate, LowRate, Hitches, MemoryGrowth };

struct ExperimentTemplate {
    std::string id;
    std::string question;
    std::string change;          // the one thing the player changes
    std::string keepSame;
    ExperimentMeasure measure = ExperimentMeasure::AverageRate;
    std::vector<std::string> allowedConditions;   // comparison fields that may differ
    std::vector<std::string> allowedSettings;     // settings meanings that may differ
    bool changeMustShow = false;                  // the settings or conditions must show that the change was made
    bool oneRecording = false;                    // answered by one recording
};

const std::vector<ExperimentTemplate>& experimentTemplates();
const ExperimentTemplate* experimentTemplate(const std::string& id);

struct SessionChoice {
    SessionId id;
    std::string title;           // "Today · 12 min"
};
// Finished recordings made on this PC, newest first.
Result<std::vector<SessionChoice>> experimentSessions(storage::Store& store, const GameId& game);

struct ExperimentView {
    std::string id;
    std::string templateId;
    std::string question, change, keepSame;
    std::string baselineTitle;
    std::string candidateTitle;              // empty while waiting for the second recording
    bool done = false;
    std::string summary;                     // the verdict in words; empty while waiting
    std::vector<std::string> notes;
};

// Newest first.
Result<std::vector<ExperimentView>> experimentsFor(storage::Store& store, const GameId& game);
// Returns the new experiment's id.
Result<std::string> startExperiment(storage::Store& store, const GameId& game, const std::string& templateId,
                                    const SessionId& baseline);
// Compares the second recording with the first and stores the verdict. When something else changed too, nothing is
// stored and the error says what differs. For a one-recording question `candidate` is ignored.
Result<ExperimentView> finishExperiment(storage::Store& store, const std::string& experimentId, const SessionId& candidate);
Status removeExperiment(storage::Store& store, const std::string& experimentId);

nlohmann::json experimentJson(const ExperimentView& view);

}  // namespace ludoris::application
