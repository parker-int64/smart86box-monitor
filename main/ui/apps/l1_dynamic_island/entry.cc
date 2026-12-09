/* Build wrapper: the upstream app exposes its singleton through
 * MCUI_EXAMPLE_ENTRY_FN, so every ported app gets its own symbol in this
 * multi-app firmware instead of colliding on GetExampleApp(). */
#define MCUI_EXAMPLE_ENTRY_FN GetL1DynamicIslandApp
#include "app.cc"
