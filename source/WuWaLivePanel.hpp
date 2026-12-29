#pragma once
#include "WuWaLiveStudioState.hpp"
#include "WuWaCameraExtensionAbi.h"
#include "WuWaLiveSettings.hpp"
#include "WuWaLiveCatalog.hpp"
#include "WuWaLiveSharedState.hpp"
#include "WuWaLiveAppreciation.hpp"
#include "WuWaLiveFaceEditor.hpp"
#include "WuWaLiveUiTheme.hpp"
#ifdef IMGUI_VERSION_NUM
#include "WuWaLiveAvatarAtlas.hpp"
#include "WuWaLiveMmd.hpp"
#include <iomanip>
#ifdef WUWA_EMBEDDED_PREVIEW
#include "WuWaLiveStageViewport.hpp"
#endif
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace wuwa_live_panel {

using TextId = wuwa_live_settings::TextId;

// The extension ABI is renderer-neutral. F11 calls it from its native window
// thread; only our ReShade callback owns an ImGui frame.
enum class RenderSurface { host_api, reshade };

class Controller {
    int page_tab_{0}; // 动作、表情、鉴赏
    std::atomic<bool> standalone_open_{false};
    std::atomic<bool> host_requested_{false};
    bool dock_seen_{false};
    uint64_t player_revision_{0};
    bool only_selected_{false};
    bool favorite_save_failed_{false};
    std::mutex library_mutex_;
    bool current_role_filter_{true},action_favorites_{},settings_open_{};
    bool host_roles_open_{};
    size_t host_role_page_{};
    int source_role_{0};
    int compact_page_{};
    bool duo_mode_{false};
    bool actor_mode_=false;
    int cast_page_=0;
    std::array<char,64> capture_name_{};
    std::vector<std::wstring> captures_;
    std::string capture_result_;
    bool show_pose_files_=false;
    int pose_model_=-1,pose_source_=-1;
    bool pose_roles_open_=false;
    wuwa_live_catalog::LibraryCategory pose_category_{};
    std::array<char,96> pose_query_{};
    size_t pose_page_=0;
    std::vector<const wuwa_live_catalog::Entry*> pose_choices_;
    int actor_selection_=0;
    float compact_content_height_{600.f};
    bool cinema_pool_open_{};
    wuwa_live_catalog::LibraryCategory library_category_{};
    size_t library_page_{0};
    float library_rate_{1.f};
    std::array<char, 96> library_search_{};
    std::array<char, 96> role_search_{};
    std::string library_entry_;
    std::vector<std::wstring> action_packs_;
    std::wstring action_pack_;
    std::vector<std::string> pack_ids_;
    int cached_source_{-1}, cached_preferred_{-1};
    std::vector<const wuwa_live_catalog::Entry*> cached_actions_;

    const std::vector<const wuwa_live_catalog::Entry*>& body_list(int role) {
        const int preferred = source_role_ == 0 ? role : 0;
        if (cached_source_ != source_role_ || cached_preferred_ != preferred) {
            cached_actions_ = wuwa_live_catalog::catalog.all_body(source_role_, preferred);
            cached_source_ = source_role_;
            cached_preferred_ = preferred;
        }
        return cached_actions_;
    }

    void toggle_saved_action(const wuwa_live_catalog::Entry& entry, const std::vector<std::string>& favorites) {
        std::vector<std::string> equivalent;
        for (const auto& id : favorites) {
            if (wuwa_live_catalog::catalog.find_by_id(id) == &entry) equivalent.push_back(id);
        }
        favorite_save_failed_ = !wuwa_live_settings::store.toggle_favorite(entry.id, equivalent);
    }

    static void select_play_mode(int mode) {
        auto values = wuwa_live_settings::store.get();
        values.play_mode = mode;
        wuwa_live_settings::store.set(values);
        wuwa_live_settings::store.save();
        wuwa_live_state::bus.request_set_play_mode(mode);
    }

    void render_library(const WuWaCameraUiApiV1* ui, void* ctx, const wuwa_live_state::RuntimeStatus& st,
        uint32_t lang, bool can_play, [[maybe_unused]] uint64_t texture,[[maybe_unused]] RenderSurface surface) {
        std::scoped_lock lock(library_mutex_);
        if(current_role_filter_) source_role_=st.role_id;
#ifdef IMGUI_VERSION_NUM
        if(surface==RenderSurface::reshade) { render_actions_inline(st,lang,can_play,texture); return; }
#endif
        namespace cat = wuwa_live_catalog;
        auto& bus = wuwa_live_state::bus;
        const int play_mode = wuwa_live_settings::store.get().play_mode;
        const bool zh = lang == 0 || lang == 5;
        const bool photo = st.stage == "PHOTO";
        const auto& body_actions = body_list(st.role_id);
        std::array<size_t, cat::library_category_count> counts{};
        counts[0] = body_actions.size();
        const auto keyword = cat::to_lower_ascii(library_search_.data());
        std::vector<const cat::Entry*> records;
        for (const auto* entry : body_actions) {
            const auto category = cat::library_category(entry->group);
            ++counts[static_cast<size_t>(category)];
            if ((library_category_ == cat::LibraryCategory::all || library_category_ == category)
                && cat::catalog.matches_action(*entry, keyword)) records.push_back(entry);
        }
        constexpr size_t page_size = 24;
        const size_t pages = (std::max)(size_t{1}, (records.size() + page_size - 1) / page_size);
        library_page_ = (std::min)(library_page_, pages-1);
        if (ui->begin_card(ctx, "##wl_cross")) {
            std::string status;
            if (photo) status = zh ? "拍照中" : "Photo mode";
            else if (st.stage == "CROSS_LOADING") status = zh ? "加载源动作和网格" : "Loading source assets";
            else if (st.stage == "CROSS_WAIT_FRAME") status = zh ? "等待首帧" : "Waiting for first pose";
            else if (st.stage == "CROSS_PLAYING" || st.stage == "CROSS_PAUSED" || st.stage == "CROSS_HELD_END") {
                status = zh ? "跨角色重定向" : "Cross-character retarget";
                const auto* entry = cat::catalog.find_by_id(library_entry_);
                if (entry) {
                    status += " · " + cat::catalog.display_badge(entry->role_id, entry->role_key, {}, lang);
                    status += " → " + cat::catalog.display_badge(st.role_id, st.role_key, {}, lang);
                }
            } else if (st.stage == "LIBRARY_NATIVE" || (bus.library_owned.load() && st.stage == "PAUSED")) {
                status = zh ? "原版播放" : "Native playback";
            } else if (st.stage.starts_with("CROSS_EXIT_")) status = st.stage.substr(11);
            if (st.paused) status += zh ? " · 已暂停" : " · Paused";
            ui->card_header(ctx, zh ? "动作" : "Motions", status.c_str(), WUWACAMERA_UI_COLOR_ACCENT);
            const float width = ui->get_avail_width(ctx);
            const float half = (std::max)(1.f, (width-6.f)*0.5f);
            if(ui->pill_button(ctx,"##wl_cross_all",zh?"全部角色":"All roles",half,30.f,!source_role_,1)) {
                current_role_filter_=false; source_role_=0; library_page_=0;
            }
            ui->same_line(ctx,6.f);
            if(ui->pill_button(ctx,"##wl_cross_current",zh?"当前角色":"Current role",half,30.f,current_role_filter_,st.in_world)) {
                current_role_filter_=true; source_role_=st.role_id; library_page_=0;
            }
            ui->vspace(ctx,4.f);
            const auto source_name=source_role_?cat::catalog.display_badge(source_role_,{},{},lang):(zh?"全部角色":"All roles");
            const auto role_label=(zh?"来源：":"Source: ")+source_name+(zh?" · 选择角色":" · Choose role");
            if(ui->pill_button(ctx,"##wl_source_roles",role_label.c_str(),width,27.f,host_roles_open_,1)) host_roles_open_=!host_roles_open_;
            if(host_roles_open_) {
                const auto roles=cat::catalog.source_roles();
                constexpr size_t role_page_size=12;
                const size_t role_pages=(std::max)(size_t{1},(roles.size()+role_page_size-1)/role_page_size);
                host_role_page_=(std::min)(host_role_page_,role_pages-1);
                for(size_t i=host_role_page_*role_page_size;i<(std::min)(roles.size(),(host_role_page_+1)*role_page_size);++i) {
                    if((i%role_page_size)%3) ui->same_line(ctx,4.f);
                    const auto* role=roles[i];
                    const auto id="##wl_source_role_"+std::to_string(role->role_id);
                    const auto name=cat::catalog.display_badge(role->role_id,{},{},lang);
                    if(ui->pill_button(ctx,id.c_str(),name.c_str(),(width-8.f)/3.f,26.f,source_role_==role->role_id,1)) {
                        current_role_filter_=false; source_role_=role->role_id; host_roles_open_=false; library_page_=0;
                    }
                }
                if(ui->pill_button(ctx,"##wl_roles_prev",zh?"上一组角色":"Previous roles",half,25.f,0,host_role_page_>0)) --host_role_page_;
                ui->same_line(ctx,6.f);
                if(ui->pill_button(ctx,"##wl_roles_next",zh?"下一组角色":"Next roles",half,25.f,0,host_role_page_+1<role_pages)) ++host_role_page_;
            }
            ui->vspace(ctx, 6.f);
            constexpr std::array names_zh{"全部", "自然待机", "站姿换姿", "展示", "特殊", "剧情", "坐卧", "通用"};
            constexpr std::array names_en{"All", "Idle", "Stance", "Showcase", "Special", "Story", "Sit", "General"};
            const auto& names = zh ? names_zh : names_en;
            const size_t columns = width >= 225.f ? 3 : 2;
            const float chip_width = (std::max)(1.f, (width - 5.f * static_cast<float>(columns - 1)) / static_cast<float>(columns));
            for (size_t index = 0, shown = 0; index < counts.size(); ++index) {
                if (index && !counts[index]) continue;
                if (shown++ % columns) ui->same_line(ctx, 5.f);
                const std::string id = "##wl_cross_category_" + std::to_string(index);
                const std::string label = std::string(names[index]) + " " + std::to_string(counts[index]);
                const auto category = static_cast<cat::LibraryCategory>(index);
                if (ui->pill_button(ctx, id.c_str(), label.c_str(), chip_width, 25.f, library_category_ == category, 1)) {
                    library_category_ = category;
                    library_page_ = 0;
                }
            }
            ui->vspace(ctx, 5.f);
            const std::string count = std::to_string(records.size()) + (zh ? " 个动作" : " motions")
                + " · " + std::to_string(library_page_+1) + "/" + std::to_string(pages);
            ui->text(ctx, count.c_str(), WUWACAMERA_UI_COLOR_MUTED);
            favorite_status(ui,ctx,lang);
            if (ui->begin_scroll(ctx,"##wl_cross_motion_list",0.f,224.f)) {
                const size_t first = library_page_*page_size;
                const float row = ui->get_avail_width(ctx);
                const auto favorites = wuwa_live_settings::store.favorites();
                const auto saved = cat::catalog.favorite_entries(favorites, source_role_);
                for (size_t i = first; i < (std::min)(first+page_size, records.size()); ++i) {
                    const auto& entry = *records[i];
                    std::string label = cat::catalog.display_badge(entry.role_id,entry.role_key,{},lang)
                        + " · " + entry.label(lang);
                    const auto command = can_play && !photo
                        ? cat::catalog.library_command(entry, st.role_id, st.skeleton_path, play_mode) : std::string{};
                    const std::string key = "##wl_cross_" + entry.id;
                    const bool selected = entry.id == library_entry_ && (st.loading || st.playing);
                    if (ui->pill_button(ctx,key.c_str(),label.c_str(),(std::max)(1.f,row-32.f),27.f,selected,!command.empty())) {
                        library_entry_ = entry.id;
                        bus.request_play(command, play_mode);
                    }
                    ui->same_line(ctx,4.f);
                    const bool favorite=std::find(saved.begin(),saved.end(),&entry)!=saved.end();
                    const auto star="##wl_fav_"+entry.id;
                    const bool can_fav=st.in_world;
                    if(ui->pill_button(ctx,star.c_str(),favorite?"★":"☆",28.f,27.f,favorite,can_fav))
                        toggle_saved_action(entry,favorites);
                }
            }
            ui->end_scroll(ctx);
            if (ui->pill_button(ctx,"##wl_cross_prev",zh?"上一页":"Previous",half,26.f,0,library_page_>0))
                --library_page_;
            ui->same_line(ctx,6.f);
            if (ui->pill_button(ctx,"##wl_cross_next",zh?"下一页":"Next",half,26.f,0,library_page_+1<pages))
                ++library_page_;
            ui->vspace(ctx, 5.f);
            const float part = (std::max)(1.f,(width-18.f)*0.25f);
            if (ui->pill_button(ctx,"##wl_cross_pause",st.paused?tr(TextId::btn_resume,lang):tr(TextId::btn_pause,lang),
                    part,28.f,st.paused,st.playing)) bus.request_toggle_pause();
            ui->same_line(ctx,6.f);
            if (ui->pill_button(ctx,"##wl_cross_mode",play_mode_label(play_mode,lang),part,28.f,0,1)) {
                select_play_mode((play_mode + 1) % 3);
            }
            ui->same_line(ctx,6.f);
            char rate[32]{};
            std::snprintf(rate,sizeof(rate),"%.2f×",library_rate_);
            if (ui->pill_button(ctx,"##wl_cross_speed",rate,part,28.f,0,1)) { library_rate_=library_rate_>=2.f?.25f:library_rate_+.25f; bus.request_set_rate(library_rate_); }
            ui->same_line(ctx,6.f);
            if (ui->pill_button(ctx,"##wl_cross_stop",tr(TextId::btn_stop,lang),part,28.f,0,st.playing||st.loading))
                bus.request_stop();
            if (!st.last_error.empty()) ui->text_wrapped(ctx,st.last_error.c_str(),WUWACAMERA_UI_COLOR_ERR);
        }
        ui->end_card(ctx);
    }
    static const char* localized(uint32_t lang, const std::array<const char*, 6>& labels) {
        return labels[(std::min)(lang, 5u)];
    }

    void favorite_status(const WuWaCameraUiApiV1* ui, void* ctx, uint32_t lang) const {
        if (favorite_save_failed_)
            ui->text_wrapped(ctx, localized(lang, {"收藏保存失败，请检查 INI 文件。", "Could not save favorites. Check the INI file.",
                "お気に入りを保存できません。", "즐겨찾기를 저장할 수 없습니다.", "Не удалось сохранить избранное.", "收藏儲存失敗，請檢查 INI 檔案。"}),
                WUWACAMERA_UI_COLOR_ERR);
    }

    static bool toggle(const WuWaCameraUiApiV1* ui, void* ctx, const char* id, const char* label,
                       bool& value, bool enabled) {
        const std::string caption = std::string(value ? "☑ " : "☐ ") + label;
        if (!ui->pill_button(ctx, id, caption.c_str(), ui->get_avail_width(ctx), 26.0f, value, enabled)) return false;
        value = !value;
        return true;
    }

    static const char* tr(TextId id, uint32_t lang) {
        return wuwa_live_settings::text_utf8(id, lang);
    }

    static const char* group_label(wuwa_live_catalog::ActionGroup g, uint32_t lang) {
        using G = wuwa_live_catalog::ActionGroup;
        switch (g) {
        case G::idle: return tr(TextId::grp_idle, lang);
        case G::stance: return localized(lang, {"拍照与站姿", "Portraits and Stances", "撮影と立ち姿", "촬영 및 서기", "Фото и стойки", "拍照與站姿"});
        case G::team: return tr(TextId::grp_team, lang);
        case G::sit: return tr(TextId::grp_sit, lang);
        case G::social: return tr(TextId::grp_social, lang);
        case G::talk: return tr(TextId::grp_talk, lang);
        case G::emote: return tr(TextId::grp_emote, lang);
        default: return tr(TextId::grp_special, lang);
        }
    }

    static const char* play_mode_label(int mode, uint32_t lang) {
        if (mode == wuwa_live_state::PLAY_MODE_LOOP) return tr(TextId::mode_loop, lang);
        if (mode == wuwa_live_state::PLAY_MODE_HOLD_END) return tr(TextId::mode_hold_end, lang);
        return tr(TextId::mode_once, lang);
    }

    void render_grouped_actions(
        const WuWaCameraUiApiV1* ui, void* ctx,
        const std::vector<const wuwa_live_catalog::Entry*>& items,
        const wuwa_live_state::RuntimeStatus& st,
        const std::vector<std::string>& favorites, uint32_t lang, bool can_play, int play_mode,
        bool pool_grid = false) {
        const float inner_w = ui->get_avail_width(ctx);
        constexpr float col_gap = 8.0f, star_gap = 2.0f, star_w = 28.0f;
        const size_t columns = inner_w >= 2.0f * 96.0f + col_gap ? 2u : 1u;
        const float col_w = columns == 2 ? (inner_w - col_gap) * 0.5f : inner_w;
        const float main_w = (std::max)(1.0f, col_w - star_w - star_gap);
        const bool can_edit = st.in_world && st.role_id > 0 && !st.skeleton_path.empty();

        for (size_t i = 0; i < items.size();) {
            const auto group = items[i]->group;
            size_t end = i;
            while (end < items.size() && items[end]->group == group
                && (items[end]->kind == wuwa_live_catalog::EntryKind::story) ==
                   (items[i]->kind == wuwa_live_catalog::EntryKind::story)) ++end;

            if (i != 0) ui->vspace(ctx, 8.0f);
            const std::string hdr = std::string(group_label(group, lang)) + " (" + std::to_string(end - i) + ")";
            ui->text(ctx, hdr.c_str(), WUWACAMERA_UI_COLOR_ACCENT);
            ui->vspace(ctx, 4.0f);

            for (size_t k = i; k < end; ++k) {
                const auto* e = items[k];
                if ((k - i) % columns != 0) ui->same_line(ctx, col_gap);
                const bool is_active = st.playing && e->matches_active_path(st.active_asset_path);
                const auto matches = [e](const std::string& id) {
                    return wuwa_live_catalog::catalog.find_by_id(id) == e;
                };
                const bool is_fav = std::any_of(favorites.begin(), favorites.end(), matches);
                const std::string btn_id = (pool_grid ? "##wl_pool_act_" : "##wl_act_") + e->id;
                const std::string btn_label = e->role_id != st.role_id
                    ? (wuwa_live_catalog::catalog.display_badge(e->role_id, e->role_key, {}, lang) + " · " + e->label(lang))
                    : e->label(lang);
                const std::string cmd = wuwa_live_catalog::catalog.library_command(*e, st.role_id, st.skeleton_path, play_mode);
                if (ui->pill_button(ctx, btn_id.c_str(), btn_label.c_str(), main_w, 30.0f, is_active, can_play && !cmd.empty())) {
                    if (is_active && !pool_grid) wuwa_live_state::bus.request_stop();
                    else wuwa_live_state::bus.request_play(cmd, play_mode);
                }
                ui->same_line(ctx, star_gap);
                const std::string fav_id = (pool_grid ? "##wl_pool_fav_" : "##wl_fav_") + e->id;
                if (ui->pill_button(ctx, fav_id.c_str(), is_fav ? "★" : "☆", star_w, 30.0f, is_fav, can_edit)) {
                    toggle_saved_action(*e,favorites);
                }
                if ((k - i + 1) % columns == 0 && k + 1 < end) ui->vspace(ctx, 4.0f);
            }
            i = end;
        }
    }

    void render_faces(const WuWaCameraUiApiV1* ui, void* ctx, const wuwa_live_state::RuntimeStatus& st,
                      uint32_t lang, wuwa_live_settings::Values& values, bool& changed,[[maybe_unused]] RenderSurface surface) {
        auto& editor=wuwa_live_face::editor;
        const auto schema=wuwa_live_state::bus.read_face_schema();
        editor.sync(schema);
#ifdef IMGUI_VERSION_NUM
        if(surface==RenderSurface::reshade) { editor.draw_inline(lang); return; }
#endif
        (void)values; (void)changed;
        editor.draw_host(ui,ctx,st,lang);
    }

#ifdef IMGUI_VERSION_NUM
    struct DuoPicker {
        wuwa_live_duo::Scene& scene;
        const wuwa_live_state::RuntimeStatus& player;
        int actor; // -1 = player, 0..2 = companion slot 1..3
        bool picked=false;
    };
    int motion_roles(uint32_t lang,uint64_t texture,float width,int selected){
        namespace cat=wuwa_live_catalog;
        namespace ui=wuwa_live_ui;
        const bool zh=lang==0;
        int picked=0;
        ImGui::BeginGroup();{
            ImGui::SetNextItemWidth(-1.f);
            if(wuwa_live_ui::input_with_hint("##role_search",zh?"搜索角色名称":"Search roles",role_search_.data(),role_search_.size()))host_role_page_=0;
            const auto roles=cat::catalog.source_roles();
            std::vector<size_t> matches;const auto query=cat::to_lower_ascii(role_search_.data());
            for(size_t i=0;i<roles.size();++i){const auto label=cat::catalog.display_badge(roles[i]->role_id,{},{},lang);if(query.empty()||cat::to_lower_ascii(label).find(query)!=label.npos||cat::to_lower_ascii(roles[i]->role_key).find(query)!=std::string::npos)matches.push_back(i);}
            host_role_page_=(std::min)(host_role_page_,matches.empty()?size_t{0}:(matches.size()-1)/24);
            const float cell=(width-25)/6;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(5,5));
            ui::FontScope role_font(12);
            for(size_t i=host_role_page_*24;i<(std::min)(matches.size(),host_role_page_*24+24);++i){
                if((i-host_role_page_*24)%6)ImGui::SameLine();const auto* role=roles[matches[i]];const auto label=cat::catalog.display_badge(role->role_id,{},{},lang);ImGui::PushID(role->role_id);
                if(avatar_card("##role",label.c_str(),role->role_id,texture,cell,selected==role->role_id))picked=role->role_id;
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",label.c_str());ImGui::PopID();
            }
            ImGui::PopStyleVar();
            ui::pager("##role_pages",host_role_page_,matches.size(),24,zh);
        }ImGui::EndGroup();
        return picked;
    }
    void render_actions_inline(const wuwa_live_state::RuntimeStatus& st,uint32_t lang,bool can_play,uint64_t texture,DuoPicker* picker=nullptr) {
        namespace cat=wuwa_live_catalog;namespace ui=wuwa_live_ui;auto& bus=wuwa_live_state::bus;
        const bool guest=picker&&picker->actor>=0;
        auto* track=picker?(guest?&picker->scene.slot_track(picker->actor):&picker->scene.main):nullptr;
        auto* linked=(picker&&picker->scene.mirror)?&picker->scene:nullptr;
        const int play_mode = track?1:wuwa_live_settings::store.get().play_mode;
        const bool zh=lang==0;const float width=ImGui::GetContentRegionAvail().x;
        auto select_source=[&](int role,bool own){
            current_role_filter_=own;source_role_=role;host_roles_open_=false;library_page_=0;
            action_favorites_=false;library_search_[0]=0;library_category_=cat::LibraryCategory::all;
        };
        const float cell=(width-12)/3;
        if(ui::choice(zh?"当前角色":"Current",current_role_filter_&&!host_roles_open_,ImVec2(cell,32)))select_source(st.role_id,true);
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"全部角色":"All roles",!source_role_&&!host_roles_open_&&!action_favorites_,ImVec2(cell,32)))select_source(0,false);
        ImGui::SameLine(0,6);
        const auto name=source_role_&&!current_role_filter_?cat::catalog.display_badge(source_role_,{},{},lang):(zh?"选择角色":"Choose role");
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign,ImVec2(0,.5f));
        if(ui::choice((name+"###motion_choose_role").c_str(),host_roles_open_,ImVec2(cell,32))){host_roles_open_=!host_roles_open_;role_search_[0]=0;host_role_page_=0;}
        ImGui::PopStyleVar();
        const auto arrow_lo=ImGui::GetItemRectMin(),arrow_hi=ImGui::GetItemRectMax();
        const float ax=arrow_hi.x-10,ay=(arrow_lo.y+arrow_hi.y)*.5f,dy=host_roles_open_?-2.f:2.f;
        ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(ax-3,ay-dy),ImVec2(ax+3,ay-dy),ImVec2(ax,ay+dy),ImGui::GetColorU32(host_roles_open_?ImGuiCol_CheckMark:ImGuiCol_Text));
        if(host_roles_open_){
            if(int picked=motion_roles(lang,texture,width,current_role_filter_?0:source_role_))select_source(picked,false);
        }else{
            ImGui::SetNextItemWidth((std::max)(100.f,width-116));
            if(wuwa_live_ui::input_with_hint("##motion_search",source_role_?(zh?"搜索当前来源的动作":"Search selected role"):(zh?"搜角色和动作，如 菲比 展示":"Role and motion"),library_search_.data(),library_search_.size()))library_page_=0;
            ImGui::SameLine();{ui::FontScope font(12);if(ui::check(zh?"共享收藏":"Shared favorites",&action_favorites_)){
                library_page_=0;
                if(action_favorites_){action_packs_=wuwa_live_settings::store.shared_actions();action_pack_.clear();current_role_filter_=false;source_role_=0;library_category_=cat::LibraryCategory::all;library_search_[0]=0;}
            }}
            if(action_favorites_&&!action_packs_.empty()){
                using Files=wuwa_live_pose::PoseFiles;
                const std::string mine=zh?"我的收藏":"My favorites";
                ImGui::SetNextItemWidth(-1);
                if(ImGui::BeginCombo("##action_pack",action_pack_.empty()?mine.c_str():Files::utf8(action_pack_).c_str())){
                    if(ImGui::Selectable(mine.c_str(),action_pack_.empty())){action_pack_.clear();library_page_=0;}
                    for(const auto& pack:action_packs_){
                        if(ImGui::Selectable(Files::utf8(pack).c_str(),action_pack_==pack)){
                            action_pack_=pack;pack_ids_=wuwa_live_settings::store.shared_actions(pack);library_page_=0;
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            const char* categories_zh[]{"全部","自然待机","站姿换姿","展示","特殊","剧情","坐卧","通用"};
            const char* categories_en[]{"All","Idle","Stance","Showcase","Special","Story","Sit","General"};
            {ui::FontScope font(14);ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(5,5));
            for(int i=0;i<8;++i){
                if(i%4)ImGui::SameLine();const bool selected=static_cast<int>(library_category_)==i;
                if(ui::choice((zh?categories_zh:categories_en)[i],selected,ImVec2((width-15)/4,30))){library_category_=static_cast<cat::LibraryCategory>(i);library_page_=0;}
            }
            ImGui::PopStyleVar();}
            const auto favorites=wuwa_live_settings::store.favorites();const auto query=cat::to_lower_ascii(library_search_.data());
            std::vector<const cat::Entry*> records;
            const auto saved = cat::catalog.favorite_entries(favorites, source_role_);
            const bool sharing=action_favorites_&&!action_pack_.empty();
            const auto imported=sharing?cat::catalog.favorite_entries(pack_ids_,source_role_):std::vector<const cat::Entry*>{};
            const auto& candidates = sharing?imported:action_favorites_?saved:body_list(st.role_id);
            for(const auto* entry:candidates){
                if(library_category_!=cat::LibraryCategory::all&&cat::library_category(entry->group)!=library_category_)continue;
                if(!cat::catalog.matches_action(*entry,query))continue;
                records.push_back(entry);
            }
            if(records.empty())ui::muted(zh?"没有匹配动作，点「全部角色」重置":"No matches. Select All roles to reset.");
            library_page_=(std::min)(library_page_,records.empty()?size_t{0}:(records.size()-1)/6);
            if(favorite_save_failed_)ui::muted(zh?"收藏保存失败，请检查目录写入权限":"Could not save favorites");
            if(!st.last_error.empty()){ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(255,118,118,255));ImGui::TextWrapped("%s",st.last_error.c_str());ImGui::PopStyleColor();}
            ImGui::Separator();
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(4,0));
            for(size_t i=library_page_*6;i<(std::min)(records.size(),library_page_*6+6);++i){
                const auto& entry=*records[i];ImGui::PushID(entry.id.c_str());
                const auto command=can_play&&st.stage!="PHOTO"?cat::catalog.library_command(entry,st.role_id,st.skeleton_path,play_mode):std::string{};
                const bool mixed=source_role_==0;const float height=mixed?44.f:36.f;
                const auto main_command=linked?cat::catalog.library_command(entry,picker->player.role_id,picker->player.skeleton_path,1):std::string{};
                ImGui::BeginDisabled(command.empty()||(linked&&(main_command.empty()||!linked->accepts_any(entry))));
                const bool clicked=ImGui::InvisibleButton("##motion",ImVec2(width-36,height));
                const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();auto* draw=ImGui::GetWindowDrawList();
                if(library_entry_==entry.id||ImGui::IsItemHovered())draw->AddRectFilled(lo,hi,ImGui::GetColorU32(library_entry_==entry.id?ImGuiCol_ButtonActive:ImGuiCol_ButtonHovered),5);
                float x=lo.x+8;
                if(const auto* avatar=wuwa_live_avatars::find(entry.role_id);mixed&&avatar&&texture){draw->AddImageRounded(ImTextureRef(texture),ImVec2(x,lo.y+8),ImVec2(x+28,lo.y+36),ImVec2(avatar->u0,avatar->v0),ImVec2(avatar->u1,avatar->v1),IM_COL32_WHITE,4);x+=35;}
                draw->PushClipRect(lo,hi,true);
                draw->AddText(ImVec2(x,lo.y+(mixed?3:(height-ImGui::GetFontSize())*.5f)),ImGui::GetColorU32(ImGuiCol_Text),entry.label(lang).c_str());
                if(mixed){ui::FontScope font(12);const auto source=cat::catalog.display_badge(entry.role_id,entry.role_key,{},lang);draw->AddText(ImVec2(x,lo.y+23),ImGui::GetColorU32(ImGuiCol_TextDisabled),source.c_str());}
                draw->PopClipRect();if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))ImGui::SetTooltip("%s",entry.label(lang).c_str());
                if(clicked){
                    library_entry_=entry.id;
                    if(picker)picker->picked=true;
                    if(linked){
                        linked->link_motion(entry,bus.library_rate_percent.load()*.01f);
                        bus.request_play(main_command,1);
                    }else{
                        if(track){track->action=entry.id;track->time=0;track->paused=false;}
                        if(!guest)bus.request_play(command,play_mode);
                    }
                }ImGui::EndDisabled();ImGui::SameLine(0,4);
                const bool favorite=std::find(saved.begin(),saved.end(),&entry)!=saved.end();
                const bool can_fav=st.in_world;
                ImGui::BeginDisabled(!can_fav);ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(0,0,0,0));
                if(ImGui::Button(favorite?"★":"☆",ImVec2(32,height)))toggle_saved_action(entry,favorites);
                ImGui::PopStyleColor();ImGui::EndDisabled();ImGui::Separator();ImGui::PopID();
            }
            ImGui::PopStyleVar();ImGui::Dummy(ImVec2(0,0));
            ui::pager("##motion_pages",library_page_,records.size(),6,zh);
        }
        ImGui::Separator();
        if(track)return;
        ImGui::BeginDisabled(!st.playing);if(ImGui::Button(st.paused?(zh?"继续":"Resume"):(zh?"暂停":"Pause"),ImVec2(58,32)))bus.request_toggle_pause();ImGui::EndDisabled();ImGui::SameLine();
        ImGui::SetNextItemWidth(104);
        {ui::FontScope font(13);const char* labels_zh[]{"播放一次","无缝循环","播完定格"};const char* labels_en[]{"Play once","Loop","Hold end"};const auto* labels=zh?labels_zh:labels_en;
        if (ImGui::BeginCombo("##motion_mode", labels[play_mode])) {
            for (int i = 0; i < 3; ++i)
                if (ImGui::Selectable(labels[i], play_mode == i)) select_play_mode(i);
            ImGui::EndCombo();
        }}
        ImGui::SameLine();{ui::FontScope font(12);const float number_width=ImGui::CalcTextSize("2.00×").x;
        if(ui::slider("##motion_rate",&library_rate_,.25f,2,width-58-104-58-number_width-24))bus.request_set_rate(library_rate_);
        ImGui::SameLine();ImGui::Text("%.2f×",library_rate_);}ImGui::SameLine();
        ImGui::BeginDisabled(!st.playing&&!st.loading);if(ImGui::Button(zh?"停止":"Stop",ImVec2(58,32))){bus.request_stop();library_entry_.clear();}ImGui::EndDisabled();
        if(!st.last_error.empty())ImGui::TextWrapped("%s",st.last_error.c_str());
    }

    static bool avatar_draw_available() {
        const auto* table = imgui_function_table_instance();
        return table && table->ImDrawList_AddImageRounded && table->GetWindowDrawList && table->InvisibleButton
            && table->GetItemRectMin && table->GetItemRectMax && table->CalcTextSize;
    }

    static bool avatar_card(const char* id, const char* name, int role, uint64_t texture, float width, bool selected) {
        const auto* uv = wuwa_live_avatars::find(role);
        const float image = (std::min)(40.f, (std::max)(1.f, width - 12.f));
        const float height=image+ImGui::GetFontSize()*1.45f+16.f;
        if (!uv || !texture || !avatar_draw_available()) {
            const std::string label = std::string(name) + "###" + id;
            if (selected) ImGui::PushStyleColor(ImGuiCol_Button, wuwa_live_ui::selected_bg_col());
            const bool clicked = ImGui::Button(label.c_str(), ImVec2(width, height));
            if (selected) ImGui::PopStyleColor();
            return clicked;
        }
        const bool clicked = ImGui::InvisibleButton(id, ImVec2(width, height), ImGuiButtonFlags_EnableNav);
        const bool hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(lo,hi,selected?wuwa_live_ui::selected_bg_col():hovered?wuwa_live_ui::hover_bg_col():wuwa_live_ui::card_bg_col(),5.f);
        const ImVec2 image_min(lo.x + (width - image) * 0.5f, lo.y + 5.f);
        draw->AddImageRounded(ImTextureRef(texture), image_min, ImVec2(image_min.x + image, image_min.y + image),
            ImVec2(uv->u0, uv->v0), ImVec2(uv->u1, uv->v1), IM_COL32_WHITE, 6.f);
        std::string shown=name;
        if(ImGui::CalcTextSize(shown.c_str()).x>width-4){
            do{size_t start=shown.size()-1;while(start&&(static_cast<unsigned char>(shown[start])&0xc0)==0x80)--start;shown.resize(start);}while(!shown.empty()&&ImGui::CalcTextSize((shown+"…").c_str()).x>width-4);
            shown+="…";
        }
        const ImVec2 name_size=ImGui::CalcTextSize(shown.c_str());
        const float name_x = lo.x + (std::max)(5.f, (width - name_size.x) * 0.5f);
        const float name_y=image_min.y+image+4.f+ImGui::GetFontSize()*.225f;
        draw->PushClipRect(lo, ImVec2(hi.x - 5.f, hi.y), true);
        draw->AddText(ImVec2(name_x,name_y),IM_COL32(232,239,246,255),shown.c_str());
        draw->PopClipRect();
        return clicked;
    }


#endif

public:
#ifdef IMGUI_VERSION_NUM
    bool needs_avatar_texture(bool standalone) {
        std::scoped_lock lock(library_mutex_);
        return standalone&&avatar_draw_available()&&page_tab_==0;
    }

    bool draw_library_overlays(uint64_t, bool) { return false; }

#endif

    bool standalone_open() const { return standalone_open_.load(); }
    bool host_requested() const { return host_requested_.load(std::memory_order_acquire); }
    void set_standalone_open(bool v) {
        if(v)host_requested_.store(true,std::memory_order_release);
        standalone_open_.store(v);
    }
    void toggle_standalone() { set_standalone_open(!standalone_open()); }
    void mark_dock_seen() { dock_seen_ = true; }
    bool consume_dock_seen() {
        const bool s = dock_seen_;
        dock_seen_ = false;
        return s;
    }

    static const char* __cdecl get_tab_title(void*, uint32_t language) {
        (void)language;return "WuWaLive";
    }

    static void __cdecl reset_tab(void*) {
        wuwa_live_settings::store.reset_defaults();
        wuwa_live_settings::store.save();
        wuwa_live_state::bus.request_stop();
        wuwa_live_native_bones::studio.stop();
    }

    static void __cdecl render_tab_callback(void* user_data, const WuWaCameraUiApiV1* ui, void* ui_ctx) {
        if (!user_data || !ui || ui->size < sizeof(WuWaCameraUiApiV1)) return;
        static_cast<Controller*>(user_data)->host_requested_.store(true,std::memory_order_release);
#ifdef WUWA_LIVE_WITH_EMBEDDED_UI
        wuwa_live_f11::Failure failure{};
        const auto surface = wuwa_live_f11::touch(ui->language, failure);
        const bool zh = ui->language == 0 || ui->language == 5;
        if (surface == wuwa_live_f11::Touch::preparing && ui->text_wrapped)
            ui->text_wrapped(ui_ctx, zh ? "正在准备 WuWaLive 界面，请稍候。" : "Preparing WuWaLive UI. Please wait.",
                WUWACAMERA_UI_COLOR_MUTED);
        if (surface == wuwa_live_f11::Touch::failed && ui->text_wrapped) {
            ui->text_wrapped(ui_ctx, zh ? "WuWaLive 界面暂不可用。" : "WuWaLive UI is unavailable.",
                WUWACAMERA_UI_COLOR_ERR);
            ui->text_wrapped(ui_ctx, failure.data(), WUWACAMERA_UI_COLOR_MUTED);
        }
        if (surface != wuwa_live_f11::Touch::no_host) return;
#endif
        static_cast<Controller*>(user_data)->render_content(ui, ui_ctx,0,RenderSurface::host_api);
    }

#ifdef IMGUI_VERSION_NUM
    float preferred_content_height() const { return compact_content_height_; }
#ifdef WUWA_EMBEDDED_PREVIEW
    wuwa_live_preview::Viewport viewport_;
    std::unique_ptr<wuwa_live_preview::StageViewport> timeline_;
    uint64_t studioSerial_{},studioPending_{};
    #include "WuWaLiveTimelinePanel.inl"
#endif
    float preferred_content_width() const {
#ifdef WUWA_EMBEDDED_PREVIEW
        if(timeline_)return float(timeline_->layout);
        if(viewport_.open)return studio_size_==3?940.f:studio_size_==0?960.f:studio_size_==1?1180.f:1440.f;
#endif
        const bool mmd_side=actor_mode_&&cast_page_==6&&project_side_open();
        return (actor_mode_?(cast_large_||mmd_side):(duo_mode_ && stage_expanded_)) ? 760.f : 0.f; }
    #include "WuWaLiveStudioPanel.inl"
    #include "WuWaLiveActorBones.inl"
    int cast_mask_=1,cast_origin_=0,cast_zoom_=4;
    bool cast_large_=false,cast_snap_=false,cast_box_=false;
    ImVec2 cast_view_{},cast_start_{},cast_pan_{};
    wuwa_live_duo::ActorStage cast_before_;

    void select_cast(int i,bool toggle){
        constexpr int N=wuwa_live_duo::ActorStage::max_actors;
        if(toggle && (cast_mask_&(1<<i)) && cast_mask_!=(1<<i)){
            cast_mask_&=~(1<<i);
            if(actor_selection_==i)for(int k=0;k<N;++k)if(cast_mask_&(1<<k)){actor_selection_=k;break;}
        }else{
            actor_selection_=i;
            cast_mask_=(toggle?cast_mask_:0)|(1<<i);
        }
    }

    void draw_actor_map(wuwa_live_duo::ActorStage& stage,float width,float height,uint64_t texture,bool zh){
        namespace ui=wuwa_live_ui;
        const auto& io=ImGui::GetIO();
        const auto mouse=io.MousePos;
        const int all=stage.occupied();
        const int focus=actor_selection_;
        auto& guide=wuwa_live_duo::desk.guide_origin;
        const bool showing=guide.load()==stage.origin;
        const float cell=(width-24)/5;
        if(ui::choice(zh?"全选":"Select all",cast_mask_==all,ImVec2(cell,26)))cast_mask_=all;
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"单选":"Single",cast_mask_==(1<<focus),ImVec2(cell,26)))cast_mask_=1<<focus;
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"吸附":"Snap",cast_snap_,ImVec2(cell,26)))cast_snap_=!cast_snap_;
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"全景":"Fit",false,ImVec2(cell,26))){cast_zoom_=1;cast_view_={};}
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"坐标轴":"Marker",showing,ImVec2(cell,26)))guide.store(showing?0:stage.origin);
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"金圈为起点，红轴向右、绿轴向前、蓝轴向上，各 1 米。关闭面板时隐藏":"Show stage origin and forward in game while the panel is open");
        const auto top=ImGui::GetCursorScreenPos();
        const ImVec2 bottom(top.x+width,top.y+height);
        const ImVec2 mid(top.x+width*.5f,top.y+height*.5f);
        constexpr float extent=wuwa_live_duo::ActorStage::extent;
        const float base=(std::min)(width-50,height-50)/(extent*2);
        ImGui::InvisibleButton("##actor_map",ImVec2(width,height),ImGuiButtonFlags_MouseButtonLeft|
            ImGuiButtonFlags_MouseButtonRight|ImGuiButtonFlags_MouseButtonMiddle);
#ifdef wuwa_live_panel
        // The private F11 renderer owns the wheel while the map is hovered.
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
#endif
        if(ImGui::IsItemHovered() && io.MouseWheel!=0){
            const int next=std::clamp(io.MouseWheel>0?cast_zoom_*2:cast_zoom_/2,1,16);
            const float shift=(1.f/float(cast_zoom_)-1.f/float(next))/base;
            cast_view_.x+=(mouse.x-mid.x)*shift;
            cast_view_.y-=(mouse.y-mid.y)*shift;
            cast_zoom_=next;
        }
        const float scale=base*float(cast_zoom_);
        if(ImGui::IsItemClicked(2)){cast_pan_=cast_view_;cast_start_=mouse;}
        if(ImGui::IsItemActive() && ImGui::IsMouseDown(2)){
            cast_view_.x=cast_pan_.x-(mouse.x-cast_start_.x)/scale;
            cast_view_.y=cast_pan_.y+(mouse.y-cast_start_.y)/scale;
        }
        cast_view_.x=std::clamp(cast_view_.x,-extent,extent);
        cast_view_.y=std::clamp(cast_view_.y,-extent,extent);
        if(cast_zoom_==1)cast_view_={};
        const ImVec2 center(mid.x-cast_view_.x*scale,mid.y+cast_view_.y*scale);
        auto point=[&](const auto& a){return ImVec2(center.x+a.side*scale,center.y-a.forward*scale);};
        if(ImGui::IsItemClicked(0)||ImGui::IsItemClicked(1)){
            float best=20;
            int hit=-1;
            for(int k=0;k<wuwa_live_duo::ActorStage::max_actors;++k)if(all&(1<<k)){
                const auto p=point(stage.actors[k]);
                const float distance=std::hypot(mouse.x-p.x,mouse.y-p.y);
                if(distance<best || (distance==best&&k==focus)){best=distance;hit=k;}
            }
            cast_box_=hit<0 && ImGui::IsItemClicked(0);
            if(hit>=0){
                if(io.KeyShift || !(cast_mask_&(1<<hit)))select_cast(hit,io.KeyShift);
                else actor_selection_=hit;
            }
            cast_start_=mouse;
            cast_before_=stage;
        }
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled(top,bottom,IM_COL32(13,21,32,255),8);
        draw->PushClipRect(top,bottom,true);
        const int grid=cast_zoom_==1?500:cast_zoom_==2?200:100;
        for(int n=-int(extent)/grid;n<=int(extent)/grid;++n){
            const auto color=n==0?IM_COL32(60,90,111,255):IM_COL32(31,48,67,255);
            const float x=center.x+float(n)*grid*scale,y=center.y+float(n)*grid*scale;
            draw->AddLine(ImVec2(x,top.y+12),ImVec2(x,top.y+height-12),color);
            draw->AddLine(ImVec2(top.x+12,y),ImVec2(top.x+width-12,y),color);
        }

        if(ImGui::IsItemActive() && !ImGui::IsMouseDown(2)){
            if(cast_box_){
                const ImVec2 lo(std::min(mouse.x,cast_start_.x),std::min(mouse.y,cast_start_.y));
                const ImVec2 hi(std::max(mouse.x,cast_start_.x),std::max(mouse.y,cast_start_.y));
                draw->AddRectFilled(lo,hi,IM_COL32(77,208,225,30));
                draw->AddRect(lo,hi,IM_COL32(77,208,225,220));
                int mask=0;
                for(int k=0;k<wuwa_live_duo::ActorStage::max_actors;++k)if(all&(1<<k)){
                    const auto p=point(stage.actors[k]);
                    if(p.x>=lo.x&&p.x<=hi.x&&p.y>=lo.y&&p.y<=hi.y)mask|=1<<k;
                }
                if(mask){
                    cast_mask_=mask;
                    if(!(mask&(1<<actor_selection_)))for(int k=0;k<wuwa_live_duo::ActorStage::max_actors;++k)if(mask&(1<<k)){actor_selection_=k;break;}
                }
            }else if(!io.KeyShift && cast_before_.origin==stage.origin){
                auto draft=cast_before_;
                auto& lead=draft.actors[actor_selection_];
                if(ImGui::IsMouseDown(1)){
                    const auto p=point(lead);
                    if(std::hypot(mouse.x-p.x,mouse.y-p.y)>8.f){
                        float heading=std::atan2(mouse.x-p.x,p.y-mouse.y)*57.2957795f;
                        if(cast_snap_)heading=std::round(heading/15)*15;
                        draft.transform(cast_mask_,0,0,0,heading-lead.yaw);
                    }
                }else if(ImGui::IsMouseDragging(0,1.f)){
                    float dx=(mouse.x-cast_start_.x)/scale,dy=(cast_start_.y-mouse.y)/scale;
                    if(cast_snap_){
                        dx=std::round((lead.side+dx)/10)*10-lead.side;
                        dy=std::round((lead.forward+dy)/10)*10-lead.forward;
                    }
                    draft.transform(cast_mask_,dx,dy,0,0);
                }
                for(int k=0;k<wuwa_live_duo::ActorStage::max_actors;++k)if(cast_mask_&(1<<k)){
                    const auto& src=draft.actors[k];
                    auto& dst=stage.actors[k];
                    if(src.session!=dst.session)continue;
                    dst.side=src.side;dst.forward=src.forward;dst.yaw=src.yaw;
                }
            }
        }
        int first=-1,count=0;
        for(int k=0;k<wuwa_live_duo::ActorStage::max_actors;++k)if(cast_mask_&(1<<k)){
            if(first<0)first=k;
            else if(count==1 && (cast_mask_>>(k+1))==0){
                const auto& a=stage.actors[first];const auto& b=stage.actors[k];
                draw->AddLine(point(a),point(b),IM_COL32(255,222,148,180),2.f);
                char label[40]{};
                std::snprintf(label,sizeof(label),"%.0f cm",std::hypot(a.side-b.side,a.forward-b.forward));
                draw->AddText(ImVec2(top.x+8,top.y+6),IM_COL32(255,222,148,255),label);
            }
            ++count;
        }
        // The free stage is fixed at the player's starting transform.
        constexpr ImU32 origin_color=IM_COL32(255,214,142,255);
        const auto& chosen=stage.actors[actor_selection_];
        if(count==1){
            draw->AddLine(center,point(chosen),IM_COL32(255,214,142,145),1.5f);
            char label[64]{};
            std::snprintf(label,sizeof(label),zh?"距起点 %.2f 米":"Origin %.2f m",std::hypot(chosen.side,chosen.forward)*.01f);
            draw->AddText({top.x+9,top.y+6},origin_color,label);
        }
        const float cx=center.x,cy=center.y;
        draw->AddCircleFilled(center,14,IM_COL32(44,39,36,255),32);
        draw->AddCircle(center,14,origin_color,32,1.6f);
        draw->AddTriangleFilled({cx,cy-23},{cx-5,cy-16},{cx+5,cy-16},origin_color);
        draw->AddCircleFilled({cx,cy-4},3.8f,origin_color,16);
        draw->AddRectFilled({cx-7,cy+1},{cx+7,cy+7},origin_color,3);
        {
            wuwa_live_ui::FontScope mapFont(12);
            const char* title=zh?"起点":"Origin";
            draw->AddText({cx-ImGui::CalcTextSize(title).x*.5f,cy+17},origin_color,title);
            draw->AddText({top.x+9,bottom.y-22},IM_COL32(158,180,201,255),grid==500?(zh?"每格 5 米":"Grid 5 m"):grid==200?(zh?"每格 2 米":"Grid 2 m"):(zh?"每格 1 米":"Grid 1 m"));
        }
        const auto zoom=std::to_string(cast_zoom_)+"x";
        draw->AddText(ImVec2(bottom.x-34,top.y+6),IM_COL32(146,232,244,255),zoom.c_str());
        constexpr int N=wuwa_live_duo::ActorStage::max_actors;
        for(int n=0;n<N;++n){
            const int k=(actor_selection_+1+n)%N;
            const auto& a=stage.actors[k];
            if(a.model<0)continue;
            const auto p=point(a);
            const auto color=actor_accent(k-1);
            const float yaw=a.yaw*.0174532925f;
            draw->AddLine(p,ImVec2(p.x+std::sin(yaw)*22,p.y-std::cos(yaw)*22),color,4);
            draw->AddCircleFilled(p,16,IM_COL32(25,36,45,255));
            if(const auto* uv=wuwa_live_avatars::find(wuwa_live_duo::roles[a.model].id);uv&&texture&&avatar_draw_available())
                draw->AddImageRounded(ImTextureRef(texture),ImVec2(p.x-15,p.y-15),ImVec2(p.x+15,p.y+15),
                    ImVec2(uv->u0,uv->v0),ImVec2(uv->u1,uv->v1),IM_COL32_WHITE,15);
            draw->AddCircle(p,16,color,32,(cast_mask_&(1<<k))?3.f:1.f);
            if(k==actor_selection_)draw->AddCircle(p,19,IM_COL32_WHITE,32);
            draw->AddCircleFilled(ImVec2(p.x+13,p.y+12),8,color);
            wuwa_live_ui::FontScope font(11);
            draw->AddText(ImVec2(p.x+10,p.y+5),IM_COL32(10,20,30,255),std::to_string(k+1).c_str());
        }
        draw->PopClipRect();
    }

    void draw_captures(const wuwa_live_duo::ActorStage& snapshot,int focus,float width,bool zh){
        namespace ui=wuwa_live_ui;
        using Files=wuwa_live_pose::PoseFiles;
        auto& d=wuwa_live_duo::desk;
        ImGui::SetNextItemWidth(width);
        ui::input_with_hint("##capture_name",zh?"名称 · 留空按时间命名":"Name or leave blank for timestamp",
            capture_name_.data(),capture_name_.size());
        ImGui::BeginDisabled(!snapshot.active());
        if(ui::choice(zh?"保存整场":"Save stage",true,ImVec2(width,30))){
            const auto name=L"S - "+(capture_name_[0]?Files::wide(capture_name_.data()):Files::timestamp());
            const auto text=snapshot.capture(-1);
            if(text.empty())capture_result_=zh?"请等待演员全部就位":"Wait for all actors";
            else if(d.captures.save_text(name,text)){
                captures_=d.captures.list();capture_name_.fill(0);
                capture_result_=zh?"场景已保存":"Stage saved";
            }else capture_result_=zh?"检查名称或重名":"Check name or duplicate";
        }
        ImGui::EndDisabled();
        ui::muted(zh?"读取整场将替换演员和站位":"Load replaces the cast and placement");
        if(!capture_result_.empty())ImGui::TextWrapped("%s",capture_result_.c_str());
        if(ui::choice(zh?"整场":"Stages",!show_pose_files_,ImVec2((width-6)/2,26)))show_pose_files_=false;
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"读取单人姿势":"Load pose",show_pose_files_,ImVec2((width-6)/2,26)))show_pose_files_=true;
        bool any=false;
        for(const auto& name:captures_){
            const auto basename=std::wstring_view(name).substr(name.find_last_of(L'/')+1);
            if(basename.starts_with(L"D - "))continue;
            const bool one=!basename.starts_with(L"S - ");
            if(one!=show_pose_files_)continue;
            any=true;
            const auto label=Files::utf8(name);
            ImGui::PushID(label.c_str());
            const bool load=ui::choice(one?(zh?"应用姿势":"Apply"):(zh?"读取整场":"Load stage"),false,ImVec2(100,28));
            ImGui::SameLine(0,8);
            ImGui::TextWrapped("%s",label.c_str());
            ImGui::PopID();
            if(!load)continue;
            std::string text;
            if(!d.captures.load_text(name,text)||(!text.starts_with(one?"Pose1 ":"Stage1 ")&&!text.starts_with(one?"Pose2 ":"Stage2 ")&&!text.starts_with(one?"Pose3 ":"Stage3 ")&&!text.starts_with(one?"Pose4 ":"Stage4 ")&&!text.starts_with(one?"Pose5 ":"Stage5 ")&&!text.starts_with(one?"Pose6 ":"Stage6 ")&&!text.starts_with(one?"Pose7 ":"Stage7 ")&&!text.starts_with(one?"Pose8 ":"Stage8 ")&&!text.starts_with(one?"Pose9 ":"Stage9 "))){
                capture_result_=zh?"存档无效":"Invalid file";
                continue;
            }
            std::scoped_lock lock(d.mutex);
            if(d.enabled || !d.stage.restore(text,focus)){
                capture_result_=zh?"角色不匹配或存档不可用":"Role mismatch or invalid file";
                continue;
            }
            int lead=focus;
            if(!one)for(int k=0;k<wuwa_live_duo::ActorStage::max_actors;++k)if(d.stage.actors[k].model>=0){lead=k;break;}
            select_cast(lead,false);
            partner_picker_open_=false;
            cast_zoom_=4;
            studio_page(one?1:0);
            break;
        }
        if(!any)ui::muted(zh?"暂无存档":"No saves yet");
    }

    void draw_actor_pose(const wuwa_live_duo::ActorStage& snapshot,int i,float width,uint32_t lang,uint64_t texture){
        namespace duo=wuwa_live_duo;
        namespace ui=wuwa_live_ui;
        const bool zh=lang==0;
        const auto& a=snapshot.actors[i];
        const auto& role=duo::roles[a.model];
        const auto& library=wuwa_live_catalog::catalog;
        const auto* entry=library.find_by_id(a.action);
        const char* idle=zh?"默认待机":"Idle";
        auto playing=entry?entry->label(lang):std::string(idle);
        if(entry&&entry->role_id!=role.id)playing=library.display_badge(entry->role_id,entry->role_key,{},lang)+" · "+playing;
        ImGui::TextWrapped("%s  %s",a.held?(zh?"已定格":"Held"):(zh?"播放中":"Playing"),playing.c_str());
        const bool available=a.visible && a.length>0;
        const float third=(width-12)/3;
        ImGui::BeginDisabled(!available);
        const bool back=ui::choice(zh?"上一帧":"Prev frame",false,ImVec2(third,32));
        ImGui::SameLine(0,6);
        const bool toggle=ui::choice(a.held?(zh?"继续播放":"Resume"):(zh?"定格此刻":"Freeze"),a.held,ImVec2(third,32));
        ImGui::SameLine(0,6);
        const bool next=ui::choice(zh?"下一帧":"Next frame",false,ImVec2(third,32));
        float time=a.position;
        const bool scrub=ui::slider("##pose_time",&time,0,(std::max)(.001f,a.length-.001f),width);
        ImGui::Text("%.3f / %.3f s",time,a.length);
        float rate=a.rate;
        for(const float option:{.25f,.5f,1.f}){
            ImGui::SameLine(0,6);
            if(ui::choice(option==1?"1x":option==.5f?"0.5x":"0.25x",a.rate==option,ImVec2(54,23)))rate=option;
        }
        ImGui::EndDisabled();
        const float half=(width-6)/2;
        const bool freeze=ui::choice(zh?"全场定格":"Freeze all",false,ImVec2(half,28));
        ImGui::SameLine(0,6);
        const bool resume=ui::choice(zh?"全场播放":"Play all",false,ImVec2(half,28));
        bool fabric=a.offsets.fabric;
        if(wuwa_live_pose::fabric_supported(a.model)){
            if(ui::check(zh?"衣发物理":"Cloth and hair physics",&fabric)){
                auto& desk=duo::desk;
                std::scoped_lock lock(desk.mutex);
                auto& current=desk.stage.actors[i];
                if(!desk.enabled&&current.revision==a.revision){
                    current.offsets.fabric=fabric;
                    desk.stage.publish(i);
                }
            }
            ImGui::SameLine();
        }
        ui::muted(zh?"拖时间轴自动定格":"Scrub to hold");
        const char* selected=nullptr;
        namespace cat=wuwa_live_catalog;
        bool rebuild=pose_model_!=a.model;
        const float source_width=(width-12)/3;
        auto pick_source=[&](int id){
            pose_source_=id;pose_roles_open_=false;pose_query_[0]=0;
            pose_category_=cat::LibraryCategory::all;rebuild=true;
        };
        if(ui::choice(zh?"自身动作":"Own clips",pose_source_==-1&&!pose_roles_open_,ImVec2(source_width,30)))pick_source(-1);
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"全部角色":"All roles",!pose_source_&&!pose_roles_open_,ImVec2(source_width,30)))pick_source(0);
        ImGui::SameLine(0,6);
        auto name=pose_source_>0?library.display_badge(pose_source_,{},{},lang):(zh?"选择角色":"Choose role");
        if(ui::choice((name+"###cast_source").c_str(),pose_roles_open_,ImVec2(source_width,30))){
            pose_roles_open_=!pose_roles_open_;role_search_[0]=0;host_role_page_=0;
        }
        if(pose_roles_open_){
            if(int picked=motion_roles(lang,texture,width,pose_source_))pick_source(picked);
        }else{
            if(ui::choice(idle,!entry,ImVec2(90,29)))selected="";
            ImGui::SameLine(0,6);
            if(ui::choice(zh?"收藏夹":"Saved",pose_source_==-2,ImVec2(64,29)))pick_source(-2);
            ImGui::SameLine(0,6);
            if(entry){
                const auto ids=wuwa_live_settings::store.favorites();
                const bool starred=std::any_of(ids.begin(),ids.end(),[&](const auto& id){return library.find_by_id(id)==entry;});
                if(ui::choice(starred?"★":"☆",starred,ImVec2(30,29))){
                    toggle_saved_action(*entry,ids);
                    rebuild=true;
                }
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"收藏或取消当前动作":"Toggle current favorite");
                ImGui::SameLine(0,6);
            }
            ImGui::SetNextItemWidth(-1);
            rebuild|=ui::input_with_hint("##motion_query",pose_source_==0?(zh?"搜角色和动作，如 菲比 展示":"Role and motion"):(zh?"搜索当前来源的动作":"Search selected role"),pose_query_.data(),pose_query_.size());
            const char* labels[]{"全部","待机","站姿","展示","特殊","剧情","坐卧","通用",
                "All","Idle","Stance","Showcase","Special","Story","Sit","General"};
            for(int k=0;k<8;++k){
                if(k%4)ImGui::SameLine(0,5);
                if(ui::choice(labels[k+(zh?0:8)],int(pose_category_)==k,ImVec2((width-15)/4,26))){
                    pose_category_=static_cast<cat::LibraryCategory>(k);rebuild=true;
                }
            }
        }
        if(rebuild){
            const bool switched_model=pose_model_!=a.model;
            pose_model_=a.model;
            pose_page_=0;
            const auto keyword=cat::to_lower_ascii(pose_query_.data());
            if(switched_model&&pose_source_<0&&pose_source_!=-2&&library.all_body(role.id,role.id).empty())
                pose_source_=0;
            pose_choices_=pose_source_==-2?library.favorite_entries(wuwa_live_settings::store.favorites(),0):
                library.all_body(pose_source_<0?role.id:pose_source_,role.id);
            std::erase_if(pose_choices_,[&](const auto* e){
                if(pose_category_!=cat::LibraryCategory::all&&cat::library_category(e->group)!=pose_category_)return true;
                return !library.matches_action(*e,keyword)||duo::studio_command(role,e).empty();
            });
        }
        if(!pose_roles_open_){
            if(favorite_save_failed_)ui::muted(zh?"收藏保存失败":"Could not save favorite");
            if(pose_choices_.empty())ui::muted(zh?"没有匹配动作，点「全部角色」重置":"No matches. Select All roles to reset.");
            constexpr size_t page_size=8;
            ui::pager("##pose_pages",pose_page_,pose_choices_.size(),page_size,zh);
            const size_t start=pose_page_*page_size;
            for(size_t j=start;j<(std::min)(start+page_size,pose_choices_.size());++j){
                if((j-start)%2)ImGui::SameLine(0,6);
                const auto* motion=pose_choices_[j];
                ImGui::PushID(static_cast<int>(j));
                auto label=motion->label(lang);
                if(!pose_source_||pose_source_==-2)label=library.display_badge(motion->role_id,motion->role_key,{},lang)+" · "+label;
                if(ui::choice(label.c_str(),motion==entry,ImVec2(half,29)))selected=motion->id.c_str();
                if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))ImGui::SetTooltip("%s",label.c_str());
                ImGui::PopID();
            }
        }
        if(!(selected||back||next||scrub||toggle||freeze||resume||rate!=a.rate))return;
        auto& desk=duo::desk;
        std::scoped_lock lock(desk.mutex);
        auto& stage=desk.stage;
        if(desk.enabled || stage.actors[i].revision!=a.revision)return;
        if(rate!=a.rate){
            stage.actors[i].rate=rate;
            stage.publish(i);
        }else if(selected)stage.set_motion(i,selected);
        else if(back||next||scrub)stage.seek_pose(i,time,back?-1:next?1:0);
        else for(int k=0;k<wuwa_live_duo::ActorStage::max_actors;++k){
            auto& actor=stage.actors[k];
            if(actor.model<0 || (toggle && k!=i) || actor.revision!=snapshot.actors[k].revision)continue;
            const bool hold=toggle?!a.held:freeze;
            if(actor.held==hold)continue;
            actor.held=hold;
            stage.publish(k);
        }
    }

    static bool remove_avatar(int slot,int session,bool clicked,bool zh){
        auto p=ImGui::GetItemRectMin();
        ImVec2 center{p.x+12,p.y+12};
        const bool over=ImGui::IsItemHovered()&&ImGui::IsMouseHoveringRect(p,{p.x+25,p.y+25});
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddCircleFilled(center,10,over?IM_COL32(201,61,72,255):IM_COL32(29,35,48,225));
        for(float sign:{-1.f,1.f})draw->AddLine({center.x-4,center.y-sign*4},{center.x+4,center.y+sign*4},IM_COL32_WHITE,1.7f);
        if(!over)return false;
        ImGui::SetTooltip("%s",zh?"移除演员":"Remove actor");
        if(!clicked)return false;
        auto& desk=wuwa_live_duo::desk;
        std::scoped_lock lock(desk.mutex);
        if(desk.stage.actors[slot].session==session)desk.stage.assign(slot,-1);
        return true;
    }
    #include "WuWaLiveWorkspace.inl"
    void render_actor_stage(const wuwa_live_state::RuntimeStatus& status,uint32_t lang,uint64_t texture){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        const bool zh=lang==0;
        auto& d=duo::desk;
        duo::ActorStage snapshot;
        {
            std::scoped_lock lock(d.mutex);
            snapshot=d.stage;
        }
        const float width=ImGui::GetContentRegionAvail().x;
        if(cast_origin_!=snapshot.origin){
            cast_origin_=snapshot.origin;
            d.guide_origin.store(snapshot.origin);
            cast_zoom_=4;cast_view_={};cast_mask_=1<<actor_selection_;
        }
        cast_mask_&=snapshot.occupied();
        cast_mask_|=1<<actor_selection_;
        constexpr int N=duo::ActorStage::max_actors;
        const float card=(width-6.f*float(N-1))/float(N);
        int empty=-1;
        for(int i=0;i<N;++i){
            const auto& a=snapshot.actors[i];
            if(i)ImGui::SameLine(0,6.f);
            ImGui::PushID(i);
            bool clicked=false;
            if(a.model<0){
                if(empty<0)empty=i;
                const auto label=(zh?"+ 演员 ":"+ Actor ")+std::to_string(i+1);
                clicked=ui::choice(label.c_str(),actor_selection_==i,ImVec2(card,56.f+ImGui::GetFontSize()*1.45f));
            }else{
                const auto& r=duo::roles[a.model];
                clicked=avatar_card("##cast",zh?r.zh:r.en,r.id,texture,card,cast_page_==0?(cast_mask_&(1<<i))!=0:actor_selection_==i);
                if(remove_avatar(i,a.session,clicked,zh)){ImGui::PopID();return;}
            }
            ImGui::PopID();
            if(clicked){
                select_cast(i,cast_page_==0 && ImGui::GetIO().KeyShift && a.model>=0 && snapshot.actors[actor_selection_].model>=0);
                partner_picker_open_=a.model<0;
                cast_zoom_=4;cast_view_={a.side,a.forward};
                partner_filter_.fill(0);partner_picker_page_=0;
            }
        }
        const int i=actor_selection_;
        auto& a=snapshot.actors[i];
        const bool occupied=a.model>=0;
        if(a.error=="STUDIO_INVALID_CLIP" && occupied)
            ImGui::TextWrapped("%s",zh?"该动作与当前演员不兼容，已切回待机":"Incompatible motion. Returned to idle.");
        else if(!a.error.empty())ImGui::TextWrapped("%s",a.error.c_str());
        if(occupied){
            const auto& r=duo::roles[a.model];
            ImGui::Text(zh?"演员 %d · %s · %s":"Actor %d · %s · %s",i+1,zh?r.zh:r.en,
                a.visible?(zh?"已就位":"Ready"):(zh?"准备中":"Loading"));
        }else ui::muted(zh?"选择下方头像添加演员，允许重复选角":"Pick a portrait to add an actor. Duplicates allowed.");
        const bool ready=status.in_world&&status.host_ready&&!status.faulted&&wuwa_live_settings::store.get().enabled;
        ImGui::BeginDisabled(!ready);
        if(cast_page_==3){
            draw_captures(snapshot,i,width,zh);
            ImGui::EndDisabled();
            return;
        }
        int model=a.model;
        if(occupied){
            const float item=(width-18)/4;
#ifdef WUWA_EMBEDDED_PREVIEW
            const bool preview_supported=wuwa_live_preview::has_layout(model);
            ImGui::BeginDisabled(!preview_supported||!a.visible||a.length<=0);
            if(ui::choice(zh?"3D 编辑":"3D Edit",true,ImVec2(item+18,30))){
                if(cast_page_==4||cast_page_==2)studio_page(0);
                bone_part_=0;partner_picker_open_=false;
                toggle_preview(i,a.session);
            }
            ImGui::EndDisabled();
            if(!preview_supported&&ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s",zh?"该新角色暂未内置 3D 预览网格":"3D preview mesh not bundled for this role yet");
#else
            if(ui::choice(zh?"姿势":"Pose",cast_page_==2,ImVec2(item+18,30)))studio_page(2);
#endif
            ImGui::SameLine(0,6);
            ImGui::BeginDisabled(empty<0);
            if(ui::choice(zh?"复制":"Copy",false,ImVec2(item-10,30))){
                std::scoped_lock lock(d.mutex);
                if(!d.enabled && d.stage.actors[empty].model<0){
                    d.stage.assign(empty,model);
                    auto& copy=d.stage.actors[empty];
                    copy.forward=a.forward;copy.height=a.height;copy.yaw=a.yaw;
                    copy.action=a.action;copy.rate=a.rate;
                    copy.face_effects=a.face_effects;copy.trail_length=a.trail_length;copy.trail_motion=a.trail_motion;
                    if(a.held)copy.offsets=a.offsets;
                    else copy.offsets.face=a.offsets.face;
                    if(a.held)d.stage.seek_pose(empty,a.position,0);
                    else d.stage.publish(empty);
                    select_cast(empty,false);cast_zoom_=4;partner_picker_open_=false;
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine(0,6);
            if(ui::choice(zh?"换人":"Replace",partner_picker_open_,ImVec2(item-8,30))){
                partner_picker_open_=!partner_picker_open_;partner_filter_.fill(0);partner_picker_page_=0;
            }
            ImGui::SameLine(0,6);
            ImGui::SetNextItemWidth(item);
            if(ImGui::BeginCombo("##cast_tools",zh?"更多":"More")){
                if(ImGui::Selectable(zh?"2D 骨骼图":"2D skeleton",cast_page_==2))studio_page(2);
                if(ImGui::Selectable(zh?"播放中调表情":"Live expressions",cast_page_==4))studio_page(4);
                ImGui::Separator();
                if(ImGui::Selectable(zh?"移除当前演员":"Remove actor"))model=-1;
                ImGui::EndCombo();
            }
        }
        if(!occupied||partner_picker_open_){
            pick_stage_model(lang,texture,zh?"选择角色与服装":"Choose actor and outfit",model);
        }
        if(occupied && !partner_picker_open_ && model==a.model && cast_page_==2){
            draw_actor_bones(a,i,width,zh);
        }else if(occupied && !partner_picker_open_ && model==a.model && cast_page_==1){
            draw_actor_pose(snapshot,i,width,lang,texture);
        }else if(occupied&&!partner_picker_open_&&model==a.model&&cast_page_==4){
            draw_free_face(a,i,lang,false);
        }else if(occupied&&!partner_picker_open_&&model==a.model&&cast_page_==5){
            draw_free_pair(snapshot,i,width,zh);
        }else if(occupied && !partner_picker_open_ && model==a.model){
            const bool wide=cast_large_ && width>=620;
            const float map_width=wide?width-245:width;
            ImGui::BeginGroup();
            draw_actor_map(snapshot,map_width,wide?350.f:256.f,texture,zh);
            ImGui::EndGroup();
            if(wide)ImGui::SameLine(0,12);
            ImGui::BeginGroup();
            const float controls=wide?233:width;
            const auto& lead=snapshot.actors[actor_selection_];
            const int mask=cast_mask_;
            const bool group=(mask&(mask-1))!=0;
            const float half=(controls-6)/2;
            if(ui::choice(cast_large_?(zh?"收起大窗":"Compact"):(zh?"大窗精调":"Expand"),cast_large_,ImVec2(half,26)))
                cast_large_=!cast_large_;
            ImGui::SameLine(0,6);
            if(ui::choice(zh?"朝向原点":"Face origin",false,ImVec2(half,26))){
                for(int k=0;k<duo::ActorStage::max_actors;++k)if(mask&(1<<k)){
                    auto& t=snapshot.actors[k];
                    if(t.side!=0 || t.forward!=0)t.yaw=std::atan2(-t.side,-t.forward)*57.2957795f;
                }
            }
            auto axis=[&](const char* label,const char* key,float current,float low,float high,int index){
                float value=current;
                ImGui::Text("%s %.0f",label,current);
                ImGui::SameLine(105.f);
                ImGui::PushID(key);
                bool changed=ui::slider(key,&value,low,high,controls-166.f);
                ImGui::SameLine(0,4);
                if(ui::choice("-",false,{26,24})){value-=1;changed=true;}
                ImGui::SameLine(0,4);
                if(ui::choice("+",false,{26,24})){value+=1;changed=true;}
                ImGui::PopID();
                if(changed){
                    const float delta=value-current;
                    snapshot.transform(mask,index==0?delta:0,index==1?delta:0,index==2?delta:0,index==3?delta:0);
                }
            };
            using Stage=wuwa_live_duo::ActorStage;
            axis(zh?"左右 cm":"X cm","##ax",lead.side,-Stage::extent,Stage::extent,0);
            axis(zh?"前后 cm":"Y cm","##ay",lead.forward,-Stage::extent,Stage::extent,1);
            axis(zh?"高度 cm":"Z cm","##az",lead.height,-Stage::elevation,Stage::elevation,2);
            axis(zh?"朝向 °":"Yaw °","##ar",lead.yaw,-180,180,3);
            ui::muted(group?(zh?"调整选中组 · 数值以白圈为准":"Group / white ring leads"):
                (zh?"固定起点高度 · ± 微调 1 cm / 1°":"Fixed origin Z / +/- 1 cm or deg"));
            const float third=(controls-12)/3;
            const int targets=group?mask:snapshot.occupied();
            ImGui::BeginDisabled((targets&(targets-1))==0);
            const char* labels[]{zh?"并肩":"Line",zh?"合影":"Arc",zh?"围圈":"Circle"};
            for(int k=0;k<3;++k){
                if(k)ImGui::SameLine(0,6);
                if(ui::choice(labels[k],false,ImVec2(third,26))){
                    snapshot.arrange(targets,k);cast_mask_=targets;cast_zoom_=4;cast_view_={};
                }
            }
            ImGui::EndDisabled();
            if(wide){
                ui::muted(zh?"Shift 点选 · 滚轮缩放":"Shift select / wheel zoom");
                ui::muted(zh?"中键平移 · 右拖转向":"Middle pan / right turn");
                ui::muted(zh?"吸附 10 cm / 15°":"Snap 10 cm / 15 deg");
            }
            ImGui::EndGroup();
        }
        ImGui::EndDisabled();
        std::scoped_lock lock(d.mutex);
        if(d.enabled)return;
        if(model!=a.model && d.stage.actors[i].revision==a.revision){
            d.stage.assign(i,model);cast_zoom_=4;cast_view_={};cast_mask_=1<<i;
        }else if(occupied && !partner_picker_open_ && cast_page_==0)d.stage.apply_positions(snapshot);
    }

    void render_compact(uint64_t texture) {
        namespace ui=wuwa_live_ui;
        auto values=wuwa_live_settings::store.get();const uint32_t lang=values.language==1?1u:0u;const bool zh=lang==0;
        const auto status=wuwa_live_state::bus.read_status();auto& bus=wuwa_live_state::bus;
#ifdef WUWA_EMBEDDED_PREVIEW
        if(timeline_){
            if(draw_timeline(zh))return;
            close_timeline();
        }
        if(viewport_.open){
            auto& d=wuwa_live_duo::desk;
            wuwa_live_duo::ActorStage::Actor actor;
            {
                std::scoped_lock lock(d.mutex);
                actor=d.stage.actors[actor_selection_];
            }
            if(actor.preview && actor.session==viewport_.session && actor.held){
                if(cast_page_==4)draw_face_view(actor,lang);
                else draw_actor_bones(actor,actor_selection_,ImGui::GetContentRegionAvail().x,zh);
                flush_draft(actor,actor_selection_,zh);
                compact_content_height_=studio_size_==3?560.f:studio_size_==0?610.f:studio_size_==1?758.f:940.f;
                return;
            }
            viewport_.open=false;
            viewport_.release();
        }
#endif
        if(!actor_mode_&&duo_mode_&&stage_expanded_){
            ImGui::PushID(299);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(14,8));
            ImGui::BeginChild("##expanded_stage_view",ImVec2(0,0),ImGuiChildFlags_AlwaysUseWindowPadding);
            render_expanded_stage_window(status,lang,texture);
            compact_content_height_=24.f+ImGui::GetCursorPosY();
            ImGui::EndChild();ImGui::PopStyleVar();ImGui::PopID();
            return;
        }
        bool paired=false,cast_active=false;
        bool interacting=false;
        {
            auto& desk=wuwa_live_duo::desk;
            std::scoped_lock lock(desk.mutex);
            paired=desk.enabled;
            cast_active=desk.stage.active();
            if(cast_active){actor_mode_=true;duo_mode_=false;stage_expanded_=false;}
            interacting=desk.stage.hand!=0||(paired&&desk.scene.hand!=0);
        }
        const float header_avail=ImGui::GetContentRegionAvail().x;
        const auto hdr_origin=ImGui::GetCursorScreenPos();
        const bool studio=actor_mode_||duo_mode_;
        const float controls_x=hdr_origin.x+header_avail-(studio?241.f:174.f);
        ImGui::PushClipRect(hdr_origin,ImVec2(controls_x-6,hdr_origin.y+44),true);
        if(studio){
            ImGui::TextUnformatted(actor_mode_&&cast_page_==6?(zh?"MMD 项目":"MMD projects"):(zh?"创作工作室":"Studio"));
            ui::muted(duo_mode_?(zh?"玩家与搭档 · 0.42.0-mmd.39":"Player · 0.42.0-mmd.39"):(zh?"自由演员 · 0.42.0-mmd.39":"Cast · 0.42.0-mmd.39"));
        }else{
            if(const auto* avatar=wuwa_live_avatars::find(status.role_id);avatar&&texture){
                ImGui::GetWindowDrawList()->AddImageRounded(ImTextureRef(texture),hdr_origin,ImVec2(hdr_origin.x+36,hdr_origin.y+36),ImVec2(avatar->u0,avatar->v0),ImVec2(avatar->u1,avatar->v1),IM_COL32_WHITE,5);
                ImGui::Dummy(ImVec2(36,36));ImGui::SameLine(0,9);
            }
            ImGui::BeginGroup();
            const auto name=wuwa_live_catalog::catalog.display_badge(status.role_id,status.role_key,{},lang);
            ImGui::TextUnformatted(status.in_world?name.c_str():(zh?"等待角色":"Waiting for character"));
            ui::muted(zh?"单人模式":"Solo");
            ImGui::EndGroup();
        }
        ImGui::PopClipRect();
        ImGui::SetCursorScreenPos(ImVec2(controls_x,hdr_origin.y+3));
        if(ui::choice(zh?"EN":"中文",false,ImVec2(48,30))){
            values.language=zh?1:0;
            wuwa_live_settings::store.set(values);
            wuwa_live_settings::store.save();
        }
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"切换语言 / English":"Language / 简体中文");
        ImGui::SameLine(0,5);
        ImGui::BeginDisabled(cast_active||paired||parked_.active());
        if(ui::choice(zh?"单人":"Solo",!studio,ImVec2(56,30))){
            actor_mode_=duo_mode_=false;cast_large_=false;partner_picker_open_=false;close_project_side_pane();
        }
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)&&studio)ImGui::SetTooltip("%s",zh?"清场后可返回单人":"Clear the stage to return to Solo");
        ImGui::SameLine(0,5);
        if(ui::choice(zh?"创作":"Studio",studio,ImVec2(60,30))&&!studio){
            actor_mode_=!paired;duo_mode_=paired;studio_page(0);
        }
        if(actor_mode_||duo_mode_){
            ImGui::SameLine(0,5);
            ImGui::BeginDisabled(interacting);
            if(ui::choice(parked_.active()?(zh?"返回":"Back"):(zh?"清场":"Clear"),false,ImVec2(62,30))){
                auto& desk=wuwa_live_duo::desk;
                std::scoped_lock lock(desk.mutex);
                if(desk.enabled){desk.enabled=false;desk.update(true);}
                desk.stage.clear();
                if(parked_.active()){
                    desk.stage.resume_cast(parked_);parked_={};
                    actor_mode_=true;
                }else actor_mode_=false;
                duo_mode_=false;cast_page_=0;cast_large_=false;partner_picker_open_=false;close_project_side_pane();
            }
            ImGui::EndDisabled();
            if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))ImGui::SetTooltip("%s",interacting?
                (zh?"请先结束互动":"End the interaction first"):parked_.active()?
                (zh?"结束同台，恢复暂存的演员":"End session and restore your cast"):
                (zh?"移除当前演员并返回单人":"Remove all actors and return to Solo"));
        }
        ImGui::SetCursorPosY(56);
        const float width=ImGui::GetContentRegionAvail().x;
        ImGui::SetCursorPosX(12);
        if(actor_mode_||duo_mode_){
            const char* tabs_zh[]{"站位","动作","姿势","场景","表情","互动","MMD"};
            const char* tabs_en[]{"Place","Motion","Pose","Scenes","Face","Pair","MMD"};
            constexpr int free_pages[]{0,1,3,5,6};
            const int pages=actor_mode_?5:6;
            for(int index=0;index<pages;++index){
                const int page=actor_mode_?free_pages[index]:index;
                if(index)ImGui::SameLine(0,4);
                if(ui::tab(("##studio_page_"+std::to_string(page)).c_str(),duo_mode_&&page==5?(zh?"同步":"Sync"):(zh?tabs_zh:tabs_en)[page],cast_page_==page,(width-4*(pages-1))/pages,true))
                    studio_page(page);
            }
        }else{
            const char* pages_zh[]{"动作","表情","电影","设置"};
            const char* pages_en[]{"Motion","Face","Cinema","Setup"};
            if(compact_page_<0||compact_page_>3)compact_page_=0;
            for(int i=0;i<4;++i){
                if(i)ImGui::SameLine(0,4);
                if(ui::tab(("##solo_page_"+std::to_string(i)).c_str(),(zh?pages_zh:pages_en)[i],compact_page_==i,(width-12)/4,true)){
                    compact_page_=i;
                    if(i==1)wuwa_live_face::editor.refresh_profiles();
                }
            }
        }
        ImGui::SetCursorPos(ImVec2(0,104));ImGui::Separator();ImGui::SetCursorPos(ImVec2(0,116));
        ImGui::PushID(actor_mode_?300+cast_page_:duo_mode_?(200+duo_page_):compact_page_);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(14,0));
        ImGui::BeginChild(actor_mode_?"##cast_body":"##live_page_content",ImVec2(0,0),ImGuiChildFlags_AlwaysUseWindowPadding);
        if(actor_mode_&&cast_page_==6)draw_mmd(status,lang,texture);
        else if(actor_mode_)render_actor_stage(status,lang,texture);
        else if(duo_mode_)render_duo(status,lang,texture);
        else if(compact_page_==0){
            if(current_role_filter_)source_role_=status.role_id;
            render_actions_inline(status,lang,values.enabled&&status.in_world&&status.host_ready&&!status.faulted&&!status.skeleton_path.empty(),texture);
        }else if(compact_page_==1)wuwa_live_face::editor.draw_inline(lang);
        else if(compact_page_==2){
            bool changed=false;const bool requested=bus.cinema_requested.load();
            if(ui::section("##cinema_controls")){
                ui::line(zh?"电影模式":"Cinema mode");
                {ui::FontScope font(12);const char* hints_zh[]{"仅手动开始","官方视角可用","独立运行"};const char* hints_en[]{"Manual start only","Official camera","Independent"};
                for(int i=0;i<3;++i){if(i)ImGui::SameLine(0,7);const auto lo=ImGui::GetCursorScreenPos();const char* text=(zh?hints_zh:hints_en)[i];const auto size=ImGui::CalcTextSize(text);
                    ImGui::Dummy(ImVec2(size.x+14,24));ImGui::GetWindowDrawList()->AddText(ImVec2(lo.x+7,lo.y+5),ImGui::GetColorU32(ImGuiCol_TextDisabled),text);}}
                ImGui::BeginDisabled(!values.enabled||!status.in_world||!status.host_ready||status.faulted);
                if(ui::choice(requested?(zh?"退出电影模式":"Exit cinema mode"):(zh?"开始电影模式":"Start cinema mode"),true,ImVec2(-1,34))){if(requested)bus.cinema_requested.store(false);else bus.request_start_appreciation();}
                ImGui::EndDisabled();
            }ui::end_section();
            if(ui::section("##cinema_behavior")){
                ui::line(zh?"动作与表情":"Motions and expressions");
                changed|=ui::setting("motions",zh?"自动连播鉴赏池动作":"Auto-perform motion pool",&values.appreciation_enabled,true);
                changed|=ui::setting("faces",zh?"随机搭配友好表情":"Use random friendly expressions",&values.appreciation_random_face,true);
                ui::muted(zh?"表演节奏（与镜头切换解耦）":"Performance cadence (independent of cuts)");
                const char* labels_zh[]{"播完自动换","播完稍停换","仅进入时"};const char* labels_en[]{"Auto-chain","Chain w/ pause","On entry"};
                const float cell=(ImGui::GetContentRegionAvail().x-12)/3;
                {ui::FontScope font(13);for(int i=0;i<3;++i){if(i)ImGui::SameLine();if(ui::choice((zh?labels_zh:labels_en)[i],values.appreciation_cadence==i,ImVec2(cell,30))){values.appreciation_cadence=i;changed=true;}}}
            }ui::end_section();
            if(ui::section("##cinema_pool")){
                ui::line(zh?"共享动作池":"Shared motion pool");ImGui::SameLine();
                ImGui::SetCursorPosX(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-ImGui::CalcTextSize(zh?"编辑动作池":"Edit motion pool").x-18);
                if(ImGui::Button(zh?"编辑动作池":"Edit motion pool")){compact_page_=0;current_role_filter_=false;source_role_=0;action_favorites_=false;
                    library_search_[0]=0;library_page_=0;host_roles_open_=false;library_category_=wuwa_live_catalog::LibraryCategory::all;}
                const auto favorites=wuwa_live_settings::store.favorites();
                changed|=ui::setting("all_idles",zh?"全角色自然待机":"Natural idles from all roles",&values.appreciation_all_idles);
                if(values.appreciation_all_idles)
                    ui::muted(zh?"下次选动作时从全角色自然待机中随机挑选，保留收藏":"Next pick uses all roles’ idles. Favorites stay saved.");
                else ui::muted(favorites.empty()?(zh?"使用自动推荐默认池 · 动作页星标可加入任意角色动作":"Using the recommended pool · Star any role's motions to add"):(zh?"使用全角色共享收藏":"Using favorite motions (cross-role enabled)"));
                if(ui::choice(zh?"共享收藏":"Shared favorites",cinema_pool_open_))cinema_pool_open_=!cinema_pool_open_;
                ImGui::SameLine();if(ImGui::Button(zh?"清空共享收藏":"Clear shared"))favorite_save_failed_=!wuwa_live_settings::store.clear_favorites();
                if(favorite_save_failed_)ui::muted(zh?"收藏保存失败，请检查目录写入权限":"Could not save favorites");
                ImGui::SameLine();
                ImGui::TextDisabled(zh?"共 %zu 条":"%zu saved",favorites.size());
                if(cinema_pool_open_){
                    if(favorites.empty())ui::line(zh?"尚未收藏动作":"No favorite motions",12,true);
                    else for(const auto& id:favorites){
                        const auto* entry=wuwa_live_catalog::catalog.find_by_id(id);
                        if(!entry)continue;
                        const std::string line=entry->role_id!=status.role_id
                            ?(wuwa_live_catalog::catalog.display_badge(entry->role_id,entry->role_key,{},lang)+" · "+entry->label(lang))
                            :entry->label(lang);
                        ui::line(line.c_str());
                    }
                }
            }ui::end_section();
            if(!status.last_error.empty())ImGui::TextWrapped("%s",status.last_error.c_str());
            if(changed){wuwa_live_settings::store.set(values);wuwa_live_settings::store.save();}
        }else{
            bool changed=false;
            if(ui::section("##shared_library")){
                ui::line(zh?"收藏与分享":"Library and sharing");
                ImGui::TextWrapped("%s",zh?"个人文件在 Win64/WuWaLive/Library/My。分享时将 My 的副本改为作者名，放在对方 My 旁边。":"Copy Win64/WuWaLive/Library/My, rename the copy after the creator and place it beside My.");
            }ui::end_section();
            if(ui::section("##module_settings")){
                ui::line(zh?"模块":"Module");
                changed|=ui::setting("enabled",zh?"启用 WuWaLive":"Enable WuWaLive",&values.enabled);
                changed|=ui::setting("cross_fx",zh?"跨角色保留原版特效与物件":"Keep original VFX & props in cross-role",&values.cross_fx_enabled);
            }ui::end_section();
            if(ui::section("##face_settings")){
                ui::line(zh?"表情行为":"Expression behavior");
                changed|=ui::setting("blink",zh?"表情时暂停自动眨眼":"Pause auto-blink during expressions",&values.face_pause_blink);
                changed|=ui::setting("restore",zh?"移动或停止时恢复默认表情":"Restore natural on movement or stop",&values.face_auto_clear);
            }ui::end_section();
            if(changed){if(!values.enabled){bus.request_stop();bus.cinema_requested.store(false);}wuwa_live_settings::store.set(values);wuwa_live_settings::store.save();}
        }
        ImGui::Dummy(ImVec2(0,12));if(!actor_mode_&&!duo_mode_&&compact_page_==0)ui::line(zh?"选择动作即播放 · 星标收藏":"Select to play · Star to save",12,true);
        compact_content_height_=116.f+ImGui::GetCursorPosY();
        ImGui::EndChild();ImGui::PopStyleVar();ImGui::PopID();
    }

    void render_photo_compact(uint64_t texture) {
        namespace ui=wuwa_live_ui;
        const auto values=wuwa_live_settings::store.get();const uint32_t lang=values.language==1?1u:0u;const bool zh=lang==0;
        const auto status=wuwa_live_state::bus.read_status();
        if(const auto* avatar=wuwa_live_avatars::find(status.role_id);avatar&&texture){
            const auto lo=ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddImageRounded(ImTextureRef(texture),lo,ImVec2(lo.x+32,lo.y+32),ImVec2(avatar->u0,avatar->v0),ImVec2(avatar->u1,avatar->v1),IM_COL32_WHITE,5);
            ImGui::Dummy(ImVec2(32,32));ImGui::SameLine(0,9);
        }
        ImGui::BeginGroup();
        const auto name=wuwa_live_catalog::catalog.display_badge(status.role_id,status.role_key,{},lang);
        ImGui::TextUnformatted(status.in_world?name.c_str():(zh?"等待角色":"Waiting for character"));
        if(status.playing) ui::muted(status.paused?(zh?"已定格 · 可自由调整机位":"Paused · Camera free"):(zh?"演绎中 · 可自由调整机位":"Playing · Camera free"));
        else ui::muted(zh?"拍照演绎扩展 · 视角不受锁定":"Photo Mode Live · Camera stays free");
        ImGui::EndGroup();
        ImGui::SetCursorPosY(50);
        const float width=ImGui::GetContentRegionAvail().x;
        const char* pages_zh[]{"动作","表情"};const char* pages_en[]{"Motions","Expressions"};
        if(compact_page_>1) compact_page_=0;
        ImGui::SetCursorPosX(12);
        for(int i=0;i<2;++i){if(i)ImGui::SameLine(0,6);if(ui::tab(("##photo_live_page_"+std::to_string(i)).c_str(),(zh?pages_zh:pages_en)[i],compact_page_==i,(width-6)/2,true))compact_page_=i;}
        ImGui::SetCursorPos(ImVec2(0,96));ImGui::Separator();ImGui::SetCursorPos(ImVec2(0,108));
        ImGui::PushID(100+compact_page_);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(14,0));
        ImGui::BeginChild("##photo_live_page_content",ImVec2(0,0),ImGuiChildFlags_AlwaysUseWindowPadding);
        if(compact_page_==0){
            if(current_role_filter_)source_role_=status.role_id;
            render_actions_inline(status,lang,values.enabled&&status.in_world&&status.host_ready&&!status.faulted&&!status.skeleton_path.empty(),texture);
        }else{
            wuwa_live_face::editor.draw_inline(lang);
        }
        ImGui::Dummy(ImVec2(0,8));
        compact_content_height_=108.f+ImGui::GetCursorPosY();
        ImGui::EndChild();ImGui::PopStyleVar();ImGui::PopID();
    }

#endif

    void render_content(const WuWaCameraUiApiV1* ui, void* ctx, uint64_t avatar_texture = 0,
        RenderSurface surface=RenderSurface::host_api) {
#ifdef IMGUI_VERSION_NUM
        wuwa_live_ui::ThemeScope theme(surface==RenderSurface::reshade);
        if (surface==RenderSurface::reshade) { render_compact(avatar_texture); return; }
#endif
        auto v=wuwa_live_settings::store.get();
        const uint32_t lang=ui->language<=5u?ui->language:static_cast<uint32_t>(v.language);
        const bool zh=lang==0||lang==5;
        const auto st=wuwa_live_state::bus.read_status();
        const auto cam=wuwa_live_state::bus.read_camera();
        const bool fused=wuwa_live_state::bus.host_fused.load(std::memory_order_relaxed);
        const bool can_play=v.enabled&&st.in_world&&st.host_ready&&!st.faulted&&!st.skeleton_path.empty();
        const bool settings_view=settings_open_;
        bool changed=false;
        constexpr std::array tab_ids{"##wl_page_actions","##wl_page_face","##wl_page_apprec"};
        const std::array tab_labels{
            localized(lang,{"动作","Motions","動作","동작","Движения","動作"}),
            localized(lang,{"表情","Expressions","表情","표정","Мимика","表情"}),
            localized(lang,{"鉴赏","Showcase","鑑賞","감상","Обзор","鑑賞"})};
        const float nav_width=(std::max)(1.f,(ui->get_avail_width(ctx)-12.f)/3.f);
        for(int i=0;i<3;++i) {
            if(i) ui->same_line(ctx,6.f);
            if(ui->pill_button(ctx,tab_ids[i],tab_labels[i],nav_width,32.f,page_tab_==i,1)) {
                page_tab_=i;
                settings_open_=false;
                if(i==1) wuwa_live_face::editor.refresh_profiles();
            }
        }
        ui->vspace(ctx,8.f);
        std::string active_body=st.body_type,active_key=st.role_key;
        if(active_body.empty()||active_key.empty()) wuwa_live_catalog::Catalog::parse_mesh_path(st.mesh_path,active_body,active_key);
        std::string role_badge=st.in_world?wuwa_live_catalog::catalog.display_badge(st.role_id,active_key,active_body,lang):tr(TextId::badge_waiting,lang);
        if(!v.enabled) role_badge+=zh?" · 已关闭":" · Disabled";
        ui->text(ctx,role_badge.c_str(),WUWACAMERA_UI_COLOR_MUTED);
        ui->vspace(ctx,8.f);
        if(!settings_view&&page_tab_==0) render_library(ui,ctx,st,lang,can_play,avatar_texture,surface);
        else if(!settings_view&&page_tab_==1) render_faces(ui,ctx,st,lang,v,changed,surface);
        else if(!settings_view) {
            const std::string_view skeleton=st.in_world?(st.skeleton_path.empty()?std::string_view{"!"}:std::string_view{st.skeleton_path}):std::string_view{};
            const auto daily=st.in_world?wuwa_live_catalog::catalog.daily_for(st.role_id,active_key,active_body,skeleton):std::vector<const wuwa_live_catalog::Entry*>{};
            const auto story=st.in_world?wuwa_live_catalog::catalog.story_for(st.role_id,active_key,active_body,skeleton):std::vector<const wuwa_live_catalog::Entry*>{};
            const auto fav_ids=st.role_id>0?wuwa_live_settings::store.favorites():std::vector<std::string>{};
            bool using_default_pool=true;
            const auto pool=st.in_world?wuwa_live_catalog::catalog.resolved_appreciation_pool(fav_ids,st.role_id,active_key,active_body,skeleton,using_default_pool):std::vector<const wuwa_live_catalog::Entry*>{};
            const auto selected=wuwa_live_catalog::catalog.selected_for(fav_ids,st.role_id,skeleton);
            if(st.player_revision!=player_revision_) { only_selected_=false; favorite_save_failed_=false; player_revision_=st.player_revision; }
            const bool cinema_on = wuwa_live_state::bus.appreciation_active.load(std::memory_order_relaxed) || cam.idle_cinema_active;
            std::string cbadge = cinema_on ? tr(TextId::apprec_badge_active, lang) : tr(TextId::apprec_badge_ready, lang);
            if (cinema_on && cam.idle_cinema_shot_index >= 0) {
                cbadge += " #" + std::to_string(cam.idle_cinema_shot_index + 1);
            }
            if (ui->begin_card(ctx, "##wl_card_apprec")) {
                ui->card_header(ctx, tr(TextId::apprec_card_title, lang), cbadge.c_str(),
                                cinema_on ? WUWACAMERA_UI_COLOR_OK : WUWACAMERA_UI_COLOR_ACCENT);
                ui->vspace(ctx, 4.0f);

                changed |= toggle(ui, ctx, "##wl_apprec_en", tr(TextId::apprec_enable, lang), v.appreciation_enabled, v.enabled);
                ui->vspace(ctx, 2.0f);
                changed |= toggle(ui, ctx, "##wl_apprec_look", tr(TextId::link_idle_cinema, lang), v.link_idle_cinema,
                                  v.enabled && v.look_at_camera);
                ui->vspace(ctx, 2.0f);
                changed |= toggle(ui, ctx, "##wl_random_face", localized(lang, {
                    "鉴赏切镜时同步随机搭配友好表情", "Random friendly expressions on cuts",
                    "カットのたびに親しみやすい表情を選択", "컷 전환 시 친근한 표정 무작위 선택",
                    "Дружелюбная мимика при смене кадра", "鑑賞切鏡時同步隨機搭配友善表情"}),
                    v.appreciation_random_face, v.enabled && v.appreciation_enabled);
                ui->vspace(ctx, 6.0f);

                ui->text(ctx, tr(TextId::apprec_cadence_label, lang), WUWACAMERA_UI_COLOR_MUTED);
                ui->vspace(ctx, 4.0f);
                const float card_avail = ui->get_avail_width(ctx);
                const float cgap = 8.0f;
                const float cw = (std::max)(1.0f, (card_avail - cgap * 2.0f) / 3.0f);
                if (ui->pill_button(ctx, "##wl_cad_0", tr(TextId::apprec_cadence_every, lang), cw, 30.0f,
                                    v.appreciation_cadence == 0 ? 1 : 0, (v.enabled && v.appreciation_enabled) ? 1 : 0)) {
                    v.appreciation_cadence = 0; changed = true;
                }
                ui->same_line(ctx, cgap);
                if (ui->pill_button(ctx, "##wl_cad_1", tr(TextId::apprec_cadence_two, lang), cw, 30.0f,
                                    v.appreciation_cadence == 1 ? 1 : 0, (v.enabled && v.appreciation_enabled) ? 1 : 0)) {
                    v.appreciation_cadence = 1; changed = true;
                }
                ui->same_line(ctx, cgap);
                if (ui->pill_button(ctx, "##wl_cad_2", tr(TextId::apprec_cadence_single, lang), cw, 30.0f,
                                    v.appreciation_cadence == 2 ? 1 : 0, (v.enabled && v.appreciation_enabled) ? 1 : 0)) {
                    v.appreciation_cadence = 2; changed = true;
                }

                ui->vspace(ctx, 8.0f);
                const bool can_launch = fused && wuwa_live_appreciation::ready(v, st) && !pool.empty();
                if (ui->pill_button(ctx, "##wl_start_apprec", tr(TextId::apprec_start_now, lang),
                                    card_avail, 34.0f, can_launch ? 1 : 0, can_launch ? 1 : 0)) {
                    wuwa_live_state::bus.request_start_appreciation();
                }
                if (!fused) {
                    ui->vspace(ctx, 4.0f);
                    ui->text_wrapped(ctx, tr(TextId::apprec_no_camera_hint, lang), WUWACAMERA_UI_COLOR_MUTED);
                }
            }
            ui->end_card(ctx);

            ui->vspace(ctx, 8.0f);

            const std::string count = std::to_string(selected.size());
            const char* all_idles = localized(lang, {"全角色自然待机", "Natural idles from all roles",
                "全キャラの待機モーション", "모든 캐릭터 대기 동작", "Ожидание всех персонажей", "全角色自然待機"});
            const std::string pool_badge = v.appreciation_all_idles ? all_idles : using_default_pool
                ? std::string(localized(lang, {"自动推荐默认池", "Recommended Pool", "おすすめ一覧", "추천 목록",
                    "Рекомендуемый набор", "自動推薦預設池"})) + " (" + std::to_string(pool.size()) + ")"
                : std::string(localized(lang, {"共享收藏", "Shared Favorites", "お気に入り", "즐겨찾기",
                    "Избранное", "已自訂收藏"})) + " ★ " + count;
            if (ui->begin_card(ctx, "##wl_card_pool")) {
                ui->card_header(ctx, tr(TextId::apprec_pool_title, lang), st.in_world ? pool_badge.c_str() : role_badge.c_str(),
                                using_default_pool && !v.appreciation_all_idles ? WUWACAMERA_UI_COLOR_MUTED : WUWACAMERA_UI_COLOR_ACCENT);
                changed |= toggle(ui, ctx, "##wl_all_idles", all_idles, v.appreciation_all_idles, v.enabled);
                ui->vspace(ctx, 6.0f);
                const float width = ui->get_avail_width(ctx);
                const float gap = 6.0f;
                const bool stacked = width < 290.0f;
                const float edit_w = stacked ? width : (width - 2.0f * gap) * 0.39f;
                const float selected_w = stacked ? width : (width - 2.0f * gap) * 0.34f;
                const float clear_w = stacked ? width : width - edit_w - selected_w - 2.0f * gap;
                const auto view_gap = [&] {
                    if (stacked) ui->vspace(ctx, gap);
                    else ui->same_line(ctx, gap);
                };
                if (ui->pill_button(ctx, "##wl_pool_edit", localized(lang, {"编辑动作池（全部动作）", "Edit Pool · All Actions",
                    "全アクションを編集", "전체 동작 편집", "Все движения", "編輯動作池（全部動作）"}),
                    edit_w, 28.0f, !only_selected_, st.in_world)) only_selected_ = false;
                view_gap();
                const std::string only = std::string(localized(lang, {"仅看已选", "Selected Only", "選択済み", "선택 항목만",
                    "Только выбранные", "僅看已選"})) + " (" + count + ")";
                if (ui->pill_button(ctx, "##wl_pool_selected", only.c_str(), selected_w, 28.0f, only_selected_, st.in_world))
                    only_selected_ = true;
                view_gap();
                if (ui->pill_button(ctx, "##wl_clear_favs", tr(TextId::apprec_clear_favs, lang), clear_w, 28.0f, 0,
                    st.in_world && st.role_id > 0 && !fav_ids.empty()))
                    favorite_save_failed_ = !wuwa_live_settings::store.clear_favorites();
                ui->vspace(ctx, 6.0f);
                favorite_status(ui, ctx, lang);

                if (ui->begin_scroll(ctx, "##wl_pool_scroll", 0.0f, 260.0f)) {
                    if (only_selected_) {
                        if (selected.empty()) ui->text_wrapped(ctx, localized(lang, {"还没有已选动作", "No selected actions",
                            "選択済みのアクションがありません", "선택한 동작이 없습니다", "Нет выбранных движений", "還沒有已選動作"}),
                            WUWACAMERA_UI_COLOR_MUTED);
                        else render_grouped_actions(ui, ctx, selected, st, fav_ids, lang, can_play, wuwa_live_state::PLAY_MODE_LOOP, true);
                    } else if (daily.empty() && story.empty()) {
                        ui->text_wrapped(ctx, tr(TextId::empty_daily, lang), WUWACAMERA_UI_COLOR_MUTED);
                    } else {
                        auto pool_items = daily;
                        pool_items.insert(pool_items.end(), story.begin(), story.end());
                        render_grouped_actions(ui, ctx, pool_items, st, fav_ids, lang, can_play, wuwa_live_state::PLAY_MODE_LOOP, true);
                    }
                }
                ui->end_scroll(ctx);
            }
            ui->end_card(ctx);

        }
        ui->vspace(ctx,8.f);
        if(ui->pill_button(ctx,"##wl_settings",settings_view?(zh?"返回":"Back"):(zh?"设置":"Settings"),100.f,26.f,settings_view,1)) settings_open_=!settings_open_;
        if(settings_view) {
            ui->vspace(ctx,6.f);
            if(ui->begin_card(ctx,"##wl_settings_body")) {
                const bool before=v.enabled;
                changed|=toggle(ui,ctx,"##wl_enable",tr(TextId::enable_module,lang),v.enabled,true);
                if(before&&!v.enabled) wuwa_live_state::bus.request_stop();
                changed|=toggle(ui,ctx,"##wl_cross_fx",zh?"跨角色保留原版特效与物件":"Keep original VFX & props in cross-role",v.cross_fx_enabled,v.enabled);
                changed|=toggle(ui,ctx,"##wl_lookat",tr(TextId::look_at_camera,lang),v.look_at_camera,v.enabled);
                changed|=toggle(ui,ctx,"##wl_cinema_look",tr(TextId::link_idle_cinema,lang),v.link_idle_cinema,v.enabled&&fused);
                changed|=toggle(ui,ctx,"##wl_face_blink",zh?"表情时暂停自动眨眼":"Pause auto-blink during expressions",v.face_pause_blink,v.enabled);
                changed|=toggle(ui,ctx,"##wl_face_restore",zh?"移动或停止时恢复默认表情":"Restore face on movement or stop",v.face_auto_clear,v.enabled);
            }
            ui->end_card(ctx);
        }
        if(changed) { wuwa_live_settings::store.set(v); wuwa_live_settings::store.save(); }
    }

};

inline Controller controller;

} // namespace wuwa_live_panel

#ifdef IMGUI_VERSION_NUM
namespace wuwa_live_standalone_ui {

struct Colors {
    static constexpr ImU32 canvas_bg = IM_COL32(21, 27, 36, 255);
    static constexpr ImU32 card_bg = IM_COL32(27, 35, 47, 255);
    static constexpr ImU32 card_border = IM_COL32(47, 59, 76, 255);
    static constexpr ImU32 scroll_bg = IM_COL32(20, 26, 36, 255);
    static constexpr ImU32 pill_bg = IM_COL32(35, 43, 55, 255);
    static constexpr ImU32 pill_hover = IM_COL32(45, 56, 72, 255);
    static constexpr ImU32 pill_border = IM_COL32(65, 78, 96, 255);
    static constexpr ImU32 pill_sel_bg = IM_COL32(34, 65, 83, 255);
    static constexpr ImU32 pill_sel_hover = IM_COL32(41, 78, 99, 255);
    static constexpr ImU32 accent = IM_COL32(101, 205, 220, 255);
    static constexpr ImU32 text_title = IM_COL32(239, 245, 250, 255);
    static constexpr ImU32 text_primary = IM_COL32(232, 239, 246, 255);
    static constexpr ImU32 text_muted = IM_COL32(149, 169, 189, 255);
    static constexpr ImU32 text_disabled = IM_COL32(117, 133, 150, 255);
    static constexpr ImU32 text_footer = IM_COL32(118, 140, 159, 255);
    static constexpr ImU32 status_ok = IM_COL32(116, 216, 162, 255);
    static constexpr ImU32 status_err = IM_COL32(243, 154, 124, 255);
};

inline bool has_custom_draw() {
    const auto* t = imgui_function_table_instance();
    return t && t->GetWindowDrawList && t->InvisibleButton && t->GetItemRectMin && t->GetItemRectMax && t->CalcTextSize;
}

inline ImU32 role_color(int32_t role) {
    switch (role) {
    case WUWACAMERA_UI_COLOR_TITLE: return Colors::text_title;
    case WUWACAMERA_UI_COLOR_MUTED: return Colors::text_muted;
    case WUWACAMERA_UI_COLOR_DISABLED: return Colors::text_disabled;
    case WUWACAMERA_UI_COLOR_ACCENT: return Colors::accent;
    case WUWACAMERA_UI_COLOR_OK: return Colors::status_ok;
    case WUWACAMERA_UI_COLOR_ERR: return Colors::status_err;
    default: return Colors::text_primary;
    }
}

inline void colored_text(const char* value, ImU32 color) {
    const auto* t = imgui_function_table_instance();
    if (t && t->PushStyleColor && t->PopStyleColor) {
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(value);
        ImGui::PopStyleColor();
    } else {
        ImGui::TextUnformatted(value);
    }
}

inline bool pill_button(const char* id, const char* label, float width, float height, bool selected, bool enabled) {
    const bool tab = std::strncmp(id, "##wl_page_", 10) == 0;
    if (!has_custom_draw()) {
        const auto* t = imgui_function_table_instance();
        const bool disabled = !enabled && t->BeginDisabled && t->EndDisabled;
        const bool style = t->PushStyleColor && t->PopStyleColor;
        if (disabled) ImGui::BeginDisabled();
        if (style && (tab || selected)) ImGui::PushStyleColor(ImGuiCol_Button,
            selected ? IM_COL32(39,77,91,255) : IM_COL32(0,0,0,0));
        if (style && !enabled && !disabled) ImGui::PushStyleColor(ImGuiCol_Text, Colors::text_disabled);
        const std::string stable = std::string(label) + "###" + id;
        const bool clicked = ImGui::Button(stable.c_str(), ImVec2(width, height));
        if (style && !enabled && !disabled) ImGui::PopStyleColor();
        if (style && (tab || selected)) ImGui::PopStyleColor();
        if (disabled) ImGui::EndDisabled();
        return enabled && clicked;
    }
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(width, height));
    const ImVec2 p0 = ImGui::GetItemRectMin();
    const ImVec2 p1 = ImGui::GetItemRectMax();
    const bool hovered = enabled && ImGui::IsItemHovered();
    auto* dl = ImGui::GetWindowDrawList();
    const ImU32 bg = (enabled && selected) ? (hovered ? Colors::pill_sel_hover : Colors::pill_sel_bg)
                                           : (hovered ? Colors::pill_hover : Colors::pill_bg);
    const ImU32 border = (enabled && selected) ? Colors::accent : Colors::pill_border;
    if (tab) {
        if (hovered || selected) dl->AddRectFilled(p0, p1, IM_COL32(27,37,49,255));
        if (selected) dl->AddRectFilled(ImVec2(p0.x,p1.y-2.0f), p1, Colors::accent);
    } else {
        dl->AddRectFilled(p0, p1, bg, 6.0f);
        dl->AddRect(p0, p1, border, 6.0f, 0, 1.0f);
    }
    const float text_left = p0.x + 6.0f;
    const float text_right = p1.x - 6.0f;
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const float box_w = (std::max)(1.0f, text_right - text_left);
    const float tx = text_left + (std::max)(0.0f, (box_w - ts.x) * 0.5f);
    const float ty = p0.y + ((p1.y - p0.y) - ts.y) * 0.5f;
    dl->PushClipRect(ImVec2(text_left, p0.y), ImVec2(text_right, p1.y), true);
    dl->AddText(ImVec2(tx, ty), enabled ? Colors::text_primary : Colors::text_disabled, label);
    dl->PopClipRect();
    return enabled && clicked;
}

inline int __cdecl api_begin_card(void*, const char* id) {
    const auto* t = imgui_function_table_instance();
    if (!id || !t || !t->BeginChild || !t->EndChild) return 0;
    if (has_custom_draw() && t->PushStyleColor && t->PushStyleVar) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Colors::card_bg);
        ImGui::PushStyleColor(ImGuiCol_Border, Colors::card_border);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 12.0f));
    }
    return ImGui::BeginChild(id, ImVec2(0.0f, 0.0f),
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse) ? 1 : 0;
}

inline void __cdecl api_end_card(void*) {
    const auto* t = imgui_function_table_instance();
    if (!t || !t->BeginChild || !t->EndChild) return;
    ImGui::EndChild();
    if (has_custom_draw() && t->PushStyleColor && t->PushStyleVar) {
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    }
}

inline void __cdecl api_vspace(void*, float px) {
    const auto* t = imgui_function_table_instance();
    if (t && t->Dummy) ImGui::Dummy(ImVec2(0.0f, px));
}

inline void __cdecl api_same_line(void*, float spacing) { ImGui::SameLine(0.0f, spacing); }

inline void __cdecl api_text(void*, const char* v, int32_t role) {
    if (v) colored_text(v, role_color(role));
}

inline void __cdecl api_text_wrapped(void*, const char* v, int32_t role) {
    if (!v) return;
    const auto* t = imgui_function_table_instance();
    if (t && t->PushStyleColor && t->PopStyleColor) {
        ImGui::PushStyleColor(ImGuiCol_Text, role_color(role));
        ImGui::TextWrapped("%s", v);
        ImGui::PopStyleColor();
    } else {
        ImGui::TextWrapped("%s", v);
    }
}

inline void __cdecl api_card_header(void*, const char* title, const char* badge, int32_t badge_role) {
    if (!title) title = "";
    if (!has_custom_draw()) {
        ImGui::TextUnformatted(title);
        if (badge && badge[0]) { ImGui::SameLine(); ImGui::TextUnformatted(badge); }
        return;
    }
    const float avail = (std::max)(80.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = ImGui::CalcTextSize(title);
    const float row_h = (std::max)(22.0f, ts.y + 4.0f);
    auto* dl = ImGui::GetWindowDrawList();
    dl->AddText(ImVec2(p.x, p.y + (row_h - ts.y) * 0.5f), Colors::text_title, title);
    if (badge && badge[0]) {
        const ImVec2 bs = ImGui::CalcTextSize(badge);
        const float bw = (std::min)(avail * 0.58f, bs.x + 16.0f);
        const float bh = 22.0f;
        const ImVec2 b0(p.x + (std::max)(ts.x + 8.0f, avail - bw), p.y + (row_h - bh) * 0.5f);
        const ImVec2 b1(p.x + avail, b0.y + bh);
        const ImU32 bc = role_color(badge_role);
        dl->AddRectFilled(b0, b1, IM_COL32(23, 36, 49, 255), 11.0f);
        dl->AddRect(b0, b1, bc, 11.0f, 0, 1.0f);
        dl->PushClipRect(ImVec2(b0.x + 6.0f, b0.y), ImVec2(b1.x - 6.0f, b1.y), true);
        const float bx = b0.x + ((b1.x - b0.x) - bs.x) * 0.5f;
        dl->AddText(ImVec2((std::max)(b0.x + 7.0f, bx), b0.y + (bh - bs.y) * 0.5f), bc, badge);
        dl->PopClipRect();
    }
    ImGui::Dummy(ImVec2(avail, row_h));
}

inline void __cdecl api_divider(void*) {
    if (!has_custom_draw()) { ImGui::Separator(); return; }
    const float avail = (std::max)(40.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    auto* dl = ImGui::GetWindowDrawList();
    dl->AddLine(ImVec2(p.x, p.y + 4.0f), ImVec2(p.x + avail, p.y + 4.0f), Colors::card_border, 1.0f);
    ImGui::Dummy(ImVec2(avail, 9.0f));
}

inline int __cdecl api_check_box(void*, const char* id, const char* label, int32_t* value_inout, int32_t enabled) {
    if (!id || !label || !value_inout) return 0;
    bool value = (*value_inout != 0);
    if (!has_custom_draw()) {
        const auto* t = imgui_function_table_instance();
        const bool disabled = !enabled && t->BeginDisabled && t->EndDisabled;
        const bool muted = !enabled && !disabled && t->PushStyleColor && t->PopStyleColor;
        if (disabled) ImGui::BeginDisabled();
        if (muted) ImGui::PushStyleColor(ImGuiCol_Text, Colors::text_disabled);
        const std::string stable = std::string(label) + "###" + id;
        const bool clicked = ImGui::Checkbox(stable.c_str(), &value);
        if (muted) ImGui::PopStyleColor();
        if (disabled) ImGui::EndDisabled();
        if (clicked && enabled) { *value_inout = value ? 1 : 0; return 1; }
        return 0;
    }
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const float box = 16.0f, gap = 8.0f;
    const float h = (std::max)(22.0f, ts.y + 4.0f);
    const float w = box + gap + ts.x + 4.0f;
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    if (enabled && clicked) value = !value;
    const ImVec2 p0 = ImGui::GetItemRectMin();
    const ImVec2 p1 = ImGui::GetItemRectMax();
    const bool hovered = enabled && ImGui::IsItemHovered();
    auto* dl = ImGui::GetWindowDrawList();
    const float cy = (p0.y + p1.y) * 0.5f;
    const ImVec2 b0(p0.x, cy - box * 0.5f), b1(p0.x + box, cy + box * 0.5f);
    const ImU32 fill = (enabled && value) ? Colors::pill_sel_bg : (hovered ? Colors::pill_hover : Colors::pill_bg);
    const ImU32 border = (enabled && value) ? Colors::accent : Colors::pill_border;
    dl->AddRectFilled(b0, b1, fill, 3.0f);
    dl->AddRect(b0, b1, border, 3.0f, 0, 1.1f);
    if (value) {
        const ImU32 ck = enabled ? Colors::accent : Colors::text_disabled;
        dl->AddLine(ImVec2(b0.x + 3.5f, cy + 0.5f), ImVec2(b0.x + 6.8f, b1.y - 4.0f), ck, 2.0f);
        dl->AddLine(ImVec2(b0.x + 6.8f, b1.y - 4.0f), ImVec2(b1.x - 3.5f, b0.y + 4.0f), ck, 2.0f);
    }
    dl->AddText(ImVec2(b1.x + gap, cy - ts.y * 0.5f), enabled ? Colors::text_primary : Colors::text_disabled, label);
    if (enabled && clicked) {
        *value_inout = value ? 1 : 0;
        return 1;
    }
    return 0;
}

inline int __cdecl api_pill_button(void*, const char* id, const char* label, float w, float h, int32_t selected, int32_t enabled) {
    if (!id || !label) return 0;
    return pill_button(id, label, w, h, selected != 0, enabled != 0) ? 1 : 0;
}

inline int __cdecl api_begin_scroll(void*, const char* id, float w, float h) {
    const auto* t = imgui_function_table_instance();
    if (!id || !t || !t->BeginChild || !t->EndChild) return 0;
    if (has_custom_draw() && t->PushStyleColor && t->PushStyleVar) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Colors::scroll_bg);
        ImGui::PushStyleColor(ImGuiCol_Border, Colors::card_border);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
    }
    return ImGui::BeginChild(id, ImVec2(w, h),
        ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_None) ? 1 : 0;
}

inline void __cdecl api_end_scroll(void*) {
    const auto* t = imgui_function_table_instance();
    if (!t || !t->BeginChild || !t->EndChild) return;
    ImGui::EndChild();
    if (has_custom_draw() && t->PushStyleColor && t->PushStyleVar) {
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    }
}

inline float __cdecl api_get_avail_width(void*) {
    return (std::max)(80.0f, ImGui::GetContentRegionAvail().x);
}

inline WuWaCameraUiApiV1 make_ui_api(float avail, uint32_t language, bool framed) {
    return WuWaCameraUiApiV1{
        sizeof(WuWaCameraUiApiV1),
        avail,
        language,
        framed ? 1u : 0u,
        &api_begin_card,
        &api_end_card,
        &api_vspace,
        &api_same_line,
        &api_text,
        &api_text_wrapped,
        &api_card_header,
        &api_divider,
        &api_check_box,
        &api_pill_button,
        &api_begin_scroll,
        &api_end_scroll,
        &api_get_avail_width
    };
}

inline void draw_standalone_body(bool allow_close_btn, uint64_t avatar_texture) {
    auto v = wuwa_live_settings::store.get();
    const uint32_t lang = static_cast<uint32_t>(std::clamp(v.language, 0, 5));
    const bool framed = has_custom_draw();
    const float avail = (std::max)(1.0f, ImGui::GetContentRegionAvail().x);

    if (framed) {
        const ImVec2 hdr = ImGui::GetCursorScreenPos();
        const auto* title=wuwa_live_settings::text_utf8(wuwa_live_settings::TextId::standalone_title,lang);
        if(allow_close_btn) {
            ImGui::InvisibleButton("##wl_move",ImVec2((std::min)(240.f,avail-128.f),26.f));
            ImGui::GetWindowDrawList()->AddText(hdr,Colors::text_title,title);
            if(ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                const auto pos=ImGui::GetWindowPos(),delta=ImGui::GetIO().MouseDelta;
                ImGui::SetWindowPos("##WuWaLiveStandaloneWindow",ImVec2(pos.x+delta.x,pos.y+delta.y));
            }
        } else colored_text(title,Colors::text_title);
        const ImVec2 after = ImGui::GetCursorScreenPos();
        static constexpr std::array<const char*, 6> lang_codes{"简中", "EN", "日本語", "한국어", "RU", "繁中"};
        const float lang_w = 56.0f;
        const float close_w = allow_close_btn ? 52.0f : 0.0f;
        const float right_x = hdr.x + (std::max)(180.0f, avail - lang_w - (allow_close_btn ? (close_w + 6.0f) : 0.0f));
        ImGui::SetCursorScreenPos(ImVec2(right_x, hdr.y - 3.0f));
        if (pill_button("##wl_lang_cycle", lang_codes[lang], lang_w, 26.0f, false, true)) {
            v.language = (v.language + 1) % 6;
            wuwa_live_settings::store.set(v);
            wuwa_live_settings::store.save();
        }
        if (allow_close_btn) {
            ImGui::SameLine(0.0f, 6.0f);
            if (pill_button("##wl_close_btn", "F10", close_w, 26.0f, false, true)) {
                wuwa_live_panel::controller.set_standalone_open(false);
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(hdr.x, (std::max)(after.y, hdr.y + 28.0f)));
        api_vspace(nullptr, 6.0f);
    }

    const auto api = make_ui_api(avail, lang, framed);
    wuwa_live_panel::controller.render_content(&api,nullptr,avatar_texture,wuwa_live_panel::RenderSurface::reshade);


}

inline void draw_standalone_framed(bool allow_close_btn, uint64_t avatar_texture) {
    const float avail = (std::max)(280.0f, ImGui::GetContentRegionAvail().x);
    const float canvas_w = avail;
    if (has_custom_draw()) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Colors::canvas_bg);
        ImGui::PushStyleColor(ImGuiCol_Border, Colors::card_border);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 14.0f));
        if (ImGui::BeginChild("##wuwalive_canvas", ImVec2(canvas_w, 0.0f),
                ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                ImGuiWindowFlags_None)) {
            draw_standalone_body(allow_close_btn, avatar_texture);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    } else {
        draw_standalone_body(allow_close_btn, avatar_texture);
    }
}

} // namespace wuwa_live_standalone_ui
#endif



