#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace xpbd_io {
struct NativeClipData {
    int frames{};
    int sides{};
    int models[2]{-1, -1};
    int counts[2]{};
    float basis[2][4]{};
    std::vector<float> roots[2];
    std::vector<float> quats[2];
};
bool load_native_clip(const wchar_t* clip_path, int lead, int reply, int lens,
                      NativeClipData& out, std::string& err);
bool validate_native_clip(const wchar_t* clip_path, int lead, int reply, int lens, std::string& err);
} // namespace xpbd_io

using namespace std;
namespace fs = std::filesystem;

struct V {
    float x = 0, y = 0, z = 0;
    V operator+(V b) const { return {x + b.x, y + b.y, z + b.z}; }
    V operator-(V b) const { return {x - b.x, y - b.y, z - b.z}; }
    V operator*(float a) const { return {x * a, y * a, z * a}; }
    V mul(V b) const { return {x * b.x, y * b.y, z * b.z}; }
    float dot(V b) const { return x * b.x + y * b.y + z * b.z; }
    V cross(V b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
    float sq() const { return dot(*this); }
    float len() const { return sqrtf(sq()); }
    V unit() const { return *this * (1.f / max(1e-7f, len())); }
    V cap(float a) const { return sq() > a * a ? unit() * a : *this; }
};
struct Q {
    V v; float w = 1;
    Q inv() const { return {v * (-1.f), w}; }
    Q unit() const { float s = 1.f / sqrtf(max(1e-15f, v.sq() + w * w)); return {v * s, w * s}; }
    V rot(V x) const { return x + v.cross(x * w + v.cross(x)) * 2.f; }
    Q operator*(Q b) const { return {b.v * w + v * b.w + v.cross(b.v), w * b.w - v.dot(b.v)}; }
    Q mix(Q b, float t) const {
        float s = v.dot(b.v) + w * b.w < 0 ? -t : t;
        return Q{v * (1.f - t) + b.v * s, w * (1.f - t) + b.w * s}.unit();
    }
};
Q swing(V a, V b, float limit) {
    a = a.unit(); b = b.unit(); V axis = a.cross(b); float c = a.dot(b);
    if (c < -.99999f) axis = a.cross(fabsf(a.x) < .8f ? V{1, 0, 0} : V{0, 1, 0});
    if (c < limit) return {axis.unit() * sqrtf((1.f - limit) * .5f), sqrtf((1.f + limit) * .5f)};
    return Q{axis, 1.f + c}.unit();
}
struct Bone { int p, k, branch; float depth; Q q; V t; Q g; V x, scale, tip; };
struct Edge { int a, b; float len, w; };
struct Cap { float id, j; V a, b; float r, s; };
struct Point { V x; float gap[3]; uint16_t id[8], w[8]; int k; };
struct Face { int a, b, c; float sign; V normal; };
struct Node { int end, a, b; };
struct Key { Q q; V d; };
static_assert(sizeof(Key) == 28 && sizeof(Bone) == 96 && sizeof(Point) == 60);

template<class T> void readv(ifstream& f, vector<T>& a, int n) {
    if (n < 0 || n > 100000000) throw runtime_error("size");
    a.resize(n);
    if (n) f.read(reinterpret_cast<char*>(a.data()), sizeof(T) * n);
}
int number(ifstream& f) { int a = 0; f.read(reinterpret_cast<char*>(&a), 4); return a; }

struct Mesh { vector<Node> tree; vector<int> ids; vector<Face> faces; };
struct HairLink { int a, b; float len; };
// Zero exposure for unknown rigs or ambiguous native groups.
void load_exposure(bool& hasTailPose, int model, const vector<Bone>& bones, vector<unsigned char>& out) {
    out.assign(bones.size(), 0);
    uint64_t signature = 14695981039346656037ull;
    const auto* bytes = reinterpret_cast<const unsigned char*>(bones.data());
    for (size_t j = 0; j < bones.size() * sizeof(Bone); ++j)
        signature = (signature ^ bytes[j]) * 1099511628211ull;
    // The calibrated seven-link chain is specific to this exact mesh and bind rig.
    hasTailPose = model == 75 && bones.size() == 376 && signature == 16195812458803240086ull;
    switch (model) {
#include "air_weights.inl"
    }
}
struct Asset {
    bool hasTailPose = false;
    vector<unsigned char> exposure;
    int id{}, N{};
    Q basis{};
    vector<Bone> b;
    vector<Edge> edges;
    vector<Cap> caps;
    vector<Point> pts;
    Mesh mesh[8];
    vector<int> ids, group[8];
    bool skirt = false;
    vector<Q> motion;
    vector<V> root;
    vector<float> span, edgeScale;
    vector<unsigned char> shoulder, tail, panel, seam, brim, under_brim;
    vector<HairLink> hair_links;
    vector<int> back_chest;
    vector<float> back_y_allow;
    vector<unsigned char> sculpt_upright;
    vector<uint8_t> pt_nw;

    void load_xpa(const fs::path& xpa_path) {
        ifstream f(xpa_path, ios::binary);
        f.exceptions(ios::failbit | ios::badbit);
        if (number(f) != 0x31415058 || number(f) != id || number(f) != N)
            throw runtime_error("XPA header mismatch");
        int ne = number(f), nc = number(f), nv = number(f);
        readv(f, b, N); readv(f, edges, ne); readv(f, caps, nc); readv(f, pts, nv);
        // Lateral constraints share a frozen pose within each Jacobi pass.
        // Keep two ordinary neighbours at full weight, average dense fans
        // and scale the displacement budget down for short lever arms.
        edgeScale.assign(N, 0.f);
        for (const auto& e : edges) {
            const int i = b[e.a].p, j = b[e.b].p;
            if (i == j) continue;
            if (b[i].k == b[e.a].k) edgeScale[i] += 1.f;
            if (b[j].k == b[e.a].k) edgeScale[j] += 1.f;
        }
        for (int i = 0; i < N; ++i) {
            const int k = b[i].k;
            if (k == 2 || k == 3 || k == 5 || k == 6)
                edgeScale[i] = min(1.f, b[i].tip.len() / 4.f) * (1.f / max(1.f, edgeScale[i] - 1.f));
            else
                edgeScale[i] = 1.f;
        }
        for (auto& m : mesh) {
            int h = number(f), j = number(f), k = number(f);
            readv(f, m.tree, j); readv(f, m.ids, k); readv(f, m.faces, h);
        }
        load_exposure(hasTailPose, id, b, exposure);
        if (hasTailPose) {
            // Use the continuing segment, not an average with coincident skin pivots.
            for (int j = 350; j < 357; ++j) b[j].tip = b[j + 1].x - b[j].x;
        }
        span.assign(N, 0.f);
        ids.clear();
        for (auto& g : group) g.clear();
        for (int j = N - 1; j >= 0; --j) {
            auto& u = b[j];
            if (u.p >= j) throw runtime_error("hierarchy");
            span[j] = max(span[j], u.tip.len());
            if (u.p >= 0 && b[u.p].k == u.k)
                span[u.p] = max(span[u.p], span[j] + (u.x - b[u.p].x).len());
        }
        for (int j = 0; j < N; ++j) {
            if (b[j].k) ids.push_back(j);
            group[b[j].k].push_back(j);
            int p = b[j].p;
            if (p >= 0 && b[p].k == b[j].k) span[j] = span[p];
        }
        shoulder.assign(pts.size(), 0);
        for (size_t i = 0; i < pts.size(); ++i) {
            if (pts[i].k != 3 && pts[i].k != 5 && pts[i].k != 6) continue;
            for (const auto& c : caps) {
                if (c.j != 8 && c.j != 12 && c.j != 9 && c.j != 13) continue;
                const V axis = c.b - c.a, rel = pts[i].x - c.a;
                const float t = clamp(rel.dot(axis) / max(.0001f, axis.sq()), 0.f, 1.f);
                if ((rel - axis * t).len() < c.r + t * (c.s - c.r) + 6.f) {
                    shoulder[i] = 1;
                    break;
                }
            }
        }
        // Layer 2 also contains single dangling accessories. Only panels
        // rooted on both sides of the pelvis should straddle the thighs.
        bool left = false, right = false;
        for (int j : group[2]) {
            if (b[j].p >= 0 && b[b[j].p].k == 2) continue;
            left |= b[j].x.x < -1.f;
            right |= b[j].x.x > 1.f;
        }
        skirt = left && right;
        // Auto-discover back-hair curtain cohesion links + torso forward-barrier purely from bind geometry
        // (zero per-character hardcoding!). Prevents back hair from sweeping forward across neck/chest/face
        // while preserving front-draped shoulder locks (like M24's front twin braids) untouched.
        hair_links.clear();
        back_chest.assign(N, -1);
        back_y_allow.assign(N, 1e6f);
        auto chain_root = [&](int j) {
            int r = j;
            while (b[r].p >= 0 && b[b[r].p].k == b[j].k) r = b[r].p;
            return r;
        };
        // Classify by bind shape. Props share the same layer as short ribbons.
        tail.assign(N, 0);
        panel.assign(N, 0);
        seam.assign(N, 0);
        brim.assign(N, 0);
        under_brim.assign(N, 0);
        vector<int> children(N), forks(N);
        for (int j = 0; j < N; ++j)
            if (b[j].p >= 0 && b[b[j].p].k == b[j].k) ++children[b[j].p];
        for (int j : group[1]) {
            int r = chain_root(j);
            if (children[j] >= 3) ++forks[r];
            V offset = b[j].x - b[r].x;
            if (offset.y < -55.f && fabsf(offset.z) < -.5f * offset.y)
                tail[r] = 1;
        }
        for (int j : group[1]) {
            int r = chain_root(j);
            tail[j] = tail[r] && forks[r] > 0;
        }
        // A sleeve with repeated three-way forks is a fabric panel. Pulling each
        // transverse rib independently towards gravity rolls the panel inward.
        for (int k : {5, 6}) {
            for (int j : group[k]) if (children[j] >= 3) ++forks[chain_root(j)];
            for (int j : group[k]) {
                int r = chain_root(j);
                // Compact single-stem sleeves only. Long drapes need free fall.
                // A second support at the cuff does not turn the ribs into ribbons.
                seam[j] = children[r] == 2 && forks[r] >= 2 && b[r].tip.z < -3.f;
                panel[j] = children[r] == 1 && forks[r] >= 2 && span[r] < 45.f;
            }
        }
        // Shoulder yokes start up the back and split across both shoulders.
        // Use bind height so short side branches stay supported regardless of depth.
        for (int j : group[3]) {
            int r = chain_root(j);
            if (children[r] >= 3 && b[r].tip.z > 3.f && span[r] > 30.f &&
                b[j].x.z > b[r].x.z - 5.f) seam[j] = 1;
        }
        // Keep the crown fixed. Only the downward, radial supports of a wide
        // brim may flex. They stay on the body BVH for hair contacts.
        for (int j : group[0]) {
            int head = b[j].p;
            if (head < 0 || children[j] < 4 || b[j].x.z < b[head].x.z + 6.f) continue;
            if (none_of(group[4].begin(), group[4].end(), [&](int h){ return b[h].p == head; })) continue;
            int spokes = 0;
            for (int h : group[0]) if (b[h].p == j) {
                V v = b[h].x - b[j].x;
                if (v.z < -3.f && v.x * v.x + v.y * v.y > 36.f && children[h]) ++spokes;
            }
            if (spokes != children[j]) continue;
            for (int h : group[4]) {
                int r = chain_root(h);
                if (b[r].p == head && b[h].x.z > b[head].x.z + 3.f) under_brim[h] = 1;
            }
            for (int h : group[0]) if (b[h].p == j) {
                brim[h] = 1;
                ids.push_back(h);
            }
        }
        const auto& hids = group[4];
        vector<float> chain_max_y(N, -1e6f);
        for (int j : hids) {
            int r = chain_root(j);
            chain_max_y[r] = max(chain_max_y[r], max(b[j].x.y, (b[j].x + b[j].tip).y));
        }
        for (int j : hids) {
            if (span[j] < 16.f) continue;
            int r = chain_root(j);
            int head_b = b[r].p;
            if (head_b < 0) continue;
            int chest_b = b[head_b].p;
            while (chest_b >= 0 && (b[head_b].x.z - b[chest_b].x.z) < 12.f) chest_b = b[chest_b].p;
            if (chest_b < 0) continue;
            // Pure back-of-head hair: root behind skull center AND entire bind chain behind torso centerline
            if (b[r].x.y < b[head_b].x.y - 2.0f && chain_max_y[r] < b[chest_b].x.y - 1.5f) {
                back_chest[j] = chest_b;
                const float bind_rel_y = (b[j].x + b[j].tip).y - b[chest_b].x.y;
                back_y_allow[j] = max(-2.5f, bind_rel_y + 2.5f);
            }
        }
        for (size_t ii = 0; ii < hids.size(); ++ii) {
            int i = hids[ii];
            if (span[i] < 28.f || b[i].depth <= .05f) continue;
            int ri = chain_root(i);
            if (b[ri].x.y >= -3.f) continue; // strictly back-of-head hair (never cross-link front cheek locks!)
            for (size_t jj = ii + 1; jj < hids.size(); ++jj) {
                int j = hids[jj];
                if (b[i].branch == b[j].branch || span[j] < 28.f || b[j].depth <= .05f) continue;
                int rj = chain_root(j);
                if (b[rj].x.y >= -3.f) continue;
                if (fabsf(b[i].x.z - b[j].x.z) > 10.f) continue;
                if ((b[i].x - b[j].x).len() > 22.f) continue;
                float tlen = ((b[i].x + b[i].tip) - (b[j].x + b[j].tip)).len();
                if (tlen > 34.f || tlen < .5f) continue;
                if (b[i].tip.unit().dot(b[j].tip.unit()) < .65f) continue;
                hair_links.push_back({i, j, tlen});
            }
        }
        // Auto-discover sculpted non-hanging head structures (elf ears M47/M48/M49, animal ears/horns
        // M39/M40/M75, upright ahoges & headwear fins): compact head chains (<=22cm) whose bind-pose
        // root->farthest-tip points horizontally or upward (dz/len >= -0.20) are self-supporting against
        // static gravity and must not droop or get pushed by skull surface collisions.
        sculpt_upright.assign(N, 0);
        vector<V> chain_far(N, V{0, 0, 0});
        vector<float> chain_far_sq(N, -1.f);
        for (int j : hids) {
            int r = chain_root(j);
            for (V cand : {b[j].x - b[r].x, (b[j].x + b[j].tip) - b[r].x}) {
                const float d2 = cand.sq();
                if (d2 > chain_far_sq[r]) { chain_far_sq[r] = d2; chain_far[r] = cand; }
            }
        }
        for (int j : hids) {
            int r = chain_root(j);
            if (span[r] > 22.f || chain_far_sq[r] < 1e-4f) continue;
            const float flen = sqrtf(chain_far_sq[r]);
            if (chain_far[r].z / flen >= -0.20f) sculpt_upright[j] = 1;
        }
        pt_nw.resize(pts.size());
        for (size_t i = 0; i < pts.size(); ++i) {
            auto& pt = pts[i];
            int k_out = 0;
            for (int h = 0; h < 8; ++h) {
                if (pt.w[h]) {
                    pt.id[k_out] = pt.id[h];
                    pt.w[k_out] = pt.w[h];
                    ++k_out;
                }
            }
            for (int h = k_out; h < 8; ++h) { pt.id[h] = 0; pt.w[h] = 0; }
            pt_nw[i] = static_cast<uint8_t>(k_out);
        }
    }

    void load_from_xpm(ifstream& clip, int frames, const fs::path& xpa_dir) {
        id = number(clip); N = number(clip);
        basis = {{0, 0, 0}, 1.f};
        load_xpa(xpa_dir / (L"model_" + to_wstring(id) + L".xpa"));
        readv(clip, root, frames);
        readv(clip, motion, frames * N);
    }

    void load_from_native(int model_id, int count, const float* basis_xyzw,
                          const vector<float>& roots_f, const vector<float>& quats_f,
                          int frames, const fs::path& xpa_dir) {
        id = model_id; N = count;
        basis = {{basis_xyzw[0], basis_xyzw[1], basis_xyzw[2]}, basis_xyzw[3]};
        basis = basis.unit();
        load_xpa(xpa_dir / (L"model_" + to_wstring(id) + L".xpa"));
        root.resize(frames);
        motion.resize(size_t(frames) * size_t(N));
        memcpy(root.data(), roots_f.data(), size_t(frames) * sizeof(V));
        memcpy(motion.data(), quats_f.data(), size_t(frames) * size_t(N) * sizeof(Q));
    }
};

V lo(V a, V b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)}; }
V hi(V a, V b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)}; }
bool flowing_cloth(const Asset& a, int j) {
    const int k = a.b[j].k;
    if (a.tail[j] || a.under_brim[j] || a.brim[j]) return false;
    return k == 2 || k == 3 || k == 5 || k == 6 ||
           (k == 1 && a.exposure[j] && a.span[j] >= 18.f);
}

struct Box { V a, b; };
struct TriCache { V o, u, v, n; float sq = 0.f, inv_sq = 0.f, sign = 1.f; };
struct Hit { V n; float pen = 0; void add(V v, float h) { if (h > pen) { n = v; pen = h; } } };
struct State {
    V x, tip, old, vel, d, push, torque, predicted, base, prev, anchorVel, contactN;
    Q g, skin, local, guide;
    V airVelocity;
    float motion = 0.f, yawRate = 0.f, drape = 0.f;
    float m[12]{1,0,0,0, 0,1,0,0, 0,0,1,0};
    float mass = 0, upright = 1.f; bool contact = false;
    V map(V v) const {
        return {
            m[0] * v.x + m[1] * v.y + m[2]  * v.z + m[3],
            m[4] * v.x + m[5] * v.y + m[6]  * v.z + m[7],
            m[8] * v.x + m[9] * v.y + m[10] * v.z + m[11]
        };
    }
};

struct World {
    const Asset& a;
    vector<State> s;
    vector<V> pos;
    vector<Box> bounds[4];
    vector<TriCache> tricache[4];
    vector<Cap> caps;
    vector<float> lam;
    vector<float> hair_gap0;
    Box partner_cull{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
    Q p_to_me{{0, 0, 0}, 1.f}, me_to_p{{0, 0, 0}, 1.f};
    bool has_partner_xform = false;
    bool first = true;
    float travelSpeed = 0.f, turnWeight = 0.f;
    Q tailBend[7];
    void updateTailPose(V rootVelocity) {
        const float speed = sqrtf(rootVelocity.x * rootVelocity.x + rootVelocity.y * rootVelocity.y);
        travelSpeed += (min(speed, 480.f) - travelSpeed) * .032f;
        // Approximate sagittal directions measured on additive Stand1 / Walk_F / Run_F.
        // Keep lateral motion live. Never integrate accumulated yaw into the target.
        constexpr float stand[] = {53, 66, 77, 75, 69, 40, 11};
        constexpr float walk[] = {32, 54, 56, 37, 18, -1, -21};
        constexpr float run[] = {22, 34, 48, 43, 28, -16, -59};
        const float spin = clamp((fabsf(s[2].yawRate) - 1.2f) / 4.2f, 0.f, 1.f);
        turnWeight += (spin - turnWeight) * (spin > turnWeight ? .10f : .026f);
        const float walkMix = max(clamp(travelSpeed / 165.f, 0.f, 1.f), turnWeight * .65f);
        const float runMix = clamp((travelSpeed - 165.f) / 255.f, 0.f, 1.f);
        float previous = 0.f;
        for (int i = 0; i < 7; ++i) {
            float pitch = stand[i] + walkMix * (walk[i] - stand[i]) + runMix * (run[i] - walk[i]);
            const float half = (pitch - previous) * .00872664626f;
            tailBend[i] = {{sinf(half), 0, 0}, cosf(half)};
            previous = pitch;
        }
    }

    World(const Asset& a0) : a(a0), s(a.N), pos(a.pts.size()), caps(a.caps), lam(a.edges.size()), hair_gap0(a.pts.size(), 100.f) {
        for (int k : {0, 2, 3}) {
            bounds[k].resize(a.mesh[k].tree.size());
            tricache[k].resize(a.mesh[k].faces.size());
        }
        // Calibrate exact runtime bind-pose surface signed distance for Hair vertices against mesh[0]
        // (eliminates false rest-pose hits where export_xpa.py left gap=100 on edge/skull/ear triangles!).
        for (int j = 0; j < a.N; ++j) { s[j].g = a.b[j].g; s[j].x = a.b[j].x; update(j); }
        refit(0);
        for (int idx : a.mesh[4].ids) {
            if (a.pts[idx].k != 4) continue;
            float h_bind = surface_signed_dist(a.pts[idx].x, 0, 3.2f);
            hair_gap0[idx] = min(a.pts[idx].gap[0], h_bind);
        }
        for (auto& u : s) u = {};
    }
    void bind_partner(const World& partner) {
        p_to_me = (a.basis * partner.a.basis.inv()).unit();
        me_to_p = p_to_me.inv();
        has_partner_xform = true;
    }
    void update(int j) {
        auto& u = s[j]; auto& b = a.b[j];
        u.skin = u.g * b.g.inv();
        const float qx = u.skin.v.x, qy = u.skin.v.y, qz = u.skin.v.z, qw = u.skin.w;
        const float xx = qx * qx, yy = qy * qy, zz = qz * qz;
        const float xy = qx * qy, xz = qx * qz, yz = qy * qz;
        const float wx = qw * qx, wy = qw * qy, wz = qw * qz;
        u.m[0] = 1.f - 2.f * (yy + zz); u.m[1] = 2.f * (xy - wz);        u.m[2]  = 2.f * (xz + wy);
        u.m[4] = 2.f * (xy + wz);       u.m[5] = 1.f - 2.f * (xx + zz);  u.m[6]  = 2.f * (yz - wx);
        u.m[8] = 2.f * (xz - wy);       u.m[9] = 2.f * (yz + wx);        u.m[10] = 1.f - 2.f * (xx + yy);
        const V bx = b.x;
        u.base = {
            u.x.x - (u.m[0] * bx.x + u.m[1] * bx.y + u.m[2]  * bx.z),
            u.x.y - (u.m[4] * bx.x + u.m[5] * bx.y + u.m[6]  * bx.z),
            u.x.z - (u.m[8] * bx.x + u.m[9] * bx.y + u.m[10] * bx.z)
        };
        u.m[3] = u.base.x; u.m[7] = u.base.y; u.m[11] = u.base.z;
    }
    V skin(int i) const {
        const auto& v = a.pts[i];
        const int nw = a.pt_nw[i];
        V x;
        for (int h = 0; h < nw; ++h) x = x + s[v.id[h]].map(v.x) * float(v.w[h]);
        return x * (1.f / 255.f);
    }
    void refit(int k) {
        const auto& m = a.mesh[k];
        auto& box = bounds[k];
        auto& tc = tricache[k];
        for (int i : m.ids) pos[i] = skin(i);
        const auto* faces = m.faces.data();
        const auto* pdata = pos.data();
        const int nf = int(m.faces.size());
        for (int i = 0; i < nf; ++i) {
            const auto& f = faces[i];
            const V o = pdata[f.a], u = pdata[f.b] - o, v = pdata[f.c] - o, n = u.cross(v);
            const float sq = n.sq();
            tc[i] = {o, u, v, n, sq, sq > 1e-10f ? (1.f / sq) : 0.f, f.sign};
        }
        for (int j = int(box.size()) - 1; j >= 0; --j) {
            const auto node = m.tree[j];
            if (node.a < 0) {
                const auto& l = box[j + 1]; const auto& r = box[m.tree[j + 1].end];
                box[j] = {lo(l.a, r.a), hi(l.b, r.b)};
            } else {
                V l = pdata[faces[node.a].a], r = l;
                for (int h = node.a; h < node.b; ++h) {
                    const auto& t = faces[h]; const V x = pdata[t.a], y = pdata[t.b], z = pdata[t.c];
                    l = lo(l, lo(x, lo(y, z))); r = hi(r, hi(x, hi(y, z)));
                }
                box[j] = {l, r};
            }
        }
    }
    float surface_signed_dist(V p, int k, float band) const {
        const auto& m = a.mesh[k];
        if (m.tree.empty()) return 100.f;
        float best = band * band; float h0 = 100.f;
        const auto* tree = m.tree.data();
        const auto* bnd = bounds[k].data();
        const auto* tc = tricache[k].data();
        const int tsize = int(m.tree.size());
        for (int j = 0; j < tsize;) {
            const auto& node = tree[j]; const auto& box = bnd[j];
            const float dx = max(0.f, max(box.a.x - p.x, p.x - box.b.x));
            const float dy = max(0.f, max(box.a.y - p.y, p.y - box.b.y));
            const float dz = max(0.f, max(box.a.z - p.z, p.z - box.b.z));
            if (dx * dx + dy * dy + dz * dz > best) { j = node.end; continue; }
            ++j; if (node.a < 0) continue;
            for (int i = node.a; i < node.b; ++i) {
                const auto& f = tc[i];
                if (f.inv_sq == 0.f) continue;
                const V z = p - f.o;
                const float h = z.dot(f.n);
                const float h2 = h * h;
                if (h2 >= best * f.sq) continue;
                const float r = z.cross(f.v).dot(f.n), t = f.u.cross(z).dot(f.n);
                float dist = h2 * f.inv_sq;
                if (r < 0.f || t < 0.f || r + t > f.sq) {
                    auto edge = [](V y, V e) {
                        const float esq = e.sq();
                        const float k0 = clamp(y.dot(e) / (esq > 1e-9f ? esq : 1e-9f), 0.f, 1.f);
                        return (y - e * k0).sq();
                    };
                    const float d0 = edge(z, f.u), d1 = edge(z, f.v), d2 = edge(z - f.u, f.v - f.u);
                    dist = min(d0, min(d1, d2));
                    if (dist >= best || dist - h2 * f.inv_sq > 1.44f) continue;
                }
                best = dist; h0 = h * (f.sign * sqrtf(f.inv_sq));
            }
        }
        return h0;
    }
    void surface(V p, int k, float gap, Hit& hit, float band, float cap_clear = .55f) const {
        const auto& m = a.mesh[k];
        if (m.tree.empty()) return;
        float best = band * band;
        int best_i = -1; float best_h = 0.f;
        const auto* tree = m.tree.data();
        const auto* bnd = bounds[k].data();
        const auto* tc = tricache[k].data();
        const int tsize = int(m.tree.size());
        for (int j = 0; j < tsize;) {
            const auto& node = tree[j]; const auto& box = bnd[j];
            const float dx = max(0.f, max(box.a.x - p.x, p.x - box.b.x));
            const float dy = max(0.f, max(box.a.y - p.y, p.y - box.b.y));
            const float dz = max(0.f, max(box.a.z - p.z, p.z - box.b.z));
            if (dx * dx + dy * dy + dz * dz > best) { j = node.end; continue; }
            ++j; if (node.a < 0) continue;
            for (int i = node.a; i < node.b; ++i) {
                const auto& f = tc[i];
                if (f.inv_sq == 0.f) continue;
                const V z = p - f.o;
                const float h = z.dot(f.n);
                const float h2 = h * h;
                if (h2 >= best * f.sq) continue;
                const float r = z.cross(f.v).dot(f.n), t = f.u.cross(z).dot(f.n);
                float dist = h2 * f.inv_sq;
                if (r < 0.f || t < 0.f || r + t > f.sq) {
                    auto edge = [](V y, V e) {
                        const float esq = e.sq();
                        const float k0 = clamp(y.dot(e) / (esq > 1e-9f ? esq : 1e-9f), 0.f, 1.f);
                        return (y - e * k0).sq();
                    };
                    const float d0 = edge(z, f.u), d1 = edge(z, f.v), d2 = edge(z - f.u, f.v - f.u);
                    dist = min(d0, min(d1, d2));
                    if (dist >= best || dist - h2 * f.inv_sq > 1.44f) continue;
                }
                best = dist; best_i = i; best_h = h;
            }
        }
        if (best_i >= 0) {
            const auto& f = tc[best_i];
            const float inv = f.sign * sqrtf(f.inv_sq);
            hit.add(f.n * inv, min(cap_clear, gap) - best_h * inv);
        }
    }
    void body(int frame, float t, bool do_refit = true) {
        int last = max(0, frame - 1);
        if (a.hasTailPose) updateTailPose((a.root[frame] - a.root[last]) * 60.f);
        V root = a.root[last] * (1.f - t) + a.root[frame] * t;
        for (int j = 0; j < a.N; ++j) {
            auto& b = a.b[j]; auto& u = s[j];
            if (b.k > 0 && b.k < 7 && !first) continue;
            Q local = a.motion[size_t(last) * a.N + j].mix(a.motion[size_t(frame) * a.N + j], t);
            if (a.brim[j] && !first) {
                // Follow the animated pose with a damped angular lag. Constrain
                // flex to the vertical plane of this spoke, up to 2.5 degrees up and 0.57 down.
                Q target = s[b.p].g * local;
                Q lag = target.inv() * u.g;
                V axis = b.g.inv().rot(V{0, 0, 1}.cross(b.tip).unit());
                float angle = lag.v.dot(axis) * (lag.w < 0 ? -1.f : 1.f);
                u.vel.x = .82f * u.vel.x - .025f * angle;
                local = (local * Q{axis * clamp(angle + u.vel.x, -.0218f, .005f), 1.f}).unit();
            }
            if (b.p < 0) { u.g = local; u.x = root + b.t; }
            else { auto& p = s[b.p]; u.g = (p.g * local).unit(); u.x = p.x + p.g.rot(a.b[b.p].scale.mul(b.t)); }
            const Q oldSkin = u.skin;
            u.local = local; update(j);
            if (!first) {
                // Signed body rotation in world space, smoothed before squaring.
                const Q delta = u.skin * oldSkin.inv();
                const float yaw = clamp(delta.v.z * (delta.w < 0 ? -480.f : 480.f), -10.f, 10.f);
                u.yawRate += (yaw - u.yawRate) * .10f;
            }
            if (first) u.tip = u.x + u.skin.rot(b.tip);
        }
        V clo{1e9f, 1e9f, 1e9f}, chi{-1e9f, -1e9f, -1e9f};
        for (size_t j = 0; j < caps.size(); ++j) {
            auto& c = caps[j]; auto& u = s[int(c.id)];
            c.a = u.map(a.caps[j].a); c.b = u.map(a.caps[j].b);
            const float rr = max(c.r, c.s) + 1.0f;
            const V pad{rr, rr, rr};
            clo = lo(clo, lo(c.a, c.b) - pad);
            chi = hi(chi, hi(c.a, c.b) + pad);
        }
        if (do_refit) refit(0);
        if (!bounds[0].empty()) {
            const V pad{2.5f, 2.5f, 2.5f};
            partner_cull = {lo(clo, bounds[0][0].a - pad), hi(chi, bounds[0][0].b + pad)};
        } else {
            partner_cull = {clo, chi};
        }
    }
    void stage_contact(int layer, float z, Hit& hit) const {
        if (layer == 5 || layer == 6) {
            // Do not let the sleeve rotate down through the stage while
            // clearing the shoulder. Preserve sliding along the floor.
            if (z < 0.f) {
                V offset = hit.n * hit.pen;
                offset.z = max(offset.z, min(4.f, -z));
                hit = {offset.unit(), offset.len()};
            }
            return;
        }
        if (a.skirt && (layer == 2 || layer == 3) && z < .25f) {
            // The deepest contact can point sideways. Preserve its lateral
            // component while still supporting the cloth against the stage.
            V offset = hit.n * hit.pen;
            offset.z = max(offset.z, min(4.f, (.25f - z) * 1.15f));
            hit = {offset.unit(), offset.len()};
        } else if (layer >= 2 && z < -.50f) {
            hit.add({0, 0, 1}, min(1.6f, .46f * (-.50f - z)));
        }
    }

    // Recover the original side only while the panel overlaps the thigh.
    // A sideways offset shortens the chord. Beyond the silhouette there
    // is no supporting plane, even if the leg has turned underneath.
    void thigh_support(V x, V rest, Hit& hit) const {
        for (size_t i = 0; i < caps.size(); ++i) {
            const Cap& leg = caps[i];
            if (leg.j != (rest.x >= 0 ? 16.f : 20.f)) continue;
            const V axis = leg.b - leg.a;
            const float t = (x - leg.a).dot(axis) / max(.0001f, axis.sq());
            if (t < 0.f || t > 1.f) continue;
            const V rel = x - (leg.a + axis * t);
            const float radius = leg.r + t * (leg.s - leg.r) + .12f;
            // A low hip can start on the wrong side of the mesh. Only
            // recover that crossing within the projected leg silhouette.
            const float low = clamp((32.f - s[int(leg.id)].x.z) / 16.f, 0.f, 1.f);
            const float lift = clamp((axis.unit().z + .60f) / .45f, 0.f, 1.f);
            const float crossing = max(low, lift);
            if (rel.sq() > radius * radius * (1.f + 3.f * low + 6.f * lift)) return;
            const Cap& bind = a.caps[i];
            const V d = bind.b - bind.a, v = rest - bind.a;
            const V radial = v - d * (v.dot(d) / max(.0001f, d.sq()));
            if (radial.sq() < 1.f || radial.len() > radius + 9.f) return;
            const V n = s[int(leg.id)].skin.rot(radial.unit());
            const float height = rel.dot(n);
            if (rel.sq() - height * height >= radius * radius) return;
            const float chord = sqrtf(max(0.f, radius * radius - rel.sq() + height * height));
            if (height >= chord) return;
            const float support = max(crossing, clamp((radius - rel.len()) / 2.f, 0.f, 1.f));
            V offset = n * ((chord - height) * support);
            offset.z = max(offset.z, min(0.f, .25f - x.z));
            hit.add(offset.unit(), offset.len());
            return;
        }
    }
    void capsule(V p, V rest, Hit& hit, bool other = false, float pad = .35f, float r_scale = 1.f, bool fabric = false, bool thighs = false) const {
        for (size_t j = 0; j < caps.size(); ++j) {
            auto& c = caps[j];
            if (thighs && c.j != 16 && c.j != 20) continue;
            V d = c.b - c.a, y = p - c.a;
            float inv = 1.f / max(.0001f, d.sq()), t = clamp(y.dot(d) * inv, 0.f, 1.f);
            V z = y - d * t; float r = (c.r + (c.s - c.r) * t) * r_scale + pad;
            if (z.sq() >= r * r) continue;
            if (!other) {
                auto& base = a.caps[j]; V e = base.b - base.a, w = rest - base.a;
                float h = clamp(w.dot(e) * inv, 0.f, 1.f);
                float allowance = max(0.f, (base.r + (base.s - base.r) * h) * r_scale + pad - (w - e * h).len());
                // Shoulder seams often start inside the proxy. Preserve their
                // original fit but do not waive the entire radius on moving fabric.
                if (fabric && (c.j == 8 || c.j == 12 || ((c.j == 9 || c.j == 13) && h < .5f)))
                    allowance = min(allowance, .65f);
                r -= allowance;
            }
            hit.add(z.unit(), r - z.len());
        }
    }
    // Transform a point from partner's component space into this world's component space (exact for duets!).
    void partner_hit(V p_me, const World& partner, Hit& hit) const {
        const Q pt2m = has_partner_xform ? p_to_me : (a.basis * partner.a.basis.inv()).unit();
        const Q m2p  = has_partner_xform ? me_to_p : pt2m.inv();
        const V p_other = m2p.rot(p_me);
        const auto& pc = partner.partner_cull;
        if (p_other.x < pc.a.x || p_other.x > pc.b.x ||
            p_other.y < pc.a.y || p_other.y > pc.b.y ||
            p_other.z < pc.a.z || p_other.z > pc.b.z) return;
        Hit ph{};
        partner.capsule(p_other, {}, ph, true, .50f);
        partner.surface(p_other, 0, 1.f, ph, 2.2f);
        if (ph.pen > 0.f) hit.add(pt2m.rot(ph.n), ph.pen);
    }

    // Keep output collision corrections inside the same cone as the substeps.
    float garment_limit(int j) const {
        if (a.under_brim[j]) return .97815f;
        if (a.seam[j]) {
            const Bone& b = a.b[j];
            if (b.k == 3) return b.depth == 0.f ? .985f : .955f;
            return .94f - .19f * b.depth;
        }
        return a.b[a.b[j].p].k == a.b[j].k ? .82f : .42f;
    }

    void pose(int j, bool correct) {
        auto& b = a.b[j]; auto& u = s[j]; auto& p = s[b.p];
        Q base = (p.g * b.q).unit();
        if (a.hasTailPose && j >= 350 && j < 357)
            base = (base * b.g.inv() * tailBend[j - 350] * b.g).unit();
        if (correct && u.mass > 0) {
            float gain = 1.f / max(1.f, u.mass);
            if (a.b[b.p].k == b.k) {
                V delta = p.g.inv().rot(u.push * gain);
                const float d_step = (b.k == 4) ? .03f : (b.k == 3 ? .05f : .15f);
                const float d_max  = (b.k == 4) ? .35f : (b.k == 3 ? 1.80f : (b.k == 2 ? 1.999f : 2.199f));
                u.d = (u.d + delta.cap(d_step)).cap(a.panel[j] || a.seam[j] || a.tail[j] ? .35f : d_max);
            }
            u.tip = u.tip + (u.torque * gain).cap(b.k == 3 ? .075f : .085f);
        }
        u.x = p.x + p.g.rot(a.b[b.p].scale.mul(b.t + u.d));
        V axis = (base * b.g.inv()).rot(b.tip);
        // Physical swing cone per joint (strictly > 0 cosine so no joint can ever flip 180 deg / kink!)
        const float freeHair = (b.k == 4) ? clamp((a.span[j] - 7.f) / 30.f, 0.f, 1.f) : 0.f;
        float limit = (b.k == 4) ? (.60f - .44f * freeHair)
                    : (b.k == 5 || b.k == 6) ? .32f
                    : (b.k == 3) ? .40f
                    : (b.k == 2) ? .45f
                    : .62f;
        V direction = u.tip - u.x;
        if (a.tail[j]) {
            // Bound accumulated bending in pelvis space, not just each joint.
            V rest = u.guide.rot(b.tip);
            direction = swing(rest, direction, a.hasTailPose ? .88f : .60f).rot(rest);
            limit = a.b[b.p].k == b.k ? .965f : .85f;
        }
        if (a.under_brim[j] || a.panel[j] || a.seam[j]) limit = garment_limit(j);
        if (b.k == 2 || b.k == 3) {
            int waist = j;
            while (a.b[waist].p >= 0 && a.b[a.b[waist].p].k == b.k) waist = a.b[waist].p;
            const float span = a.span[j];
            const float settle = clamp((.99f * span - s[waist].x.z) / max(12.f, span * .37f), 0.f, 1.f);
            if (settle > 0.f) {
                V outward = u.guide.rot({b.tip.x, b.tip.y, 0.f});
                outward.z = 0;
                const float len = axis.len();
                const float dz = clamp(.7f - u.x.z, -.76f * len, .25f * len);
                V guide = outward.unit() * sqrtf(max(0.f, len * len - dz * dz));
                guide.z = dz;
                if (outward.sq() > .01f) {
                    const float align = direction.unit().dot(guide.unit());
                    const float bias = .008f + .20f * clamp((.52f - align) / 1.4f, 0.f, 1.f);
                    direction = direction + (guide - direction) * (bias * settle);
                }
            }
        }
        // Preserve link length while redirecting a descending tip along the stage.
        if ((b.k == 2 || b.k == 3 || b.k == 4 || b.k == 5 || b.k == 6) && !a.under_brim[j]) {
            const float length = axis.len();
            const float clearance = .35f;
            if (length > .1f && u.x.z < length + clearance) {
                const float minZ = min(.40f * length, clearance - u.x.z);
                if (direction.unit().z * length < minZ) {
                    V slide{direction.x, direction.y, 0};
                    const V rest = u.guide.rot(b.tip);
                    const V spread{rest.x, rest.y, 0};
                    slide = slide + spread.unit() * max(0.f, .24f * length - slide.len());
                    if (slide.sq() > 1e-8f) {
                        direction = slide.unit() * sqrtf(max(0.f, length * length - minZ * minZ));
                        direction.z = minZ;
                    }
                }
            }
        }
        Q turn = swing(axis, direction, limit);
        u.g = (turn * base).unit(); u.local = (p.g.inv() * u.g).unit();
        update(j); u.tip = u.x + turn.rot(axis);
    }

    // Signed pitch error in the horizontal hip frame. Average the slow
    // bias only, so a turn can still throw the free end of a coat outward.
    void track_drape(int j) {
        auto& u = s[j];
        const auto& b = a.b[j];
        const V rest = b.tip.unit();
        const float rear = clamp((-b.x.y - 2.f) / 6.f, 0.f, 1.f);
        const float hanging = clamp((-rest.z - .45f) / .35f, 0.f, 1.f);
        if (rear * hanging == 0.f || a.span[j] < 18.f) return;
        V back = s[2].skin.rot({0, -1, 0});
        back.z = 0.f;
        const V dir = u.skin.rot(rest);
        const float error = dir.dot(back.unit()) * (-rest.z) - dir.z * rest.y;
        const float target = clamp(error, -.55f, .7f) * rear * hanging;
        u.drape += (target - u.drape) * .025f;
    }

    // Multi-layer contact at output frequency:
    // Remove persistent drape bias before projecting surface contacts.
    void polish(const World* partner) {
        auto fk = [&](int j) {
            auto& u = s[j]; auto& b = a.b[j]; auto& p = s[b.p];
            u.g = (p.g * u.local).unit();
            u.x = p.x + p.g.rot(a.b[b.p].scale.mul(b.t + u.d));
            update(j);
        };
        bool leg_contact = false;
        for (const auto& c : caps)
            if ((c.j == 16 || c.j == 20) && (c.b - c.a).unit().z > -.6f)
                leg_contact = true;
        for (int k : {2, 3, 5, 6, 4}) {
            auto& ids = a.group[k];
            if (ids.empty()) continue;
            // Ensure FK hierarchy is synced before collision passes (preserving 100% of XPBD dynamic pose!).
            for (int j : ids) {
                auto& u = s[j];
                if (u.drape != 0.f) {
                    auto& p = s[a.b[j].p];
                    V back = s[2].skin.rot({0, -1, 0});
                    const V axis = back.cross({0, 0, -1}).unit();
                    const float upright = clamp((s[2].x.z - 32.f) / 28.f, 0.f, 1.f);
                    // Spread the correction over the train rather than
                    // accumulating the same angle on every link.
                    const float portion = min(.25f, a.b[j].tip.len() / a.span[j]);
                    const float weight = portion * upright * (1.f - a.b[j].depth);
                    const Q bend{p.g.inv().rot(axis) * (weight * u.drape), 1.f};
                    u.local = (bend * u.local).unit();
                }
                fk(j);
            }
            const int passes = k == 2 ? (a.skirt ? 9 : 5) : k == 4 ? 1 : 4;
            const int stride = k == 3 ? 2 : k >= 5 ? 5 : 4;
            // Finish at the shoulder without broadening the collision shell.
            const int seam_passes = k == 3 || k >= 5 ? 3 : 0;
            const int leg_passes = leg_contact && (k == 2 || k == 3) ? 6 : 0;
            for (int pass = 0; pass < passes + seam_passes + leg_passes; ++pass) {
                const bool leg_only = pass >= passes + seam_passes;
                const bool seam_only = pass >= passes && !leg_only;
                for (int j : ids) { s[j].torque = s[j].push = {}; s[j].mass = 0; }
                auto& points = a.mesh[k].ids;
                const int sample = leg_only ? 2 : seam_only ? 1 : stride;
                for (int h = pass % sample; h < int(points.size()); h += sample) {
                    int idx = points[h]; auto& v = a.pts[idx]; if (v.k != k) continue;
                    if (seam_only && !a.shoulder[idx] && k < 5) continue;
                    V x = skin(idx); Hit hit;
                    const bool floor_only = seam_only && k >= 5 && x.z < 0.f;
                    if (seam_only && !floor_only && (!a.shoulder[idx] || x.z < 4.f)) continue;
                    const float cap_pad = (k == 4 ? .20f : (k == 2 ? .14f : .36f));
                    const float cap_rscale = (k == 4 ? .75f : 1.f);
                    if (leg_only) {
                        // Resolve only deep, current intersections. No attraction
                        // or offset for fabric that is sliding on the skin.
                        capsule(x, v.x, hit, false, 0.f, 1.f, false, true);
                        if (hit.pen < .85f) continue;
                        hit.pen -= .55f;
                    } else if (!floor_only) {
                        capsule(x, v.x, hit, false, cap_pad, cap_rscale, k == 3 || k >= 5);
                        if (k == 2 && a.skirt) thigh_support(x, v.x, hit);
                        if (k == 4) surface(x, 0, hair_gap0[idx], hit, 2.6f, -.50f);
                        else surface(x, 0, v.gap[0], hit, 3.6f);
                        if (seam_only && hit.pen < .35f) continue;
                        if (partner) partner_hit(x, *partner, hit);
                        if (k == 3) surface(x, 2, v.gap[1], hit, 6.f, .16f);
                        else if (k >= 5) {
                            surface(x, 2, v.gap[1], hit, 3.2f, .55f);
                            surface(x, 3, v.gap[2], hit, 3.2f);
                        }
                    }
                    stage_contact(k, x.z, hit);
                    if (hit.pen <= 0) continue;
                    for (int m = 0; m < 8; ++m) if (v.w[m]) {
                        int joint = v.id[m]; float weight = v.w[m] / 255.f;
                        V pt = s[joint].map(v.x);
                        for (int j = joint; j >= 0 && a.b[j].k == k; j = a.b[j].p) {
                            if (k == 4 && a.sculpt_upright[j]) continue;
                            auto& u = s[j]; V lever = pt - u.x;
                            V grad = lever.cross(hit.n);
                            float amount = weight * min(4.5f, hit.pen) * (pass >= passes ? 1.45f : 1.f);
                            u.torque = u.torque + grad * (amount / (14.f + grad.sq()));
                            u.push = u.push + hit.n * amount; u.mass += weight;
                        }
                    }
                }
                for (int j : ids) {
                    auto& u = s[j]; auto& b = a.b[j]; auto& p = s[b.p];
                    if (u.mass <= 0.f) { fk(j); continue; }
                    float gain = 1.f / max(2.8f, u.mass);
                    const float dv_cap = (k == 3 ? .10f : (k == 4 ? .06f : .15f));
                    V dv = p.g.inv().rot(u.torque * gain).cap(dv_cap);
                    const float rot_w = (k >= 5 ? .36f : (k == 3 ? .24f : (k == 4 ? .16f : .30f)));
                    u.local = (Q{dv * rot_w, 1.f} * u.local).unit();
                    if (a.b[b.p].k == k && k != 3 && k != 4)
                        u.d = (u.d + p.g.inv().rot(u.push * (gain * .20f))).cap(k == 2 ? 1.999f : 2.199f);
                    if (a.panel[j] || a.under_brim[j] || a.seam[j]) {
                        u.d = u.d.cap(.35f);
                        Q delta = u.local * b.q.inv();
                        V v = delta.v.cap(sqrtf(.5f * (1.f - garment_limit(j))));
                        u.local = Q{v, sqrtf(1.f - v.sq())} * b.q;
                    }
                    fk(j);
                }
            }
            if (k == 2 || k == 3) refit(k);
        }
    }

    void solve(int k, int step, const World* partner) {
        auto& ids = a.group[k]; if (ids.empty()) return;
        constexpr float dt = 1.f / 240.f;
        // True Earth gravity per layer (Original layer gravity; Hair = lively silky Earth gravity!)
        const float gravity[] = {0, .90f, 1.05f, .96f, 1.02f, 1.25f, 1.25f};
        // Lively lightly-underdamped silk damping at 240Hz on Hair (crisp beat-synced flow, zero syrup lag! Cloth frozen!)
        const float damp_k[]  = {0, .962f, .976f, .974f, .980f, .974f, .974f};
        // Light aerodynamic drag on Hair so whip tips stay crisp and responsive
        const float drag_k[]  = {0, .24f, .22f, .24f, .065f, .26f, .26f};

        for (int j : ids) {
            auto& b = a.b[j]; auto& u = s[j]; auto& p = s[b.p];
            u.old = u.tip;
            u.prev = u.x; // exact start-of-substep anchor position for exact world velocity decomposition!
            u.d = u.d * (k == 4 ? .92f : (k == 3 ? .975f : .968f));
            u.push = u.torque = u.contactN = {}; u.mass = 0; u.contact = false;

            const float root = 1.f - b.depth;
            const bool attached = a.b[b.p].k != k;
            // Smooth continuous hair length gradient (NO 60x cliff at 18cm! Short bangs -> mid locks -> long silk curtain)
            const float freeHair = (k == 4) ? clamp((a.span[j] - 7.f) / 30.f, 0.f, 1.f) : 0.f;
            const float shortSleeve = (k == 5 || k == 6) ? clamp((15.f - a.span[j]) / 10.f, 0.f, 1.f) : 0.f;
            const float shortNonHair = (k == 1) ? clamp((14.f - a.span[j]) / 10.f, 0.f, 1.f) : 0.f;

            // Supple root-to-tip whip gradient on Hair: firm crown/root (no jitter), ultra-supple mid/tip (flowing S-wave)!
            // Skirt/Outer/Sleeves 100% frozen!
            const bool uprightSculpt = (k == 4 && a.sculpt_upright[j] != 0);
            float stiffness = 0.f;
            if (k == 4) {
                if (uprightSculpt) {
                    stiffness = 3200.f + 2400.f * root;
                } else {
                    const float st_long  = 5.0f + 36.f * root * root * root;
                    const float st_short = 105.f + 110.f * root;
                    stiffness = st_short * (1.f - freeHair) + st_long * freeHair;
                }
            } else if (k == 2) {
                stiffness = 34.f + 98.f * root * root;
            } else if (k == 3) {
                stiffness = 24.f + 76.f * root * root;
            } else if (k == 5 || k == 6) {
                stiffness = 8.f + 36.f * root * root + shortSleeve * 85.f;
            } else {
                stiffness = 80.f + 170.f * root * root + shortNonHair * 550.f;
            }

            V base = p.x + p.g.rot(a.b[b.p].scale.mul(b.t + u.d));
            V travel = base - u.x;
            const V carry_spike = travel - travel.cap(1.6f);

            // Guide orientation & upright factor:
            // When upright (upright -> 1), sculpted anime hair ALREADY encodes Earth gravity in its sleek silhouette!
            // When tilting/bowing/lying down (upright -> 0), full Earth gravity + w_up cascades hair smoothly to the floor!
            u.guide = attached ? p.skin : p.guide;
            if (a.hasTailPose && j >= 350 && j < 357)
                u.guide = (u.guide * tailBend[j - 350]).unit();
            u.upright = attached ? clamp(p.skin.rot({0, 0, 1}).z, 0.f, 1.f) : p.upright;
            if (attached && !a.seam[j]) {
                V up = {0, 0, 1}; V z = u.guide.rot(up);
                if (k == 2 || k == 3) {
                    u.guide = swing(z, z * .20f + up * .80f, -.85f) * u.guide;
                } else if (k == 5 || k == 6) {
                    u.guide = swing(z, z * .15f + up * .85f, -.85f) * u.guide;
                } else if (k == 4 && freeHair > .01f && !uprightSculpt) {
                    const float w_up = .65f * freeHair;
                    u.guide = swing(z, z * (1.f - w_up) + up * w_up, -.85f) * u.guide;
                }
            }
            V axis = u.guide.rot(b.tip);
            V bend = (p.g * b.q * b.g.inv()).rot(b.tip);
            if (a.hasTailPose && j >= 350 && j < 357)
                bend = (p.skin * tailBend[j - 350]).rot(b.tip);
            // Low bend_w (0.28) on long hair lets each segment flex independently into a true silk S-wave instead of a rigid plank!
            float bend_w = (k == 4) ? (uprightSculpt ? .90f : (.56f - .28f * freeHair))
                         : (k == 5 || k == 6) ? (attached ? .28f : .16f)
                         : (k == 3) ? (attached ? .30f : .26f)
                         : (attached ? .24f : .22f);
            if ((a.panel[j] || a.seam[j]) && !attached) bend_w = .74f;
            V ref = axis * (1.f - bend_w) + bend * bend_w;
            // Only long hanging sleeves pull reference downward (Cloth 100% frozen!)
            if ((k == 5 || k == 6) && !attached && !a.panel[j] && !a.seam[j]) {
                const float L_tip = b.tip.len();
                V down_v = V{ref.x * .35f, ref.y * .35f, -L_tip}.unit() * L_tip;
                const float gw = .55f * b.depth;
                ref = ref * (1.f - gw) + down_v * gw;
            }

            // Pure Newtonian world-space Verlet integration:
            // Hair uses lively silk damping (0.980 on long tips, 0.958 on short bangs) + directional aero slipstream!
            const float damp = (k == 4) ? (uprightSculpt ? .78f : (damp_k[4] - .022f * (1.f - freeHair)))
                             : (k == 5 || k == 6) ? (damp_k[k] - .010f * shortSleeve)
                             : damp_k[k];
            const float drag = (k == 4) ? (drag_k[4] + .18f * (1.f - freeHair))
                             : (k == 5 || k == 6) ? (drag_k[k] + .12f * shortSleeve)
                             : drag_k[k];
            const V v_rel_prev = u.vel - u.anchorVel;
            // Air velocity at the moving pivot includes orbital motion in turns.
            // A short low-pass per link transmits the change of direction down the chain.
            const float lengthWeight = clamp((a.span[j] - 12.f) / 26.f, 0.f, 1.f);
            const float exposure = (a.tail[j] || a.under_brim[j] || uprightSculpt) ? 0.f :
                lengthWeight * (a.exposure[j] / 255.f);
            const V pivot = travel.cap(1.6f);
            const V targetFlow = attached ? pivot : pivot * .68f + p.airVelocity * .32f;
            u.airVelocity = u.airVelocity + (targetFlow - u.airVelocity) * (.32f - .17f * b.depth);
            const float speed = u.airVelocity.len() * 240.f;
            const float active = clamp((speed - 12.f) / 95.f, 0.f, 1.f);
            u.motion += (active - u.motion) * (active > u.motion ? .11f : .022f);
            const float air = 1.f / (1.f + drag * v_rel_prev.len());
            // Relax damping in motion and settle gradually after the driving motion stops.
            const float response = exposure * (.45f + .55f * b.depth);
            const float delta = response * (.028f * u.motion - .021f);
            // Long articulated props amplify a one-step anchor lag at every link.
            // Transport the tip by the current anchor displacement, with light drag.
            // A child's anchor includes the parent's constraint corrections. Feeding
            // that acceleration back at full strength excites the next short link.
            V advance = carry_spike + u.anchorVel;
            if (k == 4) {
                const float longLock = clamp((a.span[j] - 38.f) / 32.f, 0.f, 1.f);
                const float inertia = attached ? (.30f + .70f * freeHair)
                                               : (.04f + .16f * freeHair + .54f * longLock);
                advance = travel + (advance - travel) * inertia;
            }
            V v_advance = advance + v_rel_prev * ((damp + delta) * air);
            if (a.tail[j]) {
                // The locomotion guide already contains the steady trailing angle.
                const float carry = a.hasTailPose ? .997f : .96f;
                v_advance = travel * carry + v_rel_prev * (.85f * air);
            }
            if (a.panel[j] && !attached) v_advance = travel * .90f + v_rel_prev * ((.93f + delta) * air);
            // Carry the moving attachment once. Feeding the full anchor
            // acceleration into every fork makes the sleeve whip on turns.
            if (a.seam[j]) {
                const float inertia = k == 3 ? .06f : .10f + .13f * b.depth;
                v_advance = travel + (advance - travel) * inertia + v_rel_prev * (.91f * air);
            }
            V rest_world = base + ref;

            // Quadratic world-space aerodynamic slipstream on Hair ONLY:
            // - Below 14 cm/s (breathing / tiny footstep micro-jitter): ZERO aero push -> serene & steady!
            // - On back hair: filters out forward-blowing wind so stepping backward never blows back hair onto face!
            V f_aero{};
            if (k == 4 && freeHair > .01f) {
                const V v_w = u.anchorVel * 240.f;
                const float spd_w = v_w.len();
                const float eff = max(0.f, spd_w - 14.f);
                if (eff > 0.f) {
                    const float aero_g = min(2.20f, eff * eff * 0.000145f) * freeHair * (.20f + .80f * b.depth);
                    f_aero = v_w * (-aero_g / max(20.f, spd_w)) * (980.f * dt * dt);
                    const int cb = a.back_chest[j];
                    if (cb >= 0) {
                        const V fwd = s[cb].skin.rot({0, 1, 0});
                        const float ch_up = clamp(s[cb].skin.rot({0, 0, 1}).z, 0.f, 1.f);
                        const float bw = clamp((ch_up - .35f) / .33f, 0.f, 1.f);
                        const float fa_fwd = f_aero.dot(fwd);
                        if (fa_fwd > 0.f && bw > 0.f) f_aero = f_aero - fwd * (fa_fwd * (.85f * bw));
                    }
                }
            }

            // The existing hair slipstream is already quadratic. For garments
            // only add transverse pivot drag, since local velocity is damped above.
            if (k != 4 && response > 0.f && speed > 14.f) {
                const V tangent = (u.old - u.prev).unit();
                const V wind = u.airVelocity - tangent * u.airVelocity.dot(tangent);
                const float across = wind.len() * 240.f;
                const float coeff = k == 2 ? .000012f : k == 3 ? .000017f :
                                    k == 1 ? .000045f : .000026f;
                const float pressure = max(0.f, across - 14.f);
                const float accel = min(.90f, coeff * pressure * pressure);
                f_aero = wind.unit() * (-980.f * dt * dt * response * accel);
            }
            // Sample a shared breeze in stage coordinates. Absolute substeps keep
            // the phase continuous across overlapping bake chunks and duet sides.
            if (response > 0.f && (k == 4 || flowing_cloth(a, j))) {
                const float time = step * dt;
                const float phase = time - .0025f * u.x.x + .0009f * u.x.y;
                const float gust = .50f + .30f * sinf(2.05f * phase) +
                                   .15f * sinf(4.31f * phase + .012f * u.x.z) +
                                   .05f * sinf(7.61f * phase - .018f * u.x.y);
                V breeze{1.f, -.30f + .36f * sinf(1.37f * phase), .09f * sinf(3.1f * phase)};
                if (k == 4 && a.back_chest[j] >= 0) {
                    const V fwd = s[a.back_chest[j]].skin.rot({0, 1, 0});
                    breeze = breeze - fwd * max(0.f, breeze.dot(fwd));
                }
                const V linkAxis = (u.old - u.prev).unit();
                breeze = breeze - linkAxis * breeze.dot(linkAxis);
                const float catchWind = k == 4 ? .46f * freeHair : k == 1 ? .55f :
                                        k == 2 ? .26f : k == 3 ? .36f : .43f;
                const float gain = clamp(time * 1.5f, 0.f, 1.f) * (1.f - u.motion);
                f_aero = f_aero + breeze * (980.f * dt * dt * response * catchWind * gust * gain);
            }
            // Recover a fraction of the outward acceleration lost to the
            // angular speed cap. Only driven turns, never a spinning cloth link.
            if ((k == 2 || k == 3) && response > 0.f) {
                int driver = b.p;
                while (driver >= 0 && a.b[driver].k != 0) driver = a.b[driver].p;
                if (driver >= 0) {
                    const auto& bodyJoint = s[driver];
                    const float turn = max(0.f, fabsf(bodyJoint.yawRate) - 1.25f);
                    V radial = u.old - bodyJoint.x;
                    radial.z = 0;
                    const V lift = (radial * (turn * turn * .72f)).cap(820.f);
                    f_aero = f_aero + lift * (response * dt * dt);
                }
            }
            // Gravity per layer:
            // - Cloth (k=1,2,3,5,6): 100% bit-exact frozen!
            // - Hair (k=4): crisp Earth gravity (0.80G upright -> snappy natural swing & fall, zero slow-mo float;
            //   ramps to full 1.02G when bowing/lying down F4539!)
            const float reach = a.span[j] * (1.f - b.depth);
            float grav_mult = 1.f;
            if (k == 4) {
                if (uprightSculpt) {
                    grav_mult = 0.f;
                } else {
                    const float g_pose = 1.02f * (1.f - .22f * u.upright * u.upright);
                    grav_mult = (g_pose / gravity[4]) * (.28f + .72f * freeHair);
                }
            } else if (k == 5 || k == 6) {
                grav_mult = 1.f + .65f * clamp((reach - 15.f) / 35.f, 0.f, 1.f);
            }
            if (a.seam[j]) {
                grav_mult = k == 3 ? .10f : .22f + .30f * b.depth;
                stiffness = k == 3 ? 650.f : 195.f + 215.f * root;
            }
            if (a.panel[j] && !attached) {
                grav_mult = .38f;
                stiffness = 235.f;
            }
            if (a.tail[j]) {
                // Stand already includes sag, so keep just a residual weight.
                grav_mult = a.hasTailPose ? .065f : .32f;
                stiffness = 180.f + 180.f * root;
            }
            u.tip = u.tip + v_advance + f_aero
                    + (rest_world - u.tip) * (stiffness * dt * dt)
                    + V{0, 0, -980.f * gravity[k] * grav_mult * dt * dt};
            pose(j, false);
            if (k <= 4) u.predicted = u.tip - u.x;
        }

        // XPBD lateral cloth edges with pleat-expansion deadband ([0.95, 1.14] on skirt, [0.94, 1.18] on outer)
        for (int pass = 0; pass < 3; ++pass) {
            for (size_t h = 0; h < a.edges.size(); ++h) {
                auto& e = a.edges[h]; if (a.b[e.a].k != k) continue;
                // Coincident skin pivots on a tail are not adjacent cloth panels.
                if (a.tail[e.a] || a.tail[e.b]) continue;
                int i = a.b[e.a].p, j = a.b[e.b].p; if (i == j) continue;
                float mi = float(a.b[i].k == k), mj = float(a.b[j].k == k);
                if (mi + mj == 0) continue;
                V z = s[e.a].x - s[e.b].x; float len = z.len();
                float target_len = e.len;
                if (k == 2 || k == 3) {
                    const float lo_len = e.len * 0.95f;
                    const float hi_len = e.len * (k == 2 ? 1.14f : 1.18f);
                    if (len >= lo_len && len <= hi_len) { if (!pass) lam[h] = 0; continue; }
                    target_len = (len < lo_len) ? lo_len : hi_len;
                }
                float alpha = (k == 2 ? .000040f : .000090f) / (dt * dt * (.12f + e.w));
                if (!pass) lam[h] = 0;
                float dl = (target_len - len - alpha * lam[h]) / (mi + mj + alpha); lam[h] += dl;
                V d = z.unit() * clamp(dl, -.16f, .16f);
                s[i].tip = s[i].tip + d * (mi * a.edgeScale[i]);
                s[j].tip = s[j].tip - d * (mj * a.edgeScale[j]);
            }
            for (int j : ids) pose(j, false);
        }
        // Back-hair sheet cohesion (supple deadband [0.80, 1.28] keeps curtain unified while letting strands layer naturally!)
        if (k == 4 && !a.hair_links.empty()) {
            for (int pass = 0; pass < 2; ++pass) {
                for (const auto& lnk : a.hair_links) {
                    V z = s[lnk.a].tip - s[lnk.b].tip;
                    float len = z.len();
                    const float lo_len = lnk.len * .80f;
                    const float hi_len = lnk.len * 1.28f;
                    if (len >= lo_len && len <= hi_len) continue;
                    float target = (len < lo_len) ? lo_len : hi_len;
                    V d = z.unit() * clamp((target - len) * .08f, -.07f, .07f);
                    s[lnk.a].tip = s[lnk.a].tip + d;
                    s[lnk.b].tip = s[lnk.b].tip - d;
                }
                for (int j : ids) pose(j, false);
            }
        }
        // Gentle hair strand-to-strand separation (soft enough to never lock silky ribbons!)
        if (k == 4) for (int j : ids) for (int h : ids) {
            if (h >= j) break;
            if (a.b[j].branch == a.b[h].branch || a.sculpt_upright[j] || a.sculpt_upright[h]) continue;
            V z = s[j].tip - s[h].tip;
            if (z.sq() < 1.21f) {
                float minLen = min(1.1f, ((a.b[j].x + a.b[j].tip) - (a.b[h].x + a.b[h].tip)).len());
                V d = z.unit() * (max(0.f, minLen - z.len()) * .012f);
                s[j].tip = s[j].tip + d; s[h].tip = s[h].tip - d;
            }
        }
        // Rest-pose-safe bone-tip collision + KawaiiPhysics-style Back-Hair Torso Planar Barrier:
        // Pure back hair can swing freely backward & sideways, but glides smoothly behind the shoulder plane
        // instead of sweeping across the neck/chest/face (smoothly fades out during deep bows/inversions!).
        for (int j : ids) {
            if (k == 4 && a.sculpt_upright[j]) { pose(j, false); continue; }
            auto& u = s[j]; auto& b = a.b[j]; Hit hit;
            capsule(u.tip, b.x + b.tip, hit, false, k == 4 ? .20f : .35f, k == 4 ? .75f : 1.f);
            if (k == 2 && a.skirt && u.x.z < 32.f) thigh_support(u.tip, b.x + b.tip, hit);
            if (partner) partner_hit(u.tip, *partner, hit);
            if (k == 3) surface(u.tip, 2, .12f, hit, 2.f, .12f);
            if (hit.pen > 0) {
                u.tip = u.tip + hit.n * min(.055f, hit.pen * .05f);
                u.contactN = u.contactN + hit.n * hit.pen;
                u.contact = true;
            }
            const int cb = (k == 4) ? a.back_chest[j] : -1;
            if (cb >= 0) {
                const V fwd = s[cb].skin.rot({0, 1, 0});
                const V right = s[cb].skin.rot({1, 0, 0});
                const float ch_up = clamp(s[cb].skin.rot({0, 0, 1}).z, 0.f, 1.f);
                const float bw = clamp((ch_up - .35f) / .33f, 0.f, 1.f);
                if (bw > 0.f) {
                    const V rel = u.tip - s[cb].x;
                    const float x_lat = fabsf(rel.dot(right));
                    const float y_fwd = rel.dot(fwd);
                    const float y_allow = a.back_y_allow[j] + .10f * max(0.f, x_lat - 12.f);
                    if (y_fwd > y_allow) {
                        const float pen = (y_fwd - y_allow) * bw;
                        V slide = fwd * (-min(.50f, pen * .30f));
                        if (x_lat > 3.f && x_lat < 16.f) {
                            const float sgn = rel.dot(right) >= 0.f ? 1.f : -1.f;
                            slide = slide + right * (sgn * min(.16f, pen * .08f));
                        }
                        u.tip = u.tip + slide;
                    }
                }
            }
            pose(j, false);
        }
        // Substep LOD0 proxy surface collision (every vertex carries exact rest-pose gap v.gap[0..2] -> zero rest force!)
        // - Hair (k=4): bind-calibrated hair_gap0 + volume-tolerant depth (-0.65cm) + slim 0.75r safety core!
        //   Stops hidden inner-face shoulder grazing from blowing upper back hair out into a hunchback ')' arch!
        // - Outer (k=3): denser continuous 240Hz skirt clearance via smooth sliding u.d + rotation (100% frozen!)
        auto& points = a.mesh[k].ids;
        const int stride = (k == 3 ? 6 : (k == 2 ? (a.skirt ? 10 : 16) : 20));
        for (int h = step % stride; h < int(points.size()); h += stride) {
            int idx = points[h]; auto& v = a.pts[idx]; if (v.k != k) continue;
            V x = skin(idx); Hit hit;
            capsule(x, v.x, hit, false, k == 4 ? .20f : (k == 2 ? .14f : .36f), k == 4 ? .75f : 1.f, k == 3 || k >= 5);
            if (k == 2 && a.skirt) thigh_support(x, v.x, hit);
            if (k == 4) {
                surface(x, 0, hair_gap0[idx], hit, 2.8f, -.65f);
            } else {
                surface(x, 0, v.gap[0], hit, 2.8f);
            }
            if (partner) partner_hit(x, *partner, hit);
            if (k == 3) surface(x, 2, v.gap[1], hit, 6.f, .16f);
            else if (k >= 5) {
                surface(x, 2, v.gap[1], hit, 3.0f, .55f);
                surface(x, 3, v.gap[2], hit, 3.0f);
            }
            stage_contact(k, x.z, hit);
            if (hit.pen <= 0) continue;
            float denom = .05f;
            for (int m = 0; m < 8; ++m) if (v.w[m] && a.b[v.id[m]].k == k && !(k == 4 && a.sculpt_upright[v.id[m]])) {
                float w = v.w[m] / 255.f; int j = v.id[m]; auto& u = s[j];
                V arm = u.map(v.x) - u.x;
                denom += w * w * (.5f + arm.cross(hit.n).sq() / max(4.f, a.b[j].tip.sq()));
            }
            const float push_w = (k == 3 ? .085f : (k == 4 ? .020f : .13f));
            const float torq_w = (k == 3 ? .24f  : (k == 4 ? .16f  : .18f));
            for (int m = 0; m < 8; ++m) if (v.w[m] && a.b[v.id[m]].k == k && !(k == 4 && a.sculpt_upright[v.id[m]])) {
                int j = v.id[m]; auto& u = s[j]; float w = v.w[m] / 255.f;
                V force = hit.n * (min(2.2f, hit.pen) * w / denom);
                V arm = u.map(v.x) - u.x;
                V torque = arm.cross(force).cross(u.tip - u.x) * (1.f / max(4.f, a.b[j].tip.sq()));
                u.push = u.push + force * push_w;
                u.torque = u.torque + torque * torq_w;
                u.contactN = u.contactN + hit.n * (w * hit.pen);
                u.mass += w; u.contact = true;
            }
        }
        // Pure XPBD world-space velocity update (100% undiluted gravity & inertia; exact anchor-relative tangent!)
        // Hair: inelastic normal contact (zero rubber-ball bounce!) + 0.985 frictionless tangential silk glide!
        for (int j : ids) {
            auto& u = s[j]; auto& b = a.b[j];
            pose(j, true);
            if (k == 2 || k == 3) track_drape(j);
            const float L = max(1.5f, b.tip.len());
            const V anchor_v = (u.x - u.prev).cap(1.6f);
            V rel_v = (u.tip - u.x) - (u.old - u.prev);
            // Split positional depenetration from physical velocity. Reusing
            // the entire correction as momentum repeatedly launches resting hair.
            if (k == 4) {
                const float longLock = clamp((a.span[j] - 38.f) / 32.f, 0.f, 1.f);
                rel_v = rel_v - ((u.tip - u.x) - u.predicted) * (.94f - .40f * longLock);
            }
            V radial_dir = (u.tip - u.x).unit();
            rel_v = rel_v - radial_dir * rel_v.dot(radial_dir);
            const float freeHair = (k == 4) ? clamp((a.span[j] - 7.f) / 30.f, 0.f, 1.f) : 0.f;
            const float max_omega = (k == 4 ? (.018f + .030f * freeHair) : (k == 2 || k == 3 ? .019f : .020f));
            rel_v = rel_v.cap(L * max_omega);
            // One-sided velocity cushion at back-hair forward shoulder barrier (prevents forward-sweeping momentum!)
            const int cb = (k == 4) ? a.back_chest[j] : -1;
            if (cb >= 0) {
                const V fwd = s[cb].skin.rot({0, 1, 0});
                const V right = s[cb].skin.rot({1, 0, 0});
                const float ch_up = clamp(s[cb].skin.rot({0, 0, 1}).z, 0.f, 1.f);
                const float bw = clamp((ch_up - .35f) / .33f, 0.f, 1.f);
                if (bw > 0.f) {
                    const V rel = u.tip - s[cb].x;
                    const float x_lat = fabsf(rel.dot(right));
                    const float y_fwd = rel.dot(fwd);
                    const float y_allow = a.back_y_allow[j] + .10f * max(0.f, x_lat - 12.f);
                    if (y_fwd > y_allow - 1.5f) {
                        const float v_fwd = rel_v.dot(fwd);
                        if (v_fwd > 0.f) rel_v = rel_v - fwd * (v_fwd * (.78f * bw));
                    }
                }
            }
            if ((k == 2 || k == 3) && u.tip.z < 3.f) {
                // Bleed off impact, then retain tangential sliding along the floor.
                const float contact = clamp((3.f - u.tip.z) / 2.5f, 0.f, 1.f);
                rel_v = rel_v * (1.f - .12f * contact);
                if (rel_v.z < 0.f) rel_v.z *= 1.f - .55f * contact;
            }
            u.anchorVel = anchor_v;
            if (u.contact) {
                if (k == 4 && u.contactN.sq() > 1e-8f) {
                    V cn = u.contactN.unit();
                    float vn = rel_v.dot(cn);
                    V vt = rel_v - cn * vn;
                    // One-sided inelastic contact: damp ONLY velocity moving INTO the body (vn < 0),
                    // NEVER suck hair back when it launches outward into the air (vn > 0)!
                    if (vn < 0.f) vn *= .15f;
                    u.vel = anchor_v + vt * .965f + cn * vn;
                } else if ((k == 2 || k == 3 || (k == 1 && flowing_cloth(a, j))) && u.contactN.sq() > 1e-8f) {
                    // Let fabric slide along skin and other layers without
                    // converting the collision correction into a launch.
                    const V normal = u.contactN.unit();
                    const float vn = rel_v.dot(normal);
                    const float correction = ((u.tip - u.x) - u.predicted).dot(normal);
                    const float outgoing = max(0.f, vn - .8f * max(0.f, correction));
                    u.vel = anchor_v + (rel_v - normal * vn) * .972f + normal * outgoing;
                } else {
                    const float contact_damp = (k == 3 ? .88f : .82f);
                    u.vel = anchor_v + rel_v * contact_damp;
                }
            } else {
                u.vel = anchor_v + rel_v;
            }
        }
        // Soft velocity sync across back-hair curtain links (supple layered flow, no rigid plank!)
        if (k == 4 && !a.hair_links.empty()) {
            for (const auto& lnk : a.hair_links) {
                V rva = s[lnk.a].vel - s[lnk.a].anchorVel;
                V rvb = s[lnk.b].vel - s[lnk.b].anchorVel;
                V dv = (rvb - rva) * .03f;
                s[lnk.a].vel = s[lnk.a].vel + dv;
                s[lnk.b].vel = s[lnk.b].vel - dv;
            }
        }
        if ((k == 2 || k == 3) && (first || (step & 1) != 0)) refit(k);
    }
};

struct Output { vector<Key> keys; };

void simulate(const vector<Asset>& data, int start, int end, Output* out) {
    vector<World> w;
    for (auto& a : data) w.emplace_back(a);
    if (w.size() == 2) {
        w[0].bind_partner(w[1]);
        w[1].bind_partner(w[0]);
    }
    // Settle the initial pose before emitting frame zero, including prone starts.
    const int settle = any_of(data.begin(), data.end(), [](const Asset& a) { return a.skirt; }) ? 36 : 0;
    for (int tick = max(-settle, start - 72); tick < end; ++tick) {
        int f = max(0, tick);
        for (int h = 0; h < 4; ++h) {
            for (auto& side : w) side.body(f, (h + 1) * .25f, side.first || (h & 1) != 0);
            for (int k : {1, 2, 3, 5, 6, 4})
                for (size_t i = 0; i < w.size(); ++i)
                    w[i].solve(k, 4 * (tick < 0 ? tick + settle : f) + h, w.size() == 2 ? &w[1 - i] : nullptr);
            for (auto& side : w) side.first = false;
        }
        if (tick >= start) for (size_t i = 0; i < w.size(); ++i) {
            auto saved = w[i].s;
            w[i].polish(w.size() == 2 ? &w[1 - i] : nullptr);
            for (int j : data[i].ids) {
                auto& u = w[i].s[j];
                out[i].keys.push_back({u.local, u.d});
            }
            w[i].s.swap(saved);
        }
    }
}

Key mix(Key a, Key b, float t) { return {a.q.mix(b.q, t), a.d * (1.f - t) + b.d * t}; }

__declspec(noinline) void soften_cloth(const Asset& asset, int n, vector<Key>& keys, vector<Key>& tmp) {
            const auto& ids = asset.ids;
            const int m = int(ids.size());
            // A symmetric fourth-difference pass keeps slow swings and constant acceleration.
            // Sample two frames apart to catch chatter left after the one-frame polish.
            tmp = keys;
            for (int j = 0; j < m; ++j) {
                const int id = ids[j];
                if (!flowing_cloth(asset, id)) continue;
                const float depth = asset.b[id].depth;
                const float reach = clamp((asset.span[id] - 12.f) / 32.f, 0.f, 1.f);
                const float lag = .48f * depth * reach;
                for (int f = 4; f + 4 < n; ++f) {
                    const size_t t = size_t(f) * m + j;
                    const Key nearPair = mix(keys[t - 2*m], keys[t + 2*m], .5f);
                    const Key farPair = mix(keys[t - 4*m], keys[t + 4*m], .5f);
                    const Key smooth = mix(mix(keys[t], nearPair, .32f / 1.08f), farPair, -.08f);
                    const float fade = min(1.f, .25f * min(f - 3, n - 4 - f));
                    tmp[t] = mix(keys[t], mix(smooth, keys[t - m], lag), fade);
                    tmp[t].d = tmp[t].d.cap(max(keys[t].d.len(), keys[t - m].d.len()));
                }
            }
            keys.swap(tmp);
}
struct Writer {
    ofstream f; uint64_t hash = 14695981039346656037ull;
    void put(const void* ptr, size_t n) {
        f.write(reinterpret_cast<const char*>(ptr), n);
        auto* b = reinterpret_cast<const unsigned char*>(ptr);
        for (size_t i = 0; i < n; ++i) hash = (hash ^ b[i]) * 1099511628211ull;
    }
    void num(int n) { put(&n, 4); }
};

bool verify_wfc4_file(const fs::path& path, int expected_sides, int expected_frames, const int expected_models[2]) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return false;
    const auto sz = fs::file_size(path, ec);
    if (ec || sz < 24 || sz > 512ull * 1024 * 1024) return false;
    ifstream in(path, ios::binary);
    if (!in) return false;
    vector<unsigned char> buf(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<streamsize>(sz))) return false;
    if (memcmp(buf.data(), "WFC4", 4) != 0) return false;
    uint64_t hash = 14695981039346656037ull;
    for (size_t i = 0; i + 8 < buf.size(); ++i) hash = (hash ^ buf[i]) * 1099511628211ull;
    uint64_t stored = 0;
    memcpy(&stored, buf.data() + buf.size() - 8, 8);
    if (hash != stored) return false;
    int ver = 0, sides = 0, frames = 0;
    memcpy(&ver, buf.data() + 4, 4);
    memcpy(&sides, buf.data() + 8, 4);
    memcpy(&frames, buf.data() + 12, 4);
    if (ver != 2 || sides != expected_sides || frames != expected_frames) return false;
    size_t off = 16;
    for (int s = 0; s < sides; ++s) {
        if (off + 8 > buf.size() - 8) return false;
        int m = 0; uint32_t cnt = 0;
        memcpy(&m, buf.data() + off, 4);
        memcpy(&cnt, buf.data() + off + 4, 4);
        off += 8;
        if (m != expected_models[s] || cnt == 0 || cnt > 512) return false;
        const size_t ids_bytes = size_t(cnt) * 4;
        const size_t keys_bytes = size_t(frames) * size_t(cnt) * sizeof(Key);
        if (off + ids_bytes + keys_bytes > buf.size() - 8) return false;
        off += ids_bytes + keys_bytes;
    }
    return off + 8 == buf.size();
}

void write_progress(const fs::path& file, int percent) {
    if (file.empty()) return;
    static std::mutex mu;
    std::scoped_lock lock(mu);
    ofstream out(file, ios::binary | ios::trunc);
    out << clamp(percent, 0, 100);
}

int wmain(int argc, wchar_t** argv) try {
    if (argc >= 2 && wcscmp(argv[1], L"--check-clip") == 0) {
        try {
            if (argc != 6) throw runtime_error("usage: xpbd_solver --check-clip clip lead reply lens");
            string err;
            if (xpbd_io::validate_native_clip(argv[2], stoi(argv[3]), stoi(argv[4]), stoi(argv[5]), err))
                return 0;
            cerr << "xpbd_solver: " << err << '\n';
        } catch (const exception& e) {
            cerr << "xpbd_solver: " << e.what() << '\n';
        }
        return 3;
    }
    auto start = chrono::steady_clock::now();
    // Mode A (Native production):
    //   xpbd_solver.exe --native <clip_path> <lead> <reply> <lens> <xpa_dir> <out_wfc4> [--progress <file>] [--check]
    // Mode B (Legacy XPM test):
    //   xpbd_solver.exe <motion.xpm> <output.wfc> [frames] [offset]
    bool native_mode = (argc >= 2 && wcscmp(argv[1], L"--native") == 0);
    int frames = 0, sides = 0, begin = 0, n = 0;
    fs::path out_path, progress_path;
    vector<Asset> a;

    if (native_mode) {
        if (argc < 8) throw runtime_error("usage: xpbd_solver --native clip lead reply lens xpa_dir out_wfc4 [--progress file] [--check]");
        const wchar_t* clip_path = argv[2];
        const int lead = stoi(argv[3]);
        const int reply = stoi(argv[4]);
        const int lens = stoi(argv[5]);
        const fs::path xpa_dir = argv[6];
        out_path = argv[7];
        bool check_only = false;
        for (int i = 8; i < argc; ++i) {
            if (wcscmp(argv[i], L"--check") == 0) check_only = true;
            else if (wcscmp(argv[i], L"--progress") == 0 && i + 1 < argc) progress_path = argv[++i];
        }
        xpbd_io::NativeClipData clip{};
        string err;
        if (!xpbd_io::load_native_clip(clip_path, lead, reply, lens, clip, err))
            throw runtime_error(err);
        if (check_only) {
            return verify_wfc4_file(out_path, clip.sides, clip.frames, clip.models) ? 0 : 10;
        }
        frames = clip.frames; sides = clip.sides; n = frames; begin = 0;
        a.resize(sides);
        for (int s = 0; s < sides; ++s) {
            a[s].load_from_native(clip.models[s], clip.counts[s], clip.basis[s],
                                  clip.roots[s], clip.quats[s], frames, xpa_dir);
        }
    } else {
        if (argc < 3) throw runtime_error("xpbd_solver motion.xpm output.wfc [frames] [offset]");
        ifstream file(argv[1], ios::binary);
        file.exceptions(ios::failbit | ios::badbit);
        if (number(file) != 0x314d5058) throw runtime_error("XPM");
        frames = number(file); sides = number(file);
        if (sides < 1 || sides > 2 || frames <= 0) throw runtime_error("dimensions");
        a.resize(sides);
        const fs::path xpa_dir = L"assets";
        for (auto& actor : a) actor.load_from_xpm(file, frames, xpa_dir);
        out_path = argv[2];
        begin = argc > 4 ? stoi(argv[4]) : 0;
        n = argc > 3 ? min(stoi(argv[3]), frames - begin) : frames;
        if (n < 1 || begin < 0) throw runtime_error("range");
    }

    write_progress(progress_path, 2);
    const int hw = max(1, int(thread::hardware_concurrency()));
    const int chunk = clamp((n + hw - 1) / hw, 240, 1200);
    constexpr int overlap = 24;
    int count = (n + chunk - 1) / chunk;
    vector<Output> blocks(size_t(count) * sides);
    atomic<int> next{0}, done{0};
    vector<thread> pool;
    const int nthreads = min(count, hw);
    for (int j = 0; j < nthreads; ++j) pool.emplace_back([&] {
        for (int i = next++; i < count; i = next++) {
            simulate(a, begin + i * chunk, begin + min(n, (i + 1) * chunk + overlap), &blocks[size_t(i) * sides]);
            int finished = ++done;
            write_progress(progress_path, 5 + (85 * finished) / count);
        }
    });
    for (auto& t : pool) t.join();

    fs::create_directories(out_path.parent_path());
    fs::path temp_path = out_path;
    temp_path += L"." + to_wstring(GetCurrentProcessId()) + L".tmp";
    {
        Writer out;
        out.f.exceptions(ios::badbit | ios::failbit);
        out.f.open(temp_path, ios::binary);
        out.put("WFC4", 4); out.num(2); out.num(sides); out.num(n);
        for (int i = 0; i < sides; ++i) {
            auto& ids = a[i].ids; int m = int(ids.size());
            out.num(a[i].id); out.num(m); out.put(ids.data(), 4 * ids.size());
            vector<Key> keys(size_t(n) * m), tmp(size_t(n) * m);
            for (int f = 0; f < n; ++f) for (int j = 0; j < m; ++j) {
                int block = f / chunk, t = f % chunk;
                Key v = blocks[size_t(block) * sides + i].keys[size_t(t) * m + j];
                if (block && t < overlap)
                    v = mix(blocks[size_t(block - 1) * sides + i].keys[size_t(t + chunk) * m + j],
                            v, float(t + 1) / float(overlap + 1));
                keys[size_t(f) * m + j] = v;
            }
            // Crisp 6-pass binomial polish (unified across cloth & hair so whip tips stay snappy, not syrupy!)
            for (int pass = 0; pass < 6; ++pass) {
                for (int f = 0; f < n; ++f) for (int j = 0; j < m; ++j) {
                    tmp[size_t(f) * m + j] = mix(
                        keys[size_t(f) * m + j],
                        mix(keys[size_t(max(0, f - 1)) * m + j],
                            keys[size_t(min(n - 1, f + 1)) * m + j], .5f), .5f);
                }
                keys.swap(tmp);
            }
            // Targeted single-frame spike suppression: smooth ONLY frames with >10 deg jumps or sharp reversals
            for (int pass = 0; pass < 8; ++pass) {
                bool any = false;
                tmp = keys;
                for (int f = 1; f + 1 < n; ++f) for (int j = 0; j < m; ++j) {
                    const Key& kprev = keys[size_t(f - 1) * m + j];
                    const Key& kcur  = keys[size_t(f) * m + j];
                    const Key& knext = keys[size_t(f + 1) * m + j];
                    const float d1 = fabsf(kprev.q.v.dot(kcur.q.v) + kprev.q.w * kcur.q.w);
                    const float d2 = fabsf(kcur.q.v.dot(knext.q.v) + kcur.q.w * knext.q.w);
                    const float dpn = fabsf(kprev.q.v.dot(knext.q.v) + kprev.q.w * knext.q.w);
                    if (d1 < 0.9960f || d2 < 0.9960f || (dpn > min(d1, d2) + 0.0018f && min(d1, d2) < 0.9990f)) {
                        tmp[size_t(f) * m + j] = mix(kcur, mix(kprev, knext, .5f), .72f);
                        any = true;
                    }
                }
                keys.swap(tmp);
                if (!any) break;
            }
            soften_cloth(a[i], n, keys, tmp);
            for (auto& v : keys)
                if (!(fabsf(v.q.w * v.q.w + v.q.v.sq() - 1.f) < .0002f && v.d.sq() <= 4.85f))
                    throw runtime_error("key validation failed");
            out.put(keys.data(), keys.size() * sizeof(Key));
        }
        out.f.write(reinterpret_cast<const char*>(&out.hash), 8);
        out.f.close();
    }
    std::error_code ec;
    fs::rename(temp_path, out_path, ec);
    if (ec) {
        fs::remove(out_path, ec);
        ec.clear();
        fs::rename(temp_path, out_path, ec);
        if (ec) { fs::remove(temp_path, ec); throw runtime_error("rename failed"); }
    }
    write_progress(progress_path, 100);
    cout << "WFC4_OK frames=" << n << " sides=" << sides << " seconds="
         << chrono::duration<double>(chrono::steady_clock::now() - start).count() << "\n";
    return 0;
} catch (const exception& e) {
    cerr << "xpbd_solver: " << e.what() << '\n';
    return 1;
}
