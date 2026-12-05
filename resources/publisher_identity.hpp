// Build scripts select the local publisher input when available.
#define WAYMARK_PUBLIC_REPOSITORY "mcekinci/Waymark"
#ifdef WAYMARK_PRIVATE_IDENTITY
#include "publisher_private.hpp"
#else
#define WAYMARK_PUBLISHER_TEXT L"mcekinci"
#endif
