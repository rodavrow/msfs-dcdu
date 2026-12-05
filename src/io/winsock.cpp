// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/winsock.hpp"

#include <winsock2.h>

#include <mutex>
#include <stdexcept>

namespace dcdu {

void ensure_winsock() {
    static std::once_flag once;
    static int result = -1;
    std::call_once(once, [] {
        WSADATA data;
        result = WSAStartup(MAKEWORD(2, 2), &data);
    });
    if (result != 0) throw std::runtime_error("Winsock 2.2 is not available");
}

}  // namespace dcdu
