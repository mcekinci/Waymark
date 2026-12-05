#include <windows.h>
#include "startup_tasks.hpp"
int main(){auto p=&startup_tasks::enumerate;return p?0:1;}
