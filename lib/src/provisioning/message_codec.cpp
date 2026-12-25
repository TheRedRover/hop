#include "hop/provisioning/message_codec.hpp"
#include "hop_decode.h"
#include "hop_encode.h"
#include <variant>

namespace hop::provisioning {

namespace {

using ZcborMessage = message_r;

namespace choice {

constexpr auto CONFIGURE      = ZcborMessage::message_configure_m_c;
constexpr auto ACCEPTED       = ZcborMessage::message_accepted_m_c;
constexpr auto PROGRESS       = ZcborMessage::message_progress_m_c;
constexpr auto RESULT         = ZcborMessage::message_result_m_c;
constexpr auto GET_RESULT     = ZcborMessage::message_get_result_m_c;
constexpr auto ACKNOWLEDGE    = ZcborMessage::message_acknowledge_m_c;
constexpr auto ERROR          = ZcborMessage::message_error_m_c;
constexpr auto IDLE           = ZcborMessage::message_idle_m_c;
constexpr auto COMPATIBLE     = personal_auth_r::personal_auth_compatible_m_c;
constexpr auto SAE            = personal_auth_r::personal_auth_sae_m_c;
constexpr auto SUCCESS_RESULT = result_body_r::result_body_success_result_m_c;
constexpr auto FAILED_RESULT  = result_body_r::result_body_failed_result_m_c;

} // namespace choice

/**
 * View a decoded string. zcbor does not copy strings: the view points into the input buffer,
 * so it is valid only until decode_request returns, and the caller must copy it before then.
 */
std::string_view view_string(zcbor_string value) {
    return {reinterpret_cast<const char*>(value.value), value.len};
}

/**
 * Give zcbor a pointer to a string that it should encode. zcbor reads the bytes during the
 * encode call and keeps no pointer afterwards, so the string only has to live until then.
 */
zcbor_string borrow_string(std::string_view value) {
    return {reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
}

/** Copy the decoded fields, so the request stays valid after the transport reuses its buffer. */
Configure copy_configure(const configure& request) {
    const auto& body = request.configure_body_m;
    const auto& auth = body.personal_auth_m;
    auto passphrase  = view_string(auth.compatible_m.wpa2_passphrase_m);
    auto security    = wifi::PersonalSecurity::Wpa2Wpa3;

    if (auth.personal_auth_choice == choice::SAE) {
        passphrase = view_string(auth.sae_m.wpa3_passphrase_m);
        security   = wifi::PersonalSecurity::Wpa3Only;
    }

    // Both fields are copied here. The SSID becomes a std::string. The passphrase stays a view
    // until the Passphrase constructor copies it into its own wiped buffer, so no unwiped copy
    // of it is ever made.
    return {request.attempt_id_m, {std::string(view_string(body.ssid_m)), passphrase, security}};
}

/** Return true for one complete CBOR message with no trailing bytes. Strings borrow the input. */
bool read_message(std::span<const std::uint8_t> input, ZcborMessage& message) {
    if (input.empty()) {
        return false;
    }

    std::size_t consumed = 0;
    const auto status    = cbor_decode_message(input.data(), input.size(), &message, &consumed);

    return status == ZCBOR_SUCCESS && consumed == input.size();
}

/** Write the message with the generated encoder and return the byte count. */
std::optional<std::size_t> write_message(const ZcborMessage& message,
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

/** Encode a Configure after validating its credentials. */
std::optional<std::size_t> encode_message(const Configure& request,
                                          std::span<std::uint8_t> output) {
    const auto& credentials = request.credentials;
    if (!wifi::is_valid_credentials(credentials)) {
        return std::nullopt;
    }

    const auto passphrase = borrow_string(credentials.passphrase.view());

    personal_auth_r auth{};

    switch (credentials.security) {
        case wifi::PersonalSecurity::Wpa2Wpa3:
            auth.personal_auth_choice = choice::COMPATIBLE;
            auth.compatible_m         = compatible{passphrase};
            break;
        case wifi::PersonalSecurity::Wpa3Only:
            auth.personal_auth_choice = choice::SAE;
            auth.sae_m                = sae{passphrase};
            break;
    }

    ZcborMessage message{};
    message.message_choice = choice::CONFIGURE;
    message.configure_m    = configure{request.attempt_id, {borrow_string(credentials.ssid), auth}};
    return write_message(message, output);
}

/** Encode a GetResult message. */
std::optional<std::size_t> encode_message(GetResult query, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::GET_RESULT;
    message.get_result_m   = get_result{query.attempt_id};
    return write_message(message, output);
}

/** Encode an Acknowledge message. */
std::optional<std::size_t> encode_message(Acknowledge ack, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::ACKNOWLEDGE;
    message.acknowledge_m  = acknowledge{ack.attempt_id};
    return write_message(message, output);
}

/** Encode an Accepted message. */
std::optional<std::size_t> encode_message(Accepted confirmation, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::ACCEPTED;
    message.accepted_m     = accepted{confirmation.attempt_id};
    return write_message(message, output);
}

/** Encode a Progress message. */
std::optional<std::size_t> encode_message(Progress update, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::PROGRESS;
    message.progress_m = progress{update.attempt_id, {static_cast<std::uint64_t>(update.stage)}};
    return write_message(message, output);
}

/** Encode a Result message, with a failure code only when the attempt failed. */
std::optional<std::size_t> encode_message(Result outcome, std::span<std::uint8_t> output) {
    ZcborMessage message{};

    message.message_choice        = choice::RESULT;
    message.result_m.attempt_id_m = outcome.attempt_id;
    auto& body                    = message.result_m.result_body_m;

    if (outcome.error_code.has_value()) {
        body.result_body_choice = choice::FAILED_RESULT;
        body.failed_result_m    = failed_result{static_cast<std::uint64_t>(*outcome.error_code)};
    } else {
        body.result_body_choice = choice::SUCCESS_RESULT;
    }

    return write_message(message, output);
}

/** Encode an Error message. */
std::optional<std::size_t> encode_message(Error failure, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::ERROR;
    message.error_m        = error{failure.attempt_id, {static_cast<std::uint64_t>(failure.code)}};
    return write_message(message, output);
}

/** Encode an Idle message. It carries no attempt ID. */
std::optional<std::size_t> encode_message(Idle, std::span<std::uint8_t> output) {
    ZcborMessage message{};
    message.message_choice = choice::IDLE;
    return write_message(message, output);
}

} // namespace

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
            const auto& update = message.progress_m;
            return Progress{update.attempt_id_m,
                            ProgressStage{update.progress_body_m.progress_stage_m}};
        }

        case choice::RESULT: {
            const auto& outcome = message.result_m;
            const auto& body    = outcome.result_body_m;
            Result result{outcome.attempt_id_m, std::nullopt};
            if (body.result_body_choice == choice::FAILED_RESULT) {
                result.error_code = ResultCode{body.failed_result_m.error_code_m};
            }

            return result;
        }

        case choice::ERROR: {
            const auto& failure = message.error_m;
            return Error{failure.attempt_id_m, ErrorCode{failure.error_body_m.error_code_m}};
        }

        case choice::IDLE:
            return Idle{};

        default:
            return std::nullopt;
    }
}

std::optional<std::size_t> encode(const Request& request, std::span<std::uint8_t> output) {
    // Pick the encoder for the concrete request type.
    return std::visit([&](const auto& value) { return encode_message(value, output); }, request);
}

std::optional<std::size_t> encode(const Reply& reply, std::span<std::uint8_t> output) {
    // Pick the encoder for the concrete reply type.
    return std::visit([&](const auto& value) { return encode_message(value, output); }, reply);
}

} // namespace hop::provisioning
