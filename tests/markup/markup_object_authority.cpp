#include "engine/livepatch/StudioObjectAuthority.h"
#include <cstdlib>
#include <iostream>
#include <type_traits>
using aiverse::livepatch::StudioObjectAuthority;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"Studio Object authority check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
static_assert(!std::is_copy_constructible_v<StudioObjectAuthority>);
static_assert(!std::is_move_constructible_v<StudioObjectAuthority>);
int main() {
    StudioObjectAuthority authority;
    int first=0,other=0;
    check(!authority.locked());
    check(!authority.acquire(nullptr,0,true));
    check(!authority.acquire(&first,7,false));
    check(!authority.permits(&first,7,true));
    check(authority.acquire(&first,7,true));
    check(authority.locked());
    check(!authority.acquire(&first,7,true));
    check(!authority.acquire(&other,7,true));
    check(authority.permits(&first,7,true));
    check(!authority.permits(&first,7,false));
    check(!authority.permits(&first,8,true));
    check(!authority.permits(&other,7,true));
    check(!authority.release(&first,7,false));
    check(!authority.release(&other,7,true));
    check(!authority.release(&first,8,true));
    check(authority.locked());
    check(authority.release(&first,7,true));
    check(!authority.locked());
    check(!authority.release(&first,7,true));
    check(authority.acquire(&other,0,true));
    check(authority.permits(&other,0,true));
    check(!authority.permits(&first,0,true));
    check(authority.release(&other,0,true));
    std::cout<<"Studio Object authority: "<<count<<" checks passed\n";
}
