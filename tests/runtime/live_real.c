/* With the real runtime there is no allocation counter; ASan still checks memory. */
#include "stub_runtime.h"

int64_t tz_stub_live = 0;
