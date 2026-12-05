#include "recovery_store.hpp"
int main(){startup_recovery::Store store(L"",{});startup_recovery::StoreSnapshot output;return store.load(output).ok?1:0;}
