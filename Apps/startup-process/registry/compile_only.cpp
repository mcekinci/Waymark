#include <windows.h>
#include "startup_registry.hpp"
int main(){auto p=&startup_registry::enumerate;return p?0:1;}
