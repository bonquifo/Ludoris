#pragma once
// The common frame of the performance screens: heading with actions, a scrolling body, and navigation requests.
#include "app_controller.h"
#include "application/sessions.h"

#include <QWidget>

#include <optional>

class QHBoxLayout;
class QLabel;
class QScrollArea;
class QVBoxLayout;

namespace ludoris::desktop {

enum class Screen { Library, AddGame, Profile, Hardware, Estimate, Capture, Sessions, Report, Trace, Findings, Retest, Compare,
                    Preferences, Limited, Game };

// The tabs of the game page, in order.
enum class GameTab { Overview, Sessions, Estimates, HowItWorks, Files, Settings };

struct Destination {
    Screen screen = Screen::Library;
    std::optional<GameId> game;
    std::optional<SessionId> session;
    std::optional<SessionId> other;                  // the retest of a comparison
    std::optional<double> seconds;                   // a moment to show in the trace
    std::optional<TestConditions> conditions;        // to pre-fill an estimate or a capture
    std::optional<GameTab> tab;                      // for Screen::Game
    std::optional<std::string> rule;                 // a finding whose moments the report's system flow shows
};

// Text from the backend is UTF-8.
QString qs(const std::string& text);

class Page : public QWidget {
    Q_OBJECT
public:
    Page(const QString& title, QWidget* parent = nullptr);
    // Inside the game page, which shows the game: no title or subtitle of its own, and no outer margins.
    void setEmbedded(bool embedded);

signals:
    void navigate(const ludoris::desktop::Destination& destination);
    void loaded();

protected:
    // Starts a new load: clears the content, shows `message`, and returns a ticket for current().
    quint64 begin(const QString& message);
    // False once a newer load has started; its result is then dropped.
    bool current(quint64 ticket) const { return ticket == ticket_; }
    void setStatus(const QString& message);
    void setTitle(const QString& title);
    void setSubtitle(const QString& subtitle);
    // Adds a button to the heading that leads elsewhere. variant as for makeButton.
    void addAction(const QString& text, const QString& variant, const QString& icon, const Destination& destination);
    QHBoxLayout* actions() { return actions_; }
    QVBoxLayout* body() { return body_; }
    // A lime link with an arrow, leading to `destination`.
    QWidget* link(const QString& text, const Destination& destination);
    // The panel shown when a screen has nothing to show yet, with one way forward.
    void showEmpty(const QString& heading, const QString& text, const QString& action, const Destination& destination);

private:
    QLabel* title_ = nullptr;
    QLabel* subtitle_ = nullptr;
    QVBoxLayout* outer_ = nullptr;
    bool embedded_ = false;
    QLabel* status_ = nullptr;
    QHBoxLayout* actions_ = nullptr;
    QVBoxLayout* body_ = nullptr;
    quint64 ticket_ = 0;
};

// A result from the worker thread: either a view or why there is none.
template <class T>
struct Loaded {
    std::optional<T> view;
    QString error;
};
template <class T>
Loaded<T> loadedFrom(Result<T> result) {
    Loaded<T> out;
    if (result) out.view = std::move(result.value());
    else out.error = QString::fromStdString(result.error().userMessage);
    return out;
}

}  // namespace ludoris::desktop
