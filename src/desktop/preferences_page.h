#pragma once
// Privacy and overhead (screen 14). Every switch changes something; the one the product cannot offer says why.
#include "capture_controller.h"
#include "page.h"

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

    AppController& controller_;
    CaptureController& capture_;
    class QLabel* usage_ = nullptr;
};

}  // namespace ludoris::desktop
