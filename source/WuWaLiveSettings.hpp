#pragma once
#include <Windows.h>
#include "WuWaLivePoseFile.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace wuwa_live_settings {

struct Values {
    bool enabled{true};
    bool look_at_camera{true};
    bool link_idle_cinema{true};
    int play_mode{1};              // 0: 单次, 1: 无缝循环, 2: 播完定格
    bool loop_action{true};        // 镜像 play_mode == 1
    bool appreciation_enabled{true};
    bool appreciation_random_face{true};
    bool appreciation_all_idles{false};
    bool face_auto_clear{true};
    bool face_pause_blink{false};
    bool cross_fx_enabled{true};
    int32_t face_intensity{100};
    int appreciation_cadence{0};   // 0: 播完切换, 1: 播完稍停, 2: 仅进入时随机一个
    int language{0};               // 0:zh-CN, 1:en, 2:ja, 3:ko, 4:ru, 5:zh-TW
    int toggle_vk{VK_F10};
};

inline Values bounded(Values v) {
    v.play_mode = std::clamp(v.play_mode, 0, 2);
    v.loop_action = (v.play_mode == 1);
    v.appreciation_cadence = std::clamp(v.appreciation_cadence, 0, 2);
    v.language = std::clamp(v.language, 0, 5);
    if (v.toggle_vk < 0x08 || v.toggle_vk > 0xFE) v.toggle_vk = VK_F10;
    return v;
}

class Store {
    mutable std::mutex mutex_;
    std::filesystem::path path_;
    Values values_{};
    std::vector<std::string> favorites_;
    wuwa_live_pose::PoseFiles actions_;
    bool portable_=false;

    std::vector<std::string> read_actions(std::wstring_view name) const {
        std::string text;
        if(!actions_.load_text(name,text))return {};
        std::istringstream input(text);
        std::vector<std::string> result;
        std::string id;
        while(input>>id)if(id!="WuWaLive1")result.push_back(id);
        return result;
    }

    static std::string wide_to_utf8(const wchar_t* w) {
        if (!w || !w[0]) return {};
        const int need = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
        if (need <= 1) return {};
        std::string out(static_cast<size_t>(need), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), need, nullptr, nullptr);
        out.pop_back();
        return out;
    }

    static std::wstring utf8_to_wide(const std::string& s) {
        if (s.empty()) return {};
        const int need = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        if (need <= 1) return {};
        std::wstring out(static_cast<size_t>(need), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), need);
        out.pop_back();
        return out;
    }

    static std::vector<std::string> split_csv(const std::string& raw) {
        std::vector<std::string> out;
        std::istringstream iss(raw);
        std::string item;
        while (std::getline(iss, item, ',')) {
            if (!item.empty() && std::find(out.begin(), out.end(), item) == out.end()) {
                out.push_back(std::move(item));
            }
        }
        return out;
    }

    bool save_favorites_locked() const {
        if(portable_){
            std::string text="WuWaLive1\n";
            for(const auto& id:favorites_)text+=id+"\n";
            return actions_.save_text(L"Favorites",text,true);
        }
        if (path_.empty()) return false;
        // Keep the section even when empty, or clearing would re-import the legacy lists.
        std::wstring data = L"Version=1";
        data.push_back(0);
        for (const auto& id : favorites_) {
            data += utf8_to_wide(id);
            data += L"=1";
            data.push_back(0);
        }
        return WritePrivateProfileSectionW(L"SharedFavorites", data.c_str(), path_.c_str()) != FALSE;
    }

public:
    bool mount_library(const std::filesystem::path& game){
        std::scoped_lock lock(mutex_);
        actions_.set_directory(game,L"WuWaLiveActions",L".txt");
        const auto names=actions_.list();
        portable_=true;
        if(std::find(names.begin(),names.end(),L"Favorites")!=names.end()){
            favorites_=read_actions(L"Favorites");
            return true;
        }
        if(save_favorites_locked())return true;
        portable_=false;
        return false;
    }
    std::vector<std::wstring> shared_actions() const {
        std::scoped_lock lock(mutex_);
        auto names=actions_.list();
        std::erase(names,std::wstring(L"Favorites"));
        return names;
    }
    std::vector<std::string> shared_actions(std::wstring_view name) const{
        std::scoped_lock lock(mutex_);
        return read_actions(name);
    }
    void set_path(const std::filesystem::path& path) {
        std::scoped_lock lock(mutex_);
        portable_=false;
        path_ = path;
    }

    Values get() const {
        std::scoped_lock lock(mutex_);
        return values_;
    }

    void set(Values v) {
        std::scoped_lock lock(mutex_);
        values_ = bounded(v);
    }

    bool toggle_favorite(const std::string& action_id, const std::vector<std::string>& equivalent_ids = {}) {
        if (action_id.empty()) return false;
        std::scoped_lock lock(mutex_);
        const auto original = favorites_;
        const auto removed = std::erase_if(favorites_, [&](const std::string& id) {
            return id == action_id || std::find(equivalent_ids.begin(), equivalent_ids.end(), id) != equivalent_ids.end();
        });
        if (!removed) favorites_.push_back(action_id);
        if (save_favorites_locked()) return true;
        favorites_ = original;
        return false;
    }

    std::vector<std::string> favorites() const {
        std::scoped_lock lock(mutex_);
        return favorites_;
    }

    bool clear_favorites() {
        std::scoped_lock lock(mutex_);
        std::vector<std::string> original;
        original.swap(favorites_);
        if (save_favorites_locked()) return true;
        original.swap(favorites_);
        return false;
    }

    void load() {
        std::scoped_lock lock(mutex_);
        if (path_.empty()) return;
        const wchar_t* file = path_.c_str();
        const wchar_t* sec = L"WuWaLive";
        Values v{};
        v.enabled = GetPrivateProfileIntW(sec, L"Enabled", 1, file) != 0;
        v.look_at_camera = GetPrivateProfileIntW(sec, L"LookAtCamera", 1, file) != 0;
        v.link_idle_cinema = GetPrivateProfileIntW(sec, L"LinkIdleCinema", 1, file) != 0;
        const int legacy_loop = static_cast<int>(GetPrivateProfileIntW(sec, L"LoopAction", 1, file));
        v.play_mode = static_cast<int>(GetPrivateProfileIntW(sec, L"PlayMode", legacy_loop ? 1 : 0, file));
        v.appreciation_enabled = GetPrivateProfileIntW(sec, L"AppreciationEnabled", 1, file) != 0;
        v.appreciation_all_idles = GetPrivateProfileIntW(sec, L"AppreciationAllIdles", 0, file) != 0;
        v.appreciation_random_face = GetPrivateProfileIntW(sec, L"AppreciationRandomFace", 1, file) != 0;
        v.face_auto_clear = GetPrivateProfileIntW(sec, L"FaceAutoClear", 1, file) != 0;
        v.face_pause_blink = GetPrivateProfileIntW(sec, L"FacePauseBlink", 0, file) != 0;
        v.cross_fx_enabled = GetPrivateProfileIntW(sec, L"CrossFxEnabled", 1, file) != 0;
        const auto intensity = GetPrivateProfileIntW(sec, L"FaceIntensity", 100, file);
        v.face_intensity = intensity == 60 || intensity == 130 ? static_cast<int32_t>(intensity) : 100;
        v.appreciation_cadence = static_cast<int>(GetPrivateProfileIntW(sec, L"AppreciationCadence", 0, file));
        v.language = static_cast<int>(GetPrivateProfileIntW(sec, L"Language", 0, file));
        v.toggle_vk = static_cast<int>(GetPrivateProfileIntW(sec, L"ToggleKey", VK_F10, file));
        values_ = bounded(v);

        if(portable_){favorites_=read_actions(L"Favorites");return;}
        favorites_.clear();
        std::vector<wchar_t> sec_buf(32768, L'\0');
        const auto read_section = [&](const wchar_t* section) {
            for (;;) {
                const DWORD count = GetPrivateProfileSectionW(section, sec_buf.data(),
                    static_cast<DWORD>(sec_buf.size()), file);
                if (count != sec_buf.size() - 2) return count;
                sec_buf.resize(sec_buf.size() * 2);
            }
        };
        const bool shared = read_section(L"SharedFavorites") != 0;
        if (!shared && !read_section(L"Favorites")) return;
        std::unordered_set<std::string> seen;
        for (const wchar_t* cur = sec_buf.data(); *cur;) {
            const std::wstring entry(cur);
            cur += entry.size() + 1;
            const auto eq = entry.find(L'=');
            if (eq == std::wstring::npos) continue;
            const auto key = entry.substr(0, eq);
            if (shared) {
                if (key != L"Version") favorites_.push_back(wide_to_utf8(key.c_str()));
                continue;
            }
            if (!key.starts_with(L"Role_") || key.size() == 5 ||
                key.find_first_not_of(L"0123456789", 5) != std::wstring::npos) continue;
            for (auto& id : split_csv(wide_to_utf8(entry.c_str() + eq + 1)))
                if (seen.insert(id).second) favorites_.push_back(std::move(id));
        }
    }

    bool save() const {
        std::scoped_lock lock(mutex_);
        if (path_.empty()) return false;
        const wchar_t* file = path_.c_str();
        const wchar_t* sec = L"WuWaLive";
        const auto write_int = [&](const wchar_t* key, int val) {
            const auto text = std::to_wstring(val);
            return WritePrivateProfileStringW(sec, key, text.c_str(), file) != FALSE;
        };
        bool ok = true;
        ok &= write_int(L"Enabled", values_.enabled ? 1 : 0);
        ok &= write_int(L"LookAtCamera", values_.look_at_camera ? 1 : 0);
        ok &= write_int(L"LinkIdleCinema", values_.link_idle_cinema ? 1 : 0);
        ok &= write_int(L"PlayMode", values_.play_mode);
        ok &= write_int(L"LoopAction", values_.play_mode == 1 ? 1 : 0);
        ok &= write_int(L"AppreciationEnabled", values_.appreciation_enabled ? 1 : 0);
        ok &= write_int(L"AppreciationAllIdles", values_.appreciation_all_idles ? 1 : 0);
        ok &= write_int(L"AppreciationRandomFace", values_.appreciation_random_face ? 1 : 0);
        ok &= write_int(L"FaceAutoClear", values_.face_auto_clear ? 1 : 0);
        ok &= write_int(L"FacePauseBlink", values_.face_pause_blink ? 1 : 0);
        ok &= write_int(L"CrossFxEnabled", values_.cross_fx_enabled ? 1 : 0);
        ok &= write_int(L"FaceIntensity", values_.face_intensity);
        ok &= write_int(L"AppreciationCadence", values_.appreciation_cadence);
        ok &= write_int(L"Language", values_.language);
        ok &= write_int(L"ToggleKey", values_.toggle_vk);
        // Favorite changes are already committed by toggle_favorite and clear_favorites.
        return ok;
    }

    void reset_defaults() {
        std::scoped_lock lock(mutex_);
        const int keep_lang = values_.language;
        values_ = Values{};
        values_.language = keep_lang;
    }
};

inline Store store;

enum class TextId : size_t {
    tab_title = 0,
    standalone_title,
    card_perform_title,
    card_actions_title,
    enable_module,
    look_at_camera,
    link_idle_cinema,
    tab_daily,
    tab_story,
    tab_appreciation,
    grp_idle,
    grp_team,
    grp_sit,
    grp_social,
    grp_talk,
    grp_emote,
    grp_special,
    btn_pause,
    btn_resume,
    mode_loop,
    mode_hold_end,
    mode_once,
    btn_stop,
    hint_auto_interrupt,
    badge_waiting,
    badge_disabled,
    empty_daily,
    empty_story,
    status_loading,
    status_playing,
    status_paused,
    apprec_card_title,
    apprec_enable,
    apprec_cadence_label,
    apprec_cadence_every,
    apprec_cadence_two,
    apprec_cadence_single,
    apprec_start_now,
    apprec_pool_title,
    apprec_pool_default_hint,
    apprec_clear_favs,
    apprec_badge_active,
    apprec_badge_ready,
    apprec_no_camera_hint,
    reset_defaults,
    auto_saved,
    count
};

inline const char* text_utf8(TextId id, uint32_t language) {
    const size_t lang = static_cast<size_t>(std::min<uint32_t>(language, 5u));
    static constexpr std::array<std::array<const char*, 6>, static_cast<size_t>(TextId::count)> table{{
        // tab_title (同级模块名)
        {"角色演绎", "Character Acting", "キャラ演技", "캐릭터 연기", "Игра персонажа", "角色演繹"},
        // standalone_title
        {"WuWaLive · 角色演绎", "WuWaLive · Character", "WuWaLive · キャラ演技", "WuWaLive · 캐릭터", "WuWaLive · Персонаж", "WuWaLive · 角色演繹"},
        // card_perform_title
        {"注视与演绎", "Performance & Look-At", "演技と視線追従", "연기 및 시선", "Анимации и взгляд", "注視與演繹"},
        // card_actions_title
        {"动作库（点右侧 ★ 收藏进鉴赏）", "Actions (★ to add to Showcase)", "アクション (★で鑑賞に登録)", "모션 (★로 감상에 추가)", "Движения (★ в витрину)", "動作庫（點右側 ★ 收藏進鑑賞）"},
        // enable_module
        {"启用角色演绎", "Enable WuWaLive", "WuWaLive を有効化", "WuWaLive 활성화", "Включить WuWaLive", "啟用角色演繹"},
        // look_at_camera
        {"自然看镜头 (Look-At)", "Natural Camera Look-At", "カメラ視線追従 (Look-At)", "카메라 시선 추종", "Взгляд в камеру", "自然看鏡頭 (Look-At)"},
        // link_idle_cinema
        {"鉴赏/电影视角联动注视", "Look-At during Cinema Showcase", "シネマ鑑賞時に視線追従", "시네마 감상 시 시선 연동", "Взгляд в кино-режиме", "鑑賞/電影視角聯動注視"},
        // tab_daily
        {"日常姿势", "Daily Poses", "日常ポーズ", "일상 포즈", "Позы", "日常姿勢"},
        // tab_story
        {"剧情动作", "Story", "ストーリー", "스토리", "Сюжет", "劇情動作"},
        // tab_appreciation
        {"鉴赏模式", "Showcase", "鑑賞モード", "감상 모드", "Витрина", "鑑賞模式"},
        // grp_idle
        {"休闲与待机", "Idle & Leisure", "待機・リラックス", "대기 및 휴식", "Отдых", "休閒與待機"},
        // grp_team
        {"编队与站姿", "Team & Stances", "編成・立ち姿", "편성 및 스탠스", "Стойки", "編隊與站姿"},
        // grp_sit
        {"坐姿与蹲姿", "Sit & Crouch", "座る・しゃがむ", "앉기 및 웅크리기", "Сидя", "坐姿與蹲姿"},
        // grp_social
        {"互动与神态", "Gestures & Emotes", "仕草・リアクション", "제스처 및 표정", "Жесты", "互動與神態"},
        // grp_talk
        {"交谈与倾听", "Dialogue", "会話・傾聴", "대화 및 경청", "Диалог", "交談與傾聽"},
        // grp_emote
        {"情绪与演绎", "Expressions", "感情表現", "감정 표현", "Эмоции", "情緒與演繹"},
        // grp_special
        {"专属剧情动作", "Story Specials", "専用ストーリー演技", "전용 스토리 모션", "Сюжетные", "專屬劇情動作"},
        // btn_pause
        {"暂停定格", "Freeze", "一時停止", "정지", "Пауза", "暫停定格"},
        // btn_resume
        {"继续播放", "Resume", "再開", "재개", "Продолжить", "繼續播放"},
        // mode_loop
        {"模式：无缝循环", "Mode: Seamless Loop", "無縫ループ", "심리스 반복", "Цикл (плавно)", "模式：無縫循環"},
        // mode_hold_end
        {"模式：播完定格", "Mode: Freeze End", "終了時静止", "끝 포즈 정지", "Стоп в конце", "模式：播完定格"},
        // mode_once
        {"模式：单次播放", "Mode: Play Once", "1回再生", "1회 재생", "Один раз", "模式：單次播放"},
        // btn_stop
        {"停止动作", "Stop", "停止", "정지", "Стоп", "停止動作"},
        // hint_auto_interrupt
        {"无缝循环由引擎原生衔接无顿挫；移动、战斗或切人时自动 0.25s 恢复",
         "Engine-native loop with zero stutter; blends back (0.25s) on move or combat.",
         "エンジン純正ループで途切れなし。移動・戦闘時に 0.25 秒で自然復帰",
         "엔진 네이티브 심리스 반복; 이동·전투 시 0.25초 자연 복귀",
         "Нативный цикл без рывков; возврат (0.25с) при движении или бое.",
         "無縫循環由引擎原生銜接無頓挫；移動、戰鬥或切人時自動 0.25s 恢復"},
        // badge_waiting
        {"等待进入世界", "Waiting World", "ワールド待機", "월드 대기 중", "Ожидание мира", "等待進入世界"},
        // badge_disabled
        {"已关闭", "Disabled", "無効", "비활성", "Выкл", "已關閉"},
        // empty_daily
        {"进入大世界后自动匹配当前角色的日常与编队姿势",
         "Enter world to match daily & team poses for the active character.",
         "ワールドに入ると現在キャラの日常・編成ポーズが表示されます",
         "월드에 진입하면 현재 캐릭터의 일상·편성 포즈가 표시됩니다",
         "Войдите в мир для подбора поз персонажа.",
         "進入大世界後自動匹配當前角色的日常與編隊姿勢"},
        // empty_story
        {"当前角色暂无收录专属剧情动作",
         "No story animations cataloged for this character yet.",
         "このキャラ専用のストーリーモーションは未登録です",
         "이 캐릭터의 전용 스토리 모션이 없습니다",
         "Сюжетных анимаций для этого персонажа нет.",
         "當前角色暫無收錄專屬劇情動作"},
        // status_loading
        {"加载中...", "Loading...", "読込中...", "불러오는 중...", "Загрузка...", "載入中..."},
        // status_playing
        {"播放中", "Playing", "再生中", "재생 중", "Играет", "播放中"},
        // status_paused
        {"已定格", "Frozen", "定格中", "정지됨", "Пауза", "已定格"},
        // apprec_card_title
        {"电影模式 × 角色鉴赏联动", "Cinema Showcase Mode", "シネマ鑑賞モード連動", "시네마 감상 모드 연동", "Кино-витрина", "電影模式 × 角色鑑賞聯動"},
        // apprec_enable
        {"进入电影模式时自动随机摆拍喜爱姿势",
         "Auto-strike favorite poses in Idle Cinema",
         "待機シネマ開始時にお気に入りポーズを自動披露",
         "대기 시네마 진입 시 즐겨찾기 포즈 자동 연출",
         "Авто-позы в кино-режиме",
         "進入電影模式時自動隨機擺拍喜愛姿勢"},
        // apprec_cadence_label
        {"镜头切换时换姿节奏：", "Pose switch cadence:", "ポーズ切替タイミング:", "포즈 전환 주기:", "Смена позы:", "鏡頭切換時換姿節奏："},
        // apprec_cadence_every
        {"每次切镜", "Every Shot", "毎カット", "매 컷마다", "Каждый кадр", "每次切鏡"},
        // apprec_cadence_two
        {"每 2 镜", "Every 2 Shots", "2カット毎", "2컷마다", "Раз в 2 кадра", "每 2 鏡"},
        // apprec_cadence_single
        {"固定一姿", "Keep 1 Pose", "1ポーズ固定", "포즈 고정", "Одна поза", "固定一姿"},
        // apprec_start_now
        {"立即进入鉴赏模式（联动鸣潮相机电影视角）",
         "Start Showcase Now (Launch WuWaCamera Cinema)",
         "今すぐ鑑賞モードを開始 (シネマ起動)",
         "지금 감상 모드 시작 (시네마 실행)",
         "Запустить витрину сейчас",
         "立即進入鑑賞模式（聯動鳴潮相機電影視角）"},
        // apprec_pool_title
        {"全角色共享动作池", "Shared Motion Pool", "共有ポーズ", "공유 감상 포즈", "Набор поз витрины", "全角色共享動作池"},
        // apprec_pool_default_hint
        {"尚未手动收藏 ★ 姿势：进入电影模式将自动从编队待机与日常站姿中随机挑选。在「日常姿势 / 剧情动作」页点动作右侧 ☆ 即可自定义。",
         "No ★ favorites yet: automatically picks from Team & Daily stances. Click ☆ next to any action to customize.",
         "★お気に入り未設定：編成・日常ポーズから自動選出されます。各アクション右の☆で自由に登録できます。",
         "★ 즐겨찾기 없음: 편성/일상 포즈에서 자동 선택됩니다. 각 모션 오른쪽 ☆로 추가하세요.",
         "Нет ★ избранных: авто-выбор из стоек. Нажмите ☆ рядом с любым движением.",
         "尚未手動收藏 ★ 姿勢：進入電影模式將自動從編隊待機與日常站姿中隨機挑選。在「日常姿勢 / 劇情動作」頁點動作右側 ☆ 即可自訂。"},
        // apprec_clear_favs
        {"清空共享收藏", "Clear shared", "共有のお気に入りをクリア", "공유 즐겨찾기 초기화", "Очистить избранное", "清空共享收藏"},
        // apprec_badge_active
        {"鉴赏中", "Showcasing", "鑑賞中", "감상 중", "В витрине", "鑑賞中"},
        // apprec_badge_ready
        {"已就绪", "Ready", "待機中", "준비됨", "Готово", "已就緒"},
        // apprec_no_camera_hint
        {"提示：电影鉴赏需配合鸣潮相机（越肩模式）。开启越肩待机电影视角后站立待机或点上方按钮即可进入。",
         "Tip: Requires WuWaCamera in Shoulder mode. Stand idle or click Start Showcase above.",
         "ヒント：鳴潮カメラの肩越しモードで待機または上のボタンで鑑賞モードに入ります。",
         "팁: 명조 카메라 숄더뷰에서 대기하거나 위 버튼으로 바로 시작할 수 있습니다.",
         "Совет: требуется WuWaCamera (режим из-за плеча).",
         "提示：電影鑑賞需配合鳴潮相機（越肩模式）。開啟越肩待機電影視角後站立待機或點上方按鈕即可進入。"},
        // reset_defaults
        {"恢复默认设置", "Reset defaults", "デフォルトに戻す", "기본값 복원", "Сбросить настройки", "恢復預設設定"},
        // auto_saved
        {"设置自动保存", "Auto-saved", "自動保存", "자동 저장", "Автосохранение", "設定自動保存"}
    }};
    return table[static_cast<size_t>(id)][lang];
}

} // namespace wuwa_live_settings
