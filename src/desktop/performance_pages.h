#pragma once
// Session history (screen 15), session report (09), trace inspector (10), findings (11) and retest comparison (17).
#include "application/findings.h"
#include "application/report.h"
#include "page.h"

#include <functional>

namespace ludoris::desktop {

// The export and delete of one recording, shared by the session history and the recent sessions. `status` shows progress
// or an error; `removed` runs after a delete, with the error if it failed.
void exportSessionDialog(QWidget* parent, AppController& controller, const SessionId& session,
                         const std::function<void(const QString&)>& status);
void confirmRemoveSession(QWidget* parent, AppController& controller, const SessionId& session,
                          const std::function<void(const QString&)>& removed);

class HistoryPage : public Page {
    Q_OBJECT
public:
    explicit HistoryPage(AppController& controller, QWidget* parent = nullptr);
    void open(const std::optional<GameId>& game);

private:
    void show(const application::HistoryView& view);

    AppController& controller_;
    std::optional<GameId> game_;
};

class ReportPage : public Page {
    Q_OBJECT
public:
    explicit ReportPage(AppController& controller, QWidget* parent = nullptr);
    // `rule`: a finding whose moments the system flow opens on.
    void open(const std::optional<SessionId>& session, const std::optional<std::string>& rule = {});

private:
    void show(const application::ReportView& view);

    std::optional<std::string> rule_;

    AppController& controller_;
};

class TracePage : public Page {
    Q_OBJECT
public:
    explicit TracePage(AppController& controller, QWidget* parent = nullptr);
    void open(const std::optional<SessionId>& session, std::optional<double> seconds);

private:
    void load();
    void show(const application::TraceView& view);

    AppController& controller_;
    std::optional<SessionId> session_;
    application::TraceRequest request_;
    std::optional<application::TraceView> view_;
    bool keepFocus_ = false;
};

class FindingsPage : public Page {
    Q_OBJECT
public:
    explicit FindingsPage(AppController& controller, QWidget* parent = nullptr);
    void open(const std::optional<SessionId>& session);

private:
    void show(const application::FindingsView& view);

    AppController& controller_;
};

class RetestPage : public Page {
    Q_OBJECT
public:
    explicit RetestPage(AppController& controller, QWidget* parent = nullptr);
    void open(const std::optional<SessionId>& baseline, const std::optional<SessionId>& candidate);

private:
    void show(const application::RetestView& view);

    AppController& controller_;
};

}  // namespace ludoris::desktop
