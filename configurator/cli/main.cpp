// hop-cli: a command-line configurator for one device. Run "hop-cli -h" for the usage.
//
// The passphrase comes from stdin and the setup secret from a file, so that neither appears in a
// command line.

#include "hop/configurator/client.hpp"
#include "hop/configurator/l2cap_transport.hpp"
#include "hop/configurator/tls_transport.hpp"
#include "hop/detail/overloaded.hpp"
#include "hop/device/device_id.hpp"
#include "hop/security/setup_secret.hpp"
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <string.h>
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
using hop::provisioning::Message;
using namespace std::chrono_literals;

/** How long a device that is in range takes to accept the connection. */
constexpr auto CONNECT_TIMEOUT = 10s;
/** Three handshake flights of a few hundred bytes each. */
constexpr auto HANDSHAKE_TIMEOUT = 10s;
/** Longer than the 60 s Wi-Fi connection timeout on the device. */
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
  wpa3           WPA3 Personal only, passphrase of printable ASCII characters.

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
        return 6;
    }

    if (command == "get-result" || command == "acknowledge") {
        return 4;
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

/** Read the setup secret from the first line of a file. */
std::optional<hop::security::Secret> read_setup_secret(const char* path, int& error) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        error = -errno;
        return std::nullopt;
    }

    // Read into a fixed buffer, so the secret is not copied around, and wipe it afterwards.
    std::array<char, 128> text{};
    const ssize_t length = read(fd, text.data(), text.size());
    error = length < 0 ? -errno : 0;
    close(fd);

    std::string_view line(text.data(), length > 0 ? static_cast<std::size_t>(length) : 0);
    line = line.substr(0, line.find_first_of("\r\n"));

    auto secret = hop::security::parse_setup_secret(line);
    explicit_bzero(text.data(), text.size());
    if (!secret && error == 0) {
        error = -EINVAL;
    }

    return secret;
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

    const auto address = hop::transport::ble::parse_address(argv[2]);
    if (!address) {
        return usage_error("invalid address: ", argv[2]);
    }

    const std::string_view device_id = argv[3];
    if (!hop::device::is_valid_id(device_id)) {
        return usage_error("invalid device ID: ", device_id);
    }

    const auto attempt_id = parse_attempt_id(argv[5]);
    if (!attempt_id) {
        return usage_error("invalid attempt ID: ", argv[5]);
    }

    const bool configure = command == "configure";
    const bool get_result = command == "get-result";
    const bool acknowledge = command == "acknowledge";

    const std::string_view mode = configure ? argv[7] : "";
    if (configure && mode != "wpa2" && mode != "wpa3") {
        return usage_error("unknown security mode: ", mode);
    }

    int error = 0;
    const auto psk = read_setup_secret(argv[4], error);
    if (!psk) {
        return fail("cannot read the setup secret", error);
    }

    auto channel = L2capTransport::create(*address, CONNECT_TIMEOUT, error);
    if (!channel) {
        return fail("cannot connect to the device", error);
    }

    auto transport =
        TlsTransport::create(std::move(channel), device_id, *psk, HANDSHAKE_TIMEOUT, error);
    if (!transport) {
        if (error == -EPROTO) {
            std::fputs("hop-cli: the device rejected the device ID or the setup secret\n", stderr);
            return 1;
        }

        return fail("cannot set up the TLS session", error);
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
        {argv[6], hop::wifi::PersonalAuth(std::move(passphrase), security)},
    };

    error = client.send(request);
    auto& sent = std::get<hop::wifi::PersonalAuth>(request.credentials.auth).passphrase;
    explicit_bzero(sent.data(), sent.size());
    if (error < 0) {
        return fail("cannot send Configure", error);
    }

    return print_replies_until_outcome(client);
}
