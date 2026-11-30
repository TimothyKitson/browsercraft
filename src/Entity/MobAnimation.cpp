#include "MobAnimation.h"
#include "Mob.h"
#include "Game/Items.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace
{
    constexpr float PI = 3.14159265358979f;
    constexpr float DEG = PI / 180.0f;

    struct In
    {
        float f = 0.0f;
        float g = 0.0f;
        float h = 0.0f;
        float i = 0.0f;
        float j = 0.0f;
        float swing = 0.0f;
    };

    struct Bones
    {
        RigPose& pose;
        BonePose spare;

        BonePose& operator()(const char* name)
        {
            if (BonePose* b = pose.bone(name)) return *b;
            spare = BonePose();
            return spare;
        }
        bool has(const char* name) const { return pose.rig().find(name, 0) >= 0; }
        glm::vec3 restPivot(const char* name) const { return pose.rest(name).pivot; }
        glm::vec3 restRotation(const char* name) const { return pose.rest(name).rotation; }
    };

    float wrapTri(float value, float maxDeviation)
    {
        return (std::abs(std::fmod(value, maxDeviation) - maxDeviation * 0.5f) - maxDeviation * 0.25f) / (maxDeviation * 0.25f);
    }

    float lerpAngle(float delta, float start, float end)
    {
        float d = std::fmod(end - start + PI, 2.0f * PI);
        if (d < 0.0f) d += 2.0f * PI;
        return start + delta * (d - PI);
    }

    void swingArm(BonePose& arm, float h, float sigma)
    {
        arm.rotation.z += sigma * (std::cos(h * 0.09f) * 0.05f + 0.05f);
        arm.rotation.x += sigma * (std::sin(h * 0.067f) * 0.05f);
    }

    void swingArms(BonePose& left, BonePose& right, float h)
    {
        swingArm(left, h, 1.0f);
        swingArm(right, h, -1.0f);
    }

    void meleeZombie(BonePose& leftArm, BonePose& rightArm, bool attacking, float swing, float h)
    {
        const float f = std::sin(swing * PI);
        const float g = std::sin((1.0f - (1.0f - swing) * (1.0f - swing)) * PI);
        rightArm.rotation.z = 0.0f;
        leftArm.rotation.z = 0.0f;
        rightArm.rotation.y = -(0.1f - f * 0.6f);
        leftArm.rotation.y = 0.1f - f * 0.6f;
        const float a = -PI / (attacking ? 1.5f : 2.25f);
        rightArm.rotation.x = a + f * 1.2f - g * 0.4f;
        leftArm.rotation.x = a + f * 1.2f - g * 0.4f;
        swingArms(rightArm, leftArm, h);
    }

    void meleeHeld(BonePose& leftArm, BonePose& rightArm, float swing, float h)
    {
        const float f = std::sin(swing * PI);
        const float g = std::sin((1.0f - (1.0f - swing) * (1.0f - swing)) * PI);
        leftArm.rotation.z = 0.0f;
        rightArm.rotation.z = 0.0f;
        leftArm.rotation.y = PI / 20.0f;
        rightArm.rotation.y = -PI / 20.0f;
        leftArm.rotation.x = -1.8849558f + std::cos(h * 0.09f) * 0.15f + f * 2.2f - g * 0.4f;
        rightArm.rotation.x = std::cos(h * 0.19f) * 0.5f + f * 1.2f - g * 0.4f;
        swingArms(leftArm, rightArm, h);
    }

    void crossbowHold(BonePose& holding, BonePose& other, const BonePose& head)
    {
        holding.rotation.y = -0.3f + head.rotation.y;
        other.rotation.y = 0.6f + head.rotation.y;
        holding.rotation.x = -PI / 2.0f + head.rotation.x + 0.1f;
        other.rotation.x = -1.5f + head.rotation.x;
    }

    void crossbowCharge(BonePose& holding, BonePose& pulling, float progress)
    {
        holding.rotation.y = -0.8f;
        holding.rotation.x = -0.97079635f;
        pulling.rotation.x = holding.rotation.x;
        pulling.rotation.y = 0.4f + (0.85f - 0.4f) * progress;
        pulling.rotation.x = pulling.rotation.x + (-PI / 2.0f - pulling.rotation.x) * progress;
    }

    enum class ArmPose { Empty, Item, Bow, Spear, CrossbowHold, CrossbowCharge };

    void head(Bones& b, const In& in, const char* name = "head")
    {
        BonePose& hd = b(name);
        hd.rotation.x = in.j * DEG;
        hd.rotation.y = in.i * DEG;
    }

    void biped(Bones& b, const In& in, ArmPose rightPose, ArmPose leftPose, float legScale = 1.0f)
    {
        BonePose& hd = b("head");
        BonePose& body = b("body");
        BonePose& ra = b("right_arm");
        BonePose& la = b("left_arm");
        BonePose& rl = b("right_leg");
        BonePose& ll = b("left_leg");
        hd.rotation.y = in.i * DEG;
        hd.rotation.x = in.j * DEG;
        body.rotation.y = 0.0f;
        ra.pivot = b.restPivot("right_arm");
        la.pivot = b.restPivot("left_arm");
        ra.rotation.x = std::cos(in.f * 0.6662f + PI) * 2.0f * in.g * 0.5f;
        la.rotation.x = std::cos(in.f * 0.6662f) * 2.0f * in.g * 0.5f;
        ra.rotation.z = 0.0f;
        la.rotation.z = 0.0f;
        rl.rotation.x = std::cos(in.f * 0.6662f) * 1.4f * in.g * legScale;
        ll.rotation.x = std::cos(in.f * 0.6662f + PI) * 1.4f * in.g * legScale;
        rl.rotation.y = 0.005f;
        ll.rotation.y = -0.005f;
        rl.rotation.z = 0.005f;
        ll.rotation.z = -0.005f;
        ra.rotation.y = 0.0f;
        la.rotation.y = 0.0f;

        auto position = [&](ArmPose pose, BonePose& arm, BonePose& other, bool right) {
            switch (pose)
            {
                case ArmPose::Empty: arm.rotation.y = 0.0f; break;
                case ArmPose::Item:
                    arm.rotation.x = arm.rotation.x * 0.5f - PI / 10.0f;
                    arm.rotation.y = 0.0f;
                    break;
                case ArmPose::Bow:
                    if (right)
                    {
                        arm.rotation.y = -0.1f + hd.rotation.y;
                        other.rotation.y = 0.1f + hd.rotation.y + 0.4f;
                    }
                    else
                    {
                        other.rotation.y = -0.1f + hd.rotation.y - 0.4f;
                        arm.rotation.y = 0.1f + hd.rotation.y;
                    }
                    arm.rotation.x = -PI / 2.0f + hd.rotation.x;
                    other.rotation.x = -PI / 2.0f + hd.rotation.x;
                    break;
                case ArmPose::Spear:
                    arm.rotation.x = arm.rotation.x * 0.5f - PI;
                    arm.rotation.y = 0.0f;
                    break;
                case ArmPose::CrossbowHold: crossbowHold(right ? arm : other, right ? other : arm, hd); break;
                case ArmPose::CrossbowCharge: crossbowCharge(right ? arm : other, right ? other : arm, 1.0f); break;
            }
        };
        position(rightPose, ra, la, true);
        position(leftPose, la, ra, false);

        if (in.swing > 0.0f)
        {
            float f = in.swing;
            body.rotation.y = std::sin(std::sqrt(f) * PI * 2.0f) * 0.2f;
            ra.pivot.z = std::sin(body.rotation.y) * 5.0f;
            ra.pivot.x = -std::cos(body.rotation.y) * 5.0f;
            la.pivot.z = -std::sin(body.rotation.y) * 5.0f;
            la.pivot.x = std::cos(body.rotation.y) * 5.0f;
            ra.rotation.y += body.rotation.y;
            la.rotation.y += body.rotation.y;
            la.rotation.x += body.rotation.y;
            f = 1.0f - in.swing;
            f *= f;
            f *= f;
            f = 1.0f - f;
            const float g = std::sin(f * PI);
            const float hh = std::sin(in.swing * PI) * -(hd.rotation.x - 0.7f) * 0.75f;
            ra.rotation.x -= g * 1.2f + hh;
            ra.rotation.y += body.rotation.y * 2.0f;
            ra.rotation.z += std::sin(in.swing * PI) * -0.4f;
        }

        swingArm(ra, in.h, 1.0f);
        swingArm(la, in.h, -1.0f);
        if (b.has("hat")) b("hat") = b("head");
    }

    void quadruped(Bones& b, const In& in, float amount = 1.4f)
    {
        head(b, in);
        b("right_hind_leg").rotation.x = std::cos(in.f * 0.6662f) * amount * in.g;
        b("left_hind_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * amount * in.g;
        b("right_front_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * amount * in.g;
        b("left_front_leg").rotation.x = std::cos(in.f * 0.6662f) * amount * in.g;
    }

    ArmPose heldPose(const Mob& mob)
    {
        return mob.gear(Mob::MainHand) != 0 ? ArmPose::Item : ArmPose::Empty;
    }

    bool holding(const Mob& mob, StackId item) { return mob.gear(Mob::MainHand) == item; }

    void villagerLike(Bones& b, const In& in)
    {
        head(b, in);
        b("head").rotation.z = 0.0f;
        b("right_leg").rotation.x = std::cos(in.f * 0.6662f) * 1.4f * in.g * 0.5f;
        b("left_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * 1.4f * in.g * 0.5f;
        b("right_leg").rotation.y = 0.0f;
        b("left_leg").rotation.y = 0.0f;
    }

    enum class IllagerState { Crossed, Attacking, Spellcasting, Bow, CrossbowHold, CrossbowCharge, Celebrating, Neutral };

    void illager(Bones& b, const In& in, IllagerState state, bool emptyHanded)
    {
        head(b, in);
        BonePose& ra = b("right_arm");
        BonePose& la = b("left_arm");
        ra.rotation = glm::vec3(std::cos(in.f * 0.6662f + PI) * 2.0f * in.g * 0.5f, 0.0f, 0.0f);
        la.rotation = glm::vec3(std::cos(in.f * 0.6662f) * 2.0f * in.g * 0.5f, 0.0f, 0.0f);
        b("right_leg").rotation = glm::vec3(std::cos(in.f * 0.6662f) * 1.4f * in.g * 0.5f, 0.0f, 0.0f);
        b("left_leg").rotation = glm::vec3(std::cos(in.f * 0.6662f + PI) * 1.4f * in.g * 0.5f, 0.0f, 0.0f);
        switch (state)
        {
            case IllagerState::Attacking:
                if (emptyHanded) meleeZombie(la, ra, true, in.swing, in.h);
                else meleeHeld(ra, la, in.swing, in.h);
                break;
            case IllagerState::Spellcasting:
                ra.pivot = b.restPivot("right_arm");
                la.pivot = b.restPivot("left_arm");
                ra.rotation = glm::vec3(std::cos(in.h * 0.6662f) * 0.25f, 0.0f, PI * 3.0f / 4.0f);
                la.rotation = glm::vec3(std::cos(in.h * 0.6662f) * 0.25f, 0.0f, -PI * 3.0f / 4.0f);
                break;
            case IllagerState::Bow:
                ra.rotation.y = -0.1f + b("head").rotation.y;
                ra.rotation.x = -PI / 2.0f + b("head").rotation.x;
                la.rotation.x = -0.9424779f + b("head").rotation.x;
                la.rotation.y = b("head").rotation.y - 0.4f;
                la.rotation.z = PI / 2.0f;
                break;
            case IllagerState::CrossbowHold: crossbowHold(ra, la, b("head")); break;
            case IllagerState::CrossbowCharge: crossbowCharge(ra, la, 0.6f); break;
            case IllagerState::Celebrating:
                ra.rotation = glm::vec3(std::cos(in.h * 0.6662f) * 0.05f, 0.0f, 2.670354f);
                la.rotation = glm::vec3(std::cos(in.h * 0.6662f) * 0.05f, 0.0f, -PI * 3.0f / 4.0f);
                break;
            default: break;
        }
        const bool crossed = state == IllagerState::Crossed;
        b("arms").visible = crossed;
        ra.visible = !crossed;
        la.visible = !crossed;
    }

    void spiderLegs(Bones& b, const In& in)
    {
        head(b, in);
        BonePose& rh = b("right_hind_leg");
        BonePose& lh = b("left_hind_leg");
        BonePose& rm = b("right_middle_hind_leg");
        BonePose& lm = b("left_middle_hind_leg");
        BonePose& rmf = b("right_middle_front_leg");
        BonePose& lmf = b("left_middle_front_leg");
        BonePose& rf = b("right_front_leg");
        BonePose& lf = b("left_front_leg");
        rh.rotation.z = -PI / 4.0f; lh.rotation.z = PI / 4.0f;
        rm.rotation.z = -0.58119464f; lm.rotation.z = 0.58119464f;
        rmf.rotation.z = -0.58119464f; lmf.rotation.z = 0.58119464f;
        rf.rotation.z = -PI / 4.0f; lf.rotation.z = PI / 4.0f;
        rh.rotation.y = PI / 4.0f; lh.rotation.y = -PI / 4.0f;
        rm.rotation.y = PI / 8.0f; lm.rotation.y = -PI / 8.0f;
        rmf.rotation.y = -PI / 8.0f; lmf.rotation.y = PI / 8.0f;
        rf.rotation.y = -PI / 4.0f; lf.rotation.y = PI / 4.0f;
        const float a = in.f * 0.6662f;
        const float i = -(std::cos(a * 2.0f) * 0.4f) * in.g;
        const float j = -(std::cos(a * 2.0f + PI) * 0.4f) * in.g;
        const float k = -(std::cos(a * 2.0f + PI / 2.0f) * 0.4f) * in.g;
        const float l = -(std::cos(a * 2.0f + PI * 3.0f / 2.0f) * 0.4f) * in.g;
        const float m = std::abs(std::sin(a) * 0.4f) * in.g;
        const float n = std::abs(std::sin(a + PI) * 0.4f) * in.g;
        const float o = std::abs(std::sin(a + PI / 2.0f) * 0.4f) * in.g;
        const float p = std::abs(std::sin(a + PI * 3.0f / 2.0f) * 0.4f) * in.g;
        rh.rotation.y += i; lh.rotation.y += -i;
        rm.rotation.y += j; lm.rotation.y += -j;
        rmf.rotation.y += k; lmf.rotation.y += -k;
        rf.rotation.y += l; lf.rotation.y += -l;
        rh.rotation.z += m; lh.rotation.z += -m;
        rm.rotation.z += n; lm.rotation.z += -n;
        rmf.rotation.z += o; lmf.rotation.z += -o;
        rf.rotation.z += p; lf.rotation.z += -p;
    }

    void horse(Bones& b, const In& in, const Mob& mob)
    {
        const bool saddled = mob.saddled();
        for (const char* part : { "saddle", "head_saddle", "mouth_saddle_wrap", "left_saddle_mouth", "right_saddle_mouth" })
            b(part).visible = saddled;
        for (const char* part : { "left_saddle_line", "right_saddle_line" }) b(part).visible = saddled && mob.ridden();
        b("body").pivot.y = 11.0f;
        float l = std::clamp(in.i, -20.0f, 20.0f);
        float m = in.j * DEG;
        if (in.g > 0.2f) m += std::cos(in.f * 0.8f) * 0.15f * in.g;
        const float r = in.h;
        BonePose& hp = b("head_parts");
        hp.pivot = glm::vec3(hp.pivot.x, 4.0f, -12.0f);
        b("body").rotation.x = 0.0f;
        hp.rotation.x = PI / 6.0f + m;
        hp.rotation.y = l * DEG;
        const float t = std::cos(in.f * 0.6662f + PI);
        const float u = t * 0.8f * in.g;
        b("left_hind_leg").rotation.x = -t * 0.5f * in.g;
        b("right_hind_leg").rotation.x = t * 0.5f * in.g;
        b("left_front_leg").pivot.y = 14.0f;
        b("left_front_leg").pivot.z = -10.0f;
        b("right_front_leg").pivot.y = 14.0f;
        b("right_front_leg").pivot.z = -10.0f;
        b("left_front_leg").rotation.x = u;
        b("right_front_leg").rotation.x = -u;
        BonePose& tail = b("tail");
        tail.rotation.x = PI / 6.0f + in.g * 0.75f;
        tail.pivot.y = -5.0f + in.g;
        tail.pivot.z = 2.0f + in.g * 2.0f;
        tail.rotation.y = 0.0f;
        (void)r;
        const bool baby = mob.baby();
        const char* legs[4] = { "right_hind_leg", "left_hind_leg", "right_front_leg", "left_front_leg" };
        const char* babyLegs[4] = { "right_hind_baby_leg", "left_hind_baby_leg", "right_front_baby_leg", "left_front_baby_leg" };
        for (int k = 0; k < 4; ++k)
        {
            BonePose& adult = b(legs[k]);
            BonePose& small = b(babyLegs[k]);
            small.pivot.y = adult.pivot.y;
            small.pivot.z = adult.pivot.z;
            small.rotation.x = adult.rotation.x;
            adult.visible = !baby;
            small.visible = baby;
        }
        b("left_chest").visible = false;
        b("right_chest").visible = false;
    }
}

void MobAnimation::pose(const Mob& mob, RigPose& pose)
{
    Bones b{ pose, BonePose() };
    In in;
    in.f = mob.limbPos() * (mob.baby() ? 3.0f : 1.0f);
    in.g = std::min(mob.limbSpeed(), 1.0f);
    in.h = mob.age() * 20.0f;
    in.i = mob.headTurn();
    in.j = mob.headPitch();
    in.swing = mob.swingProgress();
    if (!mob.alive())
    {
        in.f = 0.0f;
        in.g = 0.0f;
    }

    switch (mob.typeId())
    {
        case MobId::Pig:
        case MobId::Cow:
        case MobId::Mooshroom:
            quadruped(b, in);
            break;
        case MobId::Sheep:
        {
            quadruped(b, in);
            const float t = mob.eatTicks();
            float neck = 0.0f;
            if (t > 0.0f)
            {
                if (t >= 4.0f && t <= 36.0f) neck = 1.0f;
                else if (t < 4.0f) neck = t / 4.0f;
                else neck = -(t - 40.0f) / 4.0f;
            }
            float headAngle = in.j * DEG;
            if (t > 4.0f && t <= 36.0f) headAngle = PI / 5.0f + 0.21991149f * std::sin((t - 4.0f) / 32.0f * 28.7f);
            else if (t > 0.0f) headAngle = PI / 5.0f;
            b("head").pivot.y = 6.0f + neck * 9.0f;
            b("head").rotation.x = headAngle;
            break;
        }
        case MobId::PolarBear:
            quadruped(b, in);
            b("body").rotation.x = PI / 2.0f;
            break;
        case MobId::Panda:
            quadruped(b, in);
            b("head").rotation.z = 0.0f;
            break;
        case MobId::Turtle:
        {
            head(b, in);
            const float f = in.f, g = in.g;
            b("right_hind_leg").rotation.x = std::cos(f * 0.6662f * 0.6f) * 0.5f * g;
            b("left_hind_leg").rotation.x = std::cos(f * 0.6662f * 0.6f + PI) * 0.5f * g;
            b("right_front_leg").rotation.z = std::cos(f * 0.6662f * 0.6f + PI) * 0.5f * g;
            b("left_front_leg").rotation.z = std::cos(f * 0.6662f * 0.6f) * 0.5f * g;
            b("right_front_leg").rotation.x = 0.0f;
            b("left_front_leg").rotation.x = 0.0f;
            b("right_front_leg").rotation.y = 0.0f;
            b("left_front_leg").rotation.y = 0.0f;
            b("right_hind_leg").rotation.y = 0.0f;
            b("left_hind_leg").rotation.y = 0.0f;
            if (mob.onGround())
            {
                b("right_front_leg").rotation = glm::vec3(0.0f, std::cos(f * 5.0f + PI) * 8.0f * g, 0.0f);
                b("left_front_leg").rotation = glm::vec3(0.0f, std::cos(f * 5.0f) * 8.0f * g, 0.0f);
                b("right_hind_leg").rotation = glm::vec3(0.0f, std::cos(f * 5.0f + PI) * 3.0f * g, 0.0f);
                b("left_hind_leg").rotation = glm::vec3(0.0f, std::cos(f * 5.0f) * 3.0f * g, 0.0f);
            }
            b("egg_belly").visible = false;
            break;
        }
        case MobId::Goat:
            quadruped(b, in);
            b("left_horn").visible = mob.hornsLeft() & 1;
            b("right_horn").visible = (mob.hornsLeft() & 2) != 0;
            break;
        case MobId::Llama:
        case MobId::TraderLlama:
            quadruped(b, in);
            b("right_chest").visible = false;
            b("left_chest").visible = false;
            break;
        case MobId::Creeper:
            head(b, in);
            b("left_hind_leg").rotation.x = std::cos(in.f * 0.6662f) * 1.4f * in.g;
            b("right_hind_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * 1.4f * in.g;
            b("left_front_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * 1.4f * in.g;
            b("right_front_leg").rotation.x = std::cos(in.f * 0.6662f) * 1.4f * in.g;
            break;
        case MobId::Chicken:
        {
            head(b, in);
            b("beak").rotation = b("head").rotation;
            b("red_thing").rotation = b("head").rotation;
            b("right_leg").rotation.x = std::cos(in.f * 0.6662f) * 1.4f * in.g;
            b("left_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * 1.4f * in.g;
            const float flap = mob.onGround() ? 0.0f : (std::sin(in.h * 1.8f) + 1.0f);
            b("right_wing").rotation.z = flap;
            b("left_wing").rotation.z = -flap;
            break;
        }
        case MobId::Spider:
        case MobId::CaveSpider:
            spiderLegs(b, in);
            break;
        case MobId::Wolf:
        {
            const bool angry = mob.hostileNow();
            BonePose& tail = b("tail");
            tail.rotation.y = angry ? 0.0f : std::cos(in.f * 0.6662f) * 1.4f * in.g;
            if (mob.sitting())
            {
                b("upper_body").pivot = glm::vec3(-1.0f, 16.0f, -3.0f);
                b("upper_body").rotation = glm::vec3(PI * 2.0f / 5.0f, 0.0f, 0.0f);
                b("body").pivot = glm::vec3(0.0f, 18.0f, 0.0f);
                b("body").rotation.x = PI / 4.0f;
                tail.pivot = glm::vec3(-1.0f, 21.0f, 6.0f);
                b("right_hind_leg").pivot = glm::vec3(-2.5f, 22.7f, 2.0f);
                b("right_hind_leg").rotation.x = PI * 3.0f / 2.0f;
                b("left_hind_leg").pivot = glm::vec3(0.5f, 22.7f, 2.0f);
                b("left_hind_leg").rotation.x = PI * 3.0f / 2.0f;
                b("right_front_leg").rotation.x = 5.811947f;
                b("right_front_leg").pivot = glm::vec3(-2.49f, 17.0f, -4.0f);
                b("left_front_leg").rotation.x = 5.811947f;
                b("left_front_leg").pivot = glm::vec3(0.51f, 17.0f, -4.0f);
            }
            else
            {
                b("body").pivot = glm::vec3(0.0f, 14.0f, 2.0f);
                b("body").rotation.x = PI / 2.0f;
                b("upper_body").pivot = glm::vec3(-1.0f, 14.0f, -3.0f);
                b("upper_body").rotation.x = PI / 2.0f;
                tail.pivot = glm::vec3(-1.0f, 12.0f, 8.0f);
                b("right_hind_leg").pivot = glm::vec3(-2.5f, 16.0f, 7.0f);
                b("left_hind_leg").pivot = glm::vec3(0.5f, 16.0f, 7.0f);
                b("right_front_leg").pivot = glm::vec3(-2.5f, 16.0f, -4.0f);
                b("left_front_leg").pivot = glm::vec3(0.5f, 16.0f, -4.0f);
                b("right_hind_leg").rotation.x = std::cos(in.f * 0.6662f) * 1.4f * in.g;
                b("left_hind_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * 1.4f * in.g;
                b("right_front_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * 1.4f * in.g;
                b("left_front_leg").rotation.x = std::cos(in.f * 0.6662f) * 1.4f * in.g;
            }
            head(b, in);
            float tailAngle = PI / 5.0f;
            if (angry) tailAngle = 1.5393804f;
            else if (mob.tamed())
            {
                const float maxHp = static_cast<float>(std::max(1, mob.maxHealth()));
                tailAngle = (0.55f - (maxHp - static_cast<float>(mob.health())) / maxHp * 0.4f) * PI;
            }
            tail.rotation.x = tailAngle;
            break;
        }
        case MobId::Cat:
        case MobId::Ocelot:
        {
            b("body").pivot = glm::vec3(0.0f, 12.0f, -10.0f);
            b("head").pivot = glm::vec3(0.0f, 15.0f, -9.0f);
            b("tail1").pivot = glm::vec3(0.0f, 15.0f, 8.0f);
            b("tail2").pivot = glm::vec3(0.0f, 20.0f, 14.0f);
            b("left_front_leg").pivot = glm::vec3(1.2f, 14.1f, -5.0f);
            b("right_front_leg").pivot = glm::vec3(-1.2f, 14.1f, -5.0f);
            b("left_hind_leg").pivot = glm::vec3(1.1f, 18.0f, 5.0f);
            b("right_hind_leg").pivot = glm::vec3(-1.1f, 18.0f, 5.0f);
            b("tail1").rotation.x = 0.9f;
            head(b, in);
            const bool sitting = mob.sitting();
            if (!sitting)
            {
                b("body").rotation.x = PI / 2.0f;
                b("left_hind_leg").rotation.x = std::cos(in.f * 0.6662f) * in.g;
                b("right_hind_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * in.g;
                b("left_front_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * in.g;
                b("right_front_leg").rotation.x = std::cos(in.f * 0.6662f) * in.g;
                b("tail2").rotation.x = 1.7278761f + 0.47123894f * std::cos(in.f) * in.g;
            }
            else
            {
                b("body").rotation.x = PI / 4.0f;
                b("body").pivot += glm::vec3(0.0f, -4.0f, 5.0f);
                b("head").pivot += glm::vec3(0.0f, -3.3f, 1.0f);
                b("tail1").pivot += glm::vec3(0.0f, 8.0f, -2.0f);
                b("tail2").pivot += glm::vec3(0.0f, 2.0f, -0.8f);
                b("tail1").rotation.x = 1.7278761f;
                b("tail2").rotation.x = 2.670354f;
                b("left_front_leg").rotation.x = -PI / 20.0f;
                b("left_front_leg").pivot = glm::vec3(1.2f, 16.1f, -7.0f);
                b("right_front_leg").rotation.x = -PI / 20.0f;
                b("right_front_leg").pivot = glm::vec3(-1.2f, 16.1f, -7.0f);
                b("left_hind_leg").rotation.x = -PI / 2.0f;
                b("left_hind_leg").pivot = glm::vec3(1.1f, 21.0f, 1.0f);
                b("right_hind_leg").rotation.x = -PI / 2.0f;
                b("right_hind_leg").pivot = glm::vec3(-1.1f, 21.0f, 1.0f);
            }
            break;
        }
        case MobId::Fox:
        {
            b("body").rotation.x = PI / 2.0f;
            b("tail").rotation.x = -0.05235988f;
            b("right_hind_leg").rotation.x = std::cos(in.f * 0.6662f) * 1.4f * in.g;
            b("left_hind_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * 1.4f * in.g;
            b("right_front_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * 1.4f * in.g;
            b("left_front_leg").rotation.x = std::cos(in.f * 0.6662f) * 1.4f * in.g;
            b("head").pivot = glm::vec3(-1.0f, 16.5f, -3.0f);
            b("body").pivot = glm::vec3(0.0f, 16.0f, -6.0f);
            b("right_hind_leg").pivot = glm::vec3(-5.0f, 17.5f, 7.0f);
            b("left_hind_leg").pivot = glm::vec3(-1.0f, 17.5f, 7.0f);
            if (mob.asleep())
            {
                b("body").rotation.z = -PI / 2.0f;
                b("body").pivot = glm::vec3(0.0f, 21.0f, -6.0f);
                b("tail").rotation.x = -PI * 5.0f / 6.0f;
                b("head").pivot = glm::vec3(1.0f, 19.49f, -3.0f);
                b("head").rotation = glm::vec3(0.0f, -PI * 2.0f / 3.0f, std::cos(in.h * 0.027f) / 22.0f);
                for (const char* leg : { "right_hind_leg", "left_hind_leg", "right_front_leg", "left_front_leg" }) b(leg).visible = false;
            }
            else if (mob.sitting())
            {
                b("body").rotation.x = PI / 6.0f;
                b("body").pivot = glm::vec3(0.0f, 9.0f, -3.0f);
                b("tail").rotation.x = PI / 4.0f;
                b("tail").pivot = glm::vec3(-4.0f, 15.0f, -2.0f);
                b("head").pivot = glm::vec3(-1.0f, 10.0f, -0.25f);
                b("head").rotation = glm::vec3(0.0f);
                b("right_hind_leg").rotation.x = -PI * 5.0f / 12.0f;
                b("right_hind_leg").pivot = glm::vec3(-5.0f, 21.5f, 6.75f);
                b("left_hind_leg").rotation.x = -PI * 5.0f / 12.0f;
                b("left_hind_leg").pivot = glm::vec3(-1.0f, 21.5f, 6.75f);
                b("right_front_leg").rotation.x = -PI / 12.0f;
                b("left_front_leg").rotation.x = -PI / 12.0f;
            }
            else
            {
                head(b, in);
            }
            break;
        }
        case MobId::Rabbit:
        {
            const float j = in.j * DEG, i = in.i * DEG;
            b("nose").rotation.x = j;
            b("head").rotation.x = j;
            b("right_ear").rotation.x = j;
            b("left_ear").rotation.x = j;
            b("nose").rotation.y = i;
            b("head").rotation.y = i;
            b("right_ear").rotation.y = i - PI / 12.0f;
            b("left_ear").rotation.y = i + PI / 12.0f;
            const float jump = mob.onGround() ? 0.0f : std::sin(std::clamp(mob.velocity().y * 2.0f + 0.5f, 0.0f, 1.0f) * PI);
            b("left_haunch").rotation.x = (jump * 50.0f - 21.0f) * DEG;
            b("right_haunch").rotation.x = (jump * 50.0f - 21.0f) * DEG;
            b("left_hind_foot").rotation.x = jump * 50.0f * DEG;
            b("right_hind_foot").rotation.x = jump * 50.0f * DEG;
            b("left_front_leg").rotation.x = (jump * -40.0f - 11.0f) * DEG;
            b("right_front_leg").rotation.x = (jump * -40.0f - 11.0f) * DEG;
            break;
        }
        case MobId::Hoglin:
        case MobId::Zoglin:
        {
            b("right_ear").rotation.z = -PI * 2.0f / 9.0f - in.g * std::sin(in.f);
            b("left_ear").rotation.z = PI * 2.0f / 9.0f + in.g * std::sin(in.f);
            b("head").rotation.y = in.i * DEG;
            const float l = mob.swingProgress() > 0.0f ? 1.0f - std::abs(1.0f - 2.0f * mob.swingProgress()) : 0.0f;
            b("head").rotation.x = 0.87266463f + (-PI / 9.0f - 0.87266463f) * l;
            b("head").pivot.y = mob.baby() ? 2.0f + 3.0f * l : 2.0f;
            b("mane").pivot.z = mob.baby() ? -3.0f : -7.0f;
            b("right_front_leg").rotation.x = std::cos(in.f) * 1.2f * in.g;
            b("left_front_leg").rotation.x = std::cos(in.f + PI) * 1.2f * in.g;
            b("right_hind_leg").rotation.x = b("left_front_leg").rotation.x;
            b("left_hind_leg").rotation.x = b("right_front_leg").rotation.x;
            break;
        }
        case MobId::Ravager:
        {
            head(b, in);
            const float k = 0.4f * in.g;
            b("right_hind_leg").rotation.x = std::cos(in.f * 0.6662f) * k;
            b("left_hind_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * k;
            b("right_front_leg").rotation.x = std::cos(in.f * 0.6662f + PI) * k;
            b("left_front_leg").rotation.x = std::cos(in.f * 0.6662f) * k;
            BonePose& neck = b("neck");
            neck.pivot = glm::vec3(0.0f, -7.0f + std::sin(neck.rotation.x), 5.5f);
            b("mouth").rotation.x = PI * 0.01f;
            break;
        }
        case MobId::Horse:
        case MobId::Donkey:
        case MobId::Mule:
        case MobId::SkeletonHorse:
        case MobId::ZombieHorse:
            horse(b, in, mob);
            break;
        case MobId::Camel:
        case MobId::Sniffer:
        case MobId::Armadillo:
            head(b, in);
            b("cube").visible = mob.rolled();
            if (mob.rolled())
            {
                b("body").hidden = true;
                b("head").visible = false;
                for (const char* part : { "left_hind_leg", "right_hind_leg", "left_front_leg", "right_front_leg", "tail" }) b(part).visible = false;
            }
            break;
        case MobId::Zombie:
        case MobId::Husk:
        case MobId::Giant:
        case MobId::ZombieVillager:
        {
            biped(b, in, heldPose(mob), ArmPose::Empty);
            meleeZombie(b("left_arm"), b("right_arm"), mob.attackingNow(), in.swing, in.h);
            break;
        }
        case MobId::Drowned:
        {
            const bool spear = holding(mob, Items::Trident) && mob.attackingNow();
            biped(b, in, spear ? ArmPose::Spear : ArmPose::Empty, ArmPose::Empty);
            meleeZombie(b("left_arm"), b("right_arm"), mob.attackingNow(), in.swing, in.h);
            if (spear)
            {
                b("right_arm").rotation.x = b("right_arm").rotation.x * 0.5f - PI;
                b("right_arm").rotation.y = 0.0f;
            }
            break;
        }
        case MobId::Skeleton:
        case MobId::Stray:
        case MobId::Bogged:
        case MobId::WitherSkeleton:
        {
            const bool bow = holding(mob, Items::Bow) && mob.attackingNow();
            biped(b, in, bow ? ArmPose::Bow : heldPose(mob), ArmPose::Empty);
            if (mob.attackingNow() && !holding(mob, Items::Bow))
            {
                const float k = std::sin(in.swing * PI);
                const float l = std::sin((1.0f - (1.0f - in.swing) * (1.0f - in.swing)) * PI);
                BonePose& ra = b("right_arm");
                BonePose& la = b("left_arm");
                ra.rotation.z = 0.0f;
                la.rotation.z = 0.0f;
                ra.rotation.y = -(0.1f - k * 0.6f);
                la.rotation.y = 0.1f - k * 0.6f;
                ra.rotation.x = -PI / 2.0f - (k * 1.2f - l * 0.4f);
                la.rotation.x = -PI / 2.0f - (k * 1.2f - l * 0.4f);
                swingArms(ra, la, in.h);
            }
            b("mushrooms").visible = !mob.sheared();
            break;
        }
        case MobId::Piglin:
        case MobId::PiglinBrute:
        case MobId::ZombiePigman:
        {
            const bool zombie = mob.typeId() == MobId::ZombiePigman;
            const bool crossbow = holding(mob, Items::Crossbow) && mob.attackingNow();
            biped(b, in, crossbow ? ArmPose::CrossbowHold : heldPose(mob), mob.gear(Mob::OffHand) ? ArmPose::Item : ArmPose::Empty);
            const float l = in.h * 0.1f + in.f * 0.5f;
            const float m = 0.08f + in.g * 0.4f;
            b("left_ear").rotation.z = -PI / 6.0f - std::cos(l * 1.2f) * m;
            b("right_ear").rotation.z = PI / 6.0f + std::cos(l) * m;
            if (zombie)
            {
                meleeZombie(b("left_arm"), b("right_arm"), mob.attackingNow(), in.swing, in.h);
            }
            else if (mob.dancing())
            {
                const float n = in.h / 60.0f;
                b("right_ear").rotation.z = PI / 6.0f + DEG * std::sin(n * 30.0f) * 10.0f;
                b("left_ear").rotation.z = -PI / 6.0f - DEG * std::cos(n * 30.0f) * 10.0f;
                b("head").pivot.x = std::sin(n * 10.0f);
                b("head").pivot.y = std::sin(n * 40.0f) + 0.4f;
                b("right_arm").rotation.z = DEG * (70.0f + std::cos(n * 40.0f) * 10.0f);
                b("left_arm").rotation.z = -b("right_arm").rotation.z;
                b("right_arm").pivot.y = std::sin(n * 40.0f) * 0.5f + 1.5f;
                b("left_arm").pivot.y = std::sin(n * 40.0f) * 0.5f + 1.5f;
                b("body").pivot.y = std::sin(n * 40.0f) * 0.35f;
            }
            else if (mob.admiring())
            {
                b("head").rotation.x = 0.5f;
                b("head").rotation.y = 0.0f;
                b("left_arm").rotation.y = 0.5f;
                b("left_arm").rotation.x = -0.9f;
            }
            else if (crossbow)
            {
                crossbowHold(b("right_arm"), b("left_arm"), b("head"));
            }
            else if (mob.attackingNow() && mob.gear(Mob::MainHand) != 0)
            {
                if (in.swing > 0.0f) meleeHeld(b("right_arm"), b("left_arm"), in.swing, in.h);
                else b("right_arm").rotation.x = -1.8f;
            }
            b("ear").visible = false;
            b("cloak").visible = false;
            const char* copies[5][2] = { { "left_pants", "left_leg" }, { "right_pants", "right_leg" }, { "left_sleeve", "left_arm" },
                                         { "right_sleeve", "right_arm" }, { "jacket", "body" } };
            for (const auto& c : copies)
                if (b.has(c[0])) b(c[0]) = b(c[1]);
            if (b.has("hat")) b("hat") = b("head");
            break;
        }
        case MobId::Enderman:
        {
            biped(b, in, ArmPose::Empty, ArmPose::Empty);
            BonePose& ra = b("right_arm");
            BonePose& la = b("left_arm");
            BonePose& rl = b("right_leg");
            BonePose& ll = b("left_leg");
            b("body").rotation.x = 0.0f;
            b("body").pivot = glm::vec3(0.0f, -14.0f, 0.0f);
            ra.rotation.x = std::clamp(ra.rotation.x * 0.5f, -0.4f, 0.4f);
            la.rotation.x = std::clamp(la.rotation.x * 0.5f, -0.4f, 0.4f);
            rl.rotation.x = std::clamp(rl.rotation.x * 0.5f, -0.4f, 0.4f);
            ll.rotation.x = std::clamp(ll.rotation.x * 0.5f, -0.4f, 0.4f);
            rl.pivot = glm::vec3(rl.pivot.x, -5.0f, 0.0f);
            ll.pivot = glm::vec3(ll.pivot.x, -5.0f, 0.0f);
            BonePose& hd = b("head");
            hd.pivot = glm::vec3(hd.pivot.x, -13.0f, 0.0f);
            if (mob.hostileNow()) hd.pivot.y -= 5.0f;
            b("hat") = hd;
            b("hat").pivot = hd.pivot;
            if (mob.hostileNow()) b("hat").pivot.y += 5.0f;
            ra.pivot = glm::vec3(-5.0f, -12.0f, 0.0f);
            la.pivot = glm::vec3(5.0f, -12.0f, 0.0f);
            break;
        }
        case MobId::Villager:
        case MobId::WanderingTrader:
            villagerLike(b, in);
            break;
        case MobId::Witch:
        {
            villagerLike(b, in);
            const float f = 0.01f * static_cast<float>(mob.serial() % 10u);
            BonePose& nose = b("nose");
            nose.pivot = glm::vec3(0.0f, -2.0f, 0.0f);
            nose.rotation = glm::vec3(std::sin(in.h * f) * 4.5f * DEG, 0.0f, std::cos(in.h * f) * 2.5f * DEG);
            break;
        }
        case MobId::Pillager:
        {
            IllagerState state = IllagerState::Neutral;
            if (holding(mob, Items::Crossbow)) state = mob.attackingNow() ? IllagerState::CrossbowHold : IllagerState::Neutral;
            else if (mob.attackingNow()) state = IllagerState::Attacking;
            illager(b, in, state, mob.gear(Mob::MainHand) == 0);
            break;
        }
        case MobId::Vindicator:
            illager(b, in, mob.attackingNow() ? IllagerState::Attacking : IllagerState::Crossed, mob.gear(Mob::MainHand) == 0);
            break;
        case MobId::Evoker:
            illager(b, in, mob.aboutToShoot() ? IllagerState::Spellcasting : IllagerState::Crossed, true);
            break;
        case MobId::Illusioner:
            illager(b, in, mob.illusioned() && mob.aboutToShoot() ? IllagerState::Spellcasting
                           : mob.attackingNow() ? IllagerState::Bow : IllagerState::Crossed, true);
            b("hat").visible = true;
            break;
        case MobId::IronGolem:
        {
            head(b, in);
            b("right_leg").rotation.x = -1.5f * wrapTri(in.f, 13.0f) * in.g;
            b("left_leg").rotation.x = 1.5f * wrapTri(in.f, 13.0f) * in.g;
            b("right_leg").rotation.y = 0.0f;
            b("left_leg").rotation.y = 0.0f;
            const float ticksLeft = mob.swingProgress() > 0.0f ? 10.0f * (1.0f - mob.swingProgress()) : 0.0f;
            if (ticksLeft > 0.0f)
            {
                b("right_arm").rotation.x = -2.0f + 1.5f * wrapTri(ticksLeft, 10.0f);
                b("left_arm").rotation.x = -2.0f + 1.5f * wrapTri(ticksLeft, 10.0f);
            }
            else
            {
                b("right_arm").rotation.x = (-0.2f + 1.5f * wrapTri(in.f, 13.0f)) * in.g;
                b("left_arm").rotation.x = (-0.2f - 1.5f * wrapTri(in.f, 13.0f)) * in.g;
            }
            break;
        }
        case MobId::SnowGolem:
        {
            head(b, in);
            BonePose& upper = b("upper_body");
            upper.rotation.y = in.i * DEG * 0.25f;
            const float s = std::sin(upper.rotation.y), c = std::cos(upper.rotation.y);
            b("left_arm").rotation.y = upper.rotation.y;
            b("right_arm").rotation.y = upper.rotation.y + PI;
            b("left_arm").pivot.x = c * 5.0f;
            b("left_arm").pivot.z = -s * 5.0f;
            b("right_arm").pivot.x = -c * 5.0f;
            b("right_arm").pivot.z = s * 5.0f;
            break;
        }
        case MobId::Blaze:
        {
            float f = in.h * PI * -0.1f;
            for (int k = 0; k < 4; ++k)
            {
                BonePose& rod = b(("part" + std::to_string(k)).c_str());
                rod.pivot = glm::vec3(std::cos(f) * 9.0f, -2.0f + std::cos((k * 2 + in.h) * 0.25f), std::sin(f) * 9.0f);
                f += 1.0f;
            }
            f = PI / 4.0f + in.h * PI * 0.03f;
            for (int k = 4; k < 8; ++k)
            {
                BonePose& rod = b(("part" + std::to_string(k)).c_str());
                rod.pivot = glm::vec3(std::cos(f) * 7.0f, 2.0f + std::cos((k * 2 + in.h) * 0.25f), std::sin(f) * 7.0f);
                f += 1.0f;
            }
            f = 0.47123894f + in.h * PI * -0.05f;
            for (int k = 8; k < 12; ++k)
            {
                BonePose& rod = b(("part" + std::to_string(k)).c_str());
                rod.pivot = glm::vec3(std::cos(f) * 5.0f, 11.0f + std::cos((k * 1.5f + in.h) * 0.5f), std::sin(f) * 5.0f);
                f += 1.0f;
            }
            head(b, in);
            break;
        }
        case MobId::Ghast:
            for (int k = 0; k < 9; ++k)
                b(("tentacle" + std::to_string(k)).c_str()).rotation.x = 0.2f * std::sin(in.h * 0.3f + k) + 0.4f;
            break;
        case MobId::Squid:
        case MobId::GlowSquid:
        {
            const float t = std::fmod(in.h * 0.12f + static_cast<float>(mob.serial() % 7u), 2.0f * PI);
            const float angle = t < PI ? std::sin((t / PI) * (t / PI) * PI) * PI * 0.25f : 0.0f;
            for (int k = 0; k < 8; ++k) b(("tentacle" + std::to_string(k)).c_str()).rotation.x = angle;
            break;
        }
        case MobId::Silverfish:
        {
            for (int k = 0; k < 7; ++k)
            {
                BonePose& seg = b(("segment" + std::to_string(k)).c_str());
                seg.rotation.y = std::cos(in.h * 0.9f + k * 0.15f * PI) * PI * 0.05f * (1 + std::abs(k - 2));
                seg.pivot.x = std::sin(in.h * 0.9f + k * 0.15f * PI) * PI * 0.2f * std::abs(k - 2);
            }
            b("layer0").rotation.y = b("segment2").rotation.y;
            b("layer1").rotation.y = b("segment4").rotation.y;
            b("layer1").pivot.x = b("segment4").pivot.x;
            b("layer2").rotation.y = b("segment1").rotation.y;
            b("layer2").pivot.x = b("segment1").pivot.x;
            break;
        }
        case MobId::Endermite:
            for (int k = 0; k < 4; ++k)
            {
                BonePose& seg = b(("segment" + std::to_string(k)).c_str());
                seg.rotation.y = std::cos(in.h * 0.9f + k * 0.15f * PI) * PI * 0.01f * (1 + std::abs(k - 2));
                seg.pivot.x = std::sin(in.h * 0.9f + k * 0.15f * PI) * PI * 0.1f * std::abs(k - 2);
            }
            break;
        case MobId::Bee:
        {
            BonePose& bone = b("bone");
            BonePose& rw = b("right_wing");
            BonePose& lw = b("left_wing");
            rw.rotation.x = 0.0f;
            b("left_antenna").rotation.x = 0.0f;
            b("right_antenna").rotation.x = 0.0f;
            bone.rotation.x = 0.0f;
            const bool resting = mob.onGround() && glm::length(mob.velocity()) < 0.01f;
            if (resting)
            {
                rw.rotation = glm::vec3(0.0f, -0.2618f, 0.0f);
                lw.rotation = glm::vec3(0.0f, 0.2618f, 0.0f);
                b("front_legs").rotation.x = 0.0f;
                b("middle_legs").rotation.x = 0.0f;
                b("back_legs").rotation.x = 0.0f;
            }
            else
            {
                const float k = in.h * 120.32113f * DEG;
                rw.rotation = glm::vec3(0.0f, 0.0f, std::cos(k) * PI * 0.15f);
                lw.rotation = glm::vec3(rw.rotation.x, rw.rotation.y, -rw.rotation.z);
                b("front_legs").rotation.x = PI / 4.0f;
                b("middle_legs").rotation.x = PI / 4.0f;
                b("back_legs").rotation.x = PI / 4.0f;
                bone.rotation = glm::vec3(0.0f);
            }
            if (!mob.hostileNow())
            {
                bone.rotation = glm::vec3(0.0f);
                if (!resting)
                {
                    const float k = std::cos(in.h * 0.18f);
                    bone.rotation.x = 0.1f + k * PI * 0.025f;
                    b("left_antenna").rotation.x = k * PI * 0.03f;
                    b("right_antenna").rotation.x = k * PI * 0.03f;
                    b("front_legs").rotation.x = -k * PI * 0.1f + PI / 8.0f;
                    b("back_legs").rotation.x = -k * PI * 0.05f + PI / 4.0f;
                    bone.pivot.y = 19.0f - std::cos(in.h * 0.18f) * 0.9f;
                }
            }
            break;
        }
        case MobId::Bat:
        {
            if (mob.roosting())
            {
                b("head").rotation.y = in.i * DEG;
                break;
            }
            const float flap = std::cos(in.h * 1.3f) * PI * 0.25f;
            b("right_wing").rotation.y = flap;
            b("left_wing").rotation.y = -flap;
            b("right_wing_tip").rotation.y = flap * 0.5f;
            b("left_wing_tip").rotation.y = -flap * 0.5f;
            b("body").rotation.x = PI / 4.0f + std::cos(in.h * 1.3f) * 0.15f;
            break;
        }
        case MobId::Parrot:
        {
            head(b, in);
            b("head").rotation.z = 0.0f;
            const bool flying = !mob.onGround() && !mob.sitting();
            b("feather").rotation.x = -0.2214f;
            b("body").rotation.x = 0.4937f;
            b("left_wing").rotation = glm::vec3(-0.6981f, -PI, 0.0f);
            b("right_wing").rotation = glm::vec3(-0.6981f, -PI, 0.0f);
            b("left_leg").rotation = glm::vec3(-0.0299f, 0.0f, 0.0f);
            b("right_leg").rotation = glm::vec3(-0.0299f, 0.0f, 0.0f);
            if (mob.sitting())
            {
                b("head").pivot.y = 17.59f;
                b("tail").rotation.x = 1.5388988f;
                b("tail").pivot.y = 22.97f;
                b("body").pivot.y = 18.4f;
                b("left_wing").rotation.z = -0.0873f;
                b("left_wing").pivot.y = 18.84f;
                b("right_wing").rotation.z = 0.0873f;
                b("right_wing").pivot.y = 18.84f;
                b("left_leg").pivot.y += 1.0f;
                b("right_leg").pivot.y += 1.0f;
                b("left_leg").rotation.x += 1.0f;
                b("right_leg").rotation.x += 1.0f;
                break;
            }
            const float flap = flying ? (std::sin(in.h * 1.4f) + 1.0f) : 0.0f;
            if (flying)
            {
                b("left_leg").rotation.x += PI * 2.0f / 9.0f;
                b("right_leg").rotation.x += PI * 2.0f / 9.0f;
            }
            else
            {
                b("left_leg").rotation.x += std::cos(in.f * 0.6662f) * 1.4f * in.g;
                b("right_leg").rotation.x += std::cos(in.f * 0.6662f + PI) * 1.4f * in.g;
            }
            const float hh = flap * 0.3f;
            b("head").pivot.y = 15.69f + hh;
            b("tail").rotation.x = 1.015f + std::cos(in.f * 0.6662f) * 0.3f * in.g;
            b("tail").pivot.y = 21.07f + hh;
            b("body").pivot.y = 16.5f + hh;
            b("left_wing").rotation.z = -0.0873f - flap;
            b("left_wing").pivot.y = 16.94f + hh;
            b("right_wing").rotation.z = 0.0873f + flap;
            b("right_wing").pivot.y = 16.94f + hh;
            b("left_leg").pivot.y = 22.0f + hh;
            b("right_leg").pivot.y = 22.0f + hh;
            break;
        }
        case MobId::Allay:
        {
            const float k = in.h * 20.0f * DEG + in.f;
            const float l = std::cos(k) * PI * 0.15f + in.g;
            const float n = in.h * 9.0f * DEG;
            const float o = std::min(in.g / 0.3f, 1.0f);
            const float p = 1.0f - o;
            head(b, in);
            b("right_wing").rotation = glm::vec3(0.43633232f * (1.0f - o), -PI / 4.0f + l, 0.0f);
            b("left_wing").rotation = glm::vec3(0.43633232f * (1.0f - o), PI / 4.0f - l, 0.0f);
            b("body").rotation.x = o * PI / 4.0f;
            b("root").pivot.y += std::cos(n) * 0.25f * p;
            const float r = 0.0f;
            b("right_arm").rotation.x = r;
            b("left_arm").rotation.x = r;
            const float t = 0.43633232f - std::cos(n + PI * 3.0f / 2.0f) * PI * 0.075f * p;
            b("left_arm").rotation.z = -t;
            b("right_arm").rotation.z = t;
            break;
        }
        case MobId::Vex:
        {
            head(b, in);
            const float k = std::cos(in.h * 5.5f * DEG) * 0.1f;
            b("right_arm").rotation.z = PI / 5.0f + k;
            b("left_arm").rotation.z = -(PI / 5.0f + k);
            b("body").rotation.x = mob.hostileNow() ? 0.0f : PI / 20.0f;
            if (mob.hostileNow() && mob.gear(Mob::MainHand) != 0)
            {
                b("right_arm").rotation.x = 3.6651914f;
                b("right_arm").rotation.y = PI / 12.0f;
                b("right_arm").rotation.z = -0.47123888f - k;
            }
            const float wing = 1.0995574f + std::cos(in.h * 45.836624f * DEG) * DEG * 16.2f;
            b("left_wing").rotation = glm::vec3(0.47123888f, wing, -0.47123888f);
            b("right_wing").rotation = glm::vec3(0.47123888f, -wing, 0.47123888f);
            break;
        }
        case MobId::Phantom:
        {
            const float k = (static_cast<float>(mob.serial() % 64u) + in.h) * 7.448451f * DEG;
            const float wing = std::cos(k) * 16.0f * DEG;
            b("left_wing_base").rotation.z = wing;
            b("left_wing_tip").rotation.z = wing;
            b("right_wing_base").rotation.z = -wing;
            b("right_wing_tip").rotation.z = -wing;
            const float tail = -(5.0f + std::cos(k * 2.0f) * 5.0f) * DEG;
            b("tail_base").rotation.x = tail;
            b("tail_tip").rotation.x = tail;
            break;
        }
        case MobId::Guardian:
        case MobId::ElderGuardian:
        {
            head(b, in);
            const float extension = mob.laserCharge() > 0.0f ? 0.3f : 0.0f;
            static const float PX[12] = { 0.0f, 0.0f, 8.0f, -8.0f, -8.0f, 8.0f, 8.0f, -8.0f, 0.0f, 0.0f, 8.0f, -8.0f };
            static const float PY[12] = { -8.0f, -8.0f, -8.0f, -8.0f, 0.0f, 0.0f, 0.0f, 0.0f, 8.0f, 8.0f, 8.0f, 8.0f };
            static const float PZ[12] = { 8.0f, -8.0f, 0.0f, 0.0f, -8.0f, -8.0f, 8.0f, 8.0f, 8.0f, -8.0f, 0.0f, 0.0f };
            for (int k = 0; k < 12; ++k)
            {
                BonePose& spike = b(("spike" + std::to_string(k)).c_str());
                const float wobble = 1.0f + std::cos(in.h * 1.5f + k) * 0.01f - extension;
                spike.pivot = glm::vec3(PX[k] * wobble, 16.0f + PY[k] * wobble, PZ[k] * wobble);
            }
            const float tailAngle = in.h * 0.15f * (1.0f + mob.limbSpeed() * 2.0f);
            b("tail0").rotation.y = std::sin(tailAngle) * PI * 0.05f;
            b("tail1").rotation.y = std::sin(tailAngle) * PI * 0.1f;
            b("tail2").rotation.y = std::sin(tailAngle) * PI * 0.15f;
            break;
        }
        case MobId::Strider:
        {
            const float g = std::min(0.25f, in.g);
            BonePose& body = b("body");
            if (!mob.ridden())
            {
                body.rotation.x = in.j * DEG;
                body.rotation.y = in.i * DEG;
            }
            body.rotation.z = 0.1f * std::sin(in.f * 1.5f) * 4.0f * g;
            body.pivot.y = 2.0f - 2.0f * std::cos(in.f * 1.5f) * 2.0f * g;
            b("left_leg").rotation.x = std::sin(in.f * 1.5f * 0.5f) * 2.0f * g;
            b("right_leg").rotation.x = std::sin(in.f * 1.5f * 0.5f + PI) * 2.0f * g;
            b("left_leg").rotation.z = PI / 18.0f * std::cos(in.f * 1.5f * 0.5f) * g;
            b("right_leg").rotation.z = PI / 18.0f * std::cos(in.f * 1.5f * 0.5f + PI) * g;
            b("left_leg").pivot.y = 8.0f + 2.0f * std::sin(in.f * 1.5f * 0.5f + PI) * 2.0f * g;
            b("right_leg").pivot.y = 8.0f + 2.0f * std::sin(in.f * 1.5f * 0.5f) * 2.0f * g;
            const float l = std::cos(in.f * 1.5f + PI) * g;
            b("right_bottom_bristle").rotation.z = -1.2217305f + l * 1.3f + 0.05f * std::sin(in.h * -0.4f);
            b("right_middle_bristle").rotation.z = -1.134464f + l * 1.2f + 0.1f * std::sin(in.h * 0.2f);
            b("right_top_bristle").rotation.z = -0.87266463f + l * 0.6f + 0.1f * std::sin(in.h * 0.4f);
            b("left_top_bristle").rotation.z = 0.87266463f + l * 0.6f + 0.1f * std::sin(in.h * 0.4f);
            b("left_middle_bristle").rotation.z = 1.134464f + l * 1.2f + 0.1f * std::sin(in.h * 0.2f);
            b("left_bottom_bristle").rotation.z = 1.2217305f + l * 1.3f + 0.05f * std::sin(in.h * -0.4f);
            break;
        }
        case MobId::Dolphin:
        {
            BonePose& body = b("body");
            body.rotation.x = in.j * DEG;
            body.rotation.y = in.i * DEG;
            if (glm::length(glm::vec2(mob.velocity().x, mob.velocity().z)) > 0.01f)
            {
                body.rotation.x += -0.05f - 0.05f * std::cos(in.h * 0.3f);
                b("tail").rotation.x = -0.1f * std::cos(in.h * 0.3f);
                b("tail_fin").rotation.x = -0.2f * std::cos(in.h * 0.3f);
            }
            break;
        }
        case MobId::Cod:
            b("tail_fin").rotation.y = -0.45f * std::sin(0.6f * in.h);
            break;
        case MobId::TropicalFish:
        case MobId::TropicalFishLarge:
            b("tail").rotation.y = -0.45f * std::sin(0.6f * in.h);
            break;
        case MobId::Salmon:
            b("body_back").rotation.y = -0.25f * std::sin(0.6f * in.h);
            break;
        case MobId::Tadpole:
            b("tail").rotation.y = -0.25f * std::sin(0.3f * in.h);
            break;
        case MobId::Pufferfish:
            b("right_blue_fin").rotation.z = -0.2f + 0.4f * std::sin(in.h * 0.2f);
            b("left_blue_fin").rotation.z = 0.2f - 0.4f * std::sin(in.h * 0.2f);
            break;
        case MobId::Axolotl:
        {
            head(b, in);
            const float swim = mob.limbSpeed();
            b("tail").rotation.y = std::sin(in.h * (swim > 0.05f ? 0.33f : 0.09f)) * (swim > 0.05f ? 0.6f : 0.1f);
            b("top_gills").rotation.x = std::sin(in.h * 0.09f) * 0.1f - 0.6f + 0.6f;
            b("left_gills").rotation.y = -0.3f + std::cos(in.h * 0.09f) * 0.1f + 0.3f;
            b("right_gills").rotation.y = 0.3f - std::cos(in.h * 0.09f) * 0.1f - 0.3f;
            const float leg = std::cos(in.f * 0.6662f) * 1.4f * in.g;
            b("right_hind_leg").rotation.x = leg;
            b("left_hind_leg").rotation.x = -leg;
            b("right_front_leg").rotation.x = -leg;
            b("left_front_leg").rotation.x = leg;
            break;
        }
        case MobId::Shulker:
        {
            const float open = mob.peek();
            const float l = (0.5f + open) * PI;
            const float m = -1.0f + std::sin(l);
            const float n = l > PI ? std::sin(in.h * 0.1f) * 0.7f : 0.0f;
            b("lid").pivot = glm::vec3(0.0f, 16.0f + std::sin(l) * 8.0f + n, 0.0f);
            b("lid").rotation.y = open > 0.3f ? m * m * m * m * PI * 0.125f : 0.0f;
            head(b, in);
            break;
        }
        case MobId::Wither:
        {
            const float k = std::cos(in.h * 0.1f);
            BonePose& rib = b("ribcage");
            rib.rotation.x = (0.065f + 0.05f * k) * PI;
            b("tail").pivot = glm::vec3(-2.0f, 6.9f + std::cos(rib.rotation.x) * 10.0f, -0.5f + std::sin(rib.rotation.x) * 10.0f);
            b("tail").rotation.x = (0.265f + 0.1f * k) * PI;
            b("center_head").rotation.y = in.i * DEG;
            b("center_head").rotation.x = in.j * DEG;
            b("right_head").rotation.y = in.i * DEG * 0.8f;
            b("left_head").rotation.y = in.i * DEG * 0.8f;
            break;
        }
        case MobId::Warden:
        {
            head(b, in);
            const float fl = std::min(0.5f, 3.0f * in.g);
            const float gg = in.f * 0.8662f;
            const float hc = std::cos(gg), hs = std::sin(gg);
            const float jj = std::min(0.35f, fl);
            b("head").rotation.z += 0.3f * hs * fl;
            b("head").rotation.x += 1.2f * std::cos(gg + PI / 2.0f) * jj;
            b("body").rotation.z = 0.1f * hs * fl;
            b("body").rotation.x = 1.0f * hc * jj;
            b("left_leg").rotation.x = 1.0f * hc * fl;
            b("right_leg").rotation.x = 1.0f * std::cos(gg + PI) * fl;
            b("left_arm").rotation.x = -(0.8f * hc * fl);
            b("left_arm").rotation.z = 0.0f;
            b("right_arm").rotation.x = -(0.8f * hs * fl);
            b("right_arm").rotation.z = 0.0f;
            const float t = in.h * 0.1f;
            b("head").rotation.z += 0.06f * std::cos(t);
            b("head").rotation.x += 0.06f * std::sin(t);
            b("body").rotation.z += 0.025f * std::sin(t);
            b("body").rotation.x += 0.025f * std::cos(t);
            break;
        }
        case MobId::Frog:
        {
            const float g = std::min(in.g * 2.5f, 1.0f);
            const float cycle = std::fmod(in.f * 1.5f * 50.0f / 1000.0f, 1.25f) / 1.25f * 2.0f * PI;
            b("left_hind_leg").rotation.x = std::sin(cycle) * 0.6f * g;
            b("right_hind_leg").rotation.x = -std::sin(cycle) * 0.6f * g;
            b("left_arm").rotation.x = -std::sin(cycle) * 0.5f * g;
            b("right_arm").rotation.x = std::sin(cycle) * 0.5f * g;
            b("croaking_body").visible = false;
            b("tongue").visible = false;
            break;
        }
        case MobId::Breeze:
        {
            const float k = in.h * PI * -0.1f;
            b("wind_top").pivot.x = std::cos(k) * 0.6f;
            b("wind_top").pivot.z = std::sin(k) * 0.6f;
            b("wind_mid").pivot.x = std::sin(k) * 0.5f * 0.8f;
            b("wind_mid").pivot.z = std::cos(k) * 0.8f;
            b("wind_bottom").pivot.x = std::cos(k) * -0.25f;
            b("wind_bottom").pivot.z = std::sin(k) * -0.25f;
            b("head").pivot.y = 4.0f + std::cos(k) / 4.0f;
            b("rods").rotation.y = in.h * PI * 0.1f;
            break;
        }
        case MobId::Slime:
        case MobId::SlimeSmall:
        case MobId::MagmaCube:
            break;
        default:
            break;
    }
}
