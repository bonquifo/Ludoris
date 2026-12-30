#pragma once
// Names from Windows' own lists, as Task Manager shows them: services and drivers (the service list) and running
// programs with their parent ids (one process snapshot). No process is opened, no module list is read.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ludoris {

struct ServiceEntry {
    std::wstring name;            // the service key name
    bool running = false;
};
struct ProcessEntry {
    std::uint32_t pid = 0;
    std::uint32_t parentPid = 0;
    std::wstring name;            // program file name
};

class SystemListings {
public:
    virtual ~SystemListings() = default;
    virtual std::vector<ServiceEntry> services() const = 0;     // Win32 services and drivers
    virtual std::vector<ProcessEntry> processes() const = 0;
};

std::shared_ptr<const SystemListings> windowsListings();

}  // namespace ludoris
