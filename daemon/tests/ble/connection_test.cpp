#include "ble/connection.hpp"
#include "hop/provisioning/message_codec.hpp"
#include "hop/systemd/handle.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <string_view>
#include <sys/socket.h>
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
using hop::provisioning::GetStatus;
using hop::provisioning::Reply;
using hop::provisioning::Request;
using hop::provisioning::Result;
using hop::security::PreSharedKey;
using hop::security::TlsCredentials;
using hop::security::TlsRole;
using hop::security::TlsSession;
using hop::transport::ble::Mtu;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;
using std::chrono::milliseconds;

constexpr std::string_view DEVICE_ID = "A7F3B291";
constexpr std::string_view KEY_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
// The same key with the last bit flipped.
constexpr std::string_view OTHER_KEY_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1e";

/** The MTU of the simulated channel, in both directions, unless a test overrides it. */
constexpr std::uint16_t MTU = 672;

/** Build credentials from a key in hex. */
TlsCredentials make_credentials(std::string_view key_hex = KEY_HEX) {
    return {std::string(DEVICE_ID), PreSharedKey::parse(key_hex).value()};
}

Configure make_configure() {
    return {42, WifiCredentials{"hop-dev", "passphrase", PersonalSecurity::Wpa2Wpa3}};
}

/** Records requests and answers each Configure with Accepted. */
class FakeHandler final : public RequestHandler {
  public:
    /** Record the request and reply Accepted through its session. */
    void handle_configure(const Configure& request, std::weak_ptr<Session> session) override {
        requests.emplace_back(request);
        last_session = session;
        if (const auto current = session.lock()) {
            current->send(Accepted{request.attempt_id});
        }
    }

    /** Record the query. */
    void handle_get_status(std::weak_ptr<Session> session) override {
        requests.emplace_back(GetStatus{});
        last_session = std::move(session);
    }

    /** Record the acknowledgement. */
    void handle_acknowledge(Acknowledge ack, std::weak_ptr<Session> session) override {
        requests.emplace_back(ack);
        last_session = std::move(session);
    }

    std::vector<Request> requests;       ///< Every request, in order.
    std::weak_ptr<Session> last_session; ///< The session of the last request.
};

/**
 * Plays the configurator on the other end of a socket pair. Its TLS session sends through the
 * fixture, which writes to the socket.
 */
class ConnectionTest : public testing::Test, public hop::transport::PacketSink {
  protected:
    void SetUp() override {
        ASSERT_GE(sd_event_new(m_event.reset_and_get_address()), 0);
        connect();
    }

    void TearDown() override {
        client.reset();
        connection.reset();
        close(m_peer);
    }

    /** Replace the connection with a new one, from a new configurator. */
    void connect(ConnectionTimeouts timeouts = {}, std::uint16_t send_mtu = MTU,
                 const TlsCredentials& client_credentials = make_credentials()) {
        connection.reset();
        if (m_peer >= 0) {
            close(m_peer);
        }

        std::array<int, 2> fds{};
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds.data()), 0);
        m_peer = fds[1];

        // The connection owns this end. Tests only fill its queue while it is open.
        m_device = fds[0];

        int error  = 0;
        connection = Connection::create(m_event.get(), fds[0], {send_mtu, MTU}, make_credentials(),
                                        handler, error, timeouts);
        ASSERT_NE(connection, nullptr) << error;

        client = TlsSession::create(TlsRole::Client, client_credentials, *this, error);
        ASSERT_NE(client, nullptr) << error;
    }

    /** The configurator's TLS session sends a packet. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        const auto length = static_cast<ssize_t>(packet.size());
        return ::send(m_peer, packet.data(), packet.size(), 0) == length ? 0 : -errno;
    }

    /** The configurator respects the device's receive MTU. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return MTU;
    }

    /** Run the handshake from the configurator's side and return its last result. */
    int handshake() {
        int state = client->continue_handshake();
        for (int flight = 0; flight < 4 && state == 0; ++flight) {
            run_loop();
            receive_into_client();
            state = client->continue_handshake();
        }

        // Let the device handle the configurator's last flight, which ends its handshake.
        run_loop();
        return state;
    }

    /** Send bytes past TLS, from the configurator's side. */
    void send_raw_packet(const std::vector<std::uint8_t>& packet) {
        ASSERT_EQ(::send(m_peer, packet.data(), packet.size(), 0),
                  static_cast<ssize_t>(packet.size()));
    }

    /** Encrypt bytes as one record and send them. */
    void send_record(const std::vector<std::uint8_t>& bytes) {
        ASSERT_EQ(client->send_message(bytes), 0);
    }

    /** Encode a message, encrypt it and send it from the configurator's side. */
    template <typename T>
    void send_message(const T& message) {
        std::array<std::uint8_t, hop::provisioning::MAX_REQUEST_SIZE> buffer{};
        const auto size = hop::provisioning::encode(message, buffer);
        ASSERT_TRUE(size.has_value());
        send_record({buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(*size)});
    }

    /** Let the connection handle everything that is pending. */
    void run_loop() {
        while (sd_event_run(m_event.get(), 0) > 0) {
        }
    }

    /** Run the loop for a while, so deadlines can expire. */
    void wait(milliseconds duration) {
        const auto deadline = std::chrono::steady_clock::now() + duration;
        auto now            = std::chrono::steady_clock::now();
        while (now < deadline) {
            const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - now);
            ASSERT_GE(sd_event_run(m_event.get(), static_cast<std::uint64_t>(left.count())), 0);
            now = std::chrono::steady_clock::now();
        }
    }

    /** Decrypt the next reply, or return std::nullopt if none has arrived. */
    std::optional<Reply> receive_reply() {
        receive_into_client();
        std::array<std::uint8_t, hop::provisioning::MAX_REPLY_SIZE> buffer{};
        const int length = client->read_message(buffer);
        if (length <= 0) {
            return std::nullopt;
        }

        return hop::provisioning::decode_reply(
            std::span(buffer.data(), static_cast<std::size_t>(length)));
    }

    /** Hang up from the configurator's side. */
    void leave() {
        ASSERT_EQ(shutdown(m_peer, SHUT_WR), 0);
    }

    /** Return true if the device has sent nothing. */
    bool peer_received_nothing() {
        std::array<std::uint8_t, 1> byte{};
        return recv(m_peer, byte.data(), byte.size(), MSG_DONTWAIT) < 0 && errno == EAGAIN;
    }

    /** Drain the packets the device sent and return true if it then hung up. */
    bool peer_sees_hangup() {
        std::array<std::uint8_t, MTU> buffer{};
        while (true) {
            const ssize_t received = recv(m_peer, buffer.data(), buffer.size(), MSG_DONTWAIT);
            if (received <= 0) {
                return received == 0;
            }
        }
    }

    /**
     * Fill the device's queue until the socket refuses more, as an L2CAP socket does once the
     * configurator has no credits left. Return the number of filler packets.
     */
    std::size_t fill_device_queue() {
        socklen_t length = sizeof(m_device_buffer);
        EXPECT_EQ(getsockopt(m_device, SOL_SOCKET, SO_SNDBUF, &m_device_buffer, &length), 0);

        // The smallest buffer the kernel allows, so that a few packets fill it.
        const int smallest = 1;
        EXPECT_EQ(setsockopt(m_device, SOL_SOCKET, SO_SNDBUF, &smallest, sizeof(smallest)), 0);

        const std::array<std::uint8_t, 1> filler{};
        std::size_t count = 0;
        while (true) {
            const auto sent = ::send(m_device, filler.data(), filler.size(), MSG_DONTWAIT);
            if (sent < 0) {
                EXPECT_EQ(errno, EAGAIN);
                return count;
            }
            if (sent == 0) {
                ADD_FAILURE() << "No progress while filling the send queue";
                return count;
            }
            ++count;
        }
    }

    /** Read the filler packets from the configurator's side and give the device room again. */
    void drain_device_queue(std::size_t count) {
        std::array<std::uint8_t, MTU> buffer{};
        for (; count > 0; --count) {
            ASSERT_EQ(recv(m_peer, buffer.data(), buffer.size(), MSG_DONTWAIT), 1);
        }

        ASSERT_EQ(
            setsockopt(m_device, SOL_SOCKET, SO_SNDBUF, &m_device_buffer, sizeof(m_device_buffer)),
            0);
    }

    FakeHandler handler;
    std::shared_ptr<Connection> connection;
    std::unique_ptr<TlsSession> client;
    std::size_t largest_device_packet = 0; ///< The largest packet the device has sent.

  private:
    /** Pass every packet the device has sent to the configurator's session. */
    void receive_into_client() {
        std::array<std::uint8_t, MTU> buffer{};
        ssize_t received = 0;
        while ((received = recv(m_peer, buffer.data(), buffer.size(), MSG_DONTWAIT)) > 0) {
            const auto length     = static_cast<std::size_t>(received);
            largest_device_packet = std::max(largest_device_packet, length);
            ASSERT_EQ(client->receive_packet(std::span(buffer.data(), length)), 0);
        }
    }

    hop::systemd::EventLoop m_event;
    int m_peer          = -1;
    int m_device        = -1;
    int m_device_buffer = 0;
};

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
    send_message(GetStatus{});
    run_loop();

    EXPECT_EQ(handler.last_session.lock(), connection);
}

TEST_F(ConnectionTest, PassesEachRecordAsOneRequest) {
    ASSERT_EQ(handshake(), 1);
    send_message(GetStatus{});
    send_message(Acknowledge{7});
    run_loop();

    ASSERT_EQ(handler.requests.size(), 2U);
    EXPECT_EQ(handler.requests[0], Request(GetStatus{}));
    EXPECT_EQ(handler.requests[1], Request(Acknowledge{7}));
}

/** The configurator must learn that the key is wrong, not just see the link drop. */
TEST_F(ConnectionTest, SendsTheAlertForAnotherKeyAndWaitsForTheHangup) {
    connect({}, MTU, make_credentials(OTHER_KEY_HEX));

    EXPECT_EQ(handshake(), -EPROTO);
    EXPECT_TRUE(connection->is_open());

    leave();
    run_loop();

    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(handler.requests.empty());
}

TEST_F(ConnectionTest, ClosesAfterTheAlertIfThePeerStays) {
    connect({.alert = milliseconds(50)}, MTU, make_credentials(OTHER_KEY_HEX));

    EXPECT_EQ(handshake(), -EPROTO);
    wait(milliseconds(150));

    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, RejectsAPlaintextRequest) {
    connect({.alert = milliseconds(50)});

    std::array<std::uint8_t, hop::provisioning::MAX_REQUEST_SIZE> buffer{};
    const auto size = hop::provisioning::encode(GetStatus{}, buffer);
    ASSERT_TRUE(size.has_value());
    send_raw_packet({buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(*size)});
    wait(milliseconds(150));

    EXPECT_TRUE(handler.requests.empty());
    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, SendsNoReplyBeforeTheHandshake) {
    connection->send(Accepted{42});

    EXPECT_TRUE(peer_received_nothing());
    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, ClosesOnAMalformedMessage) {
    ASSERT_EQ(handshake(), 1);
    send_record({0xFF, 0x00});
    run_loop();

    EXPECT_TRUE(handler.requests.empty());
    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, ClosesOnAMessageThatIsNotARequest) {
    ASSERT_EQ(handshake(), 1);
    send_message(Accepted{42});
    run_loop();

    EXPECT_TRUE(handler.requests.empty());
    EXPECT_FALSE(connection->is_open());
    EXPECT_TRUE(peer_sees_hangup());
}

TEST_F(ConnectionTest, ClosesOnAPacketLongerThanTheMtu) {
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

TEST_F(ConnectionTest, DropsRepliesAfterClosing) {
    ASSERT_EQ(handshake(), 1);
    send_record({0xFF});
    run_loop();
    ASSERT_FALSE(connection->is_open());
    ASSERT_TRUE(peer_sees_hangup());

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

TEST_F(ConnectionTest, RestartsTheIdleDeadlineOnEveryRequest) {
    connect({.idle = milliseconds(400)});

    ASSERT_EQ(handshake(), 1);
    wait(milliseconds(250));
    send_message(GetStatus{});
    wait(milliseconds(250));

    EXPECT_TRUE(connection->is_open());
}

/** A reply keeps the session alive while the configurator waits silently for the result. */
TEST_F(ConnectionTest, RestartsTheIdleDeadlineOnEveryReply) {
    connect({.idle = milliseconds(400)});

    ASSERT_EQ(handshake(), 1);
    wait(milliseconds(250));
    connection->send(Result{42, std::nullopt});
    wait(milliseconds(250));

    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, SplitsPacketsToFitTheConfigurator) {
    // The smallest MTU an LE L2CAP channel may have.
    constexpr std::uint16_t SMALLEST_MTU = 23;
    connect({}, SMALLEST_MTU);

    ASSERT_EQ(handshake(), 1);
    send_message(make_configure());
    run_loop();

    EXPECT_EQ(receive_reply(), Reply(Accepted{42}));
    EXPECT_EQ(largest_device_packet, SMALLEST_MTU);
}

TEST_F(ConnectionTest, WaitsForRoomToSendTheHandshake) {
    const std::size_t filler = fill_device_queue();
    ASSERT_GT(filler, 0U);

    // The device answers the first flight while its queue is full.
    ASSERT_EQ(client->continue_handshake(), 0);
    run_loop();
    EXPECT_TRUE(connection->is_open());

    drain_device_queue(filler);
    ASSERT_EQ(handshake(), 1);
    send_message(make_configure());
    run_loop();

    EXPECT_EQ(receive_reply(), Reply(Accepted{42}));
    EXPECT_TRUE(connection->is_open());
}

TEST_F(ConnectionTest, ClosesWhenTheConfiguratorStopsReading) {
    ASSERT_EQ(handshake(), 1);
    ASSERT_GT(fill_device_queue(), 0U);

    // Each reply waits in the queue, until the queue holds more than any flight needs.
    constexpr int MOST_REQUESTS = 2000;
    int requests                = 0;
    for (; requests < MOST_REQUESTS && connection->is_open(); ++requests) {
        send_message(make_configure());
        run_loop();
    }

    EXPECT_FALSE(connection->is_open());
    EXPECT_GT(requests, 1);
}

/** A record larger than the request buffer must never be dispatched as a partial request. */
TEST_F(ConnectionTest, DropsAnOversizedRequestAfterAuthentication) {
    connect({.alert = milliseconds(50)});
    ASSERT_EQ(handshake(), 1);
    send_record(std::vector<std::uint8_t>(hop::provisioning::MAX_REQUEST_SIZE + 1, 0));
    run_loop();
    EXPECT_TRUE(handler.requests.empty());
    wait(milliseconds(150));
    run_loop();
    EXPECT_FALSE(connection->is_open());
}

/** Once authentication fails, later packets on this link cannot restart setup. */
TEST_F(ConnectionTest, IgnoresPacketsWhileWaitingForThePeerToClose) {
    connect({}, MTU, make_credentials(OTHER_KEY_HEX));
    ASSERT_EQ(handshake(), -EPROTO);
    send_raw_packet({1, 2, 3});
    run_loop();
    EXPECT_TRUE(connection->is_open());
    EXPECT_TRUE(handler.requests.empty());
    leave();
    run_loop();
    EXPECT_FALSE(connection->is_open());
}

} // namespace
