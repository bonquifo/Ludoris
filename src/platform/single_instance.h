#pragma once
// One desktop instance per data folder. A later start asks the running one to show itself instead of running beside it:
// two would watch for the same games and share one store.
#include "win_handle.h"

#include <string>

namespace ludoris {

class SingleInstance {
public:
    // `key` names the data folder; upper and lower case are the same folder.
    static SingleInstance claim(const std::wstring& key);

    bool first() const { return first_; }
    // In the first instance: signalled when a later one asks for the window. Resets itself.
    HANDLE showRequested() const { return event_.get(); }
    // In a later instance: asks the first one to show its window.
    void askToShow() const;

private:
    UniqueHandle mutex_;
    UniqueHandle event_;
    bool first_ = true;
};

}  // namespace ludoris
