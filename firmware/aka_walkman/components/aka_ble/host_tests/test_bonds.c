// Paired devices and what is advertised (ticket 030, FR-2, FR-3).
#include <string.h>

#include "aka_ble_adv.h"
#include "aka_ble_bonds.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static aka_ble_addr_t device(int n)
{
    return (aka_ble_addr_t){.type = (uint8_t)(n % 2), .val = {(uint8_t)n, 2, 3, 4, 5, 0xC0}};
}

static aka_ble_bonds_t paired(int count)
{
    aka_ble_bonds_t bonds = {0};
    for (int i = 1; i <= count; i++) {
        const aka_ble_addr_t addr = device(i);
        bonds = aka_ble_bonds_add(bonds, &addr, NULL, NULL);
    }
    return bonds;
}

static bool has(const aka_ble_bonds_t *bonds, int n)
{
    const aka_ble_addr_t addr = device(n);
    return aka_ble_bonds_find(bonds, &addr) >= 0;
}

static void test_ninth_bond_replaces_the_oldest(void)
{
    const aka_ble_bonds_t eight = paired(8);
    const aka_ble_addr_t ninth = device(9);
    aka_ble_addr_t evicted = {0};
    bool did_evict = false;

    const aka_ble_bonds_t after = aka_ble_bonds_add(eight, &ninth, &evicted, &did_evict);

    TEST_ASSERT_TRUE(did_evict);
    const aka_ble_addr_t first = device(1);
    TEST_ASSERT_TRUE(aka_ble_addr_equal(&evicted, &first));
    TEST_ASSERT_EQUAL(AKA_BLE_BONDS_MAX, after.count);
    TEST_ASSERT_FALSE(has(&after, 1));
    for (int i = 2; i <= 9; i++) {
        TEST_ASSERT_TRUE(has(&after, i));
    }
}

static void test_pairing_again_makes_the_entry_newest_and_drops_nothing(void)
{
    const aka_ble_addr_t again = device(1);
    bool did_evict = true;

    const aka_ble_bonds_t after = aka_ble_bonds_add(paired(8), &again, NULL, &did_evict);

    TEST_ASSERT_FALSE(did_evict);
    TEST_ASSERT_EQUAL(8, after.count);
    TEST_ASSERT_TRUE(aka_ble_addr_equal(&after.addr[7], &again));
}

static void test_forget_one_and_all(void)
{
    const aka_ble_addr_t third = device(3);
    aka_ble_bonds_t bonds = aka_ble_bonds_remove(paired(8), &third);

    TEST_ASSERT_EQUAL(7, bonds.count);
    TEST_ASSERT_FALSE(has(&bonds, 3));
    TEST_ASSERT_TRUE(has(&bonds, 4));
    TEST_ASSERT_EQUAL(7, aka_ble_bonds_remove(bonds, &third).count); // not there

    while (bonds.count > 0) {
        bonds = aka_ble_bonds_remove(bonds, &bonds.addr[0]);
    }
    char text[AKA_BLE_BONDS_TEXT_BYTES];
    aka_ble_bonds_format(&bonds, text);
    TEST_ASSERT_EQUAL_STRING("", text);
    TEST_ASSERT_EQUAL(0, aka_ble_bonds_parse(text).count);
}

static void test_stored_form_keeps_the_order(void)
{
    const aka_ble_bonds_t bonds = paired(8);
    char text[AKA_BLE_BONDS_TEXT_BYTES];

    aka_ble_bonds_format(&bonds, text);
    const aka_ble_bonds_t read = aka_ble_bonds_parse(text);

    TEST_ASSERT_EQUAL(AKA_BLE_BONDS_TEXT_BYTES - 1, strlen(text));
    TEST_ASSERT_EQUAL(8, read.count);
    for (int i = 0; i < 8; i++) {
        TEST_ASSERT_TRUE(aka_ble_addr_equal(&bonds.addr[i], &read.addr[i]));
    }
}

static void test_damaged_entries_are_left_out(void)
{
    const aka_ble_bonds_t read =
        aka_ble_bonds_parse("1c00504030201,zz,2c00504030201,1c0050403020,1c00504030201,,");

    TEST_ASSERT_EQUAL(1, read.count);
    char text[AKA_BLE_ADDR_TEXT_BYTES];
    aka_ble_addr_format(&read.addr[0], text);
    TEST_ASSERT_EQUAL_STRING("C0:05:04:03:02:01", text);
    TEST_ASSERT_EQUAL(1, read.addr[0].type);
}

static void test_directed_for_10_s_at_the_last_device_then_open(void)
{
    const aka_ble_bonds_t bonds = paired(3);
    const aka_ble_addr_t last = device(2);

    const aka_ble_adv_t first = aka_ble_adv_first(&bonds, &last);

    TEST_ASSERT_TRUE(first.directed);
    TEST_ASSERT_TRUE(aka_ble_addr_equal(&first.peer, &last));
    TEST_ASSERT_EQUAL(10000, first.duration_ms);
    const aka_ble_adv_t next = aka_ble_adv_next();
    TEST_ASSERT_FALSE(next.directed);
    TEST_ASSERT_EQUAL(0, next.duration_ms);
}

static void test_a_forgotten_last_device_gives_way_to_the_newest_bond(void)
{
    const aka_ble_bonds_t bonds = paired(3);
    const aka_ble_addr_t gone = device(7);
    const aka_ble_addr_t newest = device(3);

    const aka_ble_adv_t after_forget = aka_ble_adv_first(&bonds, &gone);
    const aka_ble_adv_t unknown = aka_ble_adv_first(&bonds, NULL);

    TEST_ASSERT_TRUE(aka_ble_addr_equal(&after_forget.peer, &newest));
    TEST_ASSERT_TRUE(aka_ble_addr_equal(&unknown.peer, &newest));
}

static void test_without_bonds_it_is_open_at_once(void)
{
    const aka_ble_bonds_t none = {0};
    const aka_ble_addr_t last = device(1);

    const aka_ble_adv_t first = aka_ble_adv_first(&none, &last);

    TEST_ASSERT_FALSE(first.directed);
    TEST_ASSERT_EQUAL(0, first.duration_ms);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ninth_bond_replaces_the_oldest);
    RUN_TEST(test_pairing_again_makes_the_entry_newest_and_drops_nothing);
    RUN_TEST(test_forget_one_and_all);
    RUN_TEST(test_stored_form_keeps_the_order);
    RUN_TEST(test_damaged_entries_are_left_out);
    RUN_TEST(test_directed_for_10_s_at_the_last_device_then_open);
    RUN_TEST(test_a_forgotten_last_device_gives_way_to_the_newest_bond);
    RUN_TEST(test_without_bonds_it_is_open_at_once);
    return UNITY_END();
}
