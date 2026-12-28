// The protocol's parts against made-up data: nothing here is a real account,
// key or server answer.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_sp_blob.h"
#include "aka_sp_cover.h"
#include "aka_sp_dh.h"
#include "aka_sp_mercury.h"
#include "aka_sp_meta.h"
#include "aka_sp_pb.h"
#include "aka_sp_shannon.h"
#include "aka_sp_spirc.h"
#include "aka_sp_text.h"
#include "aka_sp_volume.h"
#include "sp_fake.h"
#include "unity.h"

#define DEVICE_ID "0123456789012345678901234567890123456789"

void setUp(void) {}
void tearDown(void) {}

// ---------------- text ----------------

static void test_base64_round_trip_and_rejects(void)
{
    const uint8_t data[] = {0, 1, 2, 250, 251};
    char text[AKA_SP_BASE64_SIZE(sizeof(data))];
    uint8_t back[sizeof(data)];
    size_t len = 0;
    TEST_ASSERT_EQUAL(8, aka_sp_base64_encode(data, sizeof(data), text, sizeof(text)));
    TEST_ASSERT_TRUE(aka_sp_base64_decode(text, strlen(text), back, sizeof(back), &len));
    TEST_ASSERT_EQUAL(sizeof(data), len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(data, back, len);
    TEST_ASSERT_FALSE(aka_sp_base64_decode(text, strlen(text), back, 2, &len));
    TEST_ASSERT_FALSE(aka_sp_base64_decode("a b=", 4, back, sizeof(back), &len));
}

static void test_form_values_are_decoded_and_bounded(void)
{
    const char *body = "action=addUser&userName=a%40b+c&blob=x%2By%3D";
    char out[16];
    TEST_ASSERT_TRUE(aka_sp_form_value(body, strlen(body), "userName", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("a@b c", out);
    TEST_ASSERT_TRUE(aka_sp_form_value(body, strlen(body), "blob", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("x+y=", out);
    TEST_ASSERT_FALSE(aka_sp_form_value(body, strlen(body), "missing", out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_sp_form_value(body, strlen(body), "userName", out, 3));
    TEST_ASSERT_FALSE(aka_sp_form_value("a=%0", 4, "a", out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_sp_form_value("a=%00", 5, "a", out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_sp_form_value("a=%zz", 5, "a", out, sizeof(out)));
}

static void test_json_reads_the_outer_object(void)
{
    const char *json = "{\"in\":{\"token\":\"no\"},\"list\":[\"a\",\"b\\/c\"],"
                       "\"token\":\"yes\",\"expires_in\":3600}";
    const size_t len = strlen(json);
    char out[16];
    uint32_t number = 0;
    TEST_ASSERT_TRUE(aka_sp_json_string(json, len, "token", 0, out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("yes", out);
    TEST_ASSERT_TRUE(aka_sp_json_string(json, len, "list", 1, out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("b/c", out);
    TEST_ASSERT_FALSE(aka_sp_json_string(json, len, "list", 2, out, sizeof(out)));
    TEST_ASSERT_TRUE(aka_sp_json_uint(json, len, "expires_in", &number));
    TEST_ASSERT_EQUAL_UINT32(3600, number);
    // Cut off anywhere, it is refused or still right, and never read past.
    for (size_t cut = 0; cut < len; cut++) {
        char *part = malloc(cut + 1);
        memcpy(part, json, cut);
        (void)aka_sp_json_string(part, cut, "list", 1, out, sizeof(out));
        (void)aka_sp_json_uint(part, cut, "expires_in", &number);
        free(part);
    }
    TEST_ASSERT_TRUE(aka_sp_json_escape("a\"b\\c\n", out, sizeof(out)));
    TEST_ASSERT_NOT_NULL(strstr(out, "a\\\"b\\\\c"));
    TEST_ASSERT_NULL(strchr(out, '\n'));
}

// E-5: what stands for a secret in a log or on the console.
static void test_the_credentials_blob_is_shown_as_stars(void)
{
    TEST_ASSERT_EQUAL_STRING("***", aka_sp_hidden("c2VjcmV0IGJsb2I="));
    TEST_ASSERT_EQUAL_STRING("-", aka_sp_hidden(""));
    TEST_ASSERT_EQUAL_STRING("-", aka_sp_hidden(NULL));
}

static void test_base62_ids(void)
{
    uint8_t gid[16];
    TEST_ASSERT_TRUE(aka_sp_base62_id("0000000000000000000010", 22, gid));
    TEST_ASSERT_EQUAL_UINT8(62, gid[15]);
    TEST_ASSERT_EQUAL_UINT8(0, gid[0]);
    TEST_ASSERT_FALSE(aka_sp_base62_id("000000000000000000001!", 22, gid));
    TEST_ASSERT_FALSE(aka_sp_base62_id("ZZZZZZZZZZZZZZZZZZZZZZ", 22, gid)); // over 128 bits
    TEST_ASSERT_FALSE(aka_sp_base62_id("00", 2, gid));
}

// ---------------- protocol buffers ----------------

static void test_damaged_messages_are_refused(void)
{
    static const uint8_t PAST_THE_END[] = {0x0a, 0x7f, 1, 2};
    static const uint8_t HUGE_LENGTH[] = {0x0a, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f};
    static const uint8_t ENDLESS[] = {0x08, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80,
                                      0x80, 0x80, 0x80, 0x80, 0x80, 0x01};
    static const uint8_t GROUP[] = {0x0b};
    static const uint8_t SHORT_FIXED[] = {0x09, 1, 2};
    const struct {
        const uint8_t *data;
        size_t len;
    } cases[] = {{PAST_THE_END, sizeof(PAST_THE_END)},
                 {HUGE_LENGTH, sizeof(HUGE_LENGTH)},
                 {ENDLESS, sizeof(ENDLESS)},
                 {GROUP, sizeof(GROUP)},
                 {SHORT_FIXED, sizeof(SHORT_FIXED)}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        aka_sp_pb_reader_t reader;
        aka_sp_pb_field_t field;
        aka_sp_pb_open(&reader, cases[i].data, cases[i].len);
        while (aka_sp_pb_next(&reader, &field)) {
        }
        TEST_ASSERT_TRUE(reader.bad);
    }
}

static void test_a_full_writer_says_so(void)
{
    uint8_t buffer[8];
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, buffer, sizeof(buffer));
    const size_t mark = aka_sp_pb_open_message(&w, 1);
    aka_sp_pb_put_string(&w, 2, "far too long for this");
    aka_sp_pb_close_message(&w, mark);
    TEST_ASSERT_TRUE(w.overflow);
    TEST_ASSERT_LESS_OR_EQUAL(sizeof(buffer), w.len);
}

// ---------------- crypto ----------------

static void test_diffie_hellman_matches_known_values(void)
{
    static const char *const PUBLIC_A =
        "2da199ffd7365195aa77c8b8dc77f0ef7cd713a2a4837e37dfa76ea0398a5fff8fb7ee8b35cf60f8f3bd09"
        "9c8729c52d30e133edbcff3175eb77d0230d4f2335a009bcd658a3fe05c12b2fc8503b8d230090f1af31fc"
        "0965d07bf3b1bd6c5f78";
    static const char *const SHARED =
        "7d3297d129625c8acd8f7c7136d05a2e511e051eb5641b141863eb96f3800295334df4378e22aa164deb55"
        "42e392f43767413c32f26f155a915887c130467b649888e13776550cd779ab046000ccb78b46ccc747a8ac"
        "1e9965e2e8ce9b25fa52";
    uint8_t a[96], b[96], public_a[96], public_b[96], one[96], two[96];
    size_t one_len = 0, two_len = 0;
    for (int i = 0; i < 96; i++) {
        a[i] = (uint8_t)(i * 7 + 3);
        b[i] = (uint8_t)(i * 13 + 101);
    }
    aka_sp_dh_public(a, public_a);
    aka_sp_dh_public(b, public_b);
    char hex[193];
    aka_sp_hex(public_a, 96, hex);
    TEST_ASSERT_EQUAL_STRING(PUBLIC_A, hex);
    TEST_ASSERT_TRUE(aka_sp_dh_shared(a, public_b, 96, one, &one_len));
    TEST_ASSERT_TRUE(aka_sp_dh_shared(b, public_a, 96, two, &two_len));
    TEST_ASSERT_EQUAL(96, one_len);
    TEST_ASSERT_EQUAL(96, two_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(one, two, 96);
    aka_sp_hex(one, one_len, hex);
    TEST_ASSERT_EQUAL_STRING(SHARED, hex);
}

static void test_diffie_hellman_refuses_bad_peer_keys(void)
{
    uint8_t secret[96] = {[95] = 5};
    uint8_t peer[97] = {0};
    uint8_t out[96];
    size_t len = 0;
    TEST_ASSERT_FALSE(aka_sp_dh_shared(secret, peer, 0, out, &len));
    TEST_ASSERT_FALSE(aka_sp_dh_shared(secret, peer, 96, out, &len)); // zero
    peer[95] = 1;
    TEST_ASSERT_FALSE(aka_sp_dh_shared(secret, peer, 96, out, &len)); // one
    memset(peer, 0xff, sizeof(peer));
    TEST_ASSERT_FALSE(aka_sp_dh_shared(secret, peer, 96, out, &len)); // past p
    TEST_ASSERT_FALSE(aka_sp_dh_shared(secret, peer, 97, out, &len)); // too long
}

// The cipher against itself only: there is no outside vector for it here.
static void test_shannon_round_trip_in_any_pieces(void)
{
    uint8_t key[32], plain[61], data[61];
    for (int i = 0; i < 32; i++) {
        key[i] = (uint8_t)(i * 5);
    }
    for (int i = 0; i < 61; i++) {
        plain[i] = (uint8_t)(i * 11);
    }
    aka_sp_shannon_t send, receive;
    aka_sp_shannon_key(&send, key, sizeof(key));
    aka_sp_shannon_key(&receive, key, sizeof(key));
    for (uint32_t packet = 0; packet < 3; packet++) {
        uint8_t mac[4], other[4];
        memcpy(data, plain, sizeof(data));
        aka_sp_shannon_nonce(&send, packet);
        aka_sp_shannon_encrypt(&send, data, sizeof(data));
        aka_sp_shannon_finish(&send, mac);
        TEST_ASSERT_NOT_EQUAL(0, memcmp(data, plain, sizeof(data)));
        aka_sp_shannon_nonce(&receive, packet);
        aka_sp_shannon_decrypt(&receive, data, 3);
        aka_sp_shannon_decrypt(&receive, data + 3, 1);
        aka_sp_shannon_decrypt(&receive, data + 4, sizeof(data) - 4);
        aka_sp_shannon_finish(&receive, other);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(plain, data, sizeof(data));
        TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, other, 4);
        // A changed byte changes the MAC.
        memcpy(data, plain, sizeof(data));
        data[20] ^= 1;
        aka_sp_shannon_nonce(&send, packet);
        aka_sp_shannon_encrypt(&send, data, sizeof(data));
        aka_sp_shannon_finish(&send, other);
        TEST_ASSERT_NOT_EQUAL(0, memcmp(mac, other, 4));
    }
}

// ---------------- the credentials of the app ----------------

static void test_a_made_up_blob_opens(void)
{
    uint8_t shared[96];
    memset(shared, 0x5a, sizeof(shared));
    static const uint8_t AUTH[] = "made-up reusable credentials";
    char blob[AKA_SP_BLOB_TEXT_MAX];
    sp_fake_blob(shared, sizeof(shared), "listener", DEVICE_ID, 1, AUTH, sizeof(AUTH), blob,
                 sizeof(blob));
    aka_sp_creds_t creds;
    TEST_ASSERT_TRUE(
        aka_sp_blob_decode(shared, sizeof(shared), blob, "listener", DEVICE_ID, &creds));
    TEST_ASSERT_EQUAL_STRING("listener", creds.user);
    TEST_ASSERT_EQUAL_UINT32(1, creds.auth_type);
    TEST_ASSERT_EQUAL(sizeof(AUTH), creds.auth_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(AUTH, creds.auth, sizeof(AUTH));

    // Another secret, another user, a changed byte: nothing comes out.
    shared[0] ^= 1;
    TEST_ASSERT_FALSE(
        aka_sp_blob_decode(shared, sizeof(shared), blob, "listener", DEVICE_ID, &creds));
    TEST_ASSERT_EQUAL(0, creds.auth_len);
    shared[0] ^= 1;
    TEST_ASSERT_FALSE(
        aka_sp_blob_decode(shared, sizeof(shared), blob, "someone", DEVICE_ID, &creds));
    blob[40] = blob[40] == 'A' ? 'B' : 'A';
    TEST_ASSERT_FALSE(
        aka_sp_blob_decode(shared, sizeof(shared), blob, "listener", DEVICE_ID, &creds));
    TEST_ASSERT_FALSE(
        aka_sp_blob_decode(shared, sizeof(shared), "", "listener", DEVICE_ID, &creds));
    TEST_ASSERT_FALSE(
        aka_sp_blob_decode(shared, sizeof(shared), "AAAA", "listener", DEVICE_ID, &creds));
    char too_long[AKA_SP_BLOB_TEXT_MAX + 64];
    memset(too_long, 'A', sizeof(too_long) - 1);
    too_long[sizeof(too_long) - 1] = '\0';
    TEST_ASSERT_FALSE(
        aka_sp_blob_decode(shared, sizeof(shared), too_long, "listener", DEVICE_ID, &creds));
}

// ---------------- mercury ----------------

static void test_a_split_reply_is_put_together(void)
{
    aka_sp_mercury_t mercury = {0};
    aka_sp_mercury_message_t message;
    uint8_t first[256], second[256];
    const size_t a = sp_fake_mercury_packet(first, 7, 2, "hm://x/y", 200, "hello ", false);
    TEST_ASSERT_FALSE(aka_sp_mercury_take(&mercury, first, a, &message));
    const size_t b = sp_fake_mercury_packet(second, 7, 1, NULL, 0, "world", true);
    TEST_ASSERT_TRUE(aka_sp_mercury_take(&mercury, second, b, &message));
    TEST_ASSERT_EQUAL_UINT64(7, message.sequence);
    TEST_ASSERT_EQUAL_STRING("hm://x/y", message.uri);
    TEST_ASSERT_EQUAL(200, message.status);
    TEST_ASSERT_EQUAL(1, message.parts);
    TEST_ASSERT_EQUAL(11, message.part_len[0]);
    TEST_ASSERT_EQUAL_MEMORY("hello world", message.part[0], 11);
    aka_sp_mercury_reset(&mercury);
}

static void test_damaged_and_oversized_replies_are_dropped(void)
{
    aka_sp_mercury_t mercury = {0};
    aka_sp_mercury_message_t message;
    uint8_t packet[256];
    const size_t len = sp_fake_mercury_packet(packet, 9, 1, "hm://a", 200, "body", false);
    for (size_t cut = 0; cut < len; cut++) {
        uint8_t *part = malloc(cut + 1);
        memcpy(part, packet, cut);
        TEST_ASSERT_FALSE(aka_sp_mercury_take(&mercury, part, cut, &message));
        free(part);
    }
    // Piece after piece of one message, far past the limit.
    static uint8_t big[60000];
    bool delivered = false;
    size_t sent = 0;
    for (int i = 0; i < 8; i++) {
        const uint8_t head[] = {0, 8, 0, 0, 0, 0, 0, 0, 0, 3, 2, 0, 1, 0xea, 0x00};
        memcpy(big, head, sizeof(head));
        delivered |= aka_sp_mercury_take(&mercury, big, sizeof(head) + 0xea00, &message);
        sent += 0xea00;
        if (sent > AKA_SP_MERCURY_MAX) {
            break;
        }
    }
    TEST_ASSERT_FALSE(delivered);
    aka_sp_mercury_reset(&mercury);
}

// ---------------- metadata ----------------

static void test_the_best_vorbis_file_is_picked(void)
{
    uint8_t data[1024];
    const size_t len = sp_fake_track(data, sizeof(data), "A title", "An artist", "An album", 180000,
                                     NULL);
    aka_sp_meta_t meta;
    TEST_ASSERT_EQUAL(AKA_SP_META_OK, aka_sp_meta_read(data, len, false, "DE", &meta));
    TEST_ASSERT_EQUAL_STRING("A title", meta.title);
    TEST_ASSERT_EQUAL_STRING("An artist", meta.artist);
    TEST_ASSERT_EQUAL_STRING("An album", meta.album);
    TEST_ASSERT_EQUAL_UINT32(180000, meta.duration_ms);
    TEST_ASSERT_EQUAL(320, meta.kbps);
    TEST_ASSERT_EQUAL_UINT8(SP_FAKE_FILE_320, meta.file[0]);
    TEST_ASSERT_TRUE(meta.has_cover);
}

static void test_a_track_kept_from_the_country_is_unavailable(void)
{
    uint8_t data[1024];
    const size_t len = sp_fake_track(data, sizeof(data), "T", "A", "B", 1000,
                                     "DEFR"); // forbidden there
    aka_sp_meta_t meta;
    TEST_ASSERT_EQUAL(AKA_SP_META_UNAVAILABLE, aka_sp_meta_read(data, len, false, "FR", &meta));
    TEST_ASSERT_EQUAL(AKA_SP_META_OK, aka_sp_meta_read(data, len, false, "US", &meta));
    TEST_ASSERT_EQUAL(AKA_SP_META_DAMAGED, aka_sp_meta_read(data, len - 1, false, "US", &meta));
    TEST_ASSERT_EQUAL(AKA_SP_META_DAMAGED, aka_sp_meta_read(data, 0, false, "US", &meta));
}

// ---------------- remote control ----------------

static void test_a_load_frame_is_read(void)
{
    uint8_t data[2048];
    const size_t len = sp_fake_frame(data, sizeof(data), "the-app", AKA_SP_FRAME_LOAD,
                                     "this-player", 3, 1, 4500, AKA_SP_STATUS_PLAY);
    aka_sp_frame_t frame;
    TEST_ASSERT_TRUE(aka_sp_spirc_read(data, len, "this-player", &frame));
    TEST_ASSERT_TRUE(frame.for_us);
    TEST_ASSERT_EQUAL(AKA_SP_FRAME_LOAD, frame.type);
    TEST_ASSERT_EQUAL_UINT32(1, frame.index);
    TEST_ASSERT_EQUAL_UINT32(4500, frame.position_ms);
    TEST_ASSERT_EQUAL_STRING("spotify:album:made-up", frame.context);
    aka_sp_tracks_t tracks = {0};
    TEST_ASSERT_TRUE(aka_sp_tracks_take(&tracks, frame.state, frame.state_len));
    TEST_ASSERT_EQUAL(3, tracks.count);
    uint8_t gid[16];
    bool episode = true;
    TEST_ASSERT_TRUE(aka_sp_tracks_get(&tracks, 2, gid, &episode));
    TEST_ASSERT_FALSE(episode);
    TEST_ASSERT_EQUAL_UINT8(3, gid[0]);
    TEST_ASSERT_FALSE(aka_sp_tracks_get(&tracks, 3, gid, &episode));
    aka_sp_tracks_free(&tracks);
    // For another player, or our own: not for us.
    TEST_ASSERT_TRUE(aka_sp_spirc_read(data, len, "another", &frame));
    TEST_ASSERT_FALSE(frame.for_us);
    TEST_ASSERT_TRUE(aka_sp_spirc_read(data, len, "the-app", &frame));
    TEST_ASSERT_FALSE(frame.for_us);
}

static void test_random_bytes_do_no_harm(void)
{
    srand(20260);
    aka_sp_mercury_t mercury = {0};
    aka_sp_mercury_message_t message;
    for (int round = 0; round < 4000; round++) {
        const size_t len = (size_t)(rand() % 200);
        uint8_t *data = malloc(len + 1);
        for (size_t i = 0; i < len; i++) {
            data[i] = (uint8_t)(rand() % (round % 2 ? 256 : 24));
        }
        aka_sp_meta_t meta;
        aka_sp_frame_t frame;
        aka_sp_tracks_t tracks = {0};
        char text[32];
        (void)aka_sp_meta_read(data, len, round % 3 == 0, "DE", &meta);
        if (aka_sp_spirc_read(data, len, "me", &frame) && frame.state != NULL) {
            (void)aka_sp_tracks_take(&tracks, frame.state, frame.state_len);
        }
        if (aka_sp_tracks_take(&tracks, data, len)) {
            uint8_t gid[16];
            bool episode = false;
            for (size_t i = 0; i < tracks.count; i++) {
                (void)aka_sp_tracks_get(&tracks, i, gid, &episode);
            }
        }
        aka_sp_tracks_free(&tracks);
        (void)aka_sp_mercury_take(&mercury, data, len, &message);
        (void)aka_sp_form_value((const char *)data, len, "a", text, sizeof(text));
        (void)aka_sp_json_string((const char *)data, len, "a", 0, text, sizeof(text));
        free(data);
    }
    aka_sp_mercury_reset(&mercury);
}

// ---------------- volume ----------------

static void test_quieter_at_once_louder_step_by_step(void)
{
    aka_sp_volume_t v;
    aka_sp_volume_start(&v, 30);
    TEST_ASSERT_EQUAL(30, aka_sp_volume_shown(&v));
    TEST_ASSERT_EQUAL(10, aka_sp_volume_remote(&v, 10));
    TEST_ASSERT_EQUAL(-1, aka_sp_volume_remote(&v, 100));
    // Without sound it does not move, however long.
    TEST_ASSERT_EQUAL(-1, aka_sp_volume_step(&v, 10, false, 100000));
    TEST_ASSERT_EQUAL(-1, aka_sp_volume_step(&v, 10, true, 100050));
    TEST_ASSERT_EQUAL(11, aka_sp_volume_step(&v, 10, true, 100100));
    TEST_ASSERT_EQUAL(-1, aka_sp_volume_step(&v, 11, true, 100150));
    // A long gap still gives one step only.
    TEST_ASSERT_EQUAL(12, aka_sp_volume_step(&v, 11, true, 900000));
    TEST_ASSERT_EQUAL(30, aka_sp_volume_user(&v));
    // Set on the player: that is the user's level from now on.
    TEST_ASSERT_EQUAL(-1, aka_sp_volume_step(&v, 5, true, 900100));
    TEST_ASSERT_EQUAL(5, aka_sp_volume_user(&v));
    TEST_ASSERT_EQUAL(5, aka_sp_volume_shown(&v));
}

static void test_volume_to_the_wire_and_back(void)
{
    for (int level = 0; level <= 100; level++) {
        TEST_ASSERT_EQUAL(level, aka_sp_volume_from_wire(aka_sp_volume_to_wire(level)));
    }
    TEST_ASSERT_EQUAL(100, aka_sp_volume_from_wire(UINT32_MAX));
}

// ---------------- the cover ----------------

static void test_the_cover_is_dithered(void)
{
    static uint8_t gray[64 * 64];
    uint8_t bits[AKA_SP_COVER_BYTES];
    memset(gray, 0, sizeof(gray));
    aka_sp_cover_bits(gray, 64, 64, bits);
    for (int i = 0; i < AKA_SP_COVER_BYTES; i++) {
        TEST_ASSERT_EQUAL_HEX8(0xff, bits[i]);
    }
    memset(gray, 255, sizeof(gray));
    aka_sp_cover_bits(gray, 64, 64, bits);
    for (int i = 0; i < AKA_SP_COVER_BYTES; i++) {
        TEST_ASSERT_EQUAL_HEX8(0x00, bits[i]);
    }
    // The left half dark: the high bits of each row's first bytes.
    for (int y = 0; y < 64; y++) {
        memset(gray + y * 64, 0, 32);
    }
    aka_sp_cover_bits(gray, 64, 64, bits);
    TEST_ASSERT_EQUAL_HEX8(0xff, bits[0]);
    TEST_ASSERT_EQUAL_HEX8(0xff, bits[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00, bits[2]);
    TEST_ASSERT_EQUAL_HEX8(0x00, bits[3]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_base64_round_trip_and_rejects);
    RUN_TEST(test_form_values_are_decoded_and_bounded);
    RUN_TEST(test_json_reads_the_outer_object);
    RUN_TEST(test_the_credentials_blob_is_shown_as_stars);
    RUN_TEST(test_base62_ids);
    RUN_TEST(test_damaged_messages_are_refused);
    RUN_TEST(test_a_full_writer_says_so);
    RUN_TEST(test_diffie_hellman_matches_known_values);
    RUN_TEST(test_diffie_hellman_refuses_bad_peer_keys);
    RUN_TEST(test_shannon_round_trip_in_any_pieces);
    RUN_TEST(test_a_made_up_blob_opens);
    RUN_TEST(test_a_split_reply_is_put_together);
    RUN_TEST(test_damaged_and_oversized_replies_are_dropped);
    RUN_TEST(test_the_best_vorbis_file_is_picked);
    RUN_TEST(test_a_track_kept_from_the_country_is_unavailable);
    RUN_TEST(test_a_load_frame_is_read);
    RUN_TEST(test_random_bytes_do_no_harm);
    RUN_TEST(test_quieter_at_once_louder_step_by_step);
    RUN_TEST(test_volume_to_the_wire_and_back);
    RUN_TEST(test_the_cover_is_dithered);
    return UNITY_END();
}
