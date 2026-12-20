// hop-wifi-check: drive wifi::NetworkManager on a real device, for scripts/pi-wifi-scenarios.sh.
//
//   hop-wifi-check start SSID wpa2|wpa3 UUID < passphrase-file
//   hop-wifi-check find UUID
//
// The passphrase comes from stdin so that it never appears in a command line. The outcome goes
// to stdout as "outcome: success" or "outcome: <ResultCode>".

#include "hop/log/log.hpp"
#include "hop/provisioning/result_code.hpp"
#include "wifi/network_manager.hpp"
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <uuid/uuid.h>

namespace {

using hop::daemon::wifi::ActivationId;
using hop::daemon::wifi::NetworkManager;
using hop::provisioning::ResultCode;

/** Print the usage and return the exit status for bad arguments. */
int usage() {
    std::fputs("usage: hop-wifi-check start SSID wpa2|wpa3 UUID < passphrase-file\n"
               "       hop-wifi-check find UUID\n",
               stderr);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    const bool start = argc == 5 && std::string_view(argv[1]) == "start";
    const bool find = argc == 3 && std::string_view(argv[1]) == "find";
    if (!start && !find) {
        return usage();
    }

    ActivationId activation{1, {}};
    if (uuid_parse(argv[start ? 4 : 2], activation.profile_uuid.data()) != 0) {
        return usage();
    }

    sd_event* event = nullptr;
    sd_bus* bus = nullptr;
    int error = sd_event_new(&event);
    if (error >= 0) {
        error = sd_bus_open_system(&bus);
    }

    if (error >= 0) {
        error = sd_bus_attach_event(bus, event, SD_EVENT_PRIORITY_NORMAL);
    }

    if (error < 0) {
        hop::log::failure("Cannot set up the event loop: ", error);
        return 1;
    }

    auto manager = NetworkManager::create(bus, event, error);
    if (!manager) {
        hop::log::failure("Cannot find the Wi-Fi device: ", error);
        return 1;
    }

    auto completion = [event](std::optional<ResultCode> failure) {
        const std::string outcome = failure ? std::string(to_string(*failure)) : "success";
        std::printf("outcome: %s\n", outcome.c_str());
        sd_event_exit(event, failure ? 1 : 0);
    };

    NetworkManager::Callbacks callbacks{completion, [event](auto) {
                                            std::printf("outcome: lookup failed\n");
                                            sd_event_exit(event, 1);
                                        }};
    bool sent = false;
    if (start) {
        const auto passphrase = hop::wifi::Passphrase::read_line(STDIN_FILENO, error);
        if (!passphrase) {
            hop::log::failure("Cannot read the passphrase: ", error);
            return 1;
        }
        const auto security = std::string_view(argv[3]) == "wpa3"
                                  ? hop::wifi::PersonalSecurity::Wpa3Only
                                  : hop::wifi::PersonalSecurity::Wpa2Wpa3;
        hop::wifi::WifiCredentials settings{argv[2],
                                            hop::wifi::PersonalAuth(passphrase->view(), security)};
        if (!hop::wifi::is_valid_credentials(settings)) {
            return usage();
        }
        sent = manager->start_async(activation, std::move(settings), std::move(callbacks));
    } else {
        sent = manager->find_outcome_async(activation, std::move(callbacks));
    }

    if (!sent) {
        hop::log::message(LOG_ERR, "The Wi-Fi request was not sent");
        return 1;
    }

    const int status = sd_event_loop(event);
    manager.reset();
    sd_bus_flush_close_unref(bus);
    sd_event_unref(event);
    return status;
}
