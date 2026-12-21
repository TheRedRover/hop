// hop-cli: a command-line configurator for one device. Run "hop-cli -h" for the usage.
//
// The passphrase comes from stdin and the setup secret from a file, so that neither appears in a
// command line.

#include "hop/configurator/client.hpp"
#include "hop/configurator/l2cap_transport.hpp"
#include "hop/configurator/tls_transport.hpp"
#include "hop/detail/overloaded.hpp"
#include "hop/device/device_id.hpp"
#include "hop/security/device_key.hpp"
#include "hop/security/setup_secret.hpp"
#include "hop/transport/ble/address.hpp"
#include "hop/wifi/credentials.hpp"
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <variant>

namespace {

using hop::configurator::Client;
using hop::configurator::L2capTransport;
using hop::configurator::TlsTransport;
using hop::provisioning::AttemptId;
using hop::provisioning::Reply;
using hop::wifi::PersonalSecurity;
using namespace std::chrono_literals;

/** Maximum wait for the L2CAP connection. */
constexpr auto CONNECT_TIMEOUT = 10s;
/** One deadline covers all TLS handshake packets. */
constexpr auto HANDSHAKE_TIMEOUT = 10s;
/** Allow the device to finish its Wi-Fi attempt before timing out on a reply. */
constexpr auto REPLY_TIMEOUT = 90s;

constexpr std::string_view SYNOPSIS =
    "usage: hop-cli configure <address> <device-id> <secret-file> <attempt-id> <ssid> wpa2|wpa3\n"
    "                         < <passphrase-file>\n"
    "       hop-cli get-result <address> <device-id> <secret-file> <attempt-id>\n"
    "       hop-cli acknowledge <address> <device-id> <secret-file> <attempt-id>\n"
    "       hop-cli -h | --help\n";

constexpr std::string_view DESCRIPTION = R"(
Set up Wi-Fi on a HOP device over Bluetooth LE. Every command runs over a TLS session keyed by
the setup secret of the device.

Commands:
  configure    Send the Wi-Fi settings and wait for the result.
  get-result   Ask for the result of an earlier attempt and wait for it.
  acknowledge  Confirm a successful result, so the device closes setup.

Operands:
  <address>      Bluetooth address of the device, such as B8:27:EB:D6:41:8F.
  <device-id>    ID of the device, such as A7F3B291. It names the setup secret.
  <secret-file>  File that holds the setup secret of the device as 64 hex digits.
                 Keep it readable only by you.
  <attempt-id>   Decimal attempt ID. Use a new one for every configure.
  <ssid>         Network name, 1 to 32 bytes.
  wpa2           WPA2/WPA3 Personal, passphrase of 8 to 63 printable ASCII characters.
  wpa3           WPA3 Personal only, passphrase of 1 to 128 printable ASCII characters.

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
  1  The device reported a failure or an error, or the connection or the TLS session failed.
  2  Invalid usage.
)";

/** Print the full help for -h or --help and return success. */
int print_help() {
    std::fwrite(SYNOPSIS.data(), 1, SYNOPSIS.size(), stdout);
    std::fwrite(DESCRIPTION.data(), 1, DESCRIPTION.size(), stdout);
    return 0;
}

/** The operation selected by the first command-line argument. */
enum class Command { Configure, GetResult, Acknowledge };

/** Parsed operands. Only Configure uses the SSID and security mode. */
struct Arguments {
    Command command;
    hop::transport::ble::Address address;
    const char* device_id;
    const char* secret_file;
    AttemptId attempt_id;
    std::string ssid{};
    PersonalSecurity security = PersonalSecurity::Wpa2Wpa3;
};

/** Print the usage error and return an empty parse result. */
std::optional<Arguments> usage_error(std::string_view problem, std::string_view value = "") {
    std::fprintf(stderr, "hop-cli: %.*s%.*s\n", static_cast<int>(problem.size()), problem.data(),
                 static_cast<int>(value.size()), value.data());
    std::fwrite(SYNOPSIS.data(), 1, SYNOPSIS.size(), stderr);
    return std::nullopt;
}

/** Report a failed step with its errno and return the exit status for failures. */
int fail(const char* step, int error) {
    std::fprintf(stderr, "hop-cli: %s: %s\n", step, std::strerror(-error));
    return 1;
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

/** Parse the operands without reading secrets. Wi-Fi settings are validated before sending. */
std::optional<Arguments> parse_arguments(int argc, char** argv) {
    if (argc < 2) {
        return usage_error("missing command");
    }

    const std::string_view name = argv[1];
    Command command;
    if (name == "configure") {
        command = Command::Configure;
    } else if (name == "get-result") {
        command = Command::GetResult;
    } else if (name == "acknowledge") {
        command = Command::Acknowledge;
    } else {
        return usage_error("unknown command: ", name);
    }

    const int operands = command == Command::Configure ? 6 : 4;
    if (argc - 2 != operands) {
        return usage_error("wrong number of operands for ", name);
    }

    const auto address = hop::transport::ble::parse_address(argv[2]);
    if (!address) {
        return usage_error("invalid address: ", argv[2]);
    }

    if (!hop::device::is_valid_id(argv[3])) {
        return usage_error("invalid device ID: ", argv[3]);
    }

    const auto attempt_id = parse_attempt_id(argv[5]);
    if (!attempt_id) {
        return usage_error("invalid attempt ID: ", argv[5]);
    }

    Arguments args{command, *address, argv[3], argv[4], *attempt_id};
    if (command == Command::Configure) {
        args.ssid = argv[6];
        const std::string_view mode = argv[7];
        if (mode == "wpa3") {
            args.security = PersonalSecurity::Wpa3Only;
        } else if (mode != "wpa2") {
            return usage_error("unknown security mode: ", mode);
        }
    }

    return args;
}

/** Return a client once the blocking L2CAP connection and TLS handshake succeed. */
std::optional<Client> connect_to_device(const Arguments& args) {
    int error = 0;
    auto secret = hop::security::read_setup_secret(args.secret_file, error);
    if (!secret) {
        fail("cannot read the setup secret", error);
        return std::nullopt;
    }

    auto channel = L2capTransport::create(args.address, CONNECT_TIMEOUT, error);
    if (!channel) {
        fail("cannot connect to the device", error);
        return std::nullopt;
    }

    const hop::security::DeviceKey key{args.device_id, std::move(*secret)};
    auto transport = TlsTransport::create(std::move(channel), key, HANDSHAKE_TIMEOUT, error);
    if (!transport) {
        if (error == -EPROTO) {
            std::fputs("hop-cli: the device rejected the device ID or the setup secret\n", stderr);
        } else {
            fail("cannot set up the TLS session", error);
        }

        return std::nullopt;
    }

    return Client(std::move(transport));
}

/** Print one validated reply. */
void print_reply(const Reply& reply) {
    const auto print = hop::detail::Overloaded{
        [](const hop::provisioning::Accepted& accepted) {
            std::printf("accepted %llu\n", static_cast<unsigned long long>(accepted.attempt_id));
        },
        [](const hop::provisioning::Progress& progress) {
            const std::string stage(to_string(progress.stage));
            std::printf("progress %llu: %s\n", static_cast<unsigned long long>(progress.attempt_id),
                        stage.c_str());
        },
        [](const hop::provisioning::Result& result) {
            const std::string outcome =
                result.error_code ? std::string(to_string(*result.error_code)) : "success";
            std::printf("result %llu: %s\n", static_cast<unsigned long long>(result.attempt_id),
                        outcome.c_str());
        },
        [](const hop::provisioning::Error& error) {
            const std::string code(to_string(error.code));
            std::printf("error %llu: %s\n", static_cast<unsigned long long>(error.attempt_id),
                        code.c_str());
        },
    };

    // Print the fields that belong to this reply type.
    std::visit(print, reply);
    std::fflush(stdout);
}

/** Return the exit status once a terminal reply arrives. */
int print_replies_until_outcome(Client& client, AttemptId expected) {
    while (true) {
        int error = 0;
        const auto reply = client.receive(expected, REPLY_TIMEOUT, error);
        if (!reply) {
            return fail("cannot receive a reply", error);
        }

        print_reply(*reply);
        if (const auto* result = std::get_if<hop::provisioning::Result>(&*reply)) {
            return result->error_code ? 1 : 0;
        }

        if (std::holds_alternative<hop::provisioning::Error>(*reply)) {
            return 1;
        }
    }
}

/** Send one command and wait for its outcome unless it is an acknowledgement. */
int execute_command(Client& client, const Arguments& args) {
    const auto id = args.attempt_id;
    int error = 0;
    if (args.command == Command::Acknowledge) {
        error = client.send(hop::provisioning::Acknowledge{id});
        return error < 0 ? fail("cannot send Acknowledge", error) : 0;
    }

    if (args.command == Command::GetResult) {
        error = client.send(hop::provisioning::GetResult{id});
        if (error < 0) {
            return fail("cannot send GetResult", error);
        }
    } else {
        // Keep the passphrase alive only until the request has been sent.
        const auto passphrase = hop::wifi::Passphrase::read_line(STDIN_FILENO, error);
        if (!passphrase) {
            return fail("cannot read the passphrase", error);
        }

        error = client.send(hop::provisioning::Configure{
            id, {args.ssid, hop::wifi::PersonalAuth(passphrase->view(), args.security)}});
        if (error < 0) {
            return fail("cannot send Configure", error);
        }
    }

    return print_replies_until_outcome(client, id);
}

} // namespace

/** Return 2 for invalid usage, 1 for a failed command or connection, and 0 on success. */
int main(int argc, char** argv) {
    if (argc == 2 && (std::string_view(argv[1]) == "-h" || std::string_view(argv[1]) == "--help")) {
        return print_help();
    }

    const auto args = parse_arguments(argc, argv);
    if (!args) {
        return 2;
    }

    auto client = connect_to_device(*args);
    if (!client) {
        return 1;
    }

    return execute_command(*client, *args);
}
