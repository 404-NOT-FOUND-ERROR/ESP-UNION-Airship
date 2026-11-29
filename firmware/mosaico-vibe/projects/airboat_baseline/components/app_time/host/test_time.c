// SPDX-License-Identifier: Apache-2.0
#include "app_time.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    app_time_t time={0};
    uint32_t remaining,late;
    const int64_t utc_1559=20000LL*86400LL+15*3600+59*60;
    assert(app_time_set_alarm(&time,utc_1559,480,0,0));
    assert(app_time_read(&time,APP_TIME_ALARM,0U,utc_1559,&remaining,&late) && remaining==60000U);
    assert(!app_time_take(&time,APP_TIME_ALARM,UINT32_MAX,utc_1559+59));
    assert(app_time_take(&time,APP_TIME_ALARM,0U,utc_1559+60));
    assert(!app_time_take(&time,APP_TIME_ALARM,0U,utc_1559+61));
    assert(!app_time_set_alarm(&time,0,480,7,0));
    assert(app_time_set_alarm(&time,utc_1559+60,480,0,0));
    assert(app_time_read(&time,APP_TIME_ALARM,0U,utc_1559+60,&remaining,&late) && remaining==86400000U);
    assert(app_time_set_after(&time,APP_TIME_COUNTDOWN,UINT32_MAX-499U,1000U));
    assert(app_time_set_after(&time,APP_TIME_INVITATION,1000U,1000U));
    assert(app_time_set_after(&time,APP_TIME_INVITATION,1500U,1000U));
    assert(!app_time_take(&time,APP_TIME_COUNTDOWN,499U,utc_1559+2000));
    assert(app_time_take(&time,APP_TIME_COUNTDOWN,500U,utc_1559-2000));
    assert(!app_time_take(&time,APP_TIME_INVITATION,2000U,0));
    assert(app_time_take(&time,APP_TIME_INVITATION,2500U,0));
    assert(app_time_cancel(&time,APP_TIME_ALARM));
    assert(!app_time_take(&time,APP_TIME_ALARM,2500U,utc_1559+90000));
    puts("PASS: independent jobs, replacement, cancellation, wrap, clock corrections, midnight, once");
}
