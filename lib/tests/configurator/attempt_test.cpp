#include "hop/configurator/attempt.hpp"
#include "hop/provisioning/message_codec.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <deque>
#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <stop_token>
#include <variant>
#include <vector>

namespace {

using namespace std::chrono_literals;
using hop::configurator::AttemptOutcome;
using hop::configurator::AttemptStage;
using hop::configurator::check_status;
using hop::configurator::Connect;
using hop::configurator::Failed;
using hop::configurator::Free;
using hop::configurator::InProgress;
using hop::configurator::Rejected;
using hop::configurator::run_attempt;
using hop::configurator::Succeeded;
using hop::configurator::Transport;
using hop::configurator::Unreachable;
using hop::provisioning::Accepted;
using hop::provisioning::Acknowledge;
using hop::provisioning::AttemptId;
using hop::provisioning::Configure;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::GetStatus;
using hop::provisioning::Idle;
using hop::provisioning::Progress;
using hop::provisioning::ProgressStage;
using hop::provisioning::Reply;
using hop::provisioning::Request;
using hop::provisioning::Result;
using hop::provisioning::ResultCode;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

using Packet = std::vector<std::uint8_t>;

// An attempt that an earlier run of the configurator started.
constexpr AttemptId EARLIER = 7;

/** Plays hopd at the message level: what it reports, how a join ends, and what it was asked. */
struct FakeDevice {
    Reply status = Idle{};               ///< The answer to GetStatus.
    std::optional<ErrorCode> refusal;    ///< Refuse Configure with this error.
    std::optional<ResultCode> failure;   ///< How a join ends. None: success.
    bool finishes                = true; ///< Whether a join ends at all.
    int configures_lost          = 0;    ///< This many Configures never arrive, and the link drops.
    int links_lost_while_joining = 0;    ///< This many links drop while the device joins.
    int connects_refused         = 0;    ///< This many connects after the first one fail.
    bool lose_acknowledge        = false; ///< The link drops during the final send.
    bool hangs_up                = true;  ///< Whether it closes the link after an Acknowledge.

    std::vector<Request> requests;   ///< Every request, in order.
    int connects                = 0; ///< Every connect, refused ones included.
    int waits_after_acknowledge = 0; ///< Every receive after an Acknowledge.
};

/** One link to the fake device. It answers each request at once. */
class FakeLink final : public Transport {
  public:
    explicit FakeLink(FakeDevice& device) : m_device(device) {}

    /** Decode the request and queue the answers of the device. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        const std::optional<Request> request = hop::provisioning::decode_request(packet);
        EXPECT_TRUE(request.has_value());
        m_device.requests.push_back(*request);

        if (const auto* configure = std::get_if<Configure>(&*request)) {
            answer_configure(*configure);
        } else if (std::holds_alternative<GetStatus>(*request)) {
            answer_get_status();
        } else if (std::holds_alternative<Acknowledge>(*request)) {
            if (m_device.lose_acknowledge) {
                return -ECONNRESET;
            }
            m_acknowledged = true;
            m_lost         = m_device.hangs_up;
        }

        return 0;
    }

    /** Allow any request in one packet. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return hop::provisioning::MAX_REQUEST_SIZE;
    }

    /** Allow any reply in one packet. */
    [[nodiscard]]
    std::size_t max_receive_size() const override {
        return hop::provisioning::MAX_REPLY_SIZE;
    }

    /** Hand out the next answer, report a lost link, or time out at once. */
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds) override {
        if (m_acknowledged) {
            ++m_device.waits_after_acknowledge;
        }

        if (m_incoming.empty()) {
            return m_lost ? -ECONNRESET : -ETIMEDOUT;
        }

        const Packet packet = m_incoming.front();
        m_incoming.pop_front();
        std::ranges::copy(packet, buffer.begin());
        return static_cast<int>(packet.size());
    }

  private:
    /** Lose the request, refuse it, or accept it and start joining. */
    void answer_configure(const Configure& configure) {
        if (m_device.configures_lost > 0) {
            --m_device.configures_lost;
            m_lost = true;
            return;
        }

        if (m_device.refusal.has_value()) {
            queue(Error{configure.attempt_id, *m_device.refusal});
            return;
        }

        m_device.status = Progress{configure.attempt_id, ProgressStage::Connecting};
        queue(Accepted{configure.attempt_id});
        keep_joining();
    }

    /** Report the status, and the outcome later if the device is joining. */
    void answer_get_status() {
        queue(m_device.status);
        if (std::holds_alternative<Progress>(m_device.status)) {
            keep_joining();
        }
    }

    /** Drop the link while joining, or end the join and report its Result. */
    void keep_joining() {
        if (m_device.links_lost_while_joining > 0) {
            --m_device.links_lost_while_joining;
            m_lost = true;
            return;
        }

        if (!m_device.finishes) {
            return;
        }

        const AttemptId id = std::get<Progress>(m_device.status).attempt_id;
        m_device.status    = Result{id, m_device.failure};
        queue(m_device.status);
    }

    /** Encode a reply for the laptop. */
    void queue(const Reply& reply) {
        std::array<std::uint8_t, hop::provisioning::MAX_REPLY_SIZE> buffer{};
        const std::optional<std::size_t> size = hop::provisioning::encode(reply, buffer);
        m_incoming.emplace_back(buffer.begin(),
                                buffer.begin() + static_cast<std::ptrdiff_t>(size.value()));
    }

    FakeDevice& m_device;
    std::deque<Packet> m_incoming;
    bool m_lost         = false;
    bool m_acknowledged = false;
};

class AttemptTest : public ::testing::Test {
  protected:
    /** Run the attempt against the fake device, with short limits. */
    AttemptOutcome run(std::stop_token stop = {}) {
        return run_attempt(make_connect(), CREDENTIALS, make_on_stage(), std::move(stop), LIMITS);
    }

    /** Check the status of the fake device, with short limits. */
    AttemptOutcome check() {
        return check_status(make_connect(), make_on_stage(), {}, LIMITS);
    }

    /** Return a connect to the fake device that follows the settings below. */
    Connect make_connect() {
        return [this](std::stop_token stop, int& error) -> std::unique_ptr<Transport> {
            ++device.connects;
            if (device.connects > 1 && device.connects_refused > 0) {
                --device.connects_refused;
                error = -EHOSTDOWN;
                return nullptr;
            }

            if (stop_in_connect) {
                stopper.request_stop();
                connect_saw_stop = stop.stop_requested();
            }

            if (unreachable) {
                error = -EHOSTDOWN;
                return nullptr;
            }

            return std::make_unique<FakeLink>(device);
        };
    }

    /** Return a stage handler that records the stages and may request a stop. */
    hop::configurator::StageHandler make_on_stage() {
        return [this](AttemptStage stage) {
            stages.push_back(stage);
            if (stage == stop_at) {
                stopper.request_stop();
            }
        };
    }

    /** The Configure that the attempt sent with the ID it chose, or a failure if none. */
    [[nodiscard]]
    Configure sent_configure() const {
        for (const Request& request : device.requests) {
            if (const auto* configure = std::get_if<Configure>(&request)) {
                return *configure;
            }
        }

        ADD_FAILURE() << "No Configure was sent";
        return {0, CREDENTIALS};
    }

    const WifiCredentials CREDENTIALS{"hop-dev", "passphrase", PersonalSecurity::Wpa2Wpa3};
    const hop::configurator::AttemptLimits LIMITS{20ms, 2, 20ms};

    FakeDevice device;
    bool unreachable      = false;       ///< Every connect fails.
    bool stop_in_connect  = false;       ///< Request a stop from inside the connect.
    bool connect_saw_stop = false;       ///< The connect's own token showed that stop.
    std::vector<AttemptStage> stages;    ///< Every stage the attempt reported.
    std::optional<AttemptStage> stop_at; ///< Request a stop when this stage begins.
    std::stop_source stopper;            ///< Used by stop_at.
};

TEST_F(AttemptTest, ConfiguresAFreeDeviceAndAcknowledges) {
    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Succeeded>(outcome));
    EXPECT_TRUE(std::get<Succeeded>(outcome).acknowledged);
    const Configure sent = sent_configure();
    EXPECT_EQ(device.requests,
              (std::vector<Request>{GetStatus{}, sent, Acknowledge{sent.attempt_id}}));
    EXPECT_EQ(stages, (std::vector{AttemptStage::Connecting, AttemptStage::Configuring}));
}

TEST_F(AttemptTest, WaitsForTheDeviceToHangUpAfterAcknowledging) {
    const AttemptOutcome outcome = run();

    EXPECT_TRUE(std::holds_alternative<Succeeded>(outcome));
    EXPECT_EQ(device.waits_after_acknowledge, 1);
}

TEST_F(AttemptTest, StopsWaitingForAHangUpAtTheLimit) {
    device.hangs_up = false;

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Succeeded>(outcome));
    EXPECT_TRUE(std::get<Succeeded>(outcome).acknowledged);
    EXPECT_GT(device.waits_after_acknowledge, 1);
}

TEST_F(AttemptTest, SendsTheCredentialsUnderANewRandomId) {
    EXPECT_TRUE(std::holds_alternative<Succeeded>(run()));
    const Configure first = sent_configure();
    EXPECT_EQ(first.credentials, CREDENTIALS);

    device = FakeDevice{};
    EXPECT_TRUE(std::holds_alternative<Succeeded>(run()));
    EXPECT_NE(sent_configure().attempt_id, first.attempt_id);
}

TEST_F(AttemptTest, ReportsAFailedJoinWithoutAcknowledging) {
    device.failure = ResultCode::AuthenticationFailed;

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Failed>(outcome));
    EXPECT_EQ(std::get<Failed>(outcome).code, ResultCode::AuthenticationFailed);
    const Configure sent = sent_configure();
    EXPECT_EQ(device.requests, (std::vector<Request>{GetStatus{}, sent}));
}

TEST_F(AttemptTest, ReportsARefusal) {
    device.refusal = ErrorCode::InvalidCredentials;

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Rejected>(outcome));
    EXPECT_EQ(std::get<Rejected>(outcome).code, ErrorCode::InvalidCredentials);
}

TEST_F(AttemptTest, ReportsADeviceItCannotReach) {
    unreachable = true;

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Unreachable>(outcome));
    EXPECT_EQ(std::get<Unreachable>(outcome).error, -EHOSTDOWN);
    EXPECT_TRUE(device.requests.empty());
}

TEST_F(AttemptTest, FollowsTheJoinOverANewLink) {
    device.links_lost_while_joining = 1;

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Succeeded>(outcome));
    const Configure sent = sent_configure();
    EXPECT_EQ(device.requests,
              (std::vector<Request>{GetStatus{}, sent, GetStatus{}, Acknowledge{sent.attempt_id}}));
    EXPECT_EQ(stages, (std::vector{AttemptStage::Connecting, AttemptStage::Configuring,
                                   AttemptStage::Reconnecting, AttemptStage::Configuring}));
}

TEST_F(AttemptTest, ReportsItsOwnFailureAfterANewLink) {
    device.links_lost_while_joining = 1;
    device.failure                  = ResultCode::NetworkNotFound;

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Failed>(outcome));
    EXPECT_EQ(std::get<Failed>(outcome).code, ResultCode::NetworkNotFound);
    const Configure sent = sent_configure();
    EXPECT_EQ(device.requests, (std::vector<Request>{GetStatus{}, sent, GetStatus{}}));
}

TEST_F(AttemptTest, SendsConfigureAgainIfItNeverArrived) {
    device.configures_lost = 1;

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Succeeded>(outcome));
    const Configure sent = sent_configure();
    EXPECT_EQ(device.requests, (std::vector<Request>{GetStatus{}, sent, GetStatus{}, sent,
                                                     Acknowledge{sent.attempt_id}}));
}

TEST_F(AttemptTest, AdoptsAJoinFromAnEarlierRun) {
    device.status = Progress{EARLIER, ProgressStage::Connecting};

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Succeeded>(outcome));
    EXPECT_EQ(device.requests, (std::vector<Request>{GetStatus{}, Acknowledge{EARLIER}}));
}

TEST_F(AttemptTest, AcknowledgesASuccessFromAnEarlierRun) {
    device.status = Result{EARLIER, std::nullopt};

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Succeeded>(outcome));
    EXPECT_EQ(device.requests, (std::vector<Request>{GetStatus{}, Acknowledge{EARLIER}}));
}

TEST_F(AttemptTest, StartsAfterAFailureFromAnEarlierRun) {
    device.status = Result{EARLIER, ResultCode::Timeout};

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Succeeded>(outcome));
    const Configure sent = sent_configure();
    EXPECT_EQ(device.requests,
              (std::vector<Request>{GetStatus{}, sent, Acknowledge{sent.attempt_id}}));
}

TEST_F(AttemptTest, KeepsTryingWhileTheDeviceIsOutOfReach) {
    device.links_lost_while_joining = 1;
    device.connects_refused         = 1;

    const AttemptOutcome outcome = run();

    EXPECT_TRUE(std::holds_alternative<Succeeded>(outcome));
    EXPECT_EQ(device.connects, 3);
}

TEST_F(AttemptTest, GivesUpAfterTheReconnectLimit) {
    device.links_lost_while_joining = 1;
    device.connects_refused         = 5;

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Unreachable>(outcome));
    EXPECT_EQ(std::get<Unreachable>(outcome).error, -EHOSTDOWN);
    EXPECT_EQ(device.connects, 3);
}

TEST_F(AttemptTest, GivesUpOnASilentDevice) {
    device.finishes = false;

    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Unreachable>(outcome));
    EXPECT_EQ(std::get<Unreachable>(outcome).error, -ETIMEDOUT);
}

TEST_F(AttemptTest, SendsNothingWhenStoppedFirst) {
    stopper.request_stop();

    const AttemptOutcome outcome = run(stopper.get_token());

    ASSERT_TRUE(std::holds_alternative<Unreachable>(outcome));
    EXPECT_EQ(std::get<Unreachable>(outcome).error, -ECANCELED);
    EXPECT_TRUE(device.requests.empty());
}

TEST_F(AttemptTest, LetsTheConnectSeeAStop) {
    stop_in_connect = true;

    const AttemptOutcome outcome = run(stopper.get_token());

    EXPECT_TRUE(connect_saw_stop);
    ASSERT_TRUE(std::holds_alternative<Unreachable>(outcome));
    EXPECT_EQ(std::get<Unreachable>(outcome).error, -ECANCELED);
}

TEST_F(AttemptTest, StopsWhileTheDeviceJoins) {
    device.finishes = false;
    stop_at         = AttemptStage::Configuring;

    const AttemptOutcome outcome = run(stopper.get_token());

    ASSERT_TRUE(std::holds_alternative<Unreachable>(outcome));
    EXPECT_EQ(std::get<Unreachable>(outcome).error, -ECANCELED);
    EXPECT_EQ(device.connects, 1);
}

TEST_F(AttemptTest, ChecksAFreeDeviceWithoutConfiguringIt) {
    const AttemptOutcome outcome = check();

    EXPECT_TRUE(std::holds_alternative<Free>(outcome));
    EXPECT_EQ(device.requests, std::vector<Request>{GetStatus{}});
    EXPECT_EQ(stages, std::vector{AttemptStage::Connecting});
}

TEST_F(AttemptTest, ChecksAJoinWithoutWaitingForIt) {
    device.status = Progress{EARLIER, ProgressStage::Connecting};

    const AttemptOutcome outcome = check();

    EXPECT_TRUE(std::holds_alternative<InProgress>(outcome));
    EXPECT_EQ(device.requests, std::vector<Request>{GetStatus{}});
    EXPECT_EQ(stages, std::vector{AttemptStage::Connecting});
}

TEST_F(AttemptTest, ChecksAndAcknowledgesASuccess) {
    device.status = Result{EARLIER, std::nullopt};

    const AttemptOutcome outcome = check();

    ASSERT_TRUE(std::holds_alternative<Succeeded>(outcome));
    EXPECT_TRUE(std::get<Succeeded>(outcome).acknowledged);
    EXPECT_EQ(device.requests, (std::vector<Request>{GetStatus{}, Acknowledge{EARLIER}}));
}

TEST_F(AttemptTest, ChecksAFailureFromAnEarlierRun) {
    device.status = Result{EARLIER, ResultCode::NetworkNotFound};

    const AttemptOutcome outcome = check();

    ASSERT_TRUE(std::holds_alternative<Failed>(outcome));
    EXPECT_EQ(std::get<Failed>(outcome).code, ResultCode::NetworkNotFound);
    EXPECT_EQ(device.requests, std::vector<Request>{GetStatus{}});
}

TEST_F(AttemptTest, ChecksADeviceItCannotReach) {
    unreachable = true;

    const AttemptOutcome outcome = check();

    ASSERT_TRUE(std::holds_alternative<Unreachable>(outcome));
    EXPECT_EQ(std::get<Unreachable>(outcome).error, -EHOSTDOWN);
    EXPECT_EQ(device.connects, 3);
}

/** A lost acknowledgement does not undo a successful join or start a second one. */
TEST_F(AttemptTest, KeepsSuccessWhenTheAcknowledgementCannotBeSent) {
    device.lose_acknowledge      = true;
    const AttemptOutcome outcome = run();

    ASSERT_TRUE(std::holds_alternative<Succeeded>(outcome));
    EXPECT_FALSE(std::get<Succeeded>(outcome).acknowledged);
    EXPECT_EQ(device.connects, 1);
    EXPECT_EQ(device.waits_after_acknowledge, 0);
    const Configure sent = sent_configure();
    EXPECT_EQ(device.requests,
              (std::vector<Request>{GetStatus{}, sent, Acknowledge{sent.attempt_id}}));
}

} // namespace
