// SPDX-License-Identifier: Apache-2.0
#include "app_experience.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
int main(void)
{
    app_experience_t s; app_experience_init(&s);
    app_experience_request_t r={.action=APP_EXPERIENCE_INVITE,.sequence=1U};
    assert(app_experience_request(&s,&r,UINT32_MAX-20U));
    assert(!app_experience_request(&s,&r,0U));
    assert(app_experience_tick(&s,true,UINT32_MAX-10U));
    app_experience_dispatched(&s,7U);assert(s.view.phase==APP_EXPERIENCE_ACTIVE && s.view.voice_generation==7U);
    app_experience_finish(&s,false,UINT32_MAX-5U);
    assert(s.view.phase==APP_EXPERIENCE_COMPLETE && !app_experience_tick(&s,true,10U));
    r=(app_experience_request_t){.action=APP_EXPERIENCE_SCHEDULE,.sequence=2U,.delay_ms=1000U};
    assert(app_experience_request(&s,&r,100U));
    assert(!app_experience_tick(&s,true,1099U));assert(s.view.remaining_ms==1U);
    assert(app_experience_tick(&s,true,1100U));app_experience_dispatched(&s,8U);
    assert(s.view.phase==APP_EXPERIENCE_ACTIVE);
    r=(app_experience_request_t){.action=APP_EXPERIENCE_CANCEL,.sequence=3U};
    assert(app_experience_request(&s,&r,1200U));assert(s.view.phase==APP_EXPERIENCE_CANCELLED);
    assert(!app_experience_tick(&s,true,1300U));
    r=(app_experience_request_t){.action=APP_EXPERIENCE_SCHEDULE,.sequence=4U,.delay_ms=86400001U};
    assert(!app_experience_request(&s,&r,1300U));
    r=(app_experience_request_t){.action=APP_EXPERIENCE_SCHEDULE,.sequence=4U,.delay_ms=1000U};
    assert(app_experience_request(&s,&r,UINT32_MAX-500U));
    assert(!app_experience_tick(&s,true,498U));
    assert(!app_experience_tick(&s,false,499U));
    assert(!app_experience_tick(&s,false,30498U));
    assert(!app_experience_tick(&s,true,30499U));
    assert(s.view.phase==APP_EXPERIENCE_EXPIRED);
    r=(app_experience_request_t){.action=APP_EXPERIENCE_INVITE,.sequence=5U};
    assert(app_experience_request(&s,&r,40000U));
    app_experience_dispatched(&s,9U);
    r.sequence=6U; assert(!app_experience_request(&s,&r,40001U));
    app_experience_finish(&s,true,40002U); assert(s.view.phase==APP_EXPERIENCE_FAILED);
    r.sequence=7U; assert(app_experience_request(&s,&r,40003U));
    assert(app_experience_tick(&s,true,40004U));
    r=(app_experience_request_t){.action=(app_experience_action_t)-1,.sequence=8U};
    assert(!app_experience_request(&s,&r,40005U));
    app_experience_dispatched(&s,10U);
    assert(app_experience_book(&s,1000U,41000U));
    app_experience_finish(&s,false,41500U);
    assert(!app_experience_tick(&s,false,42000U) && s.view.phase==APP_EXPERIENCE_PENDING);
    assert(app_experience_book(&s,2000U,42100U) && s.view.phase==APP_EXPERIENCE_SCHEDULED);
    assert(!app_experience_tick(&s,true,44099U));
    assert(!app_experience_tick(&s,false,44100U) && s.view.phase==APP_EXPERIENCE_PENDING);
    assert(app_experience_cancel_booking(&s));
    assert(!app_experience_tick(&s,true,44101U) && s.view.phase==APP_EXPERIENCE_CANCELLED);
    puts("experience state: replay, wrap, invite, active turn, expired and pending booking replacement/cancellation passed");
}
