// Who may connect, what is stored about a device, and what forgetting leaves
// (ticket 030, FR-2: only a passkey pairing gets access and changes the list).
#include "aka_ble_policy.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static const aka_ble_addr_t OWNER = {.type = 0, .val = {1, 2, 3, 4, 5, 6}};
static const aka_ble_addr_t STRANGER = {.type = 1, .val = {9, 8, 7, 6, 5, 0xC0}};
static const aka_ble_addr_t NOBODY = {.type = 0, .val = {0}};

static aka_ble_bonds_t only_the_owner(void)
{
    return aka_ble_bonds_add((aka_ble_bonds_t){0}, &OWNER, NULL, NULL);
}

static const aka_ble_link_t NEW_PAIRING = {
    .succeeded = true, .encrypted = true, .authenticated = true, .pairing = true};
static const aka_ble_link_t RECONNECT = {
    .succeeded = true, .encrypted = true, .authenticated = true};

static aka_ble_verdict_t verdict(const aka_ble_addr_t *peer, aka_ble_link_t link)
{
    const aka_ble_bonds_t list = only_the_owner();
    return aka_ble_policy_link(&list, peer, &link);
}

static void test_a_typed_passkey_pairs_a_new_device(void)
{
    TEST_ASSERT_EQUAL(AKA_BLE_LINK_PAIRED, verdict(&STRANGER, NEW_PAIRING));
}

static void test_a_saved_device_comes_back_and_a_forgotten_one_does_not(void)
{
    TEST_ASSERT_EQUAL(AKA_BLE_LINK_SECURED, verdict(&OWNER, RECONNECT));
    TEST_ASSERT_EQUAL(AKA_BLE_LINK_UNLISTED, verdict(&STRANGER, RECONNECT));
}

static void test_without_a_passkey_there_is_no_access(void)
{
    aka_ble_link_t just_works = NEW_PAIRING;
    just_works.authenticated = false;
    TEST_ASSERT_EQUAL(AKA_BLE_LINK_REFUSED, verdict(&STRANGER, just_works));
    // Also not under a saved device's address.
    TEST_ASSERT_EQUAL(AKA_BLE_LINK_REFUSED, verdict(&OWNER, just_works));

    aka_ble_link_t plain = RECONNECT;
    plain.encrypted = false;
    TEST_ASSERT_EQUAL(AKA_BLE_LINK_REFUSED, verdict(&OWNER, plain));

    aka_ble_link_t failed = RECONNECT;
    failed.succeeded = false;
    TEST_ASSERT_EQUAL(AKA_BLE_LINK_REFUSED, verdict(&OWNER, failed));
}

static void test_the_all_zero_address_gets_nothing(void)
{
    TEST_ASSERT_TRUE(aka_ble_addr_is_nobody(&NOBODY));
    TEST_ASSERT_FALSE(aka_ble_addr_is_nobody(&OWNER));
    TEST_ASSERT_EQUAL(AKA_BLE_LINK_REFUSED, verdict(&NOBODY, NEW_PAIRING));
    TEST_ASSERT_FALSE(aka_ble_policy_store(AKA_BLE_RECORD_KEY, &NOBODY, true, NULL));
}

static void test_keys_are_stored_only_after_a_passkey(void)
{
    TEST_ASSERT_TRUE(aka_ble_policy_store(AKA_BLE_RECORD_KEY, &STRANGER, true, NULL));
    TEST_ASSERT_FALSE(aka_ble_policy_store(AKA_BLE_RECORD_KEY, &STRANGER, false, NULL));
    TEST_ASSERT_FALSE(aka_ble_policy_store(AKA_BLE_RECORD_KEY, &OWNER, false, NULL));
}

static void test_only_the_trusted_device_changes_its_own_data(void)
{
    // A connection that is not trusted writes nothing, whatever address it has.
    TEST_ASSERT_FALSE(aka_ble_policy_store(AKA_BLE_RECORD_PEER_DATA, &OWNER, false, NULL));
    // A trusted one writes about itself only.
    TEST_ASSERT_TRUE(aka_ble_policy_store(AKA_BLE_RECORD_PEER_DATA, &OWNER, false, &OWNER));
    TEST_ASSERT_FALSE(aka_ble_policy_store(AKA_BLE_RECORD_PEER_DATA, &OWNER, false, &STRANGER));
    TEST_ASSERT_FALSE(aka_ble_policy_store(AKA_BLE_RECORD_ADDRESS, &OWNER, false, &OWNER));
    TEST_ASSERT_TRUE(aka_ble_policy_store(AKA_BLE_RECORD_OWN, &NOBODY, false, NULL));
}

static void test_only_the_trusted_device_deletes_its_own_records(void)
{
    // Not with a saved device's address, and not with the all-zero one, which
    // NimBLE reads as any device.
    TEST_ASSERT_FALSE(aka_ble_policy_delete(AKA_BLE_RECORD_PEER_DATA, &OWNER, NULL));
    TEST_ASSERT_FALSE(aka_ble_policy_delete(AKA_BLE_RECORD_PEER_DATA, &NOBODY, &STRANGER));
    TEST_ASSERT_FALSE(aka_ble_policy_delete(AKA_BLE_RECORD_KEY, &OWNER, &STRANGER));
    TEST_ASSERT_TRUE(aka_ble_policy_delete(AKA_BLE_RECORD_PEER_DATA, &OWNER, &OWNER));
    TEST_ASSERT_TRUE(aka_ble_policy_delete(AKA_BLE_RECORD_OWN, &NOBODY, NULL));
}

static void test_only_keys_push_out_the_oldest_device(void)
{
    const aka_ble_bonds_t list = only_the_owner();
    aka_ble_addr_t oldest = {0};

    TEST_ASSERT_TRUE(aka_ble_policy_evict(AKA_BLE_RECORD_KEY, &list, &oldest));
    TEST_ASSERT_TRUE(aka_ble_addr_equal(&oldest, &OWNER));
    TEST_ASSERT_FALSE(aka_ble_policy_evict(AKA_BLE_RECORD_PEER_DATA, &list, &oldest));
    TEST_ASSERT_FALSE(aka_ble_policy_evict(AKA_BLE_RECORD_ADDRESS, &list, &oldest));

    const aka_ble_bonds_t none = {0};
    TEST_ASSERT_FALSE(aka_ble_policy_evict(AKA_BLE_RECORD_KEY, &none, &oldest));
}

static void test_a_listed_device_without_keys_leaves_the_list(void)
{
    const aka_ble_bonds_t list =
        aka_ble_bonds_add(only_the_owner(), &STRANGER, NULL, NULL);

    const aka_ble_bonds_t kept = aka_ble_policy_with_keys(&list, &STRANGER, 1);

    TEST_ASSERT_EQUAL(1, kept.count);
    TEST_ASSERT_TRUE(aka_ble_addr_equal(&kept.addr[0], &STRANGER));
    TEST_ASSERT_EQUAL(0, aka_ble_policy_with_keys(&list, NULL, 0).count);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_typed_passkey_pairs_a_new_device);
    RUN_TEST(test_a_saved_device_comes_back_and_a_forgotten_one_does_not);
    RUN_TEST(test_without_a_passkey_there_is_no_access);
    RUN_TEST(test_the_all_zero_address_gets_nothing);
    RUN_TEST(test_keys_are_stored_only_after_a_passkey);
    RUN_TEST(test_only_the_trusted_device_changes_its_own_data);
    RUN_TEST(test_only_the_trusted_device_deletes_its_own_records);
    RUN_TEST(test_only_keys_push_out_the_oldest_device);
    RUN_TEST(test_a_listed_device_without_keys_leaves_the_list);
    return UNITY_END();
}
