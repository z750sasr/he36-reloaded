/*
 * HE36 Reloaded - quarantined Phase 7 probe target.
 *
 * The former destructive probe was removed after an independent audit found
 * that it could repeat writes after a failed/missing record, used overlapping
 * scratch sectors, and could produce false-positive retention reports. This
 * target is intentionally inert. Do not add device-writing behavior here until
 * the Phase 7 plan in docs/VALIDATION_REPORT.md has been implemented and
 * reviewed, including separate session authorization for exact hardware actions.
 */
int main(void)
{
    for (;;) {
        __asm__ volatile("nop");
    }
}
