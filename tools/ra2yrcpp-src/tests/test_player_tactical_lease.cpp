#include "../src/player_tactical_lease.hpp"
#include <cassert>
#include <iostream>

int main() {
    nxplayer::Lease lease;
    assert(!lease.active(100,1,0));
    lease.grant(100,500,1000);
    assert(lease.active(100,500,1000));
    assert(lease.active(100,700,5999));
    assert(!lease.active(100,700,6000));
    assert(!lease.active(101,700,1500));
    assert(!lease.active(100,499,1500));
    lease.grant(100,700,5900);
    assert(lease.active(100,710,6000));
    lease.clear();assert(!lease.active(100,710,6000));
    lease.grant(100,800,0xfffffff0u);
    assert(lease.active(100,810,16));
    assert(!lease.active(100,810,0x2000));
    std::cout << "PASS player tactical lease: default denied, identity, rewind, expiry, renewal, release, tick wrap\n";
}
