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

/** Return true for one complete CBOR message with no trailing bytes. Strings borrow the input. */
static bool read_message(std::span<const std::uint8_t> input, ZcborMessage& message) {
    if (input.empty()) {
        return false;
    }

    std::size_t consumed = 0;
    const auto status = cbor_decode_message(input.data(), input.size(), &message, &consumed);
    return status == ZCBOR_SUCCESS && consumed == input.size();
}

std::optional<Request> decode_request(std::span<const std::uint8_t> input) {
    ZcborMessage message{};
    if (!read_message(input, message)) {
        return std::nullopt;
    }

    switch (message.message_choice) {
        case choice::CONFIGURE:
            return copy_configure(message.configure_m);

        case choice::GET_RESULT:
            return GetResult{message.get_result_m.attempt_id_m};

        case choice::ACKNOWLEDGE:
            return Acknowledge{message.acknowledge_m.attempt_id_m};

        default:
            return std::nullopt;
    }
}

std::optional<Reply> decode_reply(std::span<const std::uint8_t> input) {
    ZcborMessage message{};
    if (!read_message(input, message)) {
        return std::nullopt;
    }

    switch (message.message_choice) {
        case choice::ACCEPTED:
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

        case choice::ERROR: {
            const auto& error = message.error_m;

            return Error{
                error.attempt_id_m,
                ErrorCode{error.error_body_m.error_code_m},
            };
        }

        default:
            return std::nullopt;
    }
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

/** Encode a Configure after validating its network settings. */
static std::optional<std::size_t> encode_message(const Configure& request,
                                                 std::span<std::uint8_t> output) {
    if (!request.is_valid()) {
        return std::nullopt;
    }

    const auto& auth = request.credentials.auth;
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

/** Encode an Accepted message. */
static std::optional<std::size_t> encode_message(Accepted confirmation,
                                                 std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::ACCEPTED;
    message.accepted_m = accepted{confirmation.attempt_id};
    return write_message(message, output);
}

/** Encode a GetResult message. */
static std::optional<std::size_t> encode_message(GetResult query, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::GET_RESULT;
    message.get_result_m = get_result{query.attempt_id};
    return write_message(message, output);
}

/** Encode an Acknowledge message. */
static std::optional<std::size_t> encode_message(Acknowledge ack, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::ACKNOWLEDGE;
    message.acknowledge_m = acknowledge{ack.attempt_id};
    return write_message(message, output);
}

/** Encode a Progress message. */
static std::optional<std::size_t> encode_message(Progress update, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::PROGRESS;
    message.progress_m = progress{update.attempt_id, {static_cast<std::uint64_t>(update.stage)}};
    return write_message(message, output);
}

/** Encode the final outcome of an attempt. */
static std::optional<std::size_t> encode_message(Result outcome, std::span<std::uint8_t> output) {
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

/** Encode an Error message. */
static std::optional<std::size_t> encode_message(Error failure, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::ERROR;
    message.error_m = error{failure.attempt_id, {static_cast<std::uint64_t>(failure.code)}};
    return write_message(message, output);
}

std::optional<std::size_t> encode(const Request& request, std::span<std::uint8_t> output) {
    // Encode the concrete request type.
    return std::visit([&](const auto& value) { return encode_message(value, output); }, request);
}

std::optional<std::size_t> encode(const Reply& reply, std::span<std::uint8_t> output) {
    // Encode the concrete reply type.
    return std::visit([&](const auto& value) { return encode_message(value, output); }, reply);
}

} // namespace hop::provisioning
