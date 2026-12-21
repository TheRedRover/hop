#include "ble/connection.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <sys/socket.h>
#include <type_traits>
#include <unistd.h>
#include <vector>

namespace {

using hop::daemon::ble::Connection;
using hop::daemon::ble::ConnectionTimeouts;
using hop::daemon::provisioning::RequestHandler;
using hop::daemon::provisioning::Session;
using hop::provisioning::Accepted;
using hop::provisioning::Acknowledge;
using hop::provisioning::Configure;
using hop::provisioning::GetResult;
using hop::provisioning::Reply;
using hop::provisioning::Request;
using hop::provisioning::Result;
using hop::security::DeviceKey;
using hop::security::TlsRole;
using hop::security::TlsSession;
using hop::test::DEVICE_ID;
using hop::test::make_key;
using hop::test::OTHER_SECRET_HEX;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;
using std::chrono::milliseconds;

/** Packet size used by the simulated BLE connection unless a test overrides it. */
constexpr std::size_t MTU = 672;
/** Records requests and answers each Configure with Accepted. */
class FakeHandler final : public RequestHandler {
  public:
    /** Record the request and send Accepted on the originating session. */
    void handle_configure(const Configure& request, std::weak_ptr<Session> session) override {
        requests.emplace_back(request);
        last_session = session;
        if (auto current = session.lock()) {
            current->send(Accepted{request.attempt_id});
        }
    }

    /** Retain the query and its session for inspection. */
    void handle_get_result(GetResult query, std::weak_ptr<Session> session) override {
        requests.emplace_back(query);
        last_session = session;
    }

    /** Record which session acknowledged the result. */
    void handle_acknowledge(Acknowledge ack, std::weak_ptr<Session> session) override {
        requests.emplace_back(ack);
        last_session = session;
    }

    std::vector<Request> requests;
    std::weak_ptr<Session> last_session;
};

/**
 * Plays the configurator on the other end of a socket pair. Its TLS session sends through the
 * fixture, which writes to the socket.
 */
class ConnectionTest : public testing::Test, public hop::transport::PacketSink {
  protected:
    void SetUp() override {
        ASSERT_GE(sd_event_new(&m_event), 0);
        connect();
    }

    /** Replace the connection with a new one, from a new configurator. */
    void connect(ConnectionTimeouts timeouts = {}, std::size_t send_mtu = MTU) {
        connection.reset();
        if (m_peer >= 0) {
            close(m_peer);
        }

        std::array<int, 2> fds{};
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds.data()), 0);
        m_peer = fds[1];

        int error = 0;
        connection = Connection::create(m_event, fds[0], MTU, send_mtu, make_key(), handler, error,
                                        timeouts);
        ASSERT_NE(connection, nullptr) << error;
        client = make_client();
    }

    void TearDown() override {
        client.reset();
        connection.reset();
        close(m_peer);
        sd_event_unref(m_event);
    }

    /** The simulated configurator must respect the daemon's receive MTU. */
    std::size_t max_packet_size() const override {
        return MTU;
    }

    /** The configurator's TLS session sends a packet. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        const auto length = static_cast<ssize_t>(packet.size());
        return ::send(m_peer, packet.data(), packet.size(), 0) == length ? 0 : -errno;
    }

    std::unique_ptr<TlsSession> make_client(const DeviceKey& key = make_key()) {
        int error = 0;
        return TlsSession::create(TlsRole::Client, key, *this, error);
    }

    /** Run the handshake from the configurator's side. Return its last result. */
    int handshake() {
        int state = client->continue_handshake();
        for (int flight = 0; flight < 4 && state == 0; ++flight) {
            run_loop();
            receive_into_client();
            state = client->continue_handshake();
        }

        // Let the device handle the client's last flight, which completes its handshake.
        run_loop();
        return state;
    }

    /** Send a packet past TLS, from the configurator's side. */
    void send_raw_packet(const std::vector<std::uint8_t>& packet) {
        ASSERT_EQ(::send(m_peer, packet.data(), packet.size(), 0),
                  static_cast<ssize_t>(packet.size()));
    }

    /** Encrypt raw bytes as one record and send them. */
    void send_record(const std::vector<std::uint8_t>& bytes) {
        ASSERT_EQ(client->send(bytes), 0);
    }

    /** Encode a message, encrypt it and send it from the configurator's side. */
    template <typename T> void send_message(const T& message) {
        std::array<std::uint8_t, 256> buffer{};
        const auto size = hop::provisioning::encode(message, buffer);
        ASSERT_TRUE(size);
        send_record({buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(*size)});
    }

    /** Let the connection handle everything that is pending. */
    void run_loop() {
        while (sd_event_run(m_event, 0) > 0) {
        }
    }

    /** Run the loop for a while, so that timers can expire. */
    void wait(milliseconds duration) {
        const auto deadline = std::chrono::steady_clock::now() + duration;
        auto now = std::chrono::steady_clock::now();
        while (now < deadline) {
            const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - now);
            ASSERT_GE(sd_event_run(m_event, static_cast<std::uint64_t>(left.count())), 0);
            now = std::chrono::steady_clock::now();
        }
    }

    /** Decrypt the next reply, or return std::nullopt if none has arrived. */
    std::optional<Reply> receive_reply() {
        receive_into_client();
        std::array<std::uint8_t, 256> buffer{};
        const int length = client->read(buffer);
        if (length <= 0) {
            return std::nullopt;
        }

        return hop::provisioning::decode_reply(
            std::span(buffer.data(), static_cast<std::size_t>(length)));
    }

    /** Close the configurator's side for writing, as a disconnect does. */
    void leave() {
        ASSERT_EQ(shutdown(m_peer, SHUT_WR), 0);
    }

    /** Return true if a nonblocking read would wait for more data. */
    bool peer_received_nothing() {
        std::array<std::uint8_t, 1> byte{};
        return recv(m_peer, byte.data(), byte.size(), MSG_DONTWAIT) < 0 && errno == EAGAIN;
    }

    /** Drain queued packets and return true if the peer then sees end of stream. */
    bool peer_sees_hangup() {
        std::array<std::uint8_t, MTU> buffer{};
        while (true) {
            const ssize_t received = recv(m_peer, buffer.data(), buffer.size(), MSG_DONTWAIT);
            if (received <= 0) {
                return received == 0;
            }
        }
    }

    FakeHandler handler;
    std::shared_ptr<Connection> connection;
    /** The largest packet the device has sent so far. */
    std::size_t largest_device_packet = 0;
    std::unique_ptr<TlsSession> client;

  private:
    /** Pass every packet the device has sent to the configurator's session. */
    void receive_into_client() {
        std::array<std::uint8_t, MTU> buffer{};
        ssize_t received = 0;
        while ((received = recv(m_peer, buffer.data(), buffer.size(), MSG_DONTWAIT)) > 0) {
            const auto length = static_cast<std::size_t>(received);
            largest_device_packet = std::max(largest_device_packet, length);
            client->receive(std::span(buffer.data(), length));
        }
    }

    sd_event* m_event = nullptr;
    int m_peer = -1;
};

Configure make_configure() {
    return Configure{
        42, WifiCredentials{"hop-dev", PersonalAuth("testpass", PersonalSecurity::Wpa2Wpa3)}};
}

TEST_F(ConnectionTest, PassesConfigureAndSendsTheReply) {
    ASSERT_EQ(handshake(), 1);
    send_message(make_configure());
    run_loop();

    ASSERT_EQ(handler.requests.size(), 1U);
    EXPECT_EQ(handler.requests[0], Request(make_configure()));
    EXPECT_EQ(receive_reply(), Reply(Accepted{42}));
    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, PassesItselfAsTheSession) {
    ASSERT_EQ(handshake(), 1);
    send_message(GetResult{7});
    run_loop();

    EXPECT_EQ(handler.last_session.lock(), connection);
}

TEST_F(ConnectionTest, PassesEachRecordAsOneRequest) {
    ASSERT_EQ(handshake(), 1);
    send_message(GetResult{7});
    send_message(Acknowledge{7});
    run_loop();

    ASSERT_EQ(handler.requests.size(), 2U);
    EXPECT_EQ(handler.requests[0], Request(GetResult{7}));
    EXPECT_EQ(handler.requests[1], Request(Acknowledge{7}));
}

TEST_F(ConnectionTest, ClosesForAnotherSecret) {
    client = make_client(make_key(DEVICE_ID, OTHER_SECRET_HEX));

    EXPECT_LT(handshake(), 0);
    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, RejectsAPlaintextRequest) {
    std::array<std::uint8_t, 64> buffer{};
    const auto size = hop::provisioning::encode(GetResult{7}, buffer);
    send_raw_packet({buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(*size)});
    run_loop();

    EXPECT_TRUE(handler.requests.empty());
    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, SendsNoReplyBeforeTheHandshake) {
    connection->send(Accepted{42});

    EXPECT_TRUE(peer_received_nothing());
    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, ClosesOnMalformedMessage) {
    ASSERT_EQ(handshake(), 1);
    send_record({0xFF, 0x00});
    run_loop();

    EXPECT_TRUE(handler.requests.empty());
    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, ClosesOnMessageThatIsNotARequest) {
    ASSERT_EQ(handshake(), 1);
    send_message(Accepted{42});
    run_loop();

    EXPECT_TRUE(handler.requests.empty());
    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, ClosesOnPacketLongerThanTheMtu) {
    send_raw_packet(std::vector<std::uint8_t>(MTU + 1, 0));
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
    static_assert(!std::is_constructible_v<hop::provisioning::Reply, GetResult>);
}

TEST_F(ConnectionTest, DropsRepliesAfterClosing) {
    ASSERT_EQ(handshake(), 1);
    send_record({0xFF});
    run_loop();
    ASSERT_FALSE(connection->is_open());

    connection->send(Result{42, std::nullopt});

    EXPECT_FALSE(connection->is_open());
}

TEST_F(ConnectionTest, ClosesWhenTheHandshakeTakesTooLong) {
    connect({.handshake = milliseconds(50)});

    // The configurator starts the handshake but never finishes it.
    ASSERT_EQ(client->continue_handshake(), 0);
    run_loop();
    wait(milliseconds(150));

    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, KeepsTheConnectionPastTheHandshakeDeadline) {
    connect({.handshake = milliseconds(100)});

    ASSERT_EQ(handshake(), 1);
    wait(milliseconds(200));

    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, ClosesWhenTheConfiguratorFallsSilent) {
    connect({.idle = milliseconds(50)});

    ASSERT_EQ(handshake(), 1);
    wait(milliseconds(150));

    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, RestartsTheIdleTimeoutOnEveryRequest) {
    connect({.idle = milliseconds(400)});

    ASSERT_EQ(handshake(), 1);
    wait(milliseconds(250));
    send_message(GetResult{7});
    wait(milliseconds(250));

    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, RestartsTheIdleTimeoutOnEveryReply) {
    connect({.idle = milliseconds(400)});

    ASSERT_EQ(handshake(), 1);
    wait(milliseconds(250));
    // A reply must keep the session alive even when the configurator stays silent.
    connection->send(Result{42, std::nullopt});
    wait(milliseconds(250));

    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, SplitsPacketsToFitTheConfigurator) {
    // The smallest MTU an LE L2CAP channel may have.
    constexpr std::size_t SMALLEST_MTU = 23;
    connect({}, SMALLEST_MTU);

    ASSERT_EQ(handshake(), 1);
    send_message(make_configure());
    run_loop();

    EXPECT_EQ(receive_reply(), Reply(Accepted{42}));
    EXPECT_EQ(largest_device_packet, SMALLEST_MTU);
}

} // namespace
