#pragma once
// Session history (screen 15), session report (09), trace inspector (10), findings (11) and retest comparison (17).
#include "application/findings.h"
#include "application/report.h"
#include "page.h"

namespace ludoris::desktop {

class HistoryPage : public Page {
    Q_OBJECT
public:
    explicit HistoryPage(AppController& controller, QWidget* parent = nullptr);
    void open(const std::optional<GameId>& game);

private:
    void show(const application::HistoryView& view);
    void exportSession(const SessionId& session);
    void removeSession(const SessionId& session);

    AppController& controller_;
    std::optional<GameId> game_;
};

class ReportPage : public Page {
    Q_OBJECT
public:
    explicit ReportPage(AppController& controller, QWidget* parent = nullptr);
    void open(const std::optional<SessionId>& session);

private:
    void show(const application::ReportView& view);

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
