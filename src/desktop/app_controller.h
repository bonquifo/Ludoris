#pragma once
// Owns the data store and the backend objects the shell uses, and runs service calls off the UI thread. Results come back
// on the UI thread.
#include "inventory/hardware_service.h"
#include "storage/store.h"

#include <QMetaObject>
#include <QObject>
#include <QThreadPool>

#include <array>
#include <memory>
#include <stop_token>
#include <thread>

namespace ludoris::desktop {

// Where a long load runs. Each lane does one load at a time, through its own connection to the data, so that neither the
// window nor quick work waits for it.
enum class Lane {
    Screens,   // what a screen shows about recordings
    Flow,      // the system flow over every recording of a game, which reads every frame
};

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

    // Runs `work(reader)` on the lane, then `done(result)` on the UI thread. Anything to be written goes to store().
    template <class Work, class Done>
    void load(Lane lane, Work work, Done done) {
        Background& background = lanes_[static_cast<std::size_t>(lane)];
        storage::Store* reader = background.reader ? background.reader.get() : store_.get();
        background.pool.start([this, reader, work = std::move(work), done = std::move(done)]() mutable {
            auto result = std::make_shared<decltype(work(*reader))>(work(*reader));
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
    struct Background {
        std::unique_ptr<storage::Store> reader;   // absent if a second connection could not be opened
        QThreadPool pool;
    };

    std::unique_ptr<storage::Store> store_;
    std::shared_ptr<inventory::HardwareService> hardware_;
    std::stop_source stop_;
    QThreadPool pool_;
    std::array<Background, 2> lanes_;
    std::jthread packer_;   // packs recordings of earlier versions once, beside everything else
};

}  // namespace ludoris::desktop
