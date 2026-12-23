#pragma once
// On/off settings. The store keeps these as booleans and refuses text, so the desktop shell reads and writes them here.
#include "../storage/store.h"

#include <string>

namespace ludoris::application {

// The saved value, else the setting's default; false for a key that is not an on/off setting.
bool flag(storage::Store& store, const std::string& key);
Status setFlag(storage::Store& store, const std::string& key, bool on);

}  // namespace ludoris::application
