// aka_ota_target_t on the board: the slot through esp_partition, SHA-256 and
// ECDSA P-256 through PSA with the key compiled into the firmware.
#include "aka_ota_flash.h"
#include "aka_ota_pubkey.h" // generated from keys/update_pub.pem
#include "aka_ota_verify.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "psa/crypto.h"

#define KEY_BITS 256

static const char *TAG = "ota";

// One install at a time (aka_ota_sd.c), so one hash and one slot are enough.
static psa_hash_operation_t hash;
static const esp_partition_t *slot_partition;
static int slot_index;
static int keep_index;

static esp_err_t logged(esp_err_t err, const char *what)
{
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
    return err;
}

static esp_err_t from_psa(psa_status_t status, const char *what)
{
    if (status != PSA_SUCCESS) {
        ESP_LOGE(TAG, "%s psa=%d", what, (int)status);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t hash_start(void *ctx)
{
    (void)ctx;
    (void)psa_hash_abort(&hash); // left over from a pass that failed
    hash = psa_hash_operation_init();
#if CONFIG_AKA_OTA_SERIAL_PUT
    aka_ota_diag_hash_start();
#endif
    esp_err_t err = from_psa(psa_crypto_init(), "crypto init");
    return err != ESP_OK ? err : from_psa(psa_hash_setup(&hash, PSA_ALG_SHA_256), "sha256");
}

static esp_err_t hash_update(void *ctx, const void *data, size_t len)
{
    (void)ctx;
#if CONFIG_AKA_OTA_SERIAL_PUT
    aka_ota_diag_hash_update(data, len);
#endif
    return from_psa(psa_hash_update(&hash, data, len), "sha256");
}

static esp_err_t hash_finish(void *ctx, uint8_t digest[AKA_OTA_DIGEST_BYTES])
{
    (void)ctx;
    size_t len = 0;
    return from_psa(psa_hash_finish(&hash, digest, AKA_OTA_DIGEST_BYTES, &len), "sha256");
}

psa_status_t aka_ota_verify_digest(const uint8_t *point, size_t point_len,
                                   const uint8_t digest[AKA_OTA_DIGEST_BYTES],
                                   const uint8_t signature[AKA_OTA_RAW_SIG_BYTES])
{
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attributes, KEY_BITS);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_VERIFY_HASH);
    psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
    psa_key_id_t key = PSA_KEY_ID_NULL;
    psa_status_t status = psa_import_key(&attributes, point, point_len, &key);
    if (status != PSA_SUCCESS) {
        return status;
    }
    status = psa_verify_hash(key, PSA_ALG_ECDSA(PSA_ALG_SHA_256), digest, AKA_OTA_DIGEST_BYTES,
                             signature, AKA_OTA_RAW_SIG_BYTES);
    (void)psa_destroy_key(key);
    return status;
}

static esp_err_t verify(void *ctx, const uint8_t digest[AKA_OTA_DIGEST_BYTES],
                        const uint8_t signature[AKA_OTA_RAW_SIG_BYTES])
{
    (void)ctx;
    const psa_status_t status =
        aka_ota_verify_digest(AKA_OTA_PUBKEY, sizeof(AKA_OTA_PUBKEY), digest, signature);
    if (status == PSA_SUCCESS) {
        return ESP_OK;
    }
    // Tells a bad signature (-149) from a fault of the check itself, and the
    // start of the hash can be compared with the file's on a computer.
    ESP_LOGE(TAG, "verify psa=%d digest=%02x%02x%02x%02x%02x%02x%02x%02x", (int)status,
             digest[0], digest[1], digest[2], digest[3], digest[4], digest[5], digest[6],
             digest[7]);
#if CONFIG_AKA_OTA_SERIAL_PUT
    aka_ota_diag_refused(AKA_OTA_PUBKEY, sizeof(AKA_OTA_PUBKEY), digest, signature);
#endif
    return ESP_ERR_INVALID_CRC;
}

static esp_err_t erase_slot(void *ctx, uint32_t offset, uint32_t len)
{
    (void)ctx;
    return logged(esp_partition_erase_range(slot_partition, offset, len), "erase");
}

static esp_err_t write_slot(void *ctx, uint32_t offset, const void *data, size_t len)
{
    (void)ctx;
    return logged(esp_partition_write(slot_partition, offset, data, len), "write");
}

static esp_err_t read_back(void *ctx, uint32_t offset, void *data, size_t len)
{
    (void)ctx;
    return logged(esp_partition_read(slot_partition, offset, data, len), "read back");
}

static esp_err_t check_image(void *ctx)
{
    (void)ctx;
    const esp_partition_pos_t position = {.offset = slot_partition->address,
                                          .size = slot_partition->size};
    esp_image_metadata_t metadata;
    return logged(esp_image_verify(ESP_IMAGE_VERIFY, &position, &metadata), "image check");
}

static esp_err_t activate(void *ctx)
{
    (void)ctx;
    aka_otadata_t data;
    esp_err_t err = logged(aka_ota_flash_read_otadata(&data), "otadata");
    if (err != ESP_OK) {
        return err;
    }
    const aka_otadata_changes_t changes = aka_otadata_activate(&data, slot_index, keep_index);
    return logged(aka_ota_flash_write_otadata(&changes), "otadata write");
}

bool aka_ota_flash_slot_loadable(int slot)
{
    const esp_partition_t *partition = aka_ota_flash_slot(slot);
    if (partition == NULL) {
        return false;
    }
    const esp_partition_pos_t position = {.offset = partition->address, .size = partition->size};
    esp_image_metadata_t metadata;
    return esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &position, &metadata) == ESP_OK;
}

aka_ota_target_t aka_ota_flash_target(int slot, int keep)
{
    slot_index = slot;
    keep_index = keep;
    slot_partition = aka_ota_flash_slot(slot);
    return (aka_ota_target_t){
        .hash_start = hash_start,
        .hash_update = hash_update,
        .hash_finish = hash_finish,
        .verify = verify,
        .slot_bytes = slot_partition != NULL ? slot_partition->size : 0,
        .erase = erase_slot,
        .write = write_slot,
        .read = read_back,
        .check_image = check_image,
        .activate = activate,
    };
}
