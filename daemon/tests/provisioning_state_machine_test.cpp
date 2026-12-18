#include "provisioning_state_machine.hpp"
#include <gtest/gtest.h>
#include <optional>
#include <variant>

namespace {

using hop::daemon::ProvisioningStateMachine;
using hop::daemon::Rejection;
using hop::provisioning::Accepted;
using hop::provisioning::Configure;
using hop::provisioning::GetResult;
using hop::provisioning::Result;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;

/** Confirm the ID of the accepted request. */
TEST(ProvisioningStateMachine, ConfirmsAcceptedAttempt) {
    ProvisioningStateMachine state_machine;
    const Configure request{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const auto outcome = state_machine.accept_attempt(request);
    const auto* accepted = std::get_if<Accepted>(&outcome);

    ASSERT_NE(accepted, nullptr);
    EXPECT_EQ(accepted->attempt_id, 42u);
}

/** Refuse a new submission while an attempt is active. */
TEST(ProvisioningStateMachine, RejectsConcurrentRequest) {
    ProvisioningStateMachine state_machine;
    const Configure first{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const Configure second{43, {"other", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const auto first_outcome = state_machine.accept_attempt(first);
    ASSERT_NE(std::get_if<Accepted>(&first_outcome), nullptr);

    const auto outcome = state_machine.accept_attempt(second);
    ASSERT_TRUE(std::holds_alternative<Rejection>(outcome));
    EXPECT_EQ(std::get<Rejection>(outcome), Rejection::AttemptActive);
}

/** Leave the attempt slot available after invalid input. */
TEST(ProvisioningStateMachine, RejectsInvalidCredentials) {
    ProvisioningStateMachine state_machine;
    const Configure request{42, {"HOP", PersonalAuth{"short", PersonalSecurity::Wpa2Wpa3}}};

    const auto invalid = state_machine.accept_attempt(request);
    ASSERT_TRUE(std::holds_alternative<Rejection>(invalid));
    EXPECT_EQ(std::get<Rejection>(invalid), Rejection::InvalidCredentials);

    const Configure corrected{43, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const auto corrected_outcome = state_machine.accept_attempt(corrected);
    const auto* accepted = std::get_if<Accepted>(&corrected_outcome);

    ASSERT_NE(accepted, nullptr);
    EXPECT_EQ(accepted->attempt_id, 43u);
}

/** Accept a completion only after a matching activation begins. */
TEST(ProvisioningStateMachine, RequiresMatchingActivationBeforeCompletion) {
    ProvisioningStateMachine state_machine;
    const Configure request{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    EXPECT_FALSE(state_machine.finish_attempt(Result{42, std::nullopt}));
    const auto request_outcome = state_machine.accept_attempt(request);
    ASSERT_NE(std::get_if<Accepted>(&request_outcome), nullptr);
    EXPECT_FALSE(state_machine.finish_attempt(Result{42, std::nullopt}));
    EXPECT_FALSE(state_machine.start_attempt(43));
    ASSERT_TRUE(state_machine.start_attempt(42));
    EXPECT_FALSE(state_machine.start_attempt(42));
    EXPECT_FALSE(state_machine.finish_attempt(Result{43, std::nullopt}));
    EXPECT_FALSE(state_machine.get_result(GetResult{42}));
    EXPECT_TRUE(state_machine.finish_attempt(Result{42, std::nullopt}));
}

/** Retain failed outcomes and allow a corrected request with a fresh ID. */
TEST(ProvisioningStateMachine, AllowsNewAttemptAfterFailure) {
    ProvisioningStateMachine state_machine;
    const Configure first{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const Configure second{43, {"HOP", PersonalAuth{"betterpass", PersonalSecurity::Wpa2Wpa3}}};

    const auto first_outcome = state_machine.accept_attempt(first);
    ASSERT_NE(std::get_if<Accepted>(&first_outcome), nullptr);
    ASSERT_TRUE(state_machine.start_attempt(42));
    ASSERT_TRUE(state_machine.finish_attempt(Result{42, 0}));

    const auto repeated = state_machine.accept_attempt(first);
    ASSERT_TRUE(std::holds_alternative<Rejection>(repeated));
    EXPECT_EQ(std::get<Rejection>(repeated), Rejection::AttemptAlreadyCompleted);

    const auto second_outcome = state_machine.accept_attempt(second);
    ASSERT_NE(std::get_if<Accepted>(&second_outcome), nullptr);

    const auto previous = state_machine.get_result(GetResult{42});
    ASSERT_TRUE(previous);
    EXPECT_EQ(previous->attempt_id, 42u);
    EXPECT_EQ(previous->error_code, 0u);
    EXPECT_FALSE(state_machine.get_result(GetResult{43}));
}

/** Keep successful outcomes available and close configuration writes. */
TEST(ProvisioningStateMachine, ClosesConfigurationAfterSuccess) {
    ProvisioningStateMachine state_machine;
    const Configure first{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const Configure second{43, {"other", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const auto first_outcome = state_machine.accept_attempt(first);
    ASSERT_NE(std::get_if<Accepted>(&first_outcome), nullptr);
    ASSERT_TRUE(state_machine.start_attempt(42));
    ASSERT_TRUE(state_machine.finish_attempt(Result{42, std::nullopt}));

    const auto closed = state_machine.accept_attempt(second);
    ASSERT_TRUE(std::holds_alternative<Rejection>(closed));
    EXPECT_EQ(std::get<Rejection>(closed), Rejection::ConfigurationClosed);

    const auto outcome = state_machine.get_result(GetResult{42});
    ASSERT_TRUE(outcome);
    EXPECT_EQ(outcome->attempt_id, 42u);
    EXPECT_FALSE(outcome->error_code);
}

} // namespace
