// Host test runner: golden vectors of ANetCore v0.16.2 and round trips.
#include <cstdio>

#include "testutil.h"

void run_crypto_tests();
void run_identity_tests();
void run_seal_tests();
void run_access_tests();
void run_grant_v2_tests();
void run_relay_tests();
void run_node_tests();

int main() {
    run_crypto_tests();
    run_identity_tests();
    run_seal_tests();
    run_access_tests();
    run_grant_v2_tests();
    run_relay_tests();
    run_node_tests();
    printf("anetlite host tests: %d checks, %d failures\n", t::g_checks, t::g_failures);
    return t::g_failures ? 1 : 0;
}
