#include <windows.h>
#include "startup_registry_actions.hpp"
int main(){auto apply=&startup_registry_actions::apply;auto undo=&startup_registry_actions::undo;return apply&&undo?0:1;}
