#pragma once
// Owns the data store and the backend objects the shell uses, and runs service calls off the UI thread one at a time.
// Results come back on the UI thread.
#include "inventory/hardware_service.h"
#include "storage/store.h"

#include <QMetaObject>
#include <QObject>
#include <QThreadPool>

#include <memory>
#include <stop_token>
#include <thread>

namespace ludoris::desktop {

class AppController : public QObject {
    Q_OBJECT
public:
    explicit AppController(std::unique_ptr<storage::Store> store);
    ~AppController() override;

    storage::Store& store() { return *store_; }
    const std::shared_ptr<inventory::HardwareService>& hardware() { return hardware_; }
    // Stops long operations (folder scans, hashing) when the application closes.
    std::stop_token stopToken() const { return stop_.get_token(); }

    // Runs `work` on the worker thread, then `done(result)` on the UI thread.
    template <class Work, class Done>
    void run(Work work, Done done) {
        pool_.start([this, work = std::move(work), done = std::move(done)]() mutable {
            auto result = std::make_shared<decltype(work())>(work());
            QMetaObject::invokeMethod(
                this, [done = std::move(done), result]() mutable { done(std::move(*result)); }, Qt::QueuedConnection);
        });
    }

    // A stored preference as text, or `fallback`. Cheap; used while building the window.
    std::string preference(const std::string& key, const std::string& fallback);
    void setPreference(const std::string& key, const std::string& value);
    // A stored whole-number preference, or `fallback`.
    int number(const std::string& key, int fallback);
    void setNumber(const std::string& key, int value);
    // On/off settings, which the store keeps as booleans.
    bool flag(const std::string& key);
    void setFlag(const std::string& key, bool on);

private:
    std::unique_ptr<storage::Store> store_;
    std::shared_ptr<inventory::HardwareService> hardware_;
    std::stop_source stop_;
    QThreadPool pool_;
    std::jthread packer_;   // packs recordings of earlier versions once, beside everything else
};

}  // namespace ludoris::desktop
