#ifndef _BDROID_BUILDCFG_H
#define _BDROID_BUILDCFG_H

#define BTM_DEF_LOCAL_NAME "PlayStation Vita"

/* vita-syscon-rtc does not expose a hardware RTC wake alarm, so
 * timer_create(CLOCK_BOOTTIME_ALARM) returns EOPNOTSUPP on Linux 6.12.
 * Fall back to CLOCK_BOOTTIME in system/bt/osi/src/alarm.cc. */
#define KERNEL_MISSING_CLOCK_BOOTTIME_ALARM TRUE

#endif
