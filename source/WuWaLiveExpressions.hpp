#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace wuwa_live_expressions {

inline constexpr int32_t left_wink = 1;
inline constexpr int32_t right_wink = 2;
inline constexpr int32_t puzzled_pair = 4;

struct Preset {
    std::array<const char*, 6> labels;
    const char* recipe;
    bool disable_blink;
    bool friendly;
    int32_t required{};
};

// Weights are adapted from the 3.8.15 DefaultFace key peaks for a held expression.
inline constexpr std::array<Preset, 46> presets{{
    {{"默认待机脸", "Default Face", "標準の表情", "기본 표정", "Обычное лицо", "預設待機臉"}, "", false, false},
    {{"温柔微笑", "Gentle Smile", "優しい笑顔", "부드러운 미소", "Мягкая улыбка", "溫柔微笑"},
     "M_Smile_L=0.355,M_Smile_R=0.355,E_Smile_L=0.22,E_Smile_R=0.22,B_Happy=0.055", false, true},
    {{"开心灿笑", "Bright Grin", "晴れやかな笑顔", "환한 웃음", "Широкая улыбка", "開心燦笑"},
     "M_Smile_L=0.70,M_Smile_R=0.70,E_Smile_L=0.50,E_Smile_R=0.50,M_Laugh=0.35,B_Happy=0.255", false, true},
    {{"笑眼盈盈", "Smiling Eyes", "目を細めた笑顔", "눈웃음", "Улыбка глазами", "笑眼盈盈"},
     "E_Smile_L=0.88,E_Smile_R=0.88,M_Smile_L=0.46,M_Smile_R=0.46", true, true},
    {{"闭眼小憩", "Resting Eyes", "目を閉じて休む", "눈 감고 휴식", "Закрытые глаза", "閉眼小憩"},
     "E_Close=1.0,M_Smile_L=0.18,M_Smile_R=0.18", true, false},
    {{"俏皮左眨眼", "Left Wink", "左ウインク", "왼쪽 윙크", "Левое подмигивание", "俏皮左眨眼"},
     "E_Close_L=0.90,M_Smile_L=0.42,M_Smile_R=0.36", true, true, left_wink},
    {{"俏皮右眨眼", "Right Wink", "右ウインク", "오른쪽 윙크", "Правое подмигивание", "俏皮右眨眼"},
     "E_Close_R=0.90,M_Smile_L=0.36,M_Smile_R=0.42", true, true, right_wink},
    {{"微张惊讶", "Mild Surprise", "小さな驚き", "살짝 놀람", "Лёгкое удивление", "微張驚訝"},
     "O=0.20,B_Happy=0.255,E_Stare=0.44", false, false},
    {{"惊呆了", "Stunned", "びっくり", "깜짝 놀람", "Изумление", "驚呆了"},
     "M_Scared=0.72,E_Stare=0.82,O=0.20", false, false},
    {{"害羞轻笑", "Shy Smile", "照れ笑い", "수줍은 미소", "Робкая улыбка", "害羞輕笑"},
     "E_Smile_L=0.53,E_Smile_R=0.53,B_Sad=0.20,B_Flat=0.22,M_Smile_L=0.30,M_Smile_R=0.30", false, true},
    {{"认真凝视", "Focused Gaze", "真剣なまなざし", "진지한 응시", "Сосредоточенный взгляд", "認真凝視"},
     "B_Down_Add=0.245,E_Focus=0.264,M_Ennui_L=0.24,M_Ennui_R=0.24", false, false},
    {{"生气撇嘴", "Angry Pout", "むっとした顔", "토라진 얼굴", "Сердитые губы", "生氣撇嘴"},
     "E_Anger=0.435,B_Anger=0.505,M_Ennui_L=0.22,M_Ennui_R=0.22", false, false},
    {{"委屈难过", "Downcast", "しょんぼり", "서운한 얼굴", "Грусть", "委屈難過"},
     "E_Sad=0.410,B_Sad=0.560,M_Ennui_L=0.315,M_Ennui_R=0.315", false, false},
    {{"疑惑思索", "Puzzled", "考え込む", "고민하는 얼굴", "Недоумение", "疑惑思索"},
     "B_Flat=0.464,B_Down_Add=0.30,E_Stare=0.291", false, false},
    {{"浅浅一笑", "Soft Smile", "Soft Smile", "Soft Smile", "Soft Smile", "浅浅一笑"},
     "M_Smile_L=0.20,M_Smile_R=0.20,E_Smile_L=0.12,E_Smile_R=0.12", false, true},
    {{"左侧坏笑", "Left Smirk", "Left Smirk", "Left Smirk", "Left Smirk", "左侧坏笑"},
     "M_Smile_L=0.68,M_Smile_R=0.08,B_Flat=0.20", false, true},
    {{"右侧坏笑", "Right Smirk", "Right Smirk", "Right Smirk", "Right Smirk", "右侧坏笑"},
     "M_Smile_L=0.08,M_Smile_R=0.68,B_Flat=0.20", false, true},
    {{"闭眼灿笑", "Eyes-Closed Grin", "Eyes-Closed Grin", "Eyes-Closed Grin", "Eyes-Closed Grin", "闭眼灿笑"},
     "E_Close=1,M_Smile_L=0.60,M_Smile_R=0.60,M_Laugh=0.20", true, true},
    {{"明亮笑容", "Wide-Eyed Smile", "Wide-Eyed Smile", "Wide-Eyed Smile", "Wide-Eyed Smile", "明亮笑容"},
     "E_Stare=0.45,M_Smile_L=0.55,M_Smile_R=0.55,B_Happy=0.15", false, true},
    {{"羞涩抿笑", "Bashful Smile", "Bashful Smile", "Bashful Smile", "Bashful Smile", "羞涩抿笑"},
     "B_Sad=0.35,M_Smile_L=0.22,M_Smile_R=0.22,E_Smile_L=0.25,E_Smile_R=0.25", false, true},
    {{"冷淡不悦", "Displeased", "Displeased", "Displeased", "Displeased", "冷淡不悦"},
     "M_Ennui_L=0.50,M_Ennui_R=0.50,E_Insipid=0.45,B_Down_Add=0.20", false, false},
    {{"惊呼", "Gasp", "Gasp", "Gasp", "Gasp", "惊呼"},
     "E_Stare=0.85,M_Scared=0.50,O=0.45,B_Up_Add=0.30", false, false},
    {{"轻声啊", "Soft Ah", "Soft Ah", "Soft Ah", "Soft Ah", "轻声啊"},
     "A=0.35,M_OpenSmall=0.25", false, false},
    {{"发音 E", "Vowel E", "Vowel E", "Vowel E", "Vowel E", "发音 E"},
     "E=0.75", false, false},
    {{"发音 I", "Vowel I", "Vowel I", "Vowel I", "Vowel I", "发音 I"},
     "I=0.75", false, false},
    {{"发音 O", "Vowel O", "Vowel O", "Vowel O", "Vowel O", "发音 O"},
     "O=0.65", false, false},
    {{"发音 U", "Vowel U", "Vowel U", "Vowel U", "Vowel U", "发音 U"},
     "U=0.65", false, false},
    {{"向左看", "Look Left", "Look Left", "Look Left", "Look Left", "向左看"},
     "Pupil_L=0.45", false, false},
    {{"向右看", "Look Right", "Look Right", "Look Right", "Look Right", "向右看"},
     "Pupil_R=0.45", false, false},
    {{"抬眼看", "Look Up", "Look Up", "Look Up", "Look Up", "抬眼看"},
     "Pupil_Up=0.40", false, false},
    {{"垂眼看", "Look Down", "Look Down", "Look Down", "Look Down", "垂眼看"},
     "Pupil_Down=0.40", false, false},
    {{"皱眉凝神", "Frowning Focus", "Frowning Focus", "Frowning Focus", "Frowning Focus", "皱眉凝神"},
     "B_Anger=0.40,E_Focus=0.45,M_Ennui_L=0.15,M_Ennui_R=0.15", false, false},
    {{"半闭双眼", "Half-Closed Eyes", "Half-Closed Eyes", "Half-Closed Eyes", "Half-Closed Eyes", "半闭双眼"},
     "E_Close=0.50", true, false},
    {{"安静休息", "Quiet Rest", "Quiet Rest", "Quiet Rest", "Quiet Rest", "安静休息"},
     "E_Close=0.75,M_Smile_L=0.08,M_Smile_R=0.08", true, false},
    {{"含笑侧目","Side Glance","Side Glance","Side Glance","Side Glance","含笑侧目"},
     "M_Smile_L=0.43,M_Smile_R=0.31,E_Smile_L=0.29,E_Smile_R=0.18,B_Happy=0.1,Pupil_L=0.24,Pupil_Up=0.04", false, true},
    {{"忍笑","Holding Back Laughter","Holding Back Laughter","Holding Back Laughter","Holding Back Laughter","忍笑"},
     "M_Smile_L=0.55,M_Smile_R=0.42,M_Close=0.29,E_Smile_L=0.49,E_Smile_R=0.37,B_Happy=0.16,Pupil_Down=0.09", false, true},
    {{"挑眉质疑","Skeptical","Skeptical","Skeptical","Skeptical","挑眉质疑"},
     "B_Puzzled_L=0.62,B_Puzzled_R=0.13,B_Flat=0.16,E_Focus=0.27,M_Ennui_R=0.24,M_OpenSmall=0.1,Pupil_R=0.17", false, false},
    {{"困倦垂眸","Drowsy","Drowsy","Drowsy","Drowsy","困倦垂眸"},
     "E_Close=0.53,B_Flat=0.22,M_OpenSmall=0.14,Pupil_Down=0.19", true, false},
    {{"得意浅笑","Self-Assured","Self-Assured","Self-Assured","Self-Assured","得意浅笑"},
     "M_Smile_L=0.62,M_Smile_R=0.17,B_Up_Add=0.19,E_Smile_L=0.34,E_Smile_R=0.12,Pupil_R=0.2,Pupil_Up=0.08", false, true},
    {{"惊讶回望","Startled Glance","Startled Glance","Startled Glance","Startled Glance","惊讶回望"},
     "E_Stare=0.56,B_Up_Add=0.38,M_OpenSmall=0.35,O=0.21,Pupil_L=0.32,Pupil_Up=0.11", false, false},
    {{"委屈抿嘴","Hurt","Hurt","Hurt","Hurt","委屈抿嘴"},
     "B_Sad=0.53,E_Sad=0.31,M_Ennui_L=0.27,M_Ennui_R=0.36,M_Close=0.25,Pupil_Down=0.15", false, false},
    {{"若有所思","Thoughtful","Thoughtful","Thoughtful","Thoughtful","若有所思"},
     "B_Flat=0.22,B_Sad=0.09,E_Focus=0.22,M_OpenSmall=0.09,M_Ennui_L=0.12,Pupil_R=0.17,Pupil_Up=0.21", false, true},
    {{"温柔注视","Tender Gaze","Tender Gaze","Tender Gaze","Tender Gaze","温柔注视"},
     "E_Smile_L=0.22,E_Smile_R=0.19,M_Smile_L=0.32,M_Smile_R=0.27,M_OpenSmall=0.12,B_Sad=0.12", false, true},
    {{"冷眼审视","Appraising","Appraising","Appraising","Appraising","冷眼审视"},
     "B_Down_Add=0.26,E_Focus=0.4,E_Close=0.14,M_Ennui_L=0.26,M_Ennui_R=0.13,Pupil_L=0.21", false, false},
    {{"开怀大笑","Laughing","Laughing","Laughing","Laughing","开怀大笑"},
     "M_Laugh=0.62,M_Smile_L=0.8,M_Smile_R=0.71,E_Smile_L=0.79,E_Smile_R=0.74,B_Happy=0.31", false, true},
    {{"自然放松","Relaxed","Relaxed","Relaxed","Relaxed","自然放松"},
     "E_Close=0.08,B_Flat=0.09,M_OpenSmall=0.07,M_Smile_L=0.1,M_Smile_R=0.07", false, true}
}};

inline constexpr const char* puzzled_recipe = "B_Puzzled_L=0.44,B_Puzzled_R=0.36,E_Stare=0.291";

inline bool supported(size_t id, int32_t capabilities) {
    return (capabilities & presets[id].required) == presets[id].required;
}

inline std::string command(size_t id, int32_t scale, int32_t capabilities) {
    if (!id) return "M|CLEAR";
    const auto& p = presets[id];
    const char* recipe = id == 13 && (capabilities & puzzled_pair) ? puzzled_recipe : p.recipe;
    return "M|" + std::to_string(id) + "|" + std::to_string(scale) + (p.disable_blink ? "|1|" : "|0|") + recipe;
}

} // namespace wuwa_live_expressions
