#include <windows.h>
#include "startup_folders.hpp"
int main(){auto p=&startup_folders::enumerate;return p?0:1;}
