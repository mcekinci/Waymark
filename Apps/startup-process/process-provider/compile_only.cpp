#include <windows.h>
#include "process_provider.hpp"
int main(){auto reader=&process_provider::capture;return reader?0:1;}
