#pragma once
// "Sessions": recent recordings of every game, newest first; opening one shows it inside its game's page.
#include "application/recent.h"
#include "page.h"

#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QLineEdit;

namespace ludoris::desktop {

class RecentPage : public Page {
    Q_OBJECT
public:
    explicit RecentPage(AppController& controller, QWidget* parent = nullptr);
    void open();

private:
    void load();
    void show(const application::RecentView& view);
    void addRow(class QVBoxLayout* into, const application::RecentRow& row);

    AppController& controller_;
    application::RecentRequest request_;
    int shown_ = 50;                       // how many are listed; "Show more" adds 50
    bool searching_ = false;               // the search box keeps the focus across reloads
};

}  // namespace ludoris::desktop
