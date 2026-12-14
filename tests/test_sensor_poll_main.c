#include "test_framework.h"

int g_he36_checks;
int g_he36_failures;

void test_sensor_poll(void);

int main(void)
{
    test_sensor_poll();
    printf("%d sensor-poll checks, %d failure(s)\n",
           g_he36_checks, g_he36_failures);
    return g_he36_failures == 0 ? 0 : 1;
}
