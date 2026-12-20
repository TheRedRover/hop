#include "ble/connection.hpp"
#include <array>
#include <gtest/gtest.h>
#include <optional>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace {

using hop::daemon::ble::Connection;
using hop::daemon::provisioning::RequestHandler;
using hop::daemon::provisioning::Session;
using hop::provisioning::Accepted;
using hop::provisioning::Acknowledge;
using hop::provisioning::Configure;
using hop::provisioning::GetResult;
using hop::provisioning::Message;
using hop::provisioning::Result;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

constexpr std::size_t MTU = 128;

/** Records requests and answers each Configure with Accepted. */
class FakeHandler final : public RequestHandler {
  public:
    void handle_configure(Configure request, std::weak_ptr<Session> session) override {
        requests.emplace_back(request);
        last_session = session;
        if (auto current = session.lock()) {
            current->send(Accepted{request.attempt_id});
        }
    }

    void handle_get_result(GetResult query, std::weak_ptr<Session> session) override {
        requests.emplace_back(query);
        last_session = session;
    }

    void handle_acknowledge(Acknowledge ack, std::weak_ptr<Session> session) override {
        requests.emplace_back(ack);
        last_session = session;
    }

    std::vector<Message> requests;
    std::weak_ptr<Session> last_session;
};

class ConnectionTest : public testing::Test {
  protected:
    void SetUp() override {
        ASSERT_GE(sd_event_new(&m_event), 0);

        std::array<int, 2> fds{};
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds.data()), 0);
        m_peer = fds[1];

        int error = 0;
        connection = Connection::create(m_event, fds[0], MTU, handler, error);
        ASSERT_NE(connection, nullptr) << error;
    }

    void TearDown() override {
        connection.reset();
        close(m_peer);
        sd_event_unref(m_event);
    }

    /** Send a packet from the configurator's side. */
    void send_packet(const std::vector<std::uint8_t>& packet) {
        ASSERT_EQ(::send(m_peer, packet.data(), packet.size(), 0),
                  static_cast<ssize_t>(packet.size()));
    }

    /** Encode a message and send it from the configurator's side. */
    template <typename T> void send_message(const T& message) {
        std::array<std::uint8_t, MTU> buffer{};
        const auto size = hop::provisioning::encode(message, buffer);
        ASSERT_TRUE(size);
        send_packet({buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(*size)});
    }

    /** Let the connection handle everything that is pending. */
    void run_loop() {
        while (sd_event_run(m_event, 0) > 0) {
        }
    }

    /** Read the next reply, or std::nullopt if the connection is closed. */
    std::optional<Message> receive_reply() {
        std::array<std::uint8_t, MTU> buffer{};
        const ssize_t received = recv(m_peer, buffer.data(), buffer.size(), MSG_DONTWAIT);
        if (received <= 0) {
            return std::nullopt;
        }

        return hop::provisioning::decode(
            std::span(buffer.data(), static_cast<std::size_t>(received)));
    }

    /** Close the configurator's side for writing, as a disconnect does. */
    void leave() {
        ASSERT_EQ(shutdown(m_peer, SHUT_WR), 0);
    }

    /** Check that the connection closed its end of the socket. */
    bool peer_sees_hangup() {
        std::array<std::uint8_t, 1> byte{};
        return recv(m_peer, byte.data(), byte.size(), MSG_DONTWAIT) == 0;
    }

    FakeHandler handler;
    std::shared_ptr<Connection> connection;

  private:
    sd_event* m_event = nullptr;
    int m_peer = -1;
};

Configure make_configure() {
    return Configure{
        42, WifiCredentials{"hop-dev", PersonalAuth("testpass", PersonalSecurity::Wpa2Wpa3)}};
}

TEST_F(ConnectionTest, PassesConfigureAndSendsTheReply) {
    send_message(make_configure());
    run_loop();

    ASSERT_EQ(handler.requests.size(), 1U);
    EXPECT_EQ(handler.requests[0], Message(make_configure()));
    EXPECT_EQ(receive_reply(), Message(Accepted{42}));
    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, PassesItselfAsTheSession) {
    send_message(GetResult{7});
    run_loop();

    EXPECT_EQ(handler.last_session.lock(), connection);
}

TEST_F(ConnectionTest, PassesEachPacketAsOneRequest) {
    send_message(GetResult{7});
    send_message(Acknowledge{7});
    run_loop();

    ASSERT_EQ(handler.requests.size(), 2U);
    EXPECT_EQ(handler.requests[0], Message(GetResult{7}));
    EXPECT_EQ(handler.requests[1], Message(Acknowledge{7}));
}

TEST_F(ConnectionTest, ClosesOnMalformedPacket) {
    send_packet({0xFF, 0x00});
    run_loop();

    EXPECT_TRUE(handler.requests.empty());
    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, ClosesOnMessageThatIsNotARequest) {
    send_message(Accepted{42});
    run_loop();

    EXPECT_TRUE(handler.requests.empty());
    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, ClosesOnPacketLongerThanTheMtu) {
    send_packet(std::vector<std::uint8_t>(MTU + 1, 0));
    run_loop();

    EXPECT_TRUE(handler.requests.empty());
    EXPECT_FALSE(connection->is_open());
}

TEST_F(ConnectionTest, ClosesWhenThePeerLeaves) {
    leave();
    run_loop();

    EXPECT_FALSE(connection->is_open());
}

TEST_F(ConnectionTest, NeverSendsARequest) {
    connection->send(GetResult{42});

    EXPECT_EQ(receive_reply(), std::nullopt);
    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, DropsRepliesAfterClosing) {
    send_packet({0xFF});
    run_loop();
    ASSERT_FALSE(connection->is_open());

    connection->send(Result{42, std::nullopt});

    EXPECT_FALSE(connection->is_open());
}

} // namespace
