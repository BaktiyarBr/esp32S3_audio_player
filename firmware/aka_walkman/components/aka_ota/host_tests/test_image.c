// Sign and verify (the real tools/sign_image.py), and every way an install is
// refused. The slot is a buffer; OpenSSL stands in for PSA.
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_ota_files.h"
#include "unity.h"

#define IMAGE_BYTES (150 * 1024 + 37)
#define SLOT_BYTES (256 * 1024)
#define BUFFER_BYTES (16 * 1024)
#define PATH_BYTES 512
#define COMMAND_BYTES 2048

static char work[64];
static uint8_t image[IMAGE_BYTES];
static uint8_t buffer[BUFFER_BYTES];

typedef struct {
    uint8_t slot[SLOT_BYTES];
    int erases;
    int activations;
    int fail_write_at; // byte offset, -1: never
    const char *truncate_at_half; // the card goes while copying
    EVP_MD_CTX *hash;
    EVP_PKEY *key;
} fake_t;

static fake_t fake;

static void run(const char *format, const char *a, const char *b, const char *c)
{
    char command[COMMAND_BYTES];
    snprintf(command, sizeof(command), format, a, b, c);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, system(command), command);
}

static const char *path(const char *name)
{
    static char paths[4][PATH_BYTES];
    static int next;
    char *out = paths[next++ % 4];
    snprintf(out, PATH_BYTES, "%s/%s", work, name);
    return out;
}

static esp_err_t hash_start(void *ctx)
{
    (void)ctx;
    return EVP_DigestInit_ex(fake.hash, EVP_sha256(), NULL) == 1 ? ESP_OK : ESP_FAIL;
}

static esp_err_t hash_update(void *ctx, const void *data, size_t len)
{
    (void)ctx;
    return EVP_DigestUpdate(fake.hash, data, len) == 1 ? ESP_OK : ESP_FAIL;
}

static esp_err_t hash_finish(void *ctx, uint8_t digest[AKA_OTA_DIGEST_BYTES])
{
    (void)ctx;
    return EVP_DigestFinal_ex(fake.hash, digest, NULL) == 1 ? ESP_OK : ESP_FAIL;
}

static esp_err_t verify(void *ctx, const uint8_t digest[AKA_OTA_DIGEST_BYTES],
                        const uint8_t signature[AKA_OTA_RAW_SIG_BYTES])
{
    (void)ctx;
    ECDSA_SIG *sig = ECDSA_SIG_new();
    ECDSA_SIG_set0(sig, BN_bin2bn(signature, 32, NULL), BN_bin2bn(signature + 32, 32, NULL));
    unsigned char *der = NULL;
    const int der_len = i2d_ECDSA_SIG(sig, &der);
    EVP_PKEY_CTX *check = EVP_PKEY_CTX_new(fake.key, NULL);
    const bool good = EVP_PKEY_verify_init(check) == 1 &&
                      EVP_PKEY_verify(check, der, (size_t)der_len, digest,
                                      AKA_OTA_DIGEST_BYTES) == 1;
    EVP_PKEY_CTX_free(check);
    OPENSSL_free(der);
    ECDSA_SIG_free(sig);
    return good ? ESP_OK : ESP_FAIL;
}

static esp_err_t erase(void *ctx, uint32_t offset, uint32_t len)
{
    (void)ctx;
    TEST_ASSERT_TRUE(offset % 4096 == 0 && len % 4096 == 0 && offset + len <= SLOT_BYTES);
    memset(fake.slot + offset, 0xFF, len);
    fake.erases++;
    return ESP_OK;
}

static esp_err_t write_slot(void *ctx, uint32_t offset, const void *data, size_t len)
{
    (void)ctx;
    if (fake.fail_write_at >= 0 && offset + len > (size_t)fake.fail_write_at) {
        return ESP_FAIL;
    }
    memcpy(fake.slot + offset, data, len);
    return ESP_OK;
}

static esp_err_t read_slot(void *ctx, uint32_t offset, void *data, size_t len)
{
    (void)ctx;
    memcpy(data, fake.slot + offset, len);
    return ESP_OK;
}

static esp_err_t check_image(void *ctx)
{
    (void)ctx;
    return ESP_OK;
}

static esp_err_t activate(void *ctx)
{
    (void)ctx;
    fake.activations++;
    return ESP_OK;
}

static const aka_ota_target_t TARGET = {
    .hash_start = hash_start,
    .hash_update = hash_update,
    .hash_finish = hash_finish,
    .verify = verify,
    .slot_bytes = SLOT_BYTES,
    .erase = erase,
    .write = write_slot,
    .read = read_slot,
    .check_image = check_image,
    .activate = activate,
};

static void progress(void *ctx, int percent)
{
    (void)ctx;
    if (fake.truncate_at_half != NULL && percent >= 45) {
        TEST_ASSERT_EQUAL_INT(0, truncate(fake.truncate_at_half, 1000));
        fake.truncate_at_half = NULL;
    }
}

static aka_ota_result_t install(const char *running_version, bool force)
{
    const aka_ota_install_t job = {
        .target = &TARGET,
        .running_version = running_version,
        .force = force,
        .buffer = buffer,
        .buffer_bytes = sizeof(buffer),
        .progress = progress,
    };
    return aka_ota_files_install(path("update"), &job, NULL);
}

// An ESP32-S3 application image as far as sign_image.py looks into it.
static void write_image(const char *version)
{
    for (size_t i = 0; i < sizeof(image); i++) {
        image[i] = (uint8_t)(i * 7 + i / 251);
    }
    image[0] = 0xE9;
    image[12] = 9;
    image[13] = 0;
    memcpy(image + 32, (const uint8_t[]){0x32, 0x54, 0xCD, 0xAB}, 4);
    memset(image + 48, 0, 32);
    memcpy(image + 48, version, strlen(version));
    FILE *file = fopen(path("app.bin"), "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_size_t(sizeof(image), fwrite(image, 1, sizeof(image), file));
    fclose(file);
}

static void sign(const char *version, const char *extra)
{
    write_image(version);
    run("rm -rf '%s/update' && mkdir '%s/update'%s", work, work, "");
    char arguments[COMMAND_BYTES];
    snprintf(arguments, sizeof(arguments),
             "'%s/app.bin' '%s/keys/update_test_key.pem' -o '%s/update/aka_walkman.bin' %s", work,
             work, work, extra);
    run("'%s' '%s/tools/sign_image.py' %s >/dev/null 2>&1", AKA_PYTHON, AKA_PROJECT_DIR,
        arguments);
}

static void flip(const char *name, long at)
{
    FILE *file = fopen(path(name), "r+b");
    TEST_ASSERT_NOT_NULL(file);
    fseek(file, at, SEEK_SET);
    const int byte = fgetc(file);
    fseek(file, at, SEEK_SET);
    fputc(byte ^ 1, file);
    fclose(file);
}

static bool exists(const char *name)
{
    struct stat info;
    return stat(path(name), &info) == 0;
}

static void assert_refused(aka_ota_result_t expected, aka_ota_result_t got)
{
    TEST_ASSERT_EQUAL_STRING(aka_ota_result_text(expected), aka_ota_result_text(got));
    TEST_ASSERT_EQUAL_INT(0, fake.activations);
}

void setUp(void)
{
    fake.erases = 0;
    fake.activations = 0;
    fake.fail_write_at = -1;
    fake.truncate_at_half = NULL;
}

void tearDown(void) {}

// E-1: the signed image verifies; with one byte flipped it does not.
static void sign_then_verify(void)
{
    sign("0.0.2", "");
    TEST_ASSERT_EQUAL_INT(AKA_OTA_OK, install("0.0.1", false));
    TEST_ASSERT_EQUAL_INT(1, fake.activations);
    TEST_ASSERT_EQUAL_MEMORY(image, fake.slot, sizeof(image));
    TEST_ASSERT_TRUE(exists("update/aka_walkman.bin.done"));
    TEST_ASSERT_TRUE(exists("update/aka_walkman.sig.done"));
    TEST_ASSERT_FALSE(exists("update/aka_walkman.bin"));
    TEST_ASSERT_FALSE(exists("update/aka_walkman.sig"));

    setUp();
    sign("0.0.2", "");
    flip("update/aka_walkman.bin", IMAGE_BYTES / 2);
    assert_refused(AKA_OTA_SIG_INVALID, install("0.0.1", false));
    TEST_ASSERT_EQUAL_INT(0, fake.erases);
    TEST_ASSERT_TRUE(exists("update/aka_walkman.bin"));
}

static void any_changed_byte_of_the_sig_is_refused(void)
{
    const long places[] = {0, 9, 25, 56, AKA_OTA_HEADER_BYTES, AKA_OTA_SIG_BYTES - 1};
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        sign("0.0.2", "");
        flip("update/aka_walkman.sig", places[i]);
        const aka_ota_result_t got = install("0.0.1", false);
        // A changed size field is noticed before the signature is.
        TEST_ASSERT_TRUE(got == AKA_OTA_SIG_INVALID || got == AKA_OTA_SIZE_MISMATCH);
        TEST_ASSERT_EQUAL_INT(0, fake.activations);
        TEST_ASSERT_EQUAL_INT(0, fake.erases);
    }
}

// E-9: no .sig, or one of the wrong length.
static void signature_missing(void)
{
    sign("0.0.2", "");
    TEST_ASSERT_EQUAL_INT(0, truncate(path("update/aka_walkman.sig"), AKA_OTA_SIG_BYTES - 1));
    assert_refused(AKA_OTA_SIG_MISSING, install("0.0.1", false));
    run("printf xx >> '%s/update/aka_walkman.sig'%s%s", work, "", "");
    assert_refused(AKA_OTA_SIG_MISSING, install("0.0.1", false));
    TEST_ASSERT_EQUAL_INT(0, remove(path("update/aka_walkman.sig")));
    assert_refused(AKA_OTA_SIG_MISSING, install("0.0.1", false));
    TEST_ASSERT_EQUAL_STRING("signature missing", aka_ota_result_text(AKA_OTA_SIG_MISSING));
    TEST_ASSERT_EQUAL_INT(0, fake.erases);
}

// E-9: a properly signed image for another board.
static void board_mismatch(void)
{
    sign("0.0.2", "--board other_board");
    assert_refused(AKA_OTA_BOARD_MISMATCH, install("0.0.1", false));
    TEST_ASSERT_EQUAL_STRING("board mismatch", aka_ota_result_text(AKA_OTA_BOARD_MISMATCH));
    TEST_ASSERT_EQUAL_INT(0, fake.erases);
}

static void version_must_be_newer_unless_forced(void)
{
    sign("0.0.1", "");
    assert_refused(AKA_OTA_NOT_NEWER, install("0.0.2", false));
    assert_refused(AKA_OTA_NOT_NEWER, install("0.0.1", false));
    TEST_ASSERT_EQUAL_INT(0, fake.erases);
    TEST_ASSERT_EQUAL_INT(AKA_OTA_OK, install("0.0.2", true));
    TEST_ASSERT_EQUAL_INT(1, fake.activations);
}

static void version_order(void)
{
    TEST_ASSERT_TRUE(aka_ota_version_newer("0.0.2", "0.0.1"));
    TEST_ASSERT_TRUE(aka_ota_version_newer("0.10.0", "0.9.9"));
    TEST_ASSERT_TRUE(aka_ota_version_newer("v1.0", "0.9.9"));
    TEST_ASSERT_TRUE(aka_ota_version_newer("1.0.1", "v1.0-12-gabc123"));
    TEST_ASSERT_FALSE(aka_ota_version_newer("1.0", "1.0.0"));
    TEST_ASSERT_FALSE(aka_ota_version_newer("0.9.9", "1.0.0"));
    // A development build (git hash) is older than any release.
    TEST_ASSERT_TRUE(aka_ota_version_newer("0.0.1", "343c78f-dirty"));
    TEST_ASSERT_TRUE(aka_ota_version_newer("0.0.1", "343c78f"));
    TEST_ASSERT_FALSE(aka_ota_version_newer("343c78f", "0.0.1"));
    TEST_ASSERT_FALSE(aka_ota_version_newer("1", "0.0.1"));
    TEST_ASSERT_FALSE(aka_ota_version_newer("1.2.3.4", "0.0.1"));
}

static void only_a_plain_version_is_a_release(void)
{
    TEST_ASSERT_TRUE(aka_ota_version_is_release("0.0.1"));
    TEST_ASSERT_TRUE(aka_ota_version_is_release("v1.2"));
    TEST_ASSERT_FALSE(aka_ota_version_is_release("343c78f"));
    TEST_ASSERT_FALSE(aka_ota_version_is_release("db3cdd5-dirty"));
    TEST_ASSERT_FALSE(aka_ota_version_is_release("v1.0-3-gabc1234"));
    TEST_ASSERT_FALSE(aka_ota_version_is_release("1.0.0-dirty"));
    TEST_ASSERT_FALSE(aka_ota_version_is_release("1"));
    TEST_ASSERT_FALSE(aka_ota_version_is_release(""));
}

static void card_removed_while_copying(void)
{
    sign("0.0.2", "");
    fake.truncate_at_half = path("update/aka_walkman.bin");
    assert_refused(AKA_OTA_READ_ERROR, install("0.0.1", false));
}

// A flash that stops taking data, as when the power goes: never activated.
static void nothing_boots_after_a_broken_write(void)
{
    sign("0.0.2", "");
    fake.fail_write_at = IMAGE_BYTES / 2;
    assert_refused(AKA_OTA_FLASH_ERROR, install("0.0.1", false));
    TEST_ASSERT_TRUE(exists("update/aka_walkman.bin"));
}

static void no_file_and_wrong_size(void)
{
    sign("0.0.2", "");
    run("printf x >> '%s/update/aka_walkman.bin'%s%s", work, "", "");
    assert_refused(AKA_OTA_SIZE_MISMATCH, install("0.0.1", false));
    TEST_ASSERT_EQUAL_INT(0, remove(path("update/aka_walkman.bin")));
    assert_refused(AKA_OTA_NO_FILE, install("0.0.1", false));
    TEST_ASSERT_FALSE(aka_ota_files_present(path("update")));
}

int main(void)
{
    snprintf(work, sizeof(work), "aka_ota_XXXXXX");
    if (mkdtemp(work) == NULL) {
        return 1;
    }
    UNITY_BEGIN();
    char command[COMMAND_BYTES];
    snprintf(command, sizeof(command), "bash '%s/tools/make_test_key.sh' '%s/keys' 2>/dev/null",
             AKA_PROJECT_DIR, work);
    if (system(command) != 0) {
        return 1;
    }
    FILE *pem = fopen(path("keys/update_pub.pem"), "r");
    fake.key = pem != NULL ? PEM_read_PUBKEY(pem, NULL, NULL, NULL) : NULL;
    fake.hash = EVP_MD_CTX_new();
    if (fake.key == NULL || fake.hash == NULL) {
        return 1;
    }
    fclose(pem);
    RUN_TEST(sign_then_verify);
    RUN_TEST(any_changed_byte_of_the_sig_is_refused);
    RUN_TEST(signature_missing);
    RUN_TEST(board_mismatch);
    RUN_TEST(version_must_be_newer_unless_forced);
    RUN_TEST(version_order);
    RUN_TEST(only_a_plain_version_is_a_release);
    RUN_TEST(card_removed_while_copying);
    RUN_TEST(nothing_boots_after_a_broken_write);
    RUN_TEST(no_file_and_wrong_size);
    EVP_PKEY_free(fake.key);
    EVP_MD_CTX_free(fake.hash);
    run("rm -rf '%s'%s%s", work, "", "");
    return UNITY_END();
}
