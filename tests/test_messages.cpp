// GoogleTest suite for the protocol v1 typed message bodies (design spec 4.2).
// The test names are the contract from the task brief; keep them verbatim.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "herald/envelope.hpp"
#include "herald/messages.hpp"

namespace {

constexpr std::int64_t kSampleTs = 1792877416123;
constexpr std::int64_t kSampleSeq = 7;
constexpr std::uint64_t kSampleFileSize = 4096;
constexpr std::uint32_t kSampleChunkSize = 16384;
constexpr std::int64_t kAckUptoSeq = 41;
constexpr std::int64_t kSyncAfterSeq = 40;
constexpr std::int64_t kInt32MaxPlus1 = 2147483648LL;
constexpr std::uint64_t kUint64Max = 18446744073709551615ULL;
constexpr std::int64_t kNegativeFileSize = -5;
constexpr std::int64_t kWrongChunkCount = 5;
constexpr std::uint32_t kSmallChunkSize = 16;

// All errors of a parse formatted as "path: message" for failure messages.
auto joinedErrors(const std::vector<herald::ValidationError> &errors)
    -> std::string {
    std::string text;
    for (const auto &error : errors) {
        if (!text.empty()) {
            text += ", ";
        }
        text += error.path + ": " + error.message;
    }
    return text;
}

// The round-trip contract of test_all_bodies_roundtrip: parsing the body a
// struct builds yields the same struct and no errors.
template <typename T>
auto roundTrips(const T &value) -> testing::AssertionResult {
    std::vector<herald::ValidationError> errors;
    const auto parsed = T::fromBody(value.toBody(), errors);
    if (!errors.empty()) {
        return testing::AssertionFailure()
               << "unexpected errors: " << joinedErrors(errors);
    }
    if (!parsed.has_value()) {
        return testing::AssertionFailure() << "fromBody returned nullopt";
    }
    if (!(*parsed == value)) {
        return testing::AssertionFailure() << "parsed value differs";
    }
    return testing::AssertionSuccess();
}

// A minimal envelope of `type` with an empty body.
auto envelopeOfType(std::string_view type) -> std::string {
    return R"({"v":1,"type":")" + std::string(type) +
           R"(","id":"6f1c","ts":1792877416123,"body":{}})";
}

// An empty-body envelope of `type` parses cleanly, i.e. the type is
// registered in kKnownTypes.
auto parsesCleanly(std::string_view type) -> bool {
    const auto result = herald::parseEnvelope(envelopeOfType(type));
    return result.errors.empty() && result.envelope.has_value();
}

} // namespace

TEST(Messages, test_call_offer_body) {
    const herald::CallSdp offer{
        "c7a2",
        "v=0\r\no=- 46117317 2 IN IP4 127.0.0.1",
    };
    const auto body = offer.toBody();
    EXPECT_EQ(body["callId"], "c7a2");
    EXPECT_EQ(body["sdp"], "v=0\r\no=- 46117317 2 IN IP4 127.0.0.1");

    const herald::Envelope wireEnvelope{
        herald::kCurrentVersion,
        std::string(herald::kTypeCallOffer),
        "6f1c",
        kSampleTs,
        body,
    };
    const auto result = herald::parseEnvelope(herald::serialize(wireEnvelope));
    ASSERT_TRUE(result.errors.empty());
    ASSERT_TRUE(result.envelope.has_value());
    const herald::Envelope &parsedEnvelope =
        result.envelope.value(); // NOLINT(bugprone-unchecked-optional-access)
    std::vector<herald::ValidationError> errors;
    const auto parsed = herald::CallSdp::fromBody(parsedEnvelope.body, errors);
    EXPECT_TRUE(errors.empty());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(*parsed == offer); // NOLINT(bugprone-unchecked-optional-access)
}

TEST(Messages, test_missing_required_field_path) {
    std::vector<herald::ValidationError> errors;
    const auto parsed =
        herald::CallSdp::fromBody(nlohmann::json{{"callId", "c7a2"}}, errors);
    EXPECT_FALSE(parsed.has_value());
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors[0].path, "body.sdp");
    EXPECT_EQ(errors[0].message, "missing");
}

TEST(Messages, test_rejects_oversized_sdp) {
    const std::string oversized(herald::kMaxSdpBytes + 1, 'v');
    std::vector<herald::ValidationError> errors;
    const auto parsed = herald::CallSdp::fromBody(
        nlohmann::json{{"callId", "c7a2"}, {"sdp", oversized}}, errors);
    EXPECT_FALSE(parsed.has_value());
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors[0].path, "body.sdp");
    EXPECT_EQ(errors[0].message, "too large");

    // Exactly at the 32 KiB limit the SDP still parses.
    std::vector<herald::ValidationError> atLimitErrors;
    const auto atLimit = herald::CallSdp::fromBody(
        nlohmann::json{
            {"callId", "c7a2"},
            {"sdp", std::string(herald::kMaxSdpBytes, 'v')},
        },
        atLimitErrors);
    EXPECT_TRUE(atLimitErrors.empty());
    ASSERT_TRUE(atLimit.has_value());
}

TEST(Messages, test_invalid_media_rejected) {
    std::vector<herald::ValidationError> errors;
    const auto parsed = herald::CallInvite::fromBody(
        nlohmann::json{{"callId", "c7a2"}, {"to", "anna"}, {"media", "radio"}},
        errors);
    EXPECT_FALSE(parsed.has_value());
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors[0].path, "body.media");
    EXPECT_EQ(errors[0].message, "invalid");
}

TEST(Messages, test_msg_send_with_file_meta) {
    const herald::FileMeta meta{
        "report.pdf", 4096, "9f2c8ab34e5d", "p2p", "file-7",
    };
    const herald::MsgSend send{"m-1", "anna", "here is the report", meta};
    const auto body = send.toBody();
    ASSERT_TRUE(body["file"].is_object());
    EXPECT_EQ(body["file"]["name"], "report.pdf");
    EXPECT_EQ(body["file"]["size"], 4096);
    EXPECT_EQ(body["file"]["sha256"], "9f2c8ab34e5d");
    EXPECT_EQ(body["file"]["transport"], "p2p");
    EXPECT_EQ(body["file"]["fileId"], "file-7");

    std::vector<herald::ValidationError> errors;
    const auto parsed = herald::MsgSend::fromBody(body, errors);
    EXPECT_TRUE(errors.empty());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(*parsed == send); // NOLINT(bugprone-unchecked-optional-access)
}

TEST(Messages, test_msg_ack_roundtrip) {
    const herald::MsgAck ack{"conv-1", 41};
    const auto body = ack.toBody();
    EXPECT_EQ(body["conversation"], "conv-1");
    EXPECT_EQ(body["uptoSeq"], 41);

    std::vector<herald::ValidationError> errors;
    const auto parsed = herald::MsgAck::fromBody(body, errors);
    EXPECT_TRUE(errors.empty());
    ASSERT_TRUE(parsed.has_value());
    // The accesses below are guarded by the ASSERT above; tidy cannot see
    // through the gtest macro.
    // NOLINTBEGIN(bugprone-unchecked-optional-access)
    EXPECT_EQ(parsed->conversation, "conv-1");
    EXPECT_EQ(parsed->uptoSeq, 41);
    EXPECT_TRUE(*parsed == ack);
    // NOLINTEND(bugprone-unchecked-optional-access)
}

TEST(Messages, test_optional_reason_defaults) {
    // A missing reason parses as nullopt...
    std::vector<herald::ValidationError> errors;
    const auto parsed =
        herald::CallEnd::fromBody(nlohmann::json{{"callId", "c7a2"}}, errors);
    EXPECT_TRUE(errors.empty());
    ASSERT_TRUE(parsed.has_value());
    // The accesses below are guarded by the ASSERT above; tidy cannot see
    // through the gtest macro.
    // NOLINTBEGIN(bugprone-unchecked-optional-access)
    EXPECT_FALSE(parsed->reason.has_value());
    // ...and toBody omits the key entirely.
    EXPECT_FALSE(parsed->toBody().contains("reason"));
    // NOLINTEND(bugprone-unchecked-optional-access)

    // A present reason round-trips.
    const herald::CallEnd ended{
        "c7a2",
        std::optional<std::string>{"cancelled"},
    };
    std::vector<herald::ValidationError> roundtripErrors;
    const auto roundtripped =
        herald::CallEnd::fromBody(ended.toBody(), roundtripErrors);
    EXPECT_TRUE(roundtripErrors.empty());
    ASSERT_TRUE(roundtripped.has_value());
    // NOLINTBEGIN(bugprone-unchecked-optional-access)
    EXPECT_EQ(*roundtripped->reason, "cancelled");
    EXPECT_TRUE(*roundtripped == ended);
    // NOLINTEND(bugprone-unchecked-optional-access)
}

TEST(Messages, test_unknown_type_now_rejected) {
    // Every family type is registered in kKnownTypes and accepted.
    for (const auto type : herald::kKnownTypes) {
        EXPECT_TRUE(parsesCleanly(type)) << "type: " << type;
    }

    // Unknown types are still rejected.
    const auto rejected = herald::parseEnvelope(envelopeOfType("chat.say"));
    EXPECT_FALSE(rejected.envelope.has_value());
    ASSERT_EQ(rejected.errors.size(), 1U);
    EXPECT_EQ(rejected.errors[0].path, "type");
    EXPECT_EQ(rejected.errors[0].message, "unknown 'chat.say'");
}

TEST(Messages, test_file_offer_body_shape) {
    // The manifest fields ride at the top level of the file.offer body; the
    // JSON shape is pinned here independently of the C++ FileManifest layout.
    const herald::FileOffer offer{
        "c7a2",
        "file-7",
        herald::FileManifest{"report.pdf", 4096, "9f2c8ab34e5d", 16384, 1},
    };
    const auto body = offer.toBody();
    EXPECT_EQ(body["callId"], "c7a2");
    EXPECT_EQ(body["fileId"], "file-7");
    EXPECT_EQ(body["name"], "report.pdf");
    EXPECT_EQ(body["size"], 4096);
    EXPECT_EQ(body["sha256"], "9f2c8ab34e5d");
    EXPECT_EQ(body["chunkSize"], 16384);
    EXPECT_EQ(body["chunkCount"], 1);

    std::vector<herald::ValidationError> errors;
    const auto parsed = herald::FileOffer::fromBody(body, errors);
    EXPECT_TRUE(errors.empty());
    ASSERT_TRUE(parsed.has_value());
    // The access below is guarded by the ASSERT above; tidy cannot see
    // through the gtest macro.
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    EXPECT_EQ(parsed->manifest, offer.manifest);
    EXPECT_TRUE(*parsed == offer); // NOLINT(bugprone-unchecked-optional-access)
}

TEST(Messages, test_all_bodies_roundtrip) {
    const herald::FileMeta meta{
        "report.pdf", 4096, "9f2c8ab34e5d", "p2p", "file-7",
    };
    const herald::MessageRecord plainRecord{
        "m-1", "anna", "bob", "hello", std::nullopt, 7, kSampleTs,
    };
    const herald::MessageRecord fileRecord{
        "m-2", "bob", "anna", "here is the report", meta, 8, kSampleTs,
    };

    EXPECT_TRUE(roundTrips(herald::SessionHello{"anna", "iphone-15"}));
    EXPECT_TRUE(
        roundTrips(herald::SessionError{"unsupported_version", "v must be 1"}));
    EXPECT_TRUE(roundTrips(herald::PresenceChanged{"anna", true}));
    EXPECT_TRUE(roundTrips(herald::PresenceChanged{"anna", false}));
    EXPECT_TRUE(roundTrips(herald::CallInvite{"c7a2", "anna", "audio"}));
    EXPECT_TRUE(roundTrips(herald::CallInvite{"c7a2", "anna", "video"}));
    EXPECT_TRUE(roundTrips(herald::CallRef{"c7a2"}));
    EXPECT_TRUE(roundTrips(herald::CallSdp{"c7a2", "v=0"}));
    EXPECT_TRUE(roundTrips(herald::CallIce{
        "c7a2",
        "candidate:1 1 UDP 2130706431 192.168.1.4 61665 typ host",
        "0",
        0,
    }));
    EXPECT_TRUE(roundTrips(herald::CallEnd{"c7a2", std::nullopt}));
    EXPECT_TRUE(roundTrips(
        herald::CallEnd{"c7a2", std::optional<std::string>{"busy"}}));
    EXPECT_TRUE(roundTrips(meta));
    EXPECT_TRUE(roundTrips(plainRecord));
    EXPECT_TRUE(roundTrips(fileRecord));
    EXPECT_TRUE(
        roundTrips(herald::MsgSend{"m-1", "bob", "hello", std::nullopt}));
    EXPECT_TRUE(roundTrips(herald::MsgSend{"m-2", "anna", "the report", meta}));
    EXPECT_TRUE(roundTrips(herald::MsgStored{"m-1", 7, kSampleTs}));
    EXPECT_TRUE(roundTrips(herald::MsgDeliver{fileRecord}));
    EXPECT_TRUE(roundTrips(herald::MsgAck{"conv-1", 41}));
    EXPECT_TRUE(roundTrips(herald::MsgSync{"conv-1", 40}));
    EXPECT_TRUE(roundTrips(herald::FileOffer{
        "c7a2",
        "file-7",
        herald::FileManifest{"report.pdf", 4096, "9f2c8ab34e5d", 16384, 1},
    }));
    EXPECT_TRUE(roundTrips(herald::FileAccept{"c7a2", "file-7"}));
    EXPECT_TRUE(
        roundTrips(herald::FileCancel{"c7a2", "file-7", "user cancelled"}));
}

// --- error branches of the fromBody validators ---

// fromBody of a non-object is rejected with exactly one "body: must be an
// object" error, for every family and the nested FileMeta/MessageRecord.
template <typename T> auto rejectsNonObjectBody() -> void {
    std::vector<herald::ValidationError> errors;
    const auto parsed = T::fromBody(nlohmann::json::array(), errors);
    EXPECT_FALSE(parsed.has_value());
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors[0].path, "body");
    EXPECT_EQ(errors[0].message, "must be an object");
}

// fromBody of `body` fails with exactly one `path: message` error.
template <typename T>
auto expectSingleError(const nlohmann::json &body, const std::string &path,
                       const std::string &message) -> void {
    std::vector<herald::ValidationError> errors;
    const auto parsed = T::fromBody(body, errors);
    EXPECT_FALSE(parsed.has_value());
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors[0].path, path);
    EXPECT_EQ(errors[0].message, message);
}

// `body` with `key` set to `value` (wrong type on purpose).
auto withField(nlohmann::json body, const char *key, nlohmann::json value)
    -> nlohmann::json {
    body[key] = std::move(value);
    return body;
}

TEST(Messages, test_rejects_non_object_body) {
    rejectsNonObjectBody<herald::SessionHello>();
    rejectsNonObjectBody<herald::SessionError>();
    rejectsNonObjectBody<herald::PresenceChanged>();
    rejectsNonObjectBody<herald::CallInvite>();
    rejectsNonObjectBody<herald::CallRef>();
    rejectsNonObjectBody<herald::CallSdp>();
    rejectsNonObjectBody<herald::CallIce>();
    rejectsNonObjectBody<herald::CallEnd>();
    rejectsNonObjectBody<herald::FileMeta>();
    rejectsNonObjectBody<herald::MessageRecord>();
    rejectsNonObjectBody<herald::MsgSend>();
    rejectsNonObjectBody<herald::MsgStored>();
    rejectsNonObjectBody<herald::MsgDeliver>();
    rejectsNonObjectBody<herald::MsgAck>();
    rejectsNonObjectBody<herald::MsgSync>();
    rejectsNonObjectBody<herald::FileOffer>();
    rejectsNonObjectBody<herald::FileAccept>();
    rejectsNonObjectBody<herald::FileCancel>();
}

TEST(Messages, test_wrong_field_types_rejected) {
    // A string field holding a boolean.
    expectSingleError<herald::SessionHello>(
        withField(herald::SessionHello{"anna", "iphone-15"}.toBody(), "user",
                  false),
        "body.user", "must be a string");

    // The enum-like string field takes the same path through requireString.
    expectSingleError<herald::CallInvite>(
        withField(herald::CallInvite{"c7a2", "anna", "audio"}.toBody(), "media",
                  false),
        "body.media", "must be a string");

    // A boolean field holding a string.
    expectSingleError<herald::PresenceChanged>(
        withField(herald::PresenceChanged{"anna", true}.toBody(), "online",
                  "yes"),
        "body.online", "must be a boolean");

    // An integer field holding a string.
    expectSingleError<herald::MsgStored>(
        withField(herald::MsgStored{"m-1", kSampleSeq, kSampleTs}.toBody(),
                  "seq", "seven"),
        "body.seq", "must be an integer");

    // The optional reason must still be a string when present.
    expectSingleError<herald::CallEnd>(
        withField(herald::CallEnd{"c7a2", std::optional<std::string>{"busy"}}
                      .toBody(),
                  "reason", false),
        "body.reason", "must be a string");
}

TEST(Messages, test_missing_required_fields_rejected) {
    expectSingleError<herald::SessionHello>(
        nlohmann::json{{"device", "iphone-15"}}, "body.user", "missing");
    expectSingleError<herald::SessionError>(
        nlohmann::json{{"detail", "v must be 1"}}, "body.code", "missing");
    expectSingleError<herald::PresenceChanged>(nlohmann::json{{"user", "anna"}},
                                               "body.online", "missing");
    expectSingleError<herald::CallInvite>(
        nlohmann::json{{"to", "anna"}, {"media", "video"}}, "body.callId",
        "missing");
    expectSingleError<herald::CallRef>(nlohmann::json::object(), "body.callId",
                                       "missing");
    expectSingleError<herald::CallIce>(
        nlohmann::json{
            {"callId", "c7a2"},
            {"candidate", "candidate:1 1 UDP 2130706431 192.168.1.4 61665"},
            {"sdpMid", "0"},
        },
        "body.sdpMLineIndex", "missing");
    expectSingleError<herald::CallEnd>(nlohmann::json::object(), "body.callId",
                                       "missing");
    expectSingleError<herald::MsgSend>(
        nlohmann::json{{"id", "m-1"}, {"to", "anna"}}, "body.text", "missing");
    expectSingleError<herald::MsgStored>(
        nlohmann::json{{"id", "m-1"}, {"ts", kSampleTs}}, "body.seq",
        "missing");
    expectSingleError<herald::MsgAck>(
        nlohmann::json{{"conversation", "conv-1"}}, "body.uptoSeq", "missing");
    expectSingleError<herald::MsgSync>(
        nlohmann::json{{"conversation", "conv-1"}}, "body.afterSeq", "missing");

    auto offer =
        herald::FileOffer{
            "c7a2",
            "file-7",
            herald::FileManifest{
                "report.pdf",
                kSampleFileSize,
                "9f2c8ab34e5d",
                kSampleChunkSize,
                1,
            },
        }
            .toBody();
    offer.erase("chunkSize");
    expectSingleError<herald::FileOffer>(offer, "body.chunkSize", "missing");

    expectSingleError<herald::FileAccept>(nlohmann::json{{"callId", "c7a2"}},
                                          "body.fileId", "missing");
    expectSingleError<herald::FileCancel>(
        nlohmann::json{{"callId", "c7a2"}, {"fileId", "file-7"}}, "body.reason",
        "missing");
}

// Identifier fields (callId, fileId, conversation, message id) must carry at
// least one character: an empty one is hostile input, not an identifier. A
// hostile peer sending call.hangup with callId "" must die at the parser,
// before any state machine can mistake it for "the current call".
TEST(Messages, test_empty_required_ids_rejected) {
    expectSingleError<herald::CallInvite>(
        withField(herald::CallInvite{"c7a2", "anna", "audio"}.toBody(),
                  "callId", ""),
        "body.callId", "must not be empty");
    expectSingleError<herald::CallRef>(
        withField(herald::CallRef{"c7a2"}.toBody(), "callId", ""),
        "body.callId", "must not be empty");
    expectSingleError<herald::CallSdp>(
        withField(herald::CallSdp{"c7a2", "v=0"}.toBody(), "callId", ""),
        "body.callId", "must not be empty");
    expectSingleError<herald::CallIce>(
        withField(herald::CallIce{"c7a2", "candidate:1 1 UDP", "0", 0}.toBody(),
                  "callId", ""),
        "body.callId", "must not be empty");
    expectSingleError<herald::CallEnd>(
        withField(herald::CallEnd{"c7a2", std::nullopt}.toBody(), "callId", ""),
        "body.callId", "must not be empty");
    expectSingleError<herald::MsgSend>(
        withField(
            herald::MsgSend{"m-1", "anna", "hello", std::nullopt}.toBody(),
            "id", ""),
        "body.id", "must not be empty");
    expectSingleError<herald::MsgStored>(
        withField(herald::MsgStored{"m-1", kSampleSeq, kSampleTs}.toBody(),
                  "id", ""),
        "body.id", "must not be empty");
    expectSingleError<herald::MsgAck>(
        withField(herald::MsgAck{"conv-1", kAckUptoSeq}.toBody(),
                  "conversation", ""),
        "body.conversation", "must not be empty");
    expectSingleError<herald::MsgSync>(
        withField(herald::MsgSync{"conv-1", kSyncAfterSeq}.toBody(),
                  "conversation", ""),
        "body.conversation", "must not be empty");
    expectSingleError<herald::FileOffer>(withField(
                                             herald::FileOffer{
                                                 "c7a2",
                                                 "file-7",
                                                 herald::FileManifest{
                                                     "report.pdf",
                                                     kSampleFileSize,
                                                     "9f2c8ab34e5d",
                                                     kSampleChunkSize,
                                                     1,
                                                 },
                                             }
                                                 .toBody(),
                                             "callId", ""),
                                         "body.callId", "must not be empty");
    expectSingleError<herald::FileOffer>(withField(
                                             herald::FileOffer{
                                                 "c7a2",
                                                 "file-7",
                                                 herald::FileManifest{
                                                     "report.pdf",
                                                     kSampleFileSize,
                                                     "9f2c8ab34e5d",
                                                     kSampleChunkSize,
                                                     1,
                                                 },
                                             }
                                                 .toBody(),
                                             "fileId", ""),
                                         "body.fileId", "must not be empty");
    expectSingleError<herald::FileAccept>(
        withField(herald::FileAccept{"c7a2", "file-7"}.toBody(), "callId", ""),
        "body.callId", "must not be empty");
    expectSingleError<herald::FileAccept>(
        withField(herald::FileAccept{"c7a2", "file-7"}.toBody(), "fileId", ""),
        "body.fileId", "must not be empty");
    expectSingleError<herald::FileCancel>(
        withField(
            herald::FileCancel{"c7a2", "file-7", "user cancelled"}.toBody(),
            "callId", ""),
        "body.callId", "must not be empty");
    expectSingleError<herald::FileCancel>(
        withField(
            herald::FileCancel{"c7a2", "file-7", "user cancelled"}.toBody(),
            "fileId", ""),
        "body.fileId", "must not be empty");

    // The nested FileMeta fileId and MessageRecord id are held to the same
    // rule, with their nested paths.
    expectSingleError<herald::FileMeta>(withField(
                                            herald::FileMeta{
                                                "report.pdf",
                                                kSampleFileSize,
                                                "9f2c8ab34e5d",
                                                "p2p",
                                                "file-7",
                                            }
                                                .toBody(),
                                            "fileId", ""),
                                        "body.fileId", "must not be empty");
    auto record =
        herald::MessageRecord{
            "m-1", "anna", "bob", "hello", std::nullopt, kSampleSeq, kSampleTs,
        }
            .toBody();
    record["id"] = "";
    expectSingleError<herald::MsgDeliver>(nlohmann::json{{"message", record}},
                                          "body.message.id",
                                          "must not be empty");
}

// Only identifiers must be non-empty: free-text and optional fields stay
// legal at zero length (an absent reason and an empty reason are both fine).
TEST(Messages, test_free_text_fields_may_be_empty) {
    std::vector<herald::ValidationError> errors;
    const auto ended = herald::CallEnd::fromBody(
        nlohmann::json{{"callId", "c7a2"}, {"reason", ""}}, errors);
    EXPECT_TRUE(errors.empty());
    ASSERT_TRUE(ended.has_value());
    // The accesses below are guarded by the ASSERT above; tidy cannot see
    // through the gtest macro.
    // NOLINTBEGIN(bugprone-unchecked-optional-access)
    ASSERT_TRUE(ended->reason.has_value());
    EXPECT_TRUE(ended->reason->empty());
    // NOLINTEND(bugprone-unchecked-optional-access)

    std::vector<herald::ValidationError> cancelErrors;
    const auto cancelled = herald::FileCancel::fromBody(
        nlohmann::json{
            {"callId", "c7a2"},
            {"fileId", "file-7"},
            {"reason", ""},
        },
        cancelErrors);
    EXPECT_TRUE(cancelErrors.empty());
    ASSERT_TRUE(cancelled.has_value());
}

TEST(Messages, test_nested_file_and_message_errors) {
    // A file field that is present but not an object.
    expectSingleError<herald::MsgSend>(
        nlohmann::json{
            {"id", "m-1"},
            {"to", "anna"},
            {"text", "hi"},
            {"file", nlohmann::json::array()},
        },
        "body.file", "must be an object");

    // A file meta object missing one of its required fields.
    auto meta =
        herald::FileMeta{
            "report.pdf", kSampleFileSize, "9f2c8ab34e5d", "p2p", "file-7",
        }
            .toBody();
    meta.erase("transport");
    expectSingleError<herald::MsgSend>(
        nlohmann::json{
            {"id", "m-1"},
            {"to", "anna"},
            {"text", "hi"},
            {"file", meta},
        },
        "body.file.transport", "missing");

    // msg.deliver without, or with a malformed, nested message record.
    expectSingleError<herald::MsgDeliver>(nlohmann::json::object(),
                                          "body.message", "missing");
    expectSingleError<herald::MsgDeliver>(nlohmann::json{{"message", "x"}},
                                          "body.message", "must be an object");

    auto record =
        herald::MessageRecord{
            "m-1", "anna", "bob", "hello", std::nullopt, kSampleSeq, kSampleTs,
        }
            .toBody();
    record.erase("seq");
    expectSingleError<herald::MsgDeliver>(nlohmann::json{{"message", record}},
                                          "body.message.seq", "missing");
}

// Numeric fields are range-checked: int-truncating casts and silent
// unsigned wraparounds must never turn hostile input into plausible values.
TEST(Messages, test_numeric_fields_range_checked) {
    // sdpMLineIndex below 0 or above INT32_MAX would truncate in the int cast.
    expectSingleError<herald::CallIce>(
        withField(herald::CallIce{"c7a2", "candidate:1 1 UDP", "0", 0}.toBody(),
                  "sdpMLineIndex", -1),
        "body.sdpMLineIndex", "out of range");
    expectSingleError<herald::CallIce>(
        withField(herald::CallIce{"c7a2", "candidate:1 1 UDP", "0", 0}.toBody(),
                  "sdpMLineIndex", kInt32MaxPlus1),
        "body.sdpMLineIndex", "out of range");
    // Unsigned numbers above INT64_MAX must be rejected, not wrapped.
    expectSingleError<herald::MsgStored>(
        withField(herald::MsgStored{"m-1", kSampleSeq, kSampleTs}.toBody(),
                  "seq", kUint64Max),
        "body.seq", "out of range");
}

// A file offer whose manifest cannot describe real chunks is rejected at the
// parser instead of hanging the transfer later.
TEST(Messages, test_file_offer_manifest_consistency) {
    // size=100, chunkSize=16 -> ceil(100/16) = 7.
    const herald::FileManifest consistent{
        "report.pdf", 100, "9f2c8ab34e5d", kSmallChunkSize, 7,
    };
    EXPECT_TRUE(roundTrips(herald::FileOffer{"c7a2", "file-7", consistent}));

    expectSingleError<herald::FileOffer>(
        withField(herald::FileOffer{"c7a2", "file-7", consistent}.toBody(),
                  "size", kNegativeFileSize),
        "body.size", "must not be negative");
    expectSingleError<herald::FileOffer>(
        withField(herald::FileOffer{"c7a2", "file-7", consistent}.toBody(),
                  "chunkSize", 0),
        "body.chunkSize", "out of range");
    expectSingleError<herald::FileOffer>(
        withField(herald::FileOffer{"c7a2", "file-7", consistent}.toBody(),
                  "chunkCount", kWrongChunkCount),
        "body.chunkCount", "inconsistent with size and chunkSize");
    // An empty file is zero chunks; claiming one is inconsistent.
    expectSingleError<herald::FileOffer>(
        withField(
            herald::FileOffer{
                "c7a2",
                "file-7",
                herald::FileManifest{
                    "empty.txt",
                    0,
                    "e3b0c442",
                    kSmallChunkSize,
                    0,
                },
            }
                .toBody(),
            "chunkCount", 1),
        "body.chunkCount", "inconsistent with size and chunkSize");
}

// kKnownTypes is hand-maintained: every kType* constant must appear in it and
// no entry may be empty — a forgotten constant would silently bless an
// unknown type.
TEST(Messages, test_known_types_cover_every_constant) {
    const std::array<std::string_view, 25> all{
        herald::kTypeSessionHello,    herald::kTypeSessionPing,
        herald::kTypeSessionPong,     herald::kTypeSessionError,
        herald::kTypePresenceChanged, herald::kTypeCallInvite,
        herald::kTypeCallRinging,     herald::kTypeCallAccept,
        herald::kTypeCallReject,      herald::kTypeCallBusy,
        herald::kTypeCallCancel,      herald::kTypeCallOffer,
        herald::kTypeCallAnswer,      herald::kTypeCallIce,
        herald::kTypeCallIceRestart,  herald::kTypeCallHangup,
        herald::kTypeMsgSend,         herald::kTypeMsgStored,
        herald::kTypeMsgDeliver,      herald::kTypeMsgAckDelivered,
        herald::kTypeMsgAckRead,      herald::kTypeMsgSync,
        herald::kTypeFileOffer,       herald::kTypeFileAccept,
        herald::kTypeFileCancel,
    };
    for (const auto type : all) {
        EXPECT_NE(std::find(herald::kKnownTypes.begin(),
                            herald::kKnownTypes.end(), type),
                  herald::kKnownTypes.end())
            << type;
    }
    for (const auto type : herald::kKnownTypes) {
        EXPECT_FALSE(type.empty());
    }
}
