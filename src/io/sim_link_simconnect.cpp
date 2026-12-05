// SPDX-License-Identifier: GPL-3.0-or-later
// SimConnect backend: writes L:vars on the user aircraft by naming them in a data
// definition ("L:<name>", unit "number"), then SetDataOnSimObject. Reconnects every 5 s
// while the simulator is not running.
#include <windows.h>

#include <SimConnect.h>

#include <map>

#include "io/log.hpp"
#include "io/sim_link_factory.hpp"

namespace dcdu {
namespace {

constexpr int64_t kRetryMs = 5000;

class SimConnectLink : public SimLink {
public:
    explicit SimConnectLink(Clock clock) : clock_(std::move(clock)) {}
    ~SimConnectLink() override { close(); }

    void poll() override {
        if (!handle_) {
            if (clock_() < next_try_ms_) return;
            next_try_ms_ = clock_() + kRetryMs;
            if (SUCCEEDED(SimConnect_Open(&handle_, "msfs-dcdu-bridge", nullptr, 0, nullptr, 0))) {
                log::info("SimConnect: connected");
            } else {
                handle_ = nullptr;
                log::verbose("SimConnect: simulator not running, retrying in 5 s");
            }
            return;
        }
        SIMCONNECT_RECV* msg = nullptr;
        DWORD size = 0;
        while (handle_ && SUCCEEDED(SimConnect_GetNextDispatch(handle_, &msg, &size))) {
            if (msg->dwID == SIMCONNECT_RECV_ID_QUIT) {
                log::info("SimConnect: simulator closed");
                close();
            } else if (msg->dwID == SIMCONNECT_RECV_ID_EXCEPTION) {
                const auto* ex = reinterpret_cast<SIMCONNECT_RECV_EXCEPTION*>(msg);
                log::warn("SimConnect: exception %lu (send id %lu)", ex->dwException,
                          ex->dwSendID);
            }
        }
    }

    bool connected() const override { return handle_ != nullptr; }

    bool set_lvar(const std::string& name, double value) override {
        if (!handle_) return false;
        auto it = defs_.find(name);
        if (it == defs_.end()) {
            const auto id = static_cast<SIMCONNECT_DATA_DEFINITION_ID>(defs_.size() + 1);
            const std::string var = "L:" + name;
            if (FAILED(SimConnect_AddToDataDefinition(handle_, id, var.c_str(), "number",
                                                      SIMCONNECT_DATATYPE_FLOAT64))) {
                fail("AddToDataDefinition");
                return false;
            }
            it = defs_.emplace(name, id).first;
        }
        if (FAILED(SimConnect_SetDataOnSimObject(handle_, it->second, SIMCONNECT_OBJECT_ID_USER,
                                                 0, 0, sizeof value, &value))) {
            fail("SetDataOnSimObject");
            return false;
        }
        return true;
    }

private:
    Clock clock_;
    HANDLE handle_ = nullptr;
    int64_t next_try_ms_ = 0;
    std::map<std::string, SIMCONNECT_DATA_DEFINITION_ID> defs_;  // per connection

    // A failed call usually means the pipe to the simulator is gone: reconnect.
    void fail(const char* call) {
        log::warn("SimConnect: %s failed, reconnecting", call);
        close();
    }

    void close() {
        if (handle_) SimConnect_Close(handle_);
        handle_ = nullptr;
        defs_.clear();
    }
};

}  // namespace

std::unique_ptr<SimLink> make_sim_link(Clock clock) {
    return std::make_unique<SimConnectLink>(std::move(clock));
}

const char* sim_backend_name() { return "SimConnect"; }

}  // namespace dcdu
