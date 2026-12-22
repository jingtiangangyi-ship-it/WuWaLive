#pragma once
#ifdef IMGUI_VERSION_NUM
#include <algorithm>
namespace wuwa_live_ui {
inline ImFont* preview_fonts[4]{};
inline thread_local bool photo_palette = false;
inline ImU32 accent_col() { return photo_palette ? IM_COL32(226,204,140,255) : IM_COL32(101,205,220,255); }
inline ImU32 accent_bright_col() { return photo_palette ? IM_COL32(244,226,172,255) : IM_COL32(154,226,235,255); }
inline ImU32 selected_bg_col() { return photo_palette ? IM_COL32(58,51,35,255) : IM_COL32(34,65,83,255); }
inline ImU32 tab_active_bg_col() { return photo_palette ? IM_COL32(36,33,26,255) : IM_COL32(28,43,54,255); }
inline ImU32 filter_active_bg_col() { return photo_palette ? IM_COL32(62,55,38,255) : IM_COL32(45,64,81,255); }
inline ImU32 button_bg_col() { return photo_palette ? IM_COL32(30,35,44,255) : IM_COL32(35,43,55,255); }
inline ImU32 hover_bg_col() { return photo_palette ? IM_COL32(40,45,56,255) : IM_COL32(45,56,72,255); }
inline ImU32 card_bg_col() { return photo_palette ? IM_COL32(22,26,34,255) : IM_COL32(27,35,47,255); }
inline ImU32 track_bg_col() { return photo_palette ? IM_COL32(56,59,68,255) : IM_COL32(53,72,88,255); }
struct FontScope {
    bool pushed{};
    explicit FontScope(int pixels){if(pixels>=12&&pixels<=15&&preview_fonts[pixels-12]){ImGui::PushFont(preview_fonts[pixels-12]);pushed=true;}}
    ~FontScope(){if(pushed)ImGui::PopFont();}
};
inline void muted(const char* text) {
    FontScope font(12);ImGui::TextDisabled("%s",text);
}
inline void line(const char* text,int pixels=14,bool dim=false) {
    FontScope font(pixels);
    const auto lo=ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(ImGui::CalcTextSize(text).x,pixels*1.45f));
    ImGui::GetWindowDrawList()->AddText(ImVec2(lo.x,lo.y+pixels*.225f),
        ImGui::GetColorU32(dim?ImGuiCol_TextDisabled:ImGuiCol_Text),text);
}
inline bool choice(const char* label,bool selected,ImVec2 size=ImVec2(0,0)) {
    if(selected){ImGui::PushStyleColor(ImGuiCol_Button,selected_bg_col());ImGui::PushStyleColor(ImGuiCol_Text,accent_col());}
    const bool clicked=ImGui::Button(label,size);
    if(selected)ImGui::PopStyleColor(2);
    return clicked;
}
inline void pager(const char* id,size_t& page,size_t total,size_t size,bool zh) {
    FontScope font(12);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(7,6.5f));
    const size_t pages=(std::max)(size_t{1},(total+size-1)/size);
    page=(std::min)(page,pages-1);ImGui::PushID(id);
    char text[80]{};std::snprintf(text,sizeof(text),zh?"%zu 项 · %zu / %zu":"%zu items · %zu / %zu",total,page+1,pages);
    const float width=ImGui::CalcTextSize(text).x+16+54;
    ImGui::SetCursorPosX(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-width);
    ImGui::AlignTextToFramePadding();ImGui::TextDisabled("%s",text);ImGui::SameLine(0,8);
    ImGui::BeginDisabled(page==0);if(ImGui::Button("‹",ImVec2(27,25)))--page;ImGui::EndDisabled();ImGui::SameLine(0,8);
    ImGui::BeginDisabled(page+1>=pages);if(ImGui::Button("›",ImVec2(27,25)))++page;ImGui::EndDisabled();ImGui::PopID();ImGui::PopStyleVar();
}
inline bool tab(const char* id,const char* label,bool selected,float width,bool main=false) {
    FontScope font(main?15:14);
    const bool pressed=ImGui::InvisibleButton(id,ImVec2(width,main?38.f:39.f));
    const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
    auto* draw=ImGui::GetWindowDrawList();
    if(main&&selected)draw->AddRectFilled(lo,hi,tab_active_bg_col());
    if(main&&ImGui::IsItemHovered())draw->AddRectFilled(lo,hi,photo_palette?IM_COL32(42,46,56,110):IM_COL32(35,43,55,100));
    if(selected)draw->AddRectFilled(ImVec2(lo.x,hi.y-2),hi,accent_col());
    const auto size=ImGui::CalcTextSize(label);
    draw->AddText(ImVec2(lo.x+(width-size.x)*.5f,lo.y+(hi.y-lo.y-size.y)*.5f),
        ImGui::GetColorU32(selected?ImGuiCol_Text:ImGuiCol_TextDisabled),label);
    return pressed;
}
inline bool filter(const char* id,const char* label,bool selected) {
    FontScope font(13);
    const float width=ImGui::CalcTextSize(label).x+18.f;
    const bool pressed=ImGui::InvisibleButton(id,ImVec2(width,28));
    const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
    if(selected||ImGui::IsItemHovered())ImGui::GetWindowDrawList()->AddRectFilled(lo,hi,
        selected?filter_active_bg_col():button_bg_col(),4);
    ImGui::GetWindowDrawList()->AddText(ImVec2(lo.x+9,lo.y+(28-ImGui::GetTextLineHeight())*.5f),
        ImGui::GetColorU32(selected?ImGuiCol_CheckMark:ImGuiCol_Text),label);
    return pressed;
}
inline bool check(const char* label,bool* value) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(0,0));
    const bool changed=ImGui::Checkbox(label,value);
    ImGui::PopStyleVar();return changed;
}
inline bool input_with_hint(const char* id,const char* hint,char* text,size_t size) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(9,10.5f));
    const bool changed=ImGui::InputTextWithHint(id,hint,text,size);
    ImGui::PopStyleVar(2);return changed;
}
inline bool setting(const char* id,const char* label,bool* value,bool check_left=false) {
    FontScope font(14);ImGui::PushID(id);
    const float row=ImGui::GetCursorPosY();ImGui::SetCursorPosY(row+9);
    bool changed;
    if(check_left)changed=check(label,value);
    else{line(label);ImGui::SameLine();ImGui::SetCursorPosX(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-17);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(1.5f,1.5f));changed=ImGui::Checkbox("##value",value);ImGui::PopStyleVar();}
    ImGui::SetCursorPosY(row+38);ImGui::Separator();ImGui::PopID();return changed;
}
inline bool section(const char* id) {
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,5.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(12,12));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(6,10));
    return ImGui::BeginChild(id,ImVec2(0,0),ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_AlwaysAutoResize|ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
}
inline void end_section(){ImGui::EndChild();ImGui::PopStyleVar(3);}
inline bool slider(const char* id,float* value,float minimum,float maximum,float width=-1.f) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(0,3));
    ImGui::PushStyleColor(ImGuiCol_FrameBg,IM_COL32(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered,IM_COL32(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive,IM_COL32(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab,IM_COL32(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive,IM_COL32(0,0,0,0));
    ImGui::SetNextItemWidth(width);
    const bool changed=ImGui::SliderFloat(id,value,minimum,maximum,"",ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_NoInput);
    const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
    const float y=(lo.y+hi.y)*.5f,left=lo.x+6,right=hi.x-6;
    const float x=left+(right-left)*(*value-minimum)/(maximum-minimum);
    auto* draw=ImGui::GetWindowDrawList();
    draw->AddRectFilled(ImVec2(left,y-2),ImVec2(right,y+2),track_bg_col(),2);
    draw->AddRectFilled(ImVec2(left,y-2),ImVec2(x,y+2),accent_col(),2);
    draw->AddCircleFilled(ImVec2(x,y),6,accent_col(),16);
    ImGui::PopStyleColor(5);ImGui::PopStyleVar();return changed;
}
struct ThemeScope {
    bool active;
    bool prev_photo;
    explicit ThemeScope(bool enabled=true,bool photo=false):active(enabled),prev_photo(photo_palette) {
        if(!active) return;
        photo_palette=photo;
        if(photo){
            // Match Wuthering Waves Photo Mode palette (deep obsidian slate + warm champagne-gold accent).
            ImGui::PushStyleColor(ImGuiCol_WindowBg,IM_COL32(16,19,25,255));
            ImGui::PushStyleColor(ImGuiCol_ChildBg,IM_COL32(22,26,34,255));
            ImGui::PushStyleColor(ImGuiCol_Border,IM_COL32(72,66,52,255));
            ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(238,241,246,255));
            ImGui::PushStyleColor(ImGuiCol_TextDisabled,IM_COL32(162,168,178,255));
            ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(30,35,44,255));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(42,47,58,255));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,IM_COL32(58,51,35,255));
            ImGui::PushStyleColor(ImGuiCol_FrameBg,IM_COL32(28,32,40,255));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered,IM_COL32(38,43,54,255));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive,IM_COL32(58,51,35,255));
            ImGui::PushStyleColor(ImGuiCol_CheckMark,IM_COL32(226,204,140,255));
            ImGui::PushStyleColor(ImGuiCol_SliderGrab,IM_COL32(226,204,140,255));
            ImGui::PushStyleColor(ImGuiCol_SliderGrabActive,IM_COL32(244,226,172,255));
            ImGui::PushStyleColor(ImGuiCol_Header,IM_COL32(58,51,35,255));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered,IM_COL32(74,65,45,255));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive,IM_COL32(58,51,35,255));
            ImGui::PushStyleColor(ImGuiCol_Tab,IM_COL32(30,35,44,255));
            ImGui::PushStyleColor(ImGuiCol_TabHovered,IM_COL32(42,47,58,255));
            ImGui::PushStyleColor(ImGuiCol_TabSelected,IM_COL32(58,51,35,255));
            ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline,IM_COL32(226,204,140,255));
        } else {
            // Match the existing standalone panel and role library palette.
            ImGui::PushStyleColor(ImGuiCol_WindowBg,IM_COL32(21,27,36,255));
            ImGui::PushStyleColor(ImGuiCol_ChildBg,IM_COL32(27,35,47,255));
            ImGui::PushStyleColor(ImGuiCol_Border,IM_COL32(47,59,76,255));
            ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(232,239,246,255));
            ImGui::PushStyleColor(ImGuiCol_TextDisabled,IM_COL32(149,169,189,255));
            ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(35,43,55,255));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(45,56,72,255));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,IM_COL32(34,65,83,255));
            ImGui::PushStyleColor(ImGuiCol_FrameBg,IM_COL32(35,43,55,255));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered,IM_COL32(45,56,72,255));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive,IM_COL32(34,65,83,255));
            ImGui::PushStyleColor(ImGuiCol_CheckMark,IM_COL32(101,205,220,255));
            ImGui::PushStyleColor(ImGuiCol_SliderGrab,IM_COL32(101,205,220,255));
            ImGui::PushStyleColor(ImGuiCol_SliderGrabActive,IM_COL32(154,226,235,255));
            ImGui::PushStyleColor(ImGuiCol_Header,IM_COL32(34,65,83,255));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered,IM_COL32(41,78,99,255));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive,IM_COL32(34,65,83,255));
            ImGui::PushStyleColor(ImGuiCol_Tab,IM_COL32(35,43,55,255));
            ImGui::PushStyleColor(ImGuiCol_TabHovered,IM_COL32(45,56,72,255));
            ImGui::PushStyleColor(ImGuiCol_TabSelected,IM_COL32(34,65,83,255));
            ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline,IM_COL32(101,205,220,255));
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,10.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,5.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(6.f,10.f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(14.f,12.f));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(9.f,9.5f));
    }
    ~ThemeScope() { if(active) { photo_palette=prev_photo; ImGui::PopStyleVar(5); ImGui::PopStyleColor(21); } }
};
}
#endif
