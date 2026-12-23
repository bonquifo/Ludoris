#pragma once
// Privacy and overhead (screen 14). Every switch changes something; the one the product cannot offer says why.
#include "application/analysis_tools.h"
#include "capture_controller.h"
#include "page.h"

class QLabel;
class QPushButton;

namespace ludoris::desktop {

class PreferencesPage : public Page {
    Q_OBJECT
public:
    PreferencesPage(AppController& controller, CaptureController& capture, QWidget* parent = nullptr);
    void open();

signals:
    void watchChanged(bool on);

private:
    void showUsage();
    void deleteRecordings();
    QWidget* makeToolsPanel();
    void showTools();
    void chooseTool(application::AnalysisTool tool);

    AppController& controller_;
    CaptureController& capture_;
    QLabel* usage_ = nullptr;
    struct ToolRow {
        QLabel* detail = nullptr;
        QPushButton* clear = nullptr;
    };
    ToolRow ghidra_, java_;
};

}  // namespace ludoris::desktop
