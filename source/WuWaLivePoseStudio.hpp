#pragma once
#include "WuWaLiveNativeBones.hpp"
#include "WuWaLivePoseFile.hpp"
#include <imgui.h>
#include <reshade.hpp>

namespace wuwa_live_pose_ui {

namespace bones=wuwa_live_native_bones;
using namespace wuwa_live_pose;

inline HWND visible_camera_panel(HWND game) {
    HWND panel=FindWindowW(L"WuWaFirstPersonSettingsV2",nullptr);
    return panel&&GetWindow(panel,GW_OWNER)==game&&IsWindowVisible(panel)?panel:nullptr;
}

inline constexpr const char* labels[]{"骨盆","下腰","中腰","胸腰","颈部","头部","左锁骨","左上臂","左前臂","左手",
    "右锁骨","右上臂","右前臂","右手","左大腿","左小腿","左脚","左脚趾","右大腿","右小腿","右脚","右脚趾"};
inline constexpr const char* hands[]{"默认","自然放松","张开手掌","握拳","剪刀手","指向"};
inline constexpr ImU32 axis_colors[]{IM_COL32(255,94,111,226),IM_COL32(104,230,157,226),IM_COL32(103,172,255,226)};
inline ImVec2 im(V2 point) { return {point.x,point.y}; }
inline V2 from(ImVec2 point) { return {point.x,point.y}; }

class Studio {
    struct Drag {
        int axis{-1};
        float anchor{}, amount{}, radius{}, scale{};
        std::array<Ring,3> ring;
        V2 translation_line;
        Edit before;
        bool changed{};
    } drag_;
    uint64_t session_{};
    bool editing_{true},hidden_{},translation_{},mirror_{},drawer_{},sync_hands_{},cursor_owned_{};
    int selected_{-1};
    ImVec2 toolbar_{};
    bool positioned_{};
    Edit edit_{};
    History history_;
    PoseFiles files_;
    std::vector<std::wstring> presets_;
    std::wstring delete_name_;
    char save_name_[193]{};
    const char* feedback_{};

    void finish_drag() {
        if (drag_.changed) history_.push(drag_.before);
        drag_={};
    }
    bool apply(const Edit& edit) {
        if (!bones::studio.apply(session_,edit)) return false;
        edit_=edit;
        return true;
    }
    void add_edit(const Edit& value) {
        const auto before=edit_;
        if (apply(value)) history_.push(before);
    }
    void undo() {
        finish_drag();
        Edit before;
        if (history_.pop(before)) apply(before);
    }
    void reset_selected(const bones::PoseFrame& frame) {
        if (selected_<0) return;
        auto value=edit_;
        if (translation_&&selected_==0) value.pelvis={};
        else rotate_joint(value,frame,{});
        add_edit(value);
    }
    void rotate_joint(Edit& edit,const bones::PoseFrame& frame,Q rotation) const {
        edit.rotation[selected_]=rotation;
        const auto other=pairs[selected_];
        if (mirror_&&other>=0&&length(frame.sagittal_normal)>0.5f&&(frame.visible&(1u<<other)))
            edit.rotation[other]=mirror(rotation,frame.frozen_basis[selected_],frame.frozen_basis[other],frame.sagittal_normal);
    }
    void switch_editing() { finish_drag(); editing_=!editing_; }

    void draw_toolbar(bool owns_input,bool active,const bones::PoseFrame& frame) {
        constexpr auto flags=ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoScrollbar|
            ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoFocusOnAppearing;
        const auto display=ImGui::GetIO().DisplaySize;
        if (!positioned_) ImGui::SetNextWindowPos({display.x*0.5f,10},ImGuiCond_Always,{0.5f,0});
        else ImGui::SetNextWindowPos(toolbar_,ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.80f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{7.f,5.f});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{4.f,4.f});
        const auto mode=owns_input?ImGuiWindowFlags_None:ImGuiWindowFlags_NoInputs;
        if (ImGui::Begin("##WuWaLivePoseToolbar",nullptr,flags|mode)) {
            ImGui::InvisibleButton("##pose_toolbar_grip",{10.f,ImGui::GetFrameHeight()});
            const auto start=ImGui::GetItemRectMin();
            for (int i=0;i<3;++i) {
                const float y=start.y+5.f+static_cast<float>(i)*4.f;
                ImGui::GetWindowDrawList()->AddLine({start.x+2.f,y},{start.x+8.f,y},IM_COL32(171,187,209,225));
            }
            if (ImGui::IsItemActive()&&ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                auto p=from(ImGui::GetWindowPos())+from(ImGui::GetIO().MouseDelta);
                p.x=std::clamp(p.x,0.f,(std::max)(0.f,display.x-ImGui::GetWindowWidth()));
                p.y=std::clamp(p.y,0.f,(std::max)(0.f,display.y-ImGui::GetFrameHeight()-12.f));
                toolbar_=im(p);
                positioned_=true;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(editing_?"编辑中 (Tab)":"看镜中 (Tab)")) switch_editing();
            ImGui::SameLine();
            ImGui::BeginDisabled(!active||selected_!=0);
            if (ImGui::SmallButton(translation_?"位移":"旋转")) { finish_drag(); translation_=!translation_; }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::SmallButton(mirror_?"镜像 ✓":"镜像")) { finish_drag(); mirror_=!mirror_; }
            ImGui::SameLine();
            if (ImGui::SmallButton(hidden_?"显示骨架 (H)":"隐藏骨架 (H)")) { finish_drag(); hidden_=!hidden_; }
            ImGui::SameLine();
            ImGui::BeginDisabled(!active||!history_.available());
            if (ImGui::SmallButton("撤销")) undo();
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!active||selected_<0);
            if (ImGui::SmallButton("重置本骨 (R)")) { finish_drag(); reset_selected(frame); }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!active);
            if (ImGui::SmallButton("全部归零")) { finish_drag(); add_edit({}); }
            ImGui::SameLine();
            if (ImGui::SmallButton(drawer_?"手型与预设 ▴":"手型与预设 ▾")) {
                drawer_=!drawer_;
                if (drawer_) presets_=files_.list();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::SmallButton("退出摆拍")) bones::studio.stop();
            if (!active) ImGui::TextDisabled("正在捕获当前姿势…");
            if (active&&drawer_&&editing_) drawer(frame);
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
    }

    void drawer(const bones::PoseFrame& frame) {
        ImGui::Separator();
        auto value=edit_;
        int left=static_cast<int>(edit_.hands[0]),right=static_cast<int>(edit_.hands[1]);
        ImGui::SetNextItemWidth(100);
        if (ImGui::Combo("左手",&left,hands,IM_ARRAYSIZE(hands))) {
            value.hands[0]=static_cast<Hand>(left);
            if (sync_hands_) value.hands[1]=value.hands[0];
            add_edit(value);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100);
        if (ImGui::Combo("右手",&right,hands,IM_ARRAYSIZE(hands))) {
            value=edit_;
            value.hands[1]=static_cast<Hand>(right);
            if (sync_hands_) value.hands[0]=value.hands[1];
            add_edit(value);
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("同步",&sync_hands_)&&sync_hands_&&edit_.hands[1]!=edit_.hands[0]) {
            value=edit_; value.hands[1]=value.hands[0]; add_edit(value);
        }

        ImGui::SetNextItemWidth(215);
        ImGui::InputTextWithHint("##pose_name","预设名称",save_name_,sizeof(save_name_));
        ImGui::SameLine();
        if (ImGui::SmallButton("保存预设")) {
            const bool saved=files_.save(PoseFiles::wide(save_name_),edit_);
            feedback_=saved?"已保存":"保存失败，请检查名称是否有效或已存在";
            if (saved) presets_=files_.list();
        }
        if (ImGui::BeginChild("##pose_presets",{330.f,100.f},ImGuiChildFlags_Borders)) {
            if (presets_.empty()) ImGui::TextDisabled("暂无预设");
            for (size_t i=0;i<presets_.size();++i) {
                const auto& entry=presets_[i];
                const auto name=PoseFiles::utf8(entry);
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(name.c_str(),false,ImGuiSelectableFlags_None,{244.f,0})) {
                    Edit loaded;
                    const bool ok=files_.load(entry,loaded);
                    if (ok) add_edit(loaded);
                    feedback_=ok?"已套用":"预设读取失败";
                }
                ImGui::SameLine();
                if (entry.find(L'/')==entry.npos&&ImGui::SmallButton("删除")) delete_name_=entry;
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        if (!delete_name_.empty()) {
            if (ImGui::SmallButton("确认删除")) {
                feedback_=files_.remove(delete_name_)?"已删除":"删除失败";
                delete_name_.clear(); presets_=files_.list();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("取消")) delete_name_.clear();
        }
        if (feedback_) ImGui::TextDisabled("%s",feedback_);
        if (selected_>=0&&ImGui::CollapsingHeader("高级数值微调")) {
            const auto current=angles(edit_.rotation[selected_]);
            float values[3]{current.x,current.y,current.z};
            ImGui::SetNextItemWidth(240);
            if (ImGui::InputFloat3(labels[selected_],values,"%.2f°",ImGuiInputTextFlags_EnterReturnsTrue)) {
                const V3 degrees{values[0],values[1],values[2]};
                if (finite(degrees)) { value=edit_; rotate_joint(value,frame,euler(degrees)); add_edit(value); }
            }
        }
    }

    void draw_body(const bones::PoseFrame& frame,const View& view,bool interactive) {
        auto* draw=ImGui::GetForegroundDrawList();
        std::array<V2,joints> points;
        std::array<bool,joints> visible{};
        const auto mouse=from(ImGui::GetIO().MousePos);
        const bool can_click=interactive&&!ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)&&!ImGui::IsAnyItemActive();
        int hovered=-1;
        float nearest=100.f,nearest_depth=std::numeric_limits<float>::infinity();
        for (size_t i=0;i<joints;++i) {
            visible[i]=(frame.visible&(1u<<i))&&view.project(frame.world[i].position,points[i]);
            if (!visible[i]) continue;
            const auto link=links[i];
            if (link>=0&&visible[link]) draw->AddLine(im(points[link]),im(points[i]),IM_COL32(159,213,253,100),1.8f);
            const auto gap=points[i]-mouse;
            const float distance=dot(gap,gap), depth=view.depth(frame.world[i].position);
            if (can_click&&(distance<nearest||(distance==nearest&&depth<nearest_depth))) {
                nearest=distance; nearest_depth=depth; hovered=static_cast<int>(i);
            }
        }
        for (size_t i=0;i<joints;++i) if (visible[i]) {
            const bool high=static_cast<int>(i)==hovered||static_cast<int>(i)==selected_;
            draw->AddCircleFilled(im(points[i]),high?10.f:6.7f,IM_COL32(110,197,255,high?78:39));
            draw->AddCircleFilled(im(points[i]),high?5.1f:3.4f,high?IM_COL32(251,236,184,255):IM_COL32(191,230,255,213));
        }
        if (hovered>=0&&drag_.axis<0) draw->AddText(im(points[hovered]+V2{11,-19}),IM_COL32(255,244,220,255),labels[hovered]);
        const bool clicked=can_click&&ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        if (clicked&&hovered>=0&&drag_.axis<0) {
            selected_=hovered;
            if (selected_!=0) translation_=false;
        }
        if (selected_>=0&&visible[selected_]) draw_handle(draw,frame,view,clicked&&hovered<0,mouse,interactive);
        else finish_drag();
    }

    void draw_handle(ImDrawList* draw,const bones::PoseFrame& frame,const View& view,bool clicked,V2 mouse,bool interactive) {
        const auto& bone=frame.world[selected_];
        const auto origin=bone.position;
        const auto radius=view.handle_size(origin);
        V2 center;
        if (!view.project(origin,center)) return;
        auto rings=drag_.ring;
        float nearest=64.f,angle=0,scale=0;
        V2 line;
        int axis_hit=-1;
        for (size_t axis=0;axis<3;++axis) {
            const auto color=drag_.axis==static_cast<int>(axis)?axis_colors[axis]|0xff000000:
                drag_.axis>=0?(axis_colors[axis]&0x00ffffff)|0x48000000:axis_colors[axis];
            const float thickness=drag_.axis==static_cast<int>(axis)?3.5f:2.f;
            if (translation_) {
                const auto direction=frame.pelvis_axes[axis];
                const float unit_length=length(direction);
                V2 end;
                if (!(unit_length>1e-5f)||!view.project(origin+direction*(radius/unit_length),end)) continue;
                const auto d=end-center;
                const auto n=std::sqrt(dot(d,d));
                if (n<7.f) continue;
                const auto tip=d*(1.f/n),side=V2{-tip.y,tip.x};
                const auto back=end-tip*10.f;
                draw->AddLine(im(center),im(end),color,thickness);
                draw->AddTriangleFilled(im(end),im(back+side*4.f),im(back-side*4.f),color);
                const auto hit=segment_hit(mouse,center,end);
                if (hit.fraction>0.15f&&hit.distance2<nearest) {
                    nearest=hit.distance2; axis_hit=static_cast<int>(axis); line=d; scale=unit_length;
                }
            } else {
                if (drag_.axis<0) rings[axis]={origin,rotate(bone.rotation,axes[(axis+1)%3])*radius,
                    rotate(bone.rotation,axes[(axis+2)%3])*radius};
                const auto& ring=rings[axis];
                V2 from;
                bool from_valid=view.project(ring.point(0),from);
                for (int i=1;i<=ring_edges;++i) {
                    V2 to;
                    const bool to_valid=view.project(ring.point(static_cast<float>(i)*360.f/ring_edges),to);
                    if (from_valid&&to_valid) draw->AddLine(im(from),im(to),color,thickness);
                    from=to; from_valid=to_valid;
                }
                if (clicked) {
                    const auto hit=ring_hit(view,ring,mouse);
                    if (hit.distance2<nearest) { nearest=hit.distance2; axis_hit=static_cast<int>(axis); angle=hit.angle; }
                }
            }
        }

        if (drag_.axis<0&&clicked&&axis_hit>=0) drag_={axis_hit,angle,0,radius,scale,rings,line,edit_,false};
        if (drag_.axis<0) return;
        if (!interactive||!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { finish_drag(); return; }
        auto value=drag_.before;
        const auto movement=from(ImGui::GetIO().MouseDelta)*(ImGui::GetIO().KeyShift?0.25f:1.f);
        if (translation_) {
            drag_.amount+=drag_along(movement,drag_.translation_line)*drag_.radius/drag_.scale/frame.height;
            value.pelvis=value.pelvis+axes[drag_.axis]*drag_.amount;
            const auto size=length(value.pelvis);
            if (size>4.f) value.pelvis=value.pelvis*(4.f/size);
        } else {
            const auto& ring=drag_.ring[drag_.axis];
            drag_.amount+=ring.drag(view,drag_.anchor+drag_.amount,movement);
            rotate_joint(value,frame,unit(value.rotation[selected_]*axis_angle(axes[drag_.axis],drag_.amount)));
        }
        if (dot(movement,movement)>0.001f) drag_.changed=apply(value)||drag_.changed;
        char amount[48];
        if (translation_) snprintf(amount,sizeof(amount),"%+.1f cm",static_cast<double>(drag_.amount*frame.height));
        else snprintf(amount,sizeof(amount),"%+.1f°",static_cast<double>(drag_.amount));
        draw->AddText(im(mouse+V2{16,15}),IM_COL32(255,255,255,255),amount);
    }

public:
    void set_directory(const std::filesystem::path& game) { files_.set_directory(game); }

    bool draw(reshade::api::effect_runtime& runtime,bool panel_open,Camera camera) {
        const auto ticket=bones::studio.ticket();
        const auto phase=bones::PoseSession::phase(ticket);
        if (phase==bones::Phase::off) {
            if (cursor_owned_) ImGui::GetIO().MouseDrawCursor=false;
            cursor_owned_=false;
            return false;
        }
        if (const auto id=bones::PoseSession::id(ticket);id!=session_) {
            session_=id; edit_={}; history_.clear(); drag_={}; selected_=-1;
            editing_=true; hidden_=translation_=drawer_=false; feedback_=nullptr; delete_name_.clear();
        }
        auto& io=ImGui::GetIO();
        const bool keyboard=!panel_open&&GetForegroundWindow()==static_cast<HWND>(runtime.get_hwnd())&&!io.WantTextInput;
        // ReShade consumes keyboard messages in edit mode before the game can report its move intent.
        if (keyboard&&editing_&&(runtime.is_key_pressed('W')||runtime.is_key_pressed('A')||
            runtime.is_key_pressed('S')||runtime.is_key_pressed('D'))) {
            bones::studio.stop();
            if (cursor_owned_) io.MouseDrawCursor=false;
            cursor_owned_=false;
            return false;
        }
        if (keyboard&&runtime.is_key_pressed(VK_TAB)) switch_editing();
        if (keyboard&&runtime.is_key_pressed('H')) { finish_drag(); hidden_=!hidden_; }
        if (keyboard&&editing_&&io.KeyCtrl&&runtime.is_key_pressed('Z')) undo();
        if (panel_open||!editing_||hidden_) finish_drag();
        bones::PoseFrame frame;
        const bool active=phase==bones::Phase::captured&&bones::studio.output.read(frame)&&frame.session==session_;
        if (active&&keyboard&&editing_&&runtime.is_key_pressed('R')) { finish_drag(); reset_selected(frame); }
        const bool interactive=!panel_open&&editing_;
        draw_toolbar(interactive,active,frame);
        if (active&&!hidden_&&bones::studio.running()) {
            if (!valid(camera)) {
                bones::FallbackCamera fallback;
                const auto now=GetTickCount64();
                if (bones::studio.camera.read(fallback)&&fallback.session==session_&&fallback.tick<=now&&now-fallback.tick<=150)
                    camera=fallback.view;
            }
            if (valid(camera)&&io.DisplaySize.x>0&&io.DisplaySize.y>0)
                draw_body(frame,View(camera,from(io.DisplaySize)),interactive&&editing_);
        }
        const bool capture=!panel_open&&editing_&&bones::studio.running();
        if (capture||cursor_owned_) io.MouseDrawCursor=capture;
        cursor_owned_=capture;
        return capture;
    }
};

inline Studio studio;

} // namespace wuwa_live_pose_ui
