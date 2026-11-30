#include "MobRig.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
#include "VanillaRigs.inl"

    const VanillaRig* findVanilla(const char* layer)
    {
        for (const VanillaRig& rig : VANILLA_RIGS)
            if (std::strcmp(rig.layer, layer) == 0) return &rig;
        return nullptr;
    }

    constexpr float TEXEL_INSET = 0.02f;

    glm::mat4 local(const glm::vec3& pivot, const glm::vec3& rotation, const glm::vec3& scale)
    {
        glm::mat4 m = glm::translate(glm::mat4(1.0f), pivot);
        if (rotation.z != 0.0f) m = glm::rotate(m, rotation.z, glm::vec3(0.0f, 0.0f, 1.0f));
        if (rotation.y != 0.0f) m = glm::rotate(m, rotation.y, glm::vec3(0.0f, 1.0f, 0.0f));
        if (rotation.x != 0.0f) m = glm::rotate(m, rotation.x, glm::vec3(1.0f, 0.0f, 0.0f));
        if (scale != glm::vec3(1.0f)) m = glm::scale(m, scale);
        return m;
    }

    glm::vec3 toEngine(const glm::vec3& p) { return glm::vec3(-p.x, 24.0f - p.y, -p.z); }

    void cuboid(std::vector<float>& out, const RigCuboid& c, const glm::mat4& m, const BoxMesh::Frame& frame,
                float extraGrow, float textureWidth, float textureHeight)
    {
        float x = c.from.x, y = c.from.y, z = c.from.z;
        float f = x + c.size.x, g = y + c.size.y, h = z + c.size.z;
        const glm::vec3 grow = c.grow + glm::vec3(extraGrow);
        x -= grow.x; y -= grow.y; z -= grow.z;
        f += grow.x; g += grow.y; h += grow.z;
        if (c.mirror) std::swap(x, f);

        const glm::vec3 p[8] = { { x, y, z }, { f, y, z }, { f, g, z }, { x, g, z },
                                 { x, y, h }, { f, y, h }, { f, g, h }, { x, g, h } };
        const float sx = c.size.x, sy = c.size.y, sz = c.size.z;
        const float j = c.u, k = c.u + sz, l = c.u + sz + sx, mm = c.u + sz + sx + sx, n = c.u + sz + sx + sz,
                    o = c.u + sz + sx + sz + sx;
        const float pv = c.v, q = c.v + sz, r = c.v + sz + sy;

        struct Face { int v[4]; float u1, v1, u2, v2; glm::vec3 normal; };
        const Face faces[6] = {
            { { 5, 4, 0, 1 }, k, pv, l, q, { 0.0f, -1.0f, 0.0f } },
            { { 2, 3, 7, 6 }, l, q, mm, pv, { 0.0f, 1.0f, 0.0f } },
            { { 0, 4, 7, 3 }, j, q, k, r, { -1.0f, 0.0f, 0.0f } },
            { { 1, 0, 3, 2 }, k, q, l, r, { 0.0f, 0.0f, -1.0f } },
            { { 5, 1, 2, 6 }, l, q, n, r, { 1.0f, 0.0f, 0.0f } },
            { { 4, 5, 6, 7 }, n, q, o, r, { 0.0f, 0.0f, 1.0f } },
        };

        const float texW = textureWidth;
        const float texH = textureHeight * c.texScaleV;
        const glm::mat3 turn(m);

        for (const Face& face : faces)
        {
            float u1 = face.u1, u2 = face.u2, v1 = face.v1, v2 = face.v2;
            if (std::abs(u2 - u1) > 2.0f * TEXEL_INSET)
            {
                const float s = u2 > u1 ? TEXEL_INSET : -TEXEL_INSET;
                u1 += s;
                u2 -= s;
            }
            if (std::abs(v2 - v1) > 2.0f * TEXEL_INSET)
            {
                const float s = v2 > v1 ? TEXEL_INSET : -TEXEL_INSET;
                v1 += s;
                v2 -= s;
            }
            const float us[4] = { u2 / texW, u1 / texW, u1 / texW, u2 / texW };
            const float vs[4] = { v1 / texH, v1 / texH, v2 / texH, v2 / texH };
            glm::vec3 corners[4];
            for (int i = 0; i < 4; ++i) corners[i] = toEngine(glm::vec3(m * glm::vec4(p[face.v[i]], 1.0f)));
            glm::vec3 normal = face.normal;
            if (c.mirror) normal.x = -normal.x;
            normal = -(turn * normal);
            BoxMesh::appendQuad(out, frame, corners, us, vs, normal);
        }
    }
}

int MobRig::find(const char* name, int layer) const
{
    for (size_t i = 0; i < bones.size(); ++i)
        if (bones[i].layer == layer && bones[i].name == name) return static_cast<int>(i);
    return -1;
}

bool MobRig::add(const char* vanillaLayer, int layer)
{
    const VanillaRig* source = findVanilla(vanillaLayer);
    if (!source) return false;
    const int offset = static_cast<int>(bones.size());
    for (int i = 0; i < source->partCount; ++i)
    {
        const VanillaPart& part = source->parts[i];
        RigBone bone;
        bone.name = part.name;
        bone.parent = part.parent < 0 ? -1 : part.parent + offset;
        bone.pivot = glm::vec3(part.px, part.py, part.pz);
        bone.rotation = glm::vec3(part.pitch, part.yaw, part.roll);
        bone.layer = layer;
        for (int c = 0; c < part.count; ++c)
        {
            const VanillaCuboid& from = source->cuboids[part.first + c];
            RigCuboid cube;
            cube.u = from.u;
            cube.v = from.v;
            cube.from = glm::vec3(from.x, from.y, from.z);
            cube.size = glm::vec3(from.w, from.h, from.d);
            cube.grow = glm::vec3(from.gx, from.gy, from.gz);
            cube.mirror = from.mirror;
            cube.texScaleV = from.texScaleV;
            bone.cuboids.push_back(cube);
        }
        bones.push_back(bone);
    }
    if (layer > 0)
    {
        for (int i = offset; i < static_cast<int>(bones.size()); ++i)
        {
            const int parent = bones[static_cast<size_t>(i)].parent;
            const int baseParent = parent < 0 ? -1 : bones[static_cast<size_t>(parent)].base;
            for (int b = 0; b < offset; ++b)
            {
                const RigBone& candidate = bones[static_cast<size_t>(b)];
                if (candidate.layer != 0 || candidate.name != bones[static_cast<size_t>(i)].name) continue;
                if (parent >= 0 && candidate.parent != baseParent) continue;
                bones[static_cast<size_t>(i)].base = b;
                break;
            }
        }
    }
    const int slot = std::clamp(layer, 0, 1);
    textureWidth[slot] = source->texWidth;
    textureHeight[slot] = source->texHeight;
    hasLayer[slot] = true;
    return true;
}

RigPose::RigPose(const MobRig& rig) : m_rig(&rig)
{
    reset();
}

void RigPose::reset()
{
    m_bones.assign(m_rig->bones.size(), BonePose());
    for (size_t i = 0; i < m_bones.size(); ++i)
    {
        m_bones[i].pivot = m_rig->bones[i].pivot;
        m_bones[i].rotation = m_rig->bones[i].rotation;
    }
    m_done = false;
}

BonePose* RigPose::bone(const char* name)
{
    const int index = m_rig->find(name, 0);
    return index < 0 ? nullptr : &m_bones[static_cast<size_t>(index)];
}

const RigBone& RigPose::rest(const char* name) const
{
    static const RigBone NONE;
    const int index = m_rig->find(name, 0);
    return index < 0 ? NONE : m_rig->bones[static_cast<size_t>(index)];
}

void RigPose::finish()
{
    const std::vector<RigBone>& bones = m_rig->bones;
    for (size_t i = 0; i < bones.size(); ++i)
    {
        const int base = bones[i].base;
        if (base < 0) continue;
        const BonePose& from = m_bones[static_cast<size_t>(base)];
        m_bones[i].rotation = from.rotation;
        m_bones[i].scale = from.scale;
        m_bones[i].visible = from.visible;
        m_bones[i].hidden = from.hidden;
        m_bones[i].pivot = bones[i].pivot + (from.pivot - bones[static_cast<size_t>(base)].pivot);
    }
    m_matrices.assign(bones.size(), glm::mat4(1.0f));
    for (size_t i = 0; i < bones.size(); ++i)
    {
        const BonePose& b = m_bones[i];
        const glm::mat4 own = local(b.pivot, b.rotation, b.scale);
        const int parent = bones[i].parent;
        if (parent >= 0)
        {
            m_matrices[i] = m_matrices[static_cast<size_t>(parent)] * own;
            if (!m_bones[static_cast<size_t>(parent)].visible) m_bones[i].visible = false;
        }
        else
        {
            m_matrices[i] = own;
        }
    }
    m_done = true;
}

glm::mat4 RigPose::matrix(int index) const
{
    return m_matrices[static_cast<size_t>(index)];
}

void RigMesh::append(std::vector<float>& out, const RigPose& pose, int layer, const BoxMesh::Frame& frame,
                     float extraGrow, int textureWidth, int textureHeight)
{
    const MobRig& rig = pose.rig();
    for (size_t i = 0; i < rig.bones.size(); ++i)
    {
        const RigBone& bone = rig.bones[i];
        if (bone.layer != layer || bone.cuboids.empty()) continue;
        const BonePose& state = pose.at(static_cast<int>(i));
        if (!state.visible || state.hidden) continue;
        const glm::mat4 m = pose.matrix(static_cast<int>(i));
        for (const RigCuboid& c : bone.cuboids)
            cuboid(out, c, m, frame, extraGrow, static_cast<float>(textureWidth), static_cast<float>(textureHeight));
    }
}

void RigMesh::bounds(const MobRig& rig, float& bottom, float& top)
{
    RigPose pose(rig);
    pose.finish();
    float low = 0.0f, high = 0.0f;
    bool any = false;
    for (size_t i = 0; i < rig.bones.size(); ++i)
    {
        const RigBone& bone = rig.bones[i];
        if (bone.layer != 0) continue;
        const glm::mat4 m = pose.matrix(static_cast<int>(i));
        for (const RigCuboid& c : bone.cuboids)
            for (int corner = 0; corner < 8; ++corner)
            {
                const glm::vec3 at(c.from.x + ((corner & 1) ? c.size.x : 0.0f), c.from.y + ((corner & 2) ? c.size.y : 0.0f),
                                   c.from.z + ((corner & 4) ? c.size.z : 0.0f));
                const float y = toEngine(glm::vec3(m * glm::vec4(at, 1.0f))).y;
                low = any ? std::min(low, y) : y;
                high = any ? std::max(high, y) : y;
                any = true;
            }
    }
    bottom = low / 16.0f;
    top = high / 16.0f;
}
