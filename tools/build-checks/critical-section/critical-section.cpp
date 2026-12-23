#include "psyqo/kernel.hh"

extern int g_shared;

void incrementTwice() {
    psyqo::Kernel::fastEnterCriticalSection();
    g_shared++;
    psyqo::Kernel::fastLeaveCriticalSection();
    psyqo::Kernel::fastEnterCriticalSection();
    g_shared++;
    psyqo::Kernel::fastLeaveCriticalSection();
}
