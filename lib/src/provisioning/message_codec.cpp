#include "hop/provisioning/message_codec.hpp"
#include "hop_decode.h"
#include "hop_encode.h"

namespace hop::provisioning {

using ZcborMessage = message_r;

namespace choice {

constexpr auto CONFIGURE = ZcborMessage::message_configure_m_c;
constexpr auto ACCEPTED = ZcborMessage::message_accepted_m_c;
constexpr auto PROGRESS = ZcborMessage::message_progress_m_c;
constexpr auto RESULT = ZcborMessage::message_result_m_c;
constexpr auto GET_RESULT = ZcborMessage::message_get_result_m_c;
constexpr auto ACKNOWLEDGE = ZcborMessage::message_acknowledge_m_c;
constexpr auto ERROR = ZcborMessage::message_error_m_c;
constexpr auto COMPATIBLE = personal_auth_r::personal_auth_compatible_m_c;
constexpr auto SAE = personal_auth_r::personal_auth_sae_m_c;
constexpr auto SUCCESS_RESULT = result_body_r::result_body_success_result_m_c;
constexpr auto FAILED_RESULT = result_body_r::result_body_failed_result_m_c;

} // namespace choice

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

/** View borrowed CBOR text without copying it. */
static std::string_view view_string(zcbor_string value) {
    return {reinterpret_cast<const char*>(value.value), value.len};
}

/**
 * Copy the passphrase from the active authentication variant.
 *
 * @param auth Authentication variant selected by the CBOR decoder.
 * @return The passphrase and its matching security mode.
 */
static wifi::PersonalAuth copy_personal_auth(const personal_auth_r& auth) {
    // The passphrase goes straight from the input buffer into a Passphrase, with no copy between.
    if (auth.personal_auth_choice == choice::SAE) {
        return {view_string(auth.sae_m.wpa3_passphrase_m), wifi::PersonalSecurity::Wpa3Only};
    }

    return {view_string(auth.compatible_m.wpa2_passphrase_m), wifi::PersonalSecurity::Wpa2Wpa3};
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

    ZcborMessage message{};
    std::size_t consumed = 0;
    const auto status = cbor_decode_message(input.data(), input.size(), &message, &consumed);

    if (status != ZCBOR_SUCCESS || consumed != input.size()) {
        return std::nullopt;
    }

    // zcbor generates message_r from the message rule in docs/protocol/messages.cddl.
    // cbor_decode_message sets message_choice to identify the active union member.
    switch (message.message_choice) {
        case choice::CONFIGURE:
            return copy_configure(message.configure_m);

        case choice::ACCEPTED:
            // accepted_m holds the decoded fields of the CDDL accepted message.
            return Accepted{message.accepted_m.attempt_id_m};

        case choice::PROGRESS: {
            const auto& progress = message.progress_m;

            return Progress{
                progress.attempt_id_m,
                ProgressStage{progress.progress_body_m.progress_stage_m},
            };
        }

        case choice::RESULT: {
            const auto& result = message.result_m;
            const auto& body = result.result_body_m;
            Result outcome{result.attempt_id_m, std::nullopt};

            if (body.result_body_choice == choice::FAILED_RESULT) {
                outcome.error_code = ResultCode{body.failed_result_m.error_code_m};
            }

            return outcome;
        }

        case choice::GET_RESULT:
            return GetResult{message.get_result_m.attempt_id_m};

        case choice::ACKNOWLEDGE:
            return Acknowledge{message.acknowledge_m.attempt_id_m};

        case choice::ERROR: {
            const auto& error = message.error_m;

            return Error{
                error.attempt_id_m,
                ErrorCode{error.error_body_m.error_code_m},
            };
        }
    }

    return std::nullopt;
}

/**
 * Write the selected message using the generated CBOR encoder.
 *
 * @param message Populated zcbor message.
 * @param output Destination buffer.
 * @return The encoded size or std::nullopt on failure.
 */
static std::optional<std::size_t> write_message(const ZcborMessage& message,
                                                std::span<std::uint8_t> output) {
    if (output.empty()) {
        return std::nullopt;
    }

    std::size_t written = 0;
    if (cbor_encode_message(output.data(), output.size(), &message, &written) != ZCBOR_SUCCESS) {
        return std::nullopt;
    }

    return written;
}

/**
 * Borrow string storage for a synchronous zcbor encode call.
 *
 * @param value Bytes owned by the configuration request.
 * @return A view that preserves the full byte length.
 */
static zcbor_string borrow_string(std::string_view value) {
    return {reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
}

bool is_request(const Message& message) noexcept {
    return std::holds_alternative<Configure>(message) ||
           std::holds_alternative<GetResult>(message) ||
           std::holds_alternative<Acknowledge>(message);
}

bool is_reply(const Message& message) noexcept {
    return std::holds_alternative<Accepted>(message) || std::holds_alternative<Progress>(message) ||
           std::holds_alternative<Result>(message) || std::holds_alternative<Error>(message);
}

std::optional<std::size_t> encode(const Message& message, std::span<std::uint8_t> output) {
    // Encode the message with the overload for its type.
    return std::visit([output](const auto& alternative) { return encode(alternative, output); },
                      message);
}

std::optional<std::size_t> encode(const Configure& request, std::span<std::uint8_t> output) {
    if (!request.is_valid()) {
        return std::nullopt;
    }

    const auto& auth = std::get<wifi::PersonalAuth>(request.credentials.auth);
    const auto passphrase = borrow_string(auth.passphrase.view());
    personal_auth_r settings{};

    if (auth.security == wifi::PersonalSecurity::Wpa3Only) {
        settings.personal_auth_choice = choice::SAE;
        settings.sae_m = sae{passphrase};
    } else {
        settings.personal_auth_choice = choice::COMPATIBLE;
        settings.compatible_m = compatible{passphrase};
    }

    ZcborMessage message{};
    message.message_choice = choice::CONFIGURE;
    message.configure_m = configure{
        request.attempt_id,
        {
            borrow_string(request.credentials.ssid),
            settings,
        },
    };
    return write_message(message, output);
}

std::optional<std::size_t> encode(Accepted confirmation, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::ACCEPTED;
    message.accepted_m = accepted{confirmation.attempt_id};
    return write_message(message, output);
}

std::optional<std::size_t> encode(GetResult query, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::GET_RESULT;
    message.get_result_m = get_result{query.attempt_id};
    return write_message(message, output);
}

std::optional<std::size_t> encode(Acknowledge ack, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::ACKNOWLEDGE;
    message.acknowledge_m = acknowledge{ack.attempt_id};
    return write_message(message, output);
}

std::optional<std::size_t> encode(Progress update, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::PROGRESS;
    message.progress_m = progress{update.attempt_id, {static_cast<std::uint64_t>(update.stage)}};
    return write_message(message, output);
}

std::optional<std::size_t> encode(Result outcome, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::RESULT;
    message.result_m = result{};
    message.result_m.attempt_id_m = outcome.attempt_id;
    auto& body = message.result_m.result_body_m;

    if (outcome.error_code.has_value()) {
        body.result_body_choice = choice::FAILED_RESULT;
        body.failed_result_m = failed_result{static_cast<std::uint64_t>(*outcome.error_code)};
    } else {
        body.result_body_choice = choice::SUCCESS_RESULT;
    }

    return write_message(message, output);
}

std::optional<std::size_t> encode(Error failure, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::ERROR;
    message.error_m = error{failure.attempt_id, {static_cast<std::uint64_t>(failure.code)}};
    return write_message(message, output);
}

} // namespace hop::provisioning
