#pragma once

#include <string>

namespace httplib { class Server; }

namespace ep::bridge {

struct BridgeState;
void configure_ipc(httplib::Server& server, BridgeState& state, std::string expected_host);
void run_ipc(BridgeState& state);

} // namespace ep::bridge
