// hop-cli: a command-line configurator for one device. Run "hop-cli -h" for the usage.
//
// The passphrase comes from stdin so that it never appears in a command line.

#include "hop/configurator/client.hpp"
#include "hop/configurator/l2cap_transport.hpp"
#include "hop/detail/overloaded.hpp"
#include <charconv>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string.h>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace {

using hop::configurator::Client;
using hop::configurator::L2capTransport;
using hop::provisioning::AttemptId;
using hop::provisioning::Message;
using namespace std::chrono_literals;

/** How long a device that is in range takes to accept the connection. */
constexpr auto CONNECT_TIMEOUT = 10s;
/** Longer than the 60 s Wi-Fi connection timeout on the device. */
constexpr auto REPLY_TIMEOUT = 90s;

constexpr std::string_view SYNOPSIS =
    "usage: hop-cli configure <address> <attempt-id> <ssid> wpa2|wpa3 < <passphrase-file>\n"
    "       hop-cli get-result <address> <attempt-id>\n"
    "       hop-cli acknowledge <address> <attempt-id>\n"
    "       hop-cli -h | --help\n";

constexpr std::string_view DESCRIPTION = R"(
Set up Wi-Fi on a HOP device over Bluetooth LE.

Commands:
  configure    Send the Wi-Fi settings and wait for the result.
  get-result   Ask for the result of an earlier attempt and wait for it.
  acknowledge  Confirm a successful result, so the device closes setup.

Operands:
  <address>     Bluetooth address of the device, such as B8:27:EB:D6:41:8F.
  <attempt-id>  Decimal attempt ID. Use a new one for every configure.
  <ssid>        Network name, 1 to 32 bytes.
  wpa2          WPA2/WPA3 Personal, passphrase of 8 to 63 printable ASCII characters.
  wpa3          WPA3 Personal only, passphrase of printable ASCII characters.

Input:
  configure reads the passphrase from the first line of standard input.

Output:
  One line per reply from the device, for example:
    accepted 2
    progress 2: Connecting
    result 2: success
    result 2: AuthenticationFailed
    error 2: UnknownAttempt

Exit status:
  0  The device reported success, or acknowledge was sent.
  1  The device reported a failure or an error, or the connection failed.
  2  Invalid usage.
)";

/** Print the full help to stdout for -h. */
int print_help() {
    std::fwrite(SYNOPSIS.data(), 1, SYNOPSIS.size(), stdout);
    std::fwrite(DESCRIPTION.data(), 1, DESCRIPTION.size(), stdout);
    return 0;
}

/** Report invalid usage on stderr and return its exit status. */
int usage_error(std::string_view problem, std::string_view value = {}) {
    std::fprintf(stderr, "hop-cli: %.*s%.*s\n", static_cast<int>(problem.size()), problem.data(),
                 static_cast<int>(value.size()), value.data());
    std::fwrite(SYNOPSIS.data(), 1, SYNOPSIS.size(), stderr);
    return 2;
}

/** Report a failed step with its errno and return the exit status for failures. */
int fail(const char* step, int error) {
    std::fprintf(stderr, "hop-cli: %s: %s\n", step, std::strerror(-error));
    return 1;
}

/** Count the operands a command takes, or return 0 for an unknown command. */
int operand_count(std::string_view command) {
    if (command == "configure") {
        return 4;
    }

    if (command == "get-result" || command == "acknowledge") {
        return 2;
    }

    return 0;
}

/** Parse a decimal attempt ID. */
std::optional<AttemptId> parse_attempt_id(std::string_view text) {
    AttemptId id = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }

    return id;
}

/** Print one reply and tell whether it ends the attempt. */
bool print_reply(const Message& reply) {
    const auto print = hop::detail::Overloaded{
        [](const hop::provisioning::Accepted& accepted) {
            std::printf("accepted %llu\n", static_cast<unsigned long long>(accepted.attempt_id));
            return false;
        },
        [](const hop::provisioning::Progress& progress) {
            const std::string stage(to_string(progress.stage));
            std::printf("progress %llu: %s\n", static_cast<unsigned long long>(progress.attempt_id),
                        stage.c_str());
            return false;
        },
        [](const hop::provisioning::Result& result) {
            const std::string outcome =
                result.error_code ? std::string(to_string(*result.error_code)) : "success";
            std::printf("result %llu: %s\n", static_cast<unsigned long long>(result.attempt_id),
                        outcome.c_str());
            return true;
        },
        [](const hop::provisioning::Error& error) {
            const std::string code(to_string(error.code));
            std::printf("error %llu: %s\n", static_cast<unsigned long long>(error.attempt_id),
                        code.c_str());
            return true;
        },
        // Client::receive() returns only replies.
        [](const auto&) { return true; },
    };

    const bool final = std::visit(print, reply);
    std::fflush(stdout);
    return final;
}

/** Print replies until a Result or an Error arrives. Return the exit status. */
int print_replies_until_outcome(Client& client) {
    while (true) {
        int error = 0;
        const auto reply = client.receive(REPLY_TIMEOUT, error);
        if (!reply) {
            return fail("cannot receive a reply", error);
        }

        if (print_reply(*reply)) {
            const auto* result = std::get_if<hop::provisioning::Result>(&*reply);
            return result && !result->error_code ? 0 : 1;
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && (std::string_view(argv[1]) == "-h" || std::string_view(argv[1]) == "--help")) {
        return print_help();
    }

    if (argc < 2) {
        return usage_error("missing command");
    }

    const std::string_view command = argv[1];
    const int operands = operand_count(command);
    if (operands == 0) {
        return usage_error("unknown command: ", command);
    }

    if (argc - 2 != operands) {
        return usage_error("wrong number of operands for ", command);
    }

    const auto attempt_id = parse_attempt_id(argv[3]);
    if (!attempt_id) {
        return usage_error("invalid attempt ID: ", argv[3]);
    }

    const bool configure = command == "configure";
    const bool get_result = command == "get-result";
    const bool acknowledge = command == "acknowledge";

    const std::string_view mode = configure ? argv[5] : "";
    if (configure && mode != "wpa2" && mode != "wpa3") {
        return usage_error("unknown security mode: ", mode);
    }

    const auto address = hop::transport::ble::parse_address(argv[2]);
    if (!address) {
        return usage_error("invalid address: ", argv[2]);
    }

    int error = 0;
    auto transport = L2capTransport::create(*address, CONNECT_TIMEOUT, error);
    if (!transport) {
        return fail("cannot connect to the device", error);
    }

    Client client(std::move(transport));

    if (get_result) {
        error = client.send(hop::provisioning::GetResult{*attempt_id});
        return error < 0 ? fail("cannot send GetResult", error)
                         : print_replies_until_outcome(client);
    }

    if (acknowledge) {
        error = client.send(hop::provisioning::Acknowledge{*attempt_id});
        return error < 0 ? fail("cannot send Acknowledge", error) : 0;
    }

    std::string passphrase;
    std::getline(std::cin, passphrase);
    const auto security = mode == "wpa3" ? hop::wifi::PersonalSecurity::Wpa3Only
                                         : hop::wifi::PersonalSecurity::Wpa2Wpa3;
    hop::provisioning::Configure request{
        *attempt_id,
        {argv[4], hop::wifi::PersonalAuth(std::move(passphrase), security)},
    };

    error = client.send(request);
    auto& sent = std::get<hop::wifi::PersonalAuth>(request.credentials.auth).passphrase;
    explicit_bzero(sent.data(), sent.size());
    if (error < 0) {
        return fail("cannot send Configure", error);
    }

    return print_replies_until_outcome(client);
}
