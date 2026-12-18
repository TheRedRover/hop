#include "daemon.hpp"
#include <gmock/gmock.h>
#include <memory>
#include <variant>

namespace {

using hop::daemon::Daemon;
using hop::daemon::ReplyQueue;
using hop::provisioning::Accepted;
using hop::provisioning::AttemptId;
using hop::provisioning::Configure;
using hop::provisioning::Error;
using hop::provisioning::Message;
using hop::provisioning::Result;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

/** Record outbound protocol messages. */
class MockReplyQueue final : public ReplyQueue {
  public:
    MOCK_METHOD(void, enqueue, (Message reply), (override));
};

/** Record activation requests without touching a Wi-Fi adapter. */
class MockWifiActivation final : public hop::WifiActivation {
  public:
    MOCK_METHOD(void, start,
                (AttemptId attempt_id, WifiCredentials credentials, Completion completion),
                (override));
};

/** Queue acceptance before handing the settings to Wi-Fi. */
TEST(Daemon, QueuesAcceptanceBeforeStartingWifi) {
    auto replies = std::make_shared<MockReplyQueue>();
    auto wifi_owner = std::make_unique<MockWifiActivation>();
    auto& wifi = *wifi_owner;
    Daemon daemon(std::move(wifi_owner));
    const Configure request{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const testing::InSequence order;
    EXPECT_CALL(*replies, enqueue(testing::_)).WillOnce([](const Message& reply) {
        const auto* accepted = std::get_if<Accepted>(&reply);
        ASSERT_NE(accepted, nullptr);
        EXPECT_EQ(accepted->attempt_id, 42u);
    });
    EXPECT_CALL(wifi, start(42u, testing::_, testing::_))
        .WillOnce(
            [](AttemptId, const WifiCredentials& credentials, hop::WifiActivation::Completion) {
                EXPECT_EQ(credentials.ssid, "HOP");
                const auto* auth = std::get_if<PersonalAuth>(&credentials.auth);
                ASSERT_NE(auth, nullptr);
                EXPECT_EQ(auth->security, PersonalSecurity::Wpa2Wpa3);
                EXPECT_EQ(auth->passphrase, "testpass");
            });

    daemon.process_configure(request, replies);
}

/** Report invalid credentials and leave Wi-Fi untouched. */
TEST(Daemon, RejectsInvalidCredentialsWithError) {
    auto replies = std::make_shared<MockReplyQueue>();
    auto wifi_owner = std::make_unique<MockWifiActivation>();
    auto& wifi = *wifi_owner;
    Daemon daemon(std::move(wifi_owner));
    const Configure invalid{43, {"HOP", PersonalAuth{"short", PersonalSecurity::Wpa2Wpa3}}};

    EXPECT_CALL(*replies, enqueue(testing::_)).WillOnce([](const Message& reply) {
        const auto* error = std::get_if<Error>(&reply);
        ASSERT_NE(error, nullptr);
        EXPECT_EQ(error->attempt_id, 43u);
        EXPECT_EQ(error->code, 1u);
    });
    EXPECT_CALL(wifi, start(testing::_, testing::_, testing::_)).Times(0);

    daemon.process_configure(invalid, replies);
}

/** Report a concurrent request and leave the active attempt unchanged. */
TEST(Daemon, RejectsActiveAttemptWithError) {
    auto replies = std::make_shared<MockReplyQueue>();
    auto wifi_owner = std::make_unique<MockWifiActivation>();
    auto& wifi = *wifi_owner;
    Daemon daemon(std::move(wifi_owner));
    const Configure active{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const Configure concurrent{43, {"other", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const testing::InSequence order;
    EXPECT_CALL(*replies, enqueue(testing::_));
    EXPECT_CALL(wifi, start(42u, testing::_, testing::_)).Times(1);
    EXPECT_CALL(*replies, enqueue(testing::_)).WillOnce([](const Message& reply) {
        const auto* error = std::get_if<Error>(&reply);
        ASSERT_NE(error, nullptr);
        EXPECT_EQ(error->attempt_id, 43u);
        EXPECT_EQ(error->code, 2u);
    });

    daemon.process_configure(active, replies);
    daemon.process_configure(concurrent, replies);
}

/** Record a successful Wi-Fi outcome in both session state and reply queue. */
TEST(Daemon, FinishesAttemptWithWifiSuccess) {
    auto replies = std::make_shared<MockReplyQueue>();
    auto wifi_owner = std::make_unique<MockWifiActivation>();
    auto& wifi = *wifi_owner;
    Daemon daemon(std::move(wifi_owner));
    const Configure request{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const testing::InSequence order;
    EXPECT_CALL(*replies, enqueue(testing::_));
    EXPECT_CALL(wifi, start(42u, testing::_, testing::_))
        .WillOnce([](AttemptId attempt_id, const WifiCredentials&,
                     hop::WifiActivation::Completion completion) {
            completion(Result{attempt_id, std::nullopt});
        });
    EXPECT_CALL(*replies, enqueue(testing::_)).WillOnce([](const Message& reply) {
        const auto* outcome = std::get_if<Result>(&reply);
        ASSERT_NE(outcome, nullptr);
        EXPECT_EQ(outcome->attempt_id, 42u);
        EXPECT_FALSE(outcome->error_code);
    });

    daemon.process_configure(request, replies);
}

/** Record a failed Wi-Fi outcome in both session state and reply queue. */
TEST(Daemon, FinishesAttemptWithWifiFailure) {
    auto replies = std::make_shared<MockReplyQueue>();
    auto wifi_owner = std::make_unique<MockWifiActivation>();
    auto& wifi = *wifi_owner;
    Daemon daemon(std::move(wifi_owner));
    const Configure request{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const testing::InSequence order;
    EXPECT_CALL(*replies, enqueue(testing::_));
    EXPECT_CALL(wifi, start(42u, testing::_, testing::_))
        .WillOnce(
            [](AttemptId attempt_id, const WifiCredentials&,
               hop::WifiActivation::Completion completion) { completion(Result{attempt_id, 7}); });
    EXPECT_CALL(*replies, enqueue(testing::_)).WillOnce([](const Message& reply) {
        const auto* outcome = std::get_if<Result>(&reply);
        ASSERT_NE(outcome, nullptr);
        EXPECT_EQ(outcome->attempt_id, 42u);
        EXPECT_EQ(outcome->error_code, 7u);
    });

    daemon.process_configure(request, replies);
}

/** Report reuse of an attempt ID after a failed Wi-Fi join. */
TEST(Daemon, RejectsCompletedAttemptWithError) {
    auto replies = std::make_shared<MockReplyQueue>();
    auto wifi_owner = std::make_unique<MockWifiActivation>();
    auto& wifi = *wifi_owner;
    Daemon daemon(std::move(wifi_owner));
    const Configure first{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const testing::InSequence order;
    EXPECT_CALL(*replies, enqueue(testing::_));
    EXPECT_CALL(wifi, start(42u, testing::_, testing::_))
        .WillOnce(
            [](AttemptId attempt_id, const WifiCredentials&,
               hop::WifiActivation::Completion completion) { completion(Result{attempt_id, 7}); });
    EXPECT_CALL(*replies, enqueue(testing::_));
    EXPECT_CALL(*replies, enqueue(testing::_)).WillOnce([](const Message& reply) {
        const auto* error = std::get_if<Error>(&reply);
        ASSERT_NE(error, nullptr);
        EXPECT_EQ(error->attempt_id, 42u);
        EXPECT_EQ(error->code, 3u);
    });

    daemon.process_configure(first, replies);
    daemon.process_configure(first, replies);
}

/** Report a new request after configuration has closed successfully. */
TEST(Daemon, RejectsClosedConfigurationWithError) {
    auto replies = std::make_shared<MockReplyQueue>();
    auto wifi_owner = std::make_unique<MockWifiActivation>();
    auto& wifi = *wifi_owner;
    Daemon daemon(std::move(wifi_owner));
    const Configure first{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const Configure second{43, {"other", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const testing::InSequence order;
    EXPECT_CALL(*replies, enqueue(testing::_));
    EXPECT_CALL(wifi, start(42u, testing::_, testing::_))
        .WillOnce([](AttemptId attempt_id, const WifiCredentials&,
                     hop::WifiActivation::Completion completion) {
            completion(Result{attempt_id, std::nullopt});
        });
    EXPECT_CALL(*replies, enqueue(testing::_));
    EXPECT_CALL(*replies, enqueue(testing::_)).WillOnce([](const Message& reply) {
        const auto* error = std::get_if<Error>(&reply);
        ASSERT_NE(error, nullptr);
        EXPECT_EQ(error->attempt_id, 43u);
        EXPECT_EQ(error->code, 4u);
    });
    EXPECT_CALL(wifi, start(testing::_, testing::_, testing::_)).Times(0);

    daemon.process_configure(first, replies);
    daemon.process_configure(second, replies);
}

/** Ignore callbacks whose attempt ID is no longer active. */
TEST(Daemon, IgnoresMismatchedWifiOutcome) {
    auto replies = std::make_shared<MockReplyQueue>();
    auto wifi_owner = std::make_unique<MockWifiActivation>();
    auto& wifi = *wifi_owner;
    Daemon daemon(std::move(wifi_owner));
    const Configure request{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    EXPECT_CALL(*replies, enqueue(testing::_)).Times(1);
    EXPECT_CALL(wifi, start(42u, testing::_, testing::_))
        .WillOnce(
            [](AttemptId, const WifiCredentials&, hop::WifiActivation::Completion completion) {
                completion(Result{43, std::nullopt});
            });

    daemon.process_configure(request, replies);
}

/** Preserve the outcome after disconnect and return it on the next session. */
TEST(Daemon, RecoversResultAfterReconnect) {
    auto replies = std::make_shared<MockReplyQueue>();
    auto wifi_owner = std::make_unique<MockWifiActivation>();
    auto& wifi = *wifi_owner;
    Daemon daemon(std::move(wifi_owner));
    const Configure request{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    hop::WifiActivation::Completion completion;
    EXPECT_CALL(*replies, enqueue(testing::_)).Times(1);
    EXPECT_CALL(wifi, start(42u, testing::_, testing::_))
        .WillOnce([&completion](AttemptId, const WifiCredentials&,
                                hop::WifiActivation::Completion callback) {
            completion = std::move(callback);
        });

    daemon.process_configure(request, replies);

    replies.reset();
    completion(Result{42, std::nullopt});

    auto new_replies = std::make_shared<MockReplyQueue>();
    EXPECT_CALL(*new_replies,
                enqueue(testing::VariantWith<Result>(testing::Field(&Result::attempt_id, 42u))));
    daemon.process_get_result(hop::provisioning::GetResult{42}, *new_replies);
}

} // namespace
