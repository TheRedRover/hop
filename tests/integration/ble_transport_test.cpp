#include "ble/connection.hpp"
#include "hop/configurator/client.hpp"
#include "hop/configurator/l2cap_transport.hpp"
#include "hop/configurator/tls_transport.hpp"
#include "test_support.hpp"
#include <array>
#include <chrono>
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <thread>

namespace {

using namespace std::chrono_literals;
using namespace hop::provisioning;
using hop::daemon::provisioning::Session;

/** Confirm a complete Configure received through the daemon's real TLS reader. */
class EchoHandler final : public hop::daemon::provisioning::RequestHandler {
  public:
    /** Echo the received attempt ID in an Accepted reply. */
    void handle_configure(const Configure& request, std::weak_ptr<Session> peer) override {
        if (auto session = peer.lock()) {
            session->send(Accepted{request.attempt_id});
        }
    }

    /** Ignore queries because this exchange ends at Accepted. */
    void handle_get_result(GetResult, std::weak_ptr<Session>) override {}

    /** Ignore acknowledgements because this peer never sends a result. */
    void handle_acknowledge(Acknowledge, std::weak_ptr<Session>) override {}
};

/** Drive both TLS endpoints over a packet socket with independent MTUs. */
void exchange(std::uint16_t client_tx, std::uint16_t server_tx) {
    using namespace hop::configurator;
    std::array<int, 2> fds{};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds.data()), 0);
    auto channel = std::make_unique<L2capTransport>(fds[1], client_tx, server_tx);
    auto key = hop::test::make_key();
    std::jthread daemon([&](std::stop_token stop) {
        sd_event* raw = nullptr;
        ASSERT_GE(sd_event_new(&raw), 0);
        std::unique_ptr<sd_event, decltype(&sd_event_unref)> event(raw, sd_event_unref);
        EchoHandler handler;
        int error = 0;
        auto connection = hop::daemon::ble::Connection::create(raw, fds[0], client_tx, server_tx,
                                                               key, handler, error);
        ASSERT_NE(connection, nullptr) << error;
        while (!stop.stop_requested() && connection->is_open()) {
            ASSERT_GE(sd_event_run(raw, 10000), 0);
        }
    });

    int error = 0;
    auto transport = TlsTransport::create(std::move(channel), key, 2s, error);
    ASSERT_NE(transport, nullptr) << error;
    Client client(std::move(transport));
    const Configure request{
        42,
        {std::string(32, 's'),
         hop::wifi::PersonalAuth(std::string(128, 'a'), hop::wifi::PersonalSecurity::Wpa3Only)}};
    ASSERT_EQ(client.send(request), 0);
    EXPECT_EQ(client.receive(42, 2s, error), Reply(Accepted{42})) << error;
}

TEST(BleTransport, HandlesAsymmetricAndLargePackets) {
    exchange(23, 672);
    exchange(672, 23);
    exchange(672, 1025);
    exchange(23, 1500);
}

} // namespace
