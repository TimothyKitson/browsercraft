#pragma once
#include "BoxMesh.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>

struct RigCuboid
{
    float u = 0.0f, v = 0.0f;
    glm::vec3 from{ 0.0f };
    glm::vec3 size{ 0.0f };
    glm::vec3 grow{ 0.0f };
    bool mirror = false;
    float texScaleV = 1.0f;
};

struct RigBone
{
    std::string name;
    int parent = -1;
    glm::vec3 pivot{ 0.0f };
    glm::vec3 rotation{ 0.0f };
    int layer = 0;
    int base = -1;
    std::vector<RigCuboid> cuboids;
};

struct MobRig
{
    std::vector<RigBone> bones;
    int textureWidth[2] = { 64, 64 };
    int textureHeight[2] = { 32, 32 };
    bool hasLayer[2] = { false, false };

    bool empty() const { return bones.empty(); }
    int find(const char* name, int layer = 0) const;
    bool add(const char* vanillaLayer, int layer);
};

struct BonePose
{
    glm::vec3 pivot{ 0.0f };
    glm::vec3 rotation{ 0.0f };
    glm::vec3 scale{ 1.0f };
    bool visible = true;
    bool hidden = false;
};

class RigPose
{
public:
    explicit RigPose(const MobRig& rig);

    const MobRig& rig() const { return *m_rig; }
    BonePose* bone(const char* name);
    BonePose& at(int index) { return m_bones[static_cast<size_t>(index)]; }
    const BonePose& at(int index) const { return m_bones[static_cast<size_t>(index)]; }
    const RigBone& rest(const char* name) const;
    size_t size() const { return m_bones.size(); }

    void reset();
    void finish();
    glm::mat4 matrix(int index) const;

private:
    const MobRig* m_rig;
    std::vector<BonePose> m_bones;
    std::vector<glm::mat4> m_matrices;
    bool m_done = false;
};

namespace RigMesh
{
    void append(std::vector<float>& out, const RigPose& pose, int layer, const BoxMesh::Frame& frame,
                float extraGrow, int textureWidth, int textureHeight);
    void bounds(const MobRig& rig, float& bottom, float& top);
}
