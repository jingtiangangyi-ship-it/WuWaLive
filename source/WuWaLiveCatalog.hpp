#pragma once
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace wuwa_live_catalog {

enum class EntryKind : uint8_t {
    curated = 0,
    photo = 1,
    role = 2,
    show = 3,
    daily = 4,
    story = 5,
    face = 6,
    legacy = 7
};

enum class ActionGroup : uint8_t {
    idle = 0,
    team = 1,
    sit = 2,
    social = 3,
    talk = 4,
    emote = 5,
    special = 6,
    stance = 7,
    story = 8
};

enum class LibraryCategory : uint8_t { all, idle, stance, team, special, story, sit, social, count };

inline constexpr size_t library_category_count = static_cast<size_t>(LibraryCategory::count);

inline LibraryCategory library_category(ActionGroup group) {
    switch (group) {
    case ActionGroup::idle: return LibraryCategory::idle;
    case ActionGroup::stance: return LibraryCategory::stance;
    case ActionGroup::team: return LibraryCategory::team;
    case ActionGroup::special: return LibraryCategory::special;
    case ActionGroup::story: return LibraryCategory::story;
    case ActionGroup::sit: return LibraryCategory::sit;
    default: return LibraryCategory::social;
    }
}

struct Entry {
    EntryKind kind{EntryKind::daily};
    ActionGroup group{ActionGroup::idle};
    std::string body_type;
    std::string role_key;
    int role_id{0};
    std::string id;
    std::string label_zh;
    std::string label_en;
    std::string asset_path;
    std::string loop_clip_path;
    std::string skeleton_path;
    char asset_kind{'M'};
    bool blocked{false};
    bool friendly_face{false};
    bool solo_face{false};

    const std::string& label(uint32_t language) const {
        if (language == 0 || language == 5) return label_zh.empty() ? label_en : label_zh;
        return label_en.empty() ? label_zh : label_en;
    }

    bool matches_active_path(std::string_view path) const {
        return path == asset_path || (!loop_clip_path.empty() && path == loop_clip_path);
    }

    std::string play_command_path(int play_mode = 0) const {
        if (asset_kind == 'K') return "K|" + asset_path;
        if (play_mode == 1 && !loop_clip_path.empty()) return "S|" + loop_clip_path;
        return asset_kind == 'S' ? ("S|" + asset_path) : asset_path;
    }
};

struct RoleInfo {
    int role_id{0};
    std::string role_key;
    std::string body_type;
    std::string display_zh;
    std::string display_en;
};

inline std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

inline bool matches_library_search(const Entry& entry, std::string_view keyword) {
    return keyword.empty() || entry.label_zh.find(keyword) != std::string::npos
        || to_lower_ascii(entry.label_en).find(keyword) != std::string::npos
        || to_lower_ascii(entry.role_key).find(keyword) != std::string::npos;
}

inline std::string normalize_object_path(std::string_view path) {
    auto normalized = to_lower_ascii(path);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    normalized.erase(std::unique(normalized.begin(), normalized.end(),
        [](char a, char b) { return a == '/' && b == '/'; }), normalized.end());
    return normalized;
}

inline bool skeleton_matches(std::string_view asset, std::string_view current) {
    if (current.empty()) return true; // Offline preview.
    if (asset.empty()) return false;
    if (asset == current) return true;

    const auto package_path = [](std::string_view path) {
        return path.substr(0, path.find('.', path.rfind('/') + 1));
    };
    const auto asset_package = package_path(asset);
    const auto current_package = package_path(current);
    return (asset == asset_package || current == current_package) && asset_package == current_package;
}

inline std::string normalize_body_type(std::string_view raw) {
    const auto low = to_lower_ascii(raw);
    if (low == "femalem") return "FemaleM";
    if (low == "femalems") return "FemaleMS";
    if (low == "females") return "FemaleS";
    if (low == "femalexl") return "FemaleXL";
    if (low == "malem") return "MaleM";
    if (low == "males") return "MaleS";
    if (low == "malexl") return "MaleXL";
    return std::string(raw);
}

inline ActionGroup parse_group(std::string_view raw, EntryKind fallback_kind) {
    if (raw == "IDLE") return ActionGroup::idle;
    if (raw == "TEAM") return ActionGroup::team;
    if (raw == "STANCE") return ActionGroup::stance;
    if (raw == "SIT") return ActionGroup::sit;
    if (raw == "SOCIAL") return ActionGroup::social;
    if (raw == "TALK") return ActionGroup::talk;
    if (raw == "EMOTE") return ActionGroup::emote;
    if (raw == "SPECIAL") return ActionGroup::special;
    if (raw == "STORY" || fallback_kind == EntryKind::story) return ActionGroup::story;
    if (fallback_kind == EntryKind::photo) return ActionGroup::idle;
    if (fallback_kind == EntryKind::show) return ActionGroup::team;
    if (fallback_kind == EntryKind::curated) return ActionGroup::social;
    return ActionGroup::special;
}

inline std::vector<std::string_view> split_tsv(std::string_view line) {
    std::vector<std::string_view> cols;
    size_t start = 0;
    while (start <= line.size()) {
        const size_t tab = line.find('\t', start);
        if (tab == std::string_view::npos) {
            cols.push_back(line.substr(start));
            break;
        }
        cols.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return cols;
}

class Catalog {
    std::vector<Entry> entries_;
    std::vector<RoleInfo> roles_;
    std::unordered_map<std::string, size_t> id_index_;
    struct SourceMesh { std::string skeleton, mesh; };
    std::unordered_map<std::string, SourceMesh> source_meshes_;

    static void trim_cr(std::string& s) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
    }

    bool matches_role(const Entry& e, int role_id, const std::string& key_low, const std::string& raw_low) const {
        if (role_id > 0 && e.role_id > 0) return role_id == e.role_id;
        if (!e.role_key.empty() && e.role_key != "*") {
            const auto ek = to_lower_ascii(e.role_key);
            if (!key_low.empty() && ek == key_low) return true;
            if (!raw_low.empty() && ek == raw_low) return true;
        }
        return false;
    }

public:
    void clear() {
        entries_.clear();
        roles_.clear();
        id_index_.clear();
        source_meshes_.clear();
    }

    size_t parse_catalog_text(std::string_view text) {
        entries_.clear();
        id_index_.clear();
        std::istringstream iss{std::string(text)};
        std::string line;
        std::vector<std::pair<std::string, std::string>> aliases;
        while (std::getline(iss, line)) {
            trim_cr(line);
            if (line.empty() || line[0] == '#') continue;
            const auto cols = split_tsv(line);
            if (cols.size() == 3 && cols[0] == "ALIAS") {
                aliases.emplace_back(cols[1], cols[2]);
                continue;
            }
            if (cols.size() < 8) continue;
            if (cols[0] == "kind") continue;
            Entry e;
            if (cols[0] == "DAILY") e.kind = EntryKind::daily;
            else if (cols[0] == "STORY") e.kind = EntryKind::story;
            // V3 variants suppressed by V4 display deduplication remain addressable by saved ID.
            else if (cols[0] == "LEGACY") e.kind = EntryKind::legacy;
            else if (cols[0] == "FACE") e.kind = EntryKind::face;
            else if (cols[0] == "CURATED") e.kind = EntryKind::curated;
            else if (cols[0] == "PHOTO") e.kind = EntryKind::photo;
            else if (cols[0] == "SHOW") e.kind = EntryKind::show;
            else if (cols[0] == "ROLE") e.kind = EntryKind::role;
            else continue;

            e.body_type = normalize_body_type(cols[1]);
            e.role_key = std::string(cols[2]);
            try { e.role_id = std::stoi(std::string(cols[3])); } catch (...) { e.role_id = 0; }
            e.id = std::string(cols[4]);
            e.label_zh = std::string(cols[5]);
            e.label_en = std::string(cols[6]);
            e.asset_path = std::string(cols[7]);
            if (cols.size() > 8) e.skeleton_path = normalize_object_path(cols[8]);
            if (cols.size() > 9) {
                if (cols[9] == "M" || cols[9] == "m") e.asset_kind = 'M';
                else if (cols[9] == "S" || cols[9] == "s") e.asset_kind = 'S';
                else if (cols[9] == "K" && cols.size() > 10 && e.kind == EntryKind::daily && cols[10] == "IDLE") e.asset_kind = 'K';
                else if (!cols[9].empty()) e.blocked = true;
            }
            if (cols.size() > 10) {
                e.group = parse_group(cols[10], e.kind);
                e.friendly_face = e.kind == EntryKind::face && cols[10] == "FRIENDLY";
            } else {
                e.group = parse_group({}, e.kind);
            }
            if (cols.size() > 11) e.loop_clip_path = cols[11];
            if (cols.size() > 12) e.solo_face = cols[12] == "SOLO";
            if (e.id.empty() || e.asset_path.empty()) continue;
            id_index_[e.id] = entries_.size();
            entries_.push_back(std::move(e));
        }
        for (const auto& [old_id, new_id] : aliases) {
            const auto it = id_index_.find(new_id);
            if (it != id_index_.end()) id_index_.emplace(old_id, it->second);
        }
        return entries_.size();
    }

    size_t parse_role_map_text(std::string_view text) {
        roles_.clear();
        std::istringstream iss{std::string(text)};
        std::string line;
        while (std::getline(iss, line)) {
            trim_cr(line);
            if (line.empty() || line[0] == '#') continue;
            const auto cols = split_tsv(line);
            if (cols.size() < 5) continue;
            if (cols[0] == "role_id") continue;
            RoleInfo r;
            try { r.role_id = std::stoi(std::string(cols[0])); } catch (...) { r.role_id = 0; }
            r.role_key = std::string(cols[1]);
            r.body_type = normalize_body_type(cols[2]);
            r.display_zh = std::string(cols[3]);
            r.display_en = std::string(cols[4]);
            if (r.role_key.empty() && r.role_id == 0) continue;
            roles_.push_back(std::move(r));
        }
        return roles_.size();
    }

    const Entry* active_body(std::string_view path) const {
        if(path.empty())return nullptr;
        for(const auto& e:entries_)if(!e.blocked&&(e.kind==EntryKind::story||e.kind==EntryKind::daily)&&e.matches_active_path(path))return &e;
        return nullptr;
    }
    size_t total_entries() const { return entries_.size(); }
    bool matches_action(const Entry& entry,std::string_view query) const {
        if(query.empty())return true;
        static constexpr std::string_view categories[]{"全部","待机","站姿","展示","特殊","剧情","坐卧","通用"};
        const auto category=categories[static_cast<size_t>(library_category(entry.group))];
        while(!query.empty()){
            const auto space=query.find(' ');
            const auto word=query.substr(0,space);
            if(!matches_library_search(entry,word)&&word!=category){
                const auto role=std::find_if(roles_.begin(),roles_.end(),[&](const auto& r){return r.role_id==entry.role_id;});
                if(role==roles_.end()||(role->display_zh.find(word)==std::string::npos&&
                    to_lower_ascii(role->display_en).find(word)==std::string::npos))return false;
            }
            if(space==query.npos)break;
            query.remove_prefix(space+1);
        }
        return true;
    }

    size_t total_roles() const { return roles_.size(); }

    size_t parse_source_meshes(std::string_view text) {
        source_meshes_.clear();
        std::istringstream input{std::string(text)};
        std::string line;
        while (std::getline(input, line)) {
            trim_cr(line);
            const auto columns = split_tsv(line);
            if (columns.size() != 2 || !columns[0].starts_with("/Game/") || !columns[1].starts_with("/Game/")) continue;
            source_meshes_.emplace(normalize_object_path(columns[0]), SourceMesh{std::string(columns[0]),std::string(columns[1])});
        }
        return source_meshes_.size();
    }

    const std::string* source_mesh(std::string_view skeleton) const {
        const auto found = source_meshes_.find(normalize_object_path(skeleton));
        return found == source_meshes_.end() ? nullptr : &found->second.mesh;
    }

    std::string library_command(const Entry& entry, int target_role, std::string_view target_skeleton, int mode) const {
        if (target_skeleton.empty()) return {};
        const auto asset = entry.play_command_path(mode);
        if (skeleton_matches(entry.skeleton_path, normalize_object_path(target_skeleton)))
            return entry.asset_kind != 'K' || entry.role_id == target_role ? "N|" + asset : std::string{};
        const auto found = source_meshes_.find(entry.skeleton_path);
        if (found == source_meshes_.end()) return {};
        return "X|" + std::to_string(entry.role_id) + "\t" + found->second.skeleton + "\t"
            + found->second.mesh + "\t" + asset;
    }

    std::vector<const RoleInfo*> source_roles() const {
        std::vector<const RoleInfo*> result;
        for (const auto& role : roles_) {
            if (std::none_of(result.begin(), result.end(), [&](const RoleInfo* prior) { return prior->role_id == role.role_id; }))
                result.push_back(&role);
        }
        return result;
    }

    std::vector<const Entry*> all_body(int role, int preferred_role = 0) const {
        std::vector<const Entry*> result;
        std::unordered_map<std::string_view, size_t> visible;
        for (const auto& entry : entries_) {
            if (entry.blocked || (role && entry.role_id != role)) continue;
            if (entry.kind != EntryKind::daily && entry.kind != EntryKind::story) continue;
            if (role == 0) {
                const auto cat = library_category(entry.group);
                // Keep the existing template collapse. Shared Rover clips also need only one row.
                const bool generic = cat == LibraryCategory::social ||
                    (cat == LibraryCategory::sit && (entry.label_zh == "坐姿" || entry.label_zh == "坐姿·二" ||
                                                     entry.label_zh == "蹲姿" || entry.label_zh == "蹲姿·二"));
                const auto [it, added] = visible.emplace(generic ? entry.label_zh : entry.asset_path, result.size());
                if (!added) {
                    if (entry.role_id == preferred_role) result[it->second] = &entry;
                    continue;
                }
            }
            result.push_back(&entry);
        }
        std::stable_sort(result.begin(), result.end(), [](const Entry* a, const Entry* b) {
            return static_cast<uint8_t>(library_category(a->group)) < static_cast<uint8_t>(library_category(b->group));
        });
        return result;
    }

    const Entry* find_by_id(const std::string& id) const {
        auto it = id_index_.find(id);
        if (it == id_index_.end() || it->second >= entries_.size()) return nullptr;
        const auto& e = entries_[it->second];
        return e.blocked ? nullptr : &e;
    }

    std::vector<const Entry*> favorite_entries(const std::vector<std::string>& ids, int source_role) const {
        std::vector<const Entry*> result;
        for (const auto& id : ids) {
            const Entry* entry = find_by_id(id);
            if (entry && entry->kind != EntryKind::face && (!source_role || entry->role_id == source_role)
                && std::find(result.begin(), result.end(), entry) == result.end()) result.push_back(entry);
        }
        return result;
    }

    static void parse_mesh_path(std::string_view mesh_path, std::string& out_body, std::string& out_role_key) {
        out_body.clear();
        out_role_key.clear();
        if (mesh_path.empty()) return;
        const std::string path(mesh_path);
        const std::array<std::string_view, 9> bodies{"FemaleMS", "FemaleXL", "FemaleM", "FemaleS", "FemaleZ", "FemaleZ2", "MaleXL", "MaleM", "MaleS"};
        for (auto b : bodies) {
            const std::string needle = "/" + std::string(b) + "/";
            const size_t pos = path.find(needle);
            if (pos != std::string::npos) {
                out_body = std::string(b);
                const size_t rstart = pos + needle.size();
                const size_t rend = path.find('/', rstart);
                if (rend != std::string::npos && rend > rstart) out_role_key = path.substr(rstart, rend - rstart);
                return;
            }
        }
        const auto low = to_lower_ascii(path);
        for (auto b : bodies) {
            const std::string needle = "/" + to_lower_ascii(b) + "/";
            const size_t pos = low.find(needle);
            if (pos != std::string::npos) {
                out_body = std::string(b);
                const size_t rstart = pos + needle.size();
                const size_t rend = path.find('/', rstart);
                if (rend != std::string::npos && rend > rstart) out_role_key = path.substr(rstart, rend - rstart);
                return;
            }
        }
    }

    std::string resolve_role_key(int role_id, std::string_view mesh_role_key) const {
        if (!mesh_role_key.empty()) {
            const auto low = to_lower_ascii(mesh_role_key);
            for (const auto& r : roles_) {
                if (to_lower_ascii(r.role_key) == low) return r.role_key;
            }
        }
        if (role_id > 0) {
            for (const auto& r : roles_) {
                if (r.role_id == role_id && !r.role_key.empty()) return r.role_key;
            }
        }
        return std::string(mesh_role_key);
    }

    std::string display_badge(int role_id, std::string_view mesh_role_key, std::string_view body_type, uint32_t language) const {
        const auto norm_body = normalize_body_type(body_type);
        const bool zh = (language == 0 || language == 5);
        std::string name;
        if (role_id > 0) {
            for (const auto& r : roles_) {
                if (r.role_id == role_id) {
                    name = zh ? r.display_zh : r.display_en;
                    if (name.empty()) name = r.role_key;
                    break;
                }
            }
        }
        if (name.empty() && !mesh_role_key.empty()) {
            const auto low = to_lower_ascii(mesh_role_key);
            for (const auto& r : roles_) {
                if (to_lower_ascii(r.role_key) == low) {
                    name = zh ? r.display_zh : r.display_en;
                    if (name.empty()) name = r.role_key;
                    break;
                }
            }
        }
        if (name.empty()) name = std::string(mesh_role_key);
        if (name.empty() && norm_body.empty()) return {};
        if (name.empty()) return norm_body;
        if (norm_body.empty()) return name;
        return name + " · " + norm_body;
    }

    // 离线预览用（按体型预览日常动作）
    std::vector<const Entry*> preview_daily_for(std::string_view body_type) const {
        std::vector<const Entry*> out;
        const auto norm = normalize_body_type(body_type);
        std::unordered_map<std::string, bool> seen_labels;
        for (const auto& e : entries_) {
            if (e.blocked) continue;
            const bool is_daily = (e.kind == EntryKind::daily || e.kind == EntryKind::photo ||
                                   e.kind == EntryKind::show || e.kind == EntryKind::curated);
            if (!is_daily) continue;
            if (!norm.empty() && e.body_type != norm) continue;
            if (seen_labels.emplace(e.label_zh, true).second) {
                out.push_back(&e);
                if (out.size() >= 18) break;
            }
        }
        return out;
    }

    // 日常姿势（按 IDLE -> TEAM -> SIT -> SOCIAL 语义聚拢）
    std::vector<const Entry*> daily_for(int role_id, std::string_view mesh_role_key, std::string_view body_type,
                                        std::string_view skeleton_path = {}) const {
        std::vector<const Entry*> out;
        const auto norm_body = normalize_body_type(body_type);
        const auto resolved_key = resolve_role_key(role_id, mesh_role_key);
        const auto key_low = to_lower_ascii(resolved_key);
        const auto raw_low = to_lower_ascii(mesh_role_key);
        const auto skeleton = normalize_object_path(skeleton_path);
        std::unordered_map<std::string, bool> seen_paths;

        for (const auto& e : entries_) {
            if (e.blocked) continue;
            const bool is_daily = (e.kind == EntryKind::daily || e.kind == EntryKind::photo || e.kind == EntryKind::show);
            if (!is_daily) continue;
            if (skeleton.empty() && !norm_body.empty() && !e.body_type.empty() && e.body_type != norm_body) continue;
            if (!skeleton_matches(e.skeleton_path, skeleton)) continue;
            if (!matches_role(e, role_id, key_low, raw_low)) continue;
            if (seen_paths.emplace(e.asset_path, true).second) {
                out.push_back(&e);
            }
        }
        // 兼容旧版 CURATED 行（按骨架匹配且未重复）
        for (const auto& e : entries_) {
            if (e.blocked || e.kind != EntryKind::curated) continue;
            if (!norm_body.empty() && e.body_type != norm_body) continue;
            if (!skeleton_matches(e.skeleton_path, skeleton)) continue;
            if (seen_paths.emplace(e.asset_path, true).second) {
                out.push_back(&e);
            }
        }
        return out;
    }

    std::vector<const Entry*> faces_for(int role_id, std::string_view skeleton_path, bool friendly_only = false, bool parallel_only = false) const {
        std::vector<const Entry*> out;
        if (role_id <= 0 || skeleton_path.empty()) return out;
        const auto skeleton = normalize_object_path(skeleton_path);
        for (const auto& e : entries_) {
            if (e.kind == EntryKind::face && !e.blocked && e.role_id == role_id
                && (!friendly_only || e.friendly_face) && (!parallel_only || !e.solo_face) && skeleton_matches(e.skeleton_path, skeleton)) out.push_back(&e);
        }
        return out;
    }

    std::vector<const Entry*> selected_for(const std::vector<std::string>& ids, int role_id,
                                            std::string_view skeleton_path) const {
        std::vector<const Entry*> out;
        if (role_id <= 0 || skeleton_path.empty()) return out;
        for (const auto* e : favorite_entries(ids, 0)) {
            if (!library_command(*e, role_id, skeleton_path, 1).empty()) out.push_back(e);
        }
        return out;
    }

    // 剧情动作（按 TALK -> EMOTE -> SPECIAL 语义聚拢）
    std::vector<const Entry*> story_for(int role_id, std::string_view mesh_role_key, std::string_view body_type,
                                        std::string_view skeleton_path = {}) const {
        std::vector<const Entry*> out;
        const auto norm_body = normalize_body_type(body_type);
        const auto resolved_key = resolve_role_key(role_id, mesh_role_key);
        const auto key_low = to_lower_ascii(resolved_key);
        const auto raw_low = to_lower_ascii(mesh_role_key);
        const auto skeleton = normalize_object_path(skeleton_path);
        std::unordered_map<std::string, bool> seen_paths;

        for (const auto& e : entries_) {
            if (e.blocked) continue;
            if (e.kind != EntryKind::story && e.kind != EntryKind::role) continue;
            if (skeleton.empty() && !norm_body.empty() && !e.body_type.empty() && e.body_type != norm_body) continue;
            if (!skeleton_matches(e.skeleton_path, skeleton)) continue;
            if (!matches_role(e, role_id, key_low, raw_low)) continue;
            if (seen_paths.emplace(e.asset_path, true).second) {
                out.push_back(&e);
            }
        }
        std::stable_sort(out.begin(), out.end(), [](const Entry* a, const Entry* b) {
            return static_cast<uint8_t>(a->group) < static_cast<uint8_t>(b->group);
        });
        return out;
    }

    // Alternate protagonist elements share the same animation assets.
    std::vector<const Entry*> natural_idles_for(int role_id, std::string_view skeleton_path) const {
        std::vector<const Entry*> pool;
        std::unordered_map<std::string_view, size_t> by_asset;
        for (const auto& e : entries_) {
            if (e.blocked || e.kind != EntryKind::daily || e.group != ActionGroup::idle) continue;
            if (library_command(e, role_id, skeleton_path, 0).empty()) continue;
            const auto [it, added] = by_asset.emplace(e.asset_path, pool.size());
            if (added) pool.push_back(&e);
            else if (e.role_id == role_id) pool[it->second] = &e;
        }
        return pool;
    }

    // 鉴赏模式默认姿势池（未手动收藏 ★ 时使用：精选编队站姿 + 休闲待机 + 优雅日常）
    std::vector<const Entry*> default_appreciation_pool(int role_id, std::string_view mesh_role_key,
                                                        std::string_view body_type,
                                                        std::string_view skeleton_path = {}) const {
        const auto daily = daily_for(role_id, mesh_role_key, body_type, skeleton_path);
        std::vector<const Entry*> out;
        // 优先编队站姿与特写摆拍 (TEAM)，再补充休闲待机 (IDLE) 与优雅神态 (SOCIAL)
        // Standing loops and changes are opt-in via the library or favorites.
        for (const auto grp : {ActionGroup::team, ActionGroup::idle, ActionGroup::social, ActionGroup::sit}) {
            for (const auto* e : daily) {
                if (e->group == grp) {
                    out.push_back(e);
                    if (out.size() >= 8) return out;
                }
            }
        }
        if (out.empty()) {
            const auto story = story_for(role_id, mesh_role_key, body_type, skeleton_path);
            for (const auto* e : story) {
                out.push_back(e);
                if (out.size() >= 6) break;
            }
        }
        return out;
    }

    // 解析某角色当前实际生效的鉴赏姿势池（优先用户收藏 ★，过滤骨架合法性；为空则回落默认池）
    std::vector<const Entry*> resolved_appreciation_pool(
        const std::vector<std::string>& fav_ids,
        int role_id, std::string_view mesh_role_key, std::string_view body_type,
        std::string_view skeleton_path, bool& out_using_default) const {
        auto out = selected_for(fav_ids, role_id, skeleton_path);
        if (!out.empty()) {
            out_using_default = false;
            return out;
        }
        out_using_default = true;
        return default_appreciation_pool(role_id, mesh_role_key, body_type, skeleton_path);
    }

    // 向后兼容接口
    std::vector<const Entry*> curated_for(std::string_view body_type, std::string_view = {}) const {
        return preview_daily_for(body_type);
    }
    std::vector<const Entry*> showcase_for(int role_id, std::string_view mesh_role_key, std::string_view body_type,
                                           std::string_view skeleton_path = {}) const {
        return daily_for(role_id, mesh_role_key, body_type, skeleton_path);
    }
    std::vector<const Entry*> exclusive_for(int role_id, std::string_view mesh_role_key, std::string_view body_type,
                                            std::string_view skeleton_path = {}) const {
        auto out = daily_for(role_id, mesh_role_key, body_type, skeleton_path);
        const auto st = story_for(role_id, mesh_role_key, body_type, skeleton_path);
        std::unordered_map<std::string, bool> seen;
        for (const auto* e : out) seen.emplace(e->asset_path, true);
        for (const auto* e : st) {
            if (seen.emplace(e->asset_path, true).second) out.push_back(e);
        }
        return out;
    }
};

inline Catalog catalog;

} // namespace wuwa_live_catalog
