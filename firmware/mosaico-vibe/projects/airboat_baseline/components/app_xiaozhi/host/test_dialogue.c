// SPDX-License-Identifier: Apache-2.0
#include "session_dialogue.h"
#include "dialogue_layout.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Host fixtures own their large state statically; production owns it on heap. */
static session_dialogue_t model;
static dialogue_layout_t layout;
static app_xiaozhi_snapshot_t voice;
static char copied[16], long_text[800];

static void copy_and_boundary(void)
{
    assert(!session_dialogue_copy(copied,sizeof(copied),"你好世界"));
    assert(strcmp(copied,"你好世界")==0);
    assert(session_dialogue_copy(copied,10U,"你好世界"));
    assert(strcmp(copied,"你好...")==0);
    assert(!session_dialogue_copy(copied,sizeof(copied),"\xE0\x80x"));
    assert(strcmp(copied,"??x")==0);
    assert(!session_dialogue_copy(copied,sizeof(copied),"\xE4\xB8"));
    assert(strcmp(copied,"??")==0);
    session_dialogue_reset(&model,3U);
    strcpy(copied,"识别文字"); session_dialogue_user(&model,copied); copied[0]='X';
    assert(strcmp(model.view.user,"识别文字")==0);
    session_dialogue_emotion(&model,50U,"happy");
    session_dialogue_start(&model,50U);
    session_dialogue_sentence(&model,50U,"第一句。");
    session_dialogue_emotion(&model,60U,"relaxed");
    session_dialogue_sentence(&model,60U,"第二句。");
    session_dialogue_present(&model,3U,0U,24000U,60U,true);
    assert(!model.view.speaking && !model.view.assistant[0]);
    session_dialogue_present(&model,3U,1U,24000U,60U,true);
    assert(model.view.speaking && strcmp(model.view.assistant,"第一句。")==0);
    assert(strcmp(model.view.emotion,"happy")==0 && model.view.next_sentence_packet==10U);
    session_dialogue_present(&model,3U,14400U,24000U,60U,true);
    assert(strcmp(model.view.assistant,"第一句。")==0);
    session_dialogue_present(&model,3U,14401U,24000U,60U,true);
    assert(strcmp(model.view.assistant,"第二句。")==0 && strcmp(model.view.emotion,"relaxed")==0);
    session_dialogue_present(&model,2U,999999U,24000U,60U,true);
    assert(model.view.generation==3U);
    session_dialogue_reset(&model,4U);
    assert(!model.view.assistant[0] && !model.view.user[0] && !model.view.speaking);
}

static void pressure_and_wrap(void)
{
    session_dialogue_reset(&model,5U); session_dialogue_start(&model,UINT32_MAX-5U);
    for (unsigned i=0U;i<SESSION_DIALOGUE_CUES+3U;++i)
        session_dialogue_sentence(&model,(uint32_t)(UINT32_MAX-5U+i),"下一句。");
    assert(model.count==SESSION_DIALOGUE_CUES && model.view.dropped_cues==3U);
    session_dialogue_present(&model,5U,999999U,16000U,60U,true);
    assert(!model.count && model.view.sentence==SESSION_DIALOGUE_CUES);
    memset(long_text,'a',sizeof(long_text)-1U);
    session_dialogue_user(&model,long_text);
    assert(model.view.truncated_texts==1U && strlen(model.view.user)<APP_XIAOZHI_TEXT_BYTES);
}

static void pages_and_roles(void)
{
    session_dialogue_reset(&model,6U);
    voice=(app_xiaozhi_snapshot_t){.voice_generation=6U,.voice_state=APP_XIAOZHI_VOICE_THINKING,.sample_rate=24000U,.frame_ms=60U};
    session_dialogue_user(&model,"你好，陪我去绿道散步吧。");
    dialogue_layout_update(&layout,&voice,&model.view,100U);
    assert(layout.visible && strcmp(layout.line[0],model.view.user)==0);
    session_dialogue_start(&model,0U);
    session_dialogue_emotion(&model,0U,"happy");
    session_dialogue_sentence(&model,0U,"你好，我是你的空中伙伴。今天我们沿着绿道慢慢走，看看身边的树木和天空，放松肩膀，感受呼吸的节奏。走到前面的路口时，再一起选择喜欢的方向。");
    session_dialogue_sentence(&model,100U,"我们继续吧。");
    voice.voice_state=APP_XIAOZHI_VOICE_SPEAKING;
    session_dialogue_present(&model,6U,0U,24000U,60U,true);
    dialogue_layout_update(&layout,&voice,&model.view,101U);
    assert(!layout.visible);
    voice.played_samples=1U;
    session_dialogue_present(&model,6U,1U,24000U,60U,true);
    dialogue_layout_update(&layout,&voice,&model.view,102U);
    assert(layout.visible && layout.pages>=2U && layout.page==0U && layout.line[1][0]);
    assert(strcmp(layout.emotion,"happy")==0);
    voice.played_samples=96000U;
    session_dialogue_present(&model,6U,voice.played_samples,24000U,60U,true);
    dialogue_layout_update(&layout,&voice,&model.view,103U);
    assert(layout.page>0U);
    voice.voice_state=APP_XIAOZHI_VOICE_CANCELLED;
    dialogue_layout_update(&layout,&voice,&model.view,104U);
    assert(!layout.visible && !layout.line[0][0] && !layout.line[1][0]);
    voice.voice_state=APP_XIAOZHI_VOICE_THINKING; voice.voice_generation=7U;
    dialogue_layout_update(&layout,&voice,&model.view,105U);
    assert(!layout.visible); /* Old turn never leaks to the new one. */
    session_dialogue_reset(&model,7U); session_dialogue_user(&model,"你好🙂𠮷");
    dialogue_layout_update(&layout,&voice,&model.view,106U);
    assert(strcmp(layout.line[0],"你好??")==0);
}

static void repeated_emotion_playback_boundary(void)
{
    session_dialogue_reset(&model, 8U);
    assert(strcmp(model.view.emotion, "neutral") == 0);
    session_dialogue_start(&model, 100U);
    session_dialogue_emotion(&model, 100U, "neutral");
    session_dialogue_sentence(&model, 100U, "第一句。");
    session_dialogue_present(&model, 8U, 1U, 24000U, 60U, true);
    assert(model.view.emotion_sequence == 1U);
    session_dialogue_sentence(&model, 102U, "同一种情绪，换一句话。");
    session_dialogue_emotion(&model, 105U, "neutral");
    session_dialogue_sentence(&model, 105U, "新的同名表情提示。");
    session_dialogue_present(&model, 8U, 2U * 1440U + 1U, 24000U, 60U, true);
    assert(model.view.sentence == 2U && model.view.emotion_sequence == 1U);
    session_dialogue_present(&model, 8U, 5U * 1440U, 24000U, 60U, true);
    assert(model.view.emotion_sequence == 1U); /* Network receipt does not restart the face. */
    session_dialogue_present(&model, 8U, 5U * 1440U + 1U, 24000U, 60U, true);
    assert(model.view.emotion_sequence == 2U && model.view.sentence == 3U);
    session_dialogue_present(&model, 8U, 99999U, 24000U, 60U, true);
    assert(model.view.emotion_sequence == 2U); /* Polling never invents a cue. */
    session_dialogue_reset(&model, 9U);
    assert(model.view.emotion_sequence == 0U && model.count == 0U);
}

int main(void)
{
    copy_and_boundary(); pressure_and_wrap(); pages_and_roles(); repeated_emotion_playback_boundary();
    puts("PASS: UTF-8 copy/truncation; ordered playback cues; delayed emotion; wrap; bounded pressure; role/page/turn isolation; visible font fallback");
    return 0;
}
