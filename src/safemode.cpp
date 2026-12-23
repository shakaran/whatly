#include "safemode.h"

#include <cstring>

namespace {
bool g_on = false;
}

namespace SafeMode {

void initFromArgs(int argc, char *argv[]) {
  for (int i = 1; i < argc; ++i)
    if (std::strcmp(argv[i], "--safe-mode") == 0)
      g_on = true;
}

bool isOn() { return g_on; }

void setOnForTesting(bool on) { g_on = on; }

} // namespace SafeMode
