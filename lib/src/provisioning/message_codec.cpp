#include <hop/provisioning/message_codec.hpp>
#include <hop_decode.h>

namespace hop::provisioning {

/**
 * Copy borrowed CBOR data before the transport releases its buffer.
 *
 * @param value CBOR string referencing the input buffer.
 * @return An owning copy of its bytes, including embedded zeros.
 */
static std::string copy_string(zcbor_string value) {
    if (value.len == 0) {
        return {};
    }

    return std::string(reinterpret_cast<const char*>(value.value), value.len);
}

/**
 * Copy the passphrase from the active authentication variant.
 *
 * @param auth Authentication variant selected by the CBOR decoder.
 * @return The passphrase and its matching security mode.
 */
static wifi::PersonalAuth copy_personal_auth(const personal_auth_r& auth) {
    if (auth.personal_auth_choice == personal_auth_r::personal_auth_sae_m_c) {
        return {copy_string(auth.sae_m.passphrase_m), wifi::PersonalSecurity::Wpa3Only};
    }

    return {copy_string(auth.compatible_m.passphrase_m), wifi::PersonalSecurity::Wpa2Wpa3};
}

/**
 * Copy the decoded fields into an owning configuration request.
 *
 * @param request Configure message produced by the CBOR decoder.
 * @return The attempt ID and network settings, ready for validation.
 */
static Configure copy_configure(const configure& request) {
    const auto& body = request.configure_body_m;
    return {request.attempt_id_m,
            {copy_string(body.ssid_m), copy_personal_auth(body.personal_auth_m)}};
}

std::optional<Message> decode(std::span<const std::uint8_t> input) {
    if (input.empty()) {
        return std::nullopt;
    }

    message_r message{};
    std::size_t consumed = 0;
    const auto status = cbor_decode_message(input.data(), input.size(), &message, &consumed);

    if (status != ZCBOR_SUCCESS || consumed != input.size()) {
        return std::nullopt;
    }

    // zcbor generates message_r from the message rule in docs/protocol/messages.cddl.
    // cbor_decode_message sets message_choice to identify the active union member.
    switch (message.message_choice) {
        case message_r::message_configure_m_c: {
            auto request = copy_configure(message.configure_m);

            if (!request.is_valid()) {
                return std::nullopt;
            }

            return request;
        }

        case message_r::message_accepted_m_c:
            // accepted_m holds the decoded fields of the CDDL accepted message.
            return Accepted{message.accepted_m.attempt_id_m};

        case message_r::message_progress_m_c: {
            const auto& progress = message.progress_m;

            return Progress{
                progress.attempt_id_m,
                progress.progress_body_m.progress_stage_m,
            };
        }

        case message_r::message_result_m_c: {
            const auto& result = message.result_m;
            const auto& body = result.result_body_m;
            Result outcome{result.attempt_id_m, std::nullopt};

            if (body.result_body_choice == result_body_r::result_body_failed_result_m_c) {
                outcome.error_code = body.failed_result_m.error_code_m;
            }

            return outcome;
        }

        case message_r::message_get_result_m_c:
            return GetResult{message.get_result_m.attempt_id_m};

        case message_r::message_acknowledge_m_c:
            return Acknowledge{message.acknowledge_m.attempt_id_m};

        case message_r::message_error_m_c: {
            const auto& error = message.error_m;

            return Error{
                error.attempt_id_m,
                error.error_body_m.error_code_m,
            };
        }
    }

    return std::nullopt;
}

} // namespace hop::provisioning
