#include "test_framework.h"

int g_he36_checks = 0;
int g_he36_failures = 0;

int main(void)
{
    test_flash_controller();
    printf("%d flash-controller checks, %d failure(s)\n",
           g_he36_checks, g_he36_failures);
    return g_he36_failures == 0 ? 0 : 1;
}
