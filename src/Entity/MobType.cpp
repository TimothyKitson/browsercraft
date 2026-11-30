#include "MobType.h"
#include "Game/Explosion.h"
#include "Game/Items.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace
{
    constexpr float HALF_PI = 1.5707964f;

    // The splay and droop of a spider's legs, straight out of the vanilla
    // model.
    constexpr float LEG_WIDE = 0.7853982f;
    constexpr float LEG_NARROW = 0.5811946f;
    constexpr float LEG_TURN = 0.3926991f;

    constexpr uint32_t rgb(uint8_t r, uint8_t g, uint8_t b)
    {
        return 0xFF000000u | (static_cast<uint32_t>(b) << 16) |
               (static_cast<uint32_t>(g) << 8) | r;
    }

    // A box copied out of a vanilla model, in Mojang's own numbers: the
    // texture offset and size of its addBox, the corner that box starts
    // at, and the offset its part is posed at.
    //
    // Mojang's axes run the other way from ours and their origin sits at
    // the top of a two-block figure, so (x, y, z) becomes (-x, 24 - y, -z)
    // and a box's minimum corner becomes its maximum. Doing that here, in
    // one place, is what lets the rest of the table be transcribed from
    // the vanilla models without a second thought.
    // Mojang measures a model downwards from a plane the renderer puts
    // somewhere above the entity's feet, and for a mob that plane is at
    // twenty-four sixteenths. A cart is not a mob and is drawn from a
    // lower one, so the base is a parameter rather than a constant.
    constexpr int MOB_BASE = 24;
    constexpr int CART_BASE = 5;
    constexpr int BOAT_BASE = 6;

    MobBox mc(Part part, int u, int v, int w, int h, int d,
              int bx, int by, int bz, int px, int py, int pz, int base = MOB_BASE)
    {
        MobBox box;
        box.part = part;
        box.size = glm::ivec3(w, h, d);
        box.origin = glm::ivec3(-(bx + px + w), base - (by + py + h), -(bz + pz + d));
        box.pivot = glm::vec3(-px, base - py, -pz);
        box.u = u;
        box.v = v;
        return box;
    }

    // Mojang's cubes can be grown a little past their own size, which
    // is how a robe sits outside the body it covers.
    MobBox inflated(MobBox box, float by)
    {
        box.inflate = by;
        return box;
    }

    MobBox mirrored(MobBox box)
    {
        box.mirror = true;
        return box;
    }

    MobBox turned(MobBox box, float pitch, float yaw = 0.0f, float roll = 0.0f)
    {
        box.pitch = pitch;
        box.yaw = yaw;
        box.roll = roll;
        return box;
    }

    MobBox over(MobBox box, float inflate)
    {
        box.inflate = inflate;
        box.layer = 1;
        return box;
    }

    // The four corners a quadruped stands on. Mojang gives each leg the
    // same box and moves it about, so this does too.
    void addLegs(std::vector<MobBox>& out, int u, int v, int w, int h, int d,
                 int bx, int by, int bz, int spread, int backZ, int frontZ)
    {
        out.push_back(mc(Part::LegBackRight,  u, v, w, h, d, bx, by, bz, -spread, 24 - h, backZ));
        out.push_back(mc(Part::LegBackLeft,   u, v, w, h, d, bx, by, bz,  spread, 24 - h, backZ));
        out.push_back(mc(Part::LegFrontRight, u, v, w, h, d, bx, by, bz, -spread, 24 - h, frontZ));
        out.push_back(mc(Part::LegFrontLeft,  u, v, w, h, d, bx, by, bz,  spread, 24 - h, frontZ));
    }

    // One of a spider's eight. The right side is drawn on the sheet and
    // the left mirrors it, and each pair sits at its own angle so the
    // legs fan out instead of sticking straight through each other.
    void addSpiderLeg(std::vector<MobBox>& out, Part part, int z, float droop, float turn)
    {
        out.push_back(turned(mc(part, 18, 0, 16, 2, 2, -15, -1, -1, -4, 15, z),
                             0.0f, turn, -droop));
        out.push_back(turned(mirrored(mc(part, 18, 0, 16, 2, 2, -1, -1, -1, 4, 15, z)),
                             0.0f, -turn, droop));
    }


    Part partForBone(const std::string& name)
    {
        auto has = [&](const char* word) { return name.find(word) != std::string::npos; };
        if (name == "lid") return Part::Lid;
        if (name == "cube") return Part::Shell;
        if (has("wing")) return has("left") ? Part::WingLeft : Part::WingRight;
        if (has("head") || has("jaw") || has("nose") || has("ear") || has("beak") || has("wattle") || has("horn") ||
            has("mouth") || has("eye") || has("snout") || has("antenna") || has("hat") || has("tongue") || has("skull"))
            return Part::Head;
        if (name == "right_front_leg" || name == "right_arm") return Part::LegFrontRight;
        if (name == "left_front_leg" || name == "left_arm") return Part::LegFrontLeft;
        if (name == "right_hind_leg" || name == "right_leg") return Part::LegBackRight;
        if (name == "left_hind_leg" || name == "left_leg") return Part::LegBackLeft;
        return Part::Body;
    }

    void useRig(MobType& t, const char* layer, const char* overlay = nullptr, float scale = 1.0f)
    {
        MobRig rig;
        if (!rig.add(layer, 0)) return;
        if (overlay) rig.add(overlay, 1);
        t.rig = rig;
        t.rigScale = scale;
        t.sheetWidth = rig.textureWidth[0];
        t.sheetHeight = rig.textureHeight[0];
        t.model.clear();
        RigPose pose(t.rig);
        pose.finish();
        for (size_t i = 0; i < t.rig.bones.size(); ++i)
        {
            const RigBone& bone = t.rig.bones[i];
            const glm::mat4 m = pose.matrix(static_cast<int>(i));
            for (const RigCuboid& c : bone.cuboids)
            {
                MobBox box;
                box.part = partForBone(bone.name);
                box.size = glm::ivec3(static_cast<int>(std::lround(c.size.x)), static_cast<int>(std::lround(c.size.y)),
                                      static_cast<int>(std::lround(c.size.z)));
                const glm::vec3 centre = glm::vec3(m * glm::vec4(c.from + c.size * 0.5f, 1.0f));
                const glm::vec3 engine(-centre.x, 24.0f - centre.y, -centre.z);
                box.origin = glm::ivec3(glm::round(engine - glm::vec3(box.size) * 0.5f));
                box.pivot = engine;
                box.u = static_cast<int>(c.u);
                box.v = static_cast<int>(c.v);
                box.mirror = c.mirror;
                box.inflate = c.grow.x;
                box.layer = bone.layer;
                t.model.push_back(box);
            }
        }
    }

    void attachRigs(std::vector<MobType>& table)
    {
        struct Use { MobId id; const char* layer; const char* overlay; float scale; };
        static const Use USES[] = {
            { MobId::Sheep, "SHEEP", "SHEEP_FUR", 1.0f },
            { MobId::Pig, "PIG", nullptr, 1.0f },
            { MobId::Cow, "COW", nullptr, 1.0f },
            { MobId::Mooshroom, "MOOSHROOM", nullptr, 1.0f },
            { MobId::Chicken, "CHICKEN", nullptr, 1.0f },
            { MobId::Zombie, "ZOMBIE", nullptr, 1.0f },
            { MobId::Husk, "HUSK", nullptr, 1.0625f },
            { MobId::Drowned, "DROWNED", "DROWNED_OUTER", 1.0f },
            { MobId::Giant, "GIANT", nullptr, 6.0f },
            { MobId::Skeleton, "SKELETON", nullptr, 1.0f },
            { MobId::Stray, "STRAY", "STRAY_OUTER", 1.0f },
            { MobId::Bogged, "BOGGED", "BOGGED_OUTER", 1.0f },
            { MobId::WitherSkeleton, "WITHER_SKELETON", nullptr, 1.2f },
            { MobId::Creeper, "CREEPER", nullptr, 1.0f },
            { MobId::Spider, "SPIDER", nullptr, 1.0f },
            { MobId::CaveSpider, "CAVE_SPIDER", nullptr, 0.7f },
            { MobId::Enderman, "ENDERMAN", nullptr, 1.0f },
            { MobId::ZombiePigman, "ZOMBIFIED_PIGLIN", nullptr, 1.0f },
            { MobId::Piglin, "PIGLIN", nullptr, 1.0f },
            { MobId::PiglinBrute, "PIGLIN_BRUTE", nullptr, 1.0f },
            { MobId::Villager, "VILLAGER", nullptr, 0.9375f },
            { MobId::WanderingTrader, "WANDERING_TRADER", nullptr, 0.9375f },
            { MobId::ZombieVillager, "ZOMBIE_VILLAGER", nullptr, 1.0f },
            { MobId::Witch, "WITCH", nullptr, 0.9375f },
            { MobId::Pillager, "PILLAGER", nullptr, 0.9375f },
            { MobId::Vindicator, "VINDICATOR", nullptr, 0.9375f },
            { MobId::Evoker, "EVOKER", nullptr, 0.9375f },
            { MobId::Illusioner, "ILLUSIONER", nullptr, 0.9375f },
            { MobId::Wolf, "WOLF", nullptr, 1.0f },
            { MobId::Cat, "CAT", nullptr, 0.8f },
            { MobId::Ocelot, "OCELOT", nullptr, 1.0f },
            { MobId::Horse, "HORSE", nullptr, 1.1f },
            { MobId::Donkey, "DONKEY", nullptr, 0.87f },
            { MobId::Mule, "MULE", nullptr, 0.92f },
            { MobId::SkeletonHorse, "SKELETON_HORSE", nullptr, 1.0f },
            { MobId::ZombieHorse, "ZOMBIE_HORSE", nullptr, 1.0f },
            { MobId::IronGolem, "IRON_GOLEM", nullptr, 1.0f },
            { MobId::SnowGolem, "SNOW_GOLEM", nullptr, 1.0f },
            { MobId::Blaze, "BLAZE", nullptr, 1.0f },
            { MobId::MagmaCube, "MAGMA_CUBE", nullptr, 2.0f },
            { MobId::Slime, "SLIME", "SLIME_OUTER", 2.0f },
            { MobId::SlimeSmall, "SLIME", "SLIME_OUTER", 2.0f },
            { MobId::Breeze, "BREEZE", nullptr, 1.0f },
            { MobId::Guardian, "GUARDIAN", nullptr, 1.0f },
            { MobId::ElderGuardian, "ELDER_GUARDIAN", nullptr, 2.35f },
            { MobId::Warden, "WARDEN", nullptr, 1.0f },
            { MobId::Shulker, "SHULKER", nullptr, 1.0f },
            { MobId::Squid, "SQUID", nullptr, 1.0f },
            { MobId::GlowSquid, "GLOW_SQUID", nullptr, 1.0f },
            { MobId::Ghast, "GHAST", nullptr, 4.5f },
            { MobId::Frog, "FROG", nullptr, 1.0f },
            { MobId::Ravager, "RAVAGER", nullptr, 1.0f },
            { MobId::Bat, "BAT", nullptr, 1.0f },
            { MobId::Silverfish, "SILVERFISH", nullptr, 1.0f },
            { MobId::Endermite, "ENDERMITE", nullptr, 1.0f },
            { MobId::Hoglin, "HOGLIN", nullptr, 1.0f },
            { MobId::Zoglin, "ZOGLIN", nullptr, 1.0f },
            { MobId::Strider, "STRIDER", nullptr, 1.0f },
            { MobId::Cod, "COD", nullptr, 1.0f },
            { MobId::Salmon, "SALMON", nullptr, 1.0f },
            { MobId::Pufferfish, "PUFFERFISH_BIG", nullptr, 1.0f },
            { MobId::Dolphin, "DOLPHIN", nullptr, 1.0f },
            { MobId::Turtle, "TURTLE", nullptr, 1.0f },
            { MobId::Axolotl, "AXOLOTL", nullptr, 1.0f },
            { MobId::TropicalFish, "TROPICAL_FISH_SMALL", nullptr, 1.0f },
            { MobId::TropicalFishLarge, "TROPICAL_FISH_LARGE", nullptr, 1.0f },
            { MobId::Tadpole, "TADPOLE", nullptr, 1.0f },
            { MobId::Rabbit, "RABBIT", nullptr, 1.0f },
            { MobId::Fox, "FOX", nullptr, 1.0f },
            { MobId::Goat, "GOAT", nullptr, 1.0f },
            { MobId::Panda, "PANDA", nullptr, 1.0f },
            { MobId::Bee, "BEE", nullptr, 1.0f },
            { MobId::Llama, "LLAMA", nullptr, 1.0f },
            { MobId::TraderLlama, "TRADER_LLAMA", nullptr, 1.0f },
            { MobId::PolarBear, "POLAR_BEAR", nullptr, 1.2f },
            { MobId::Camel, "CAMEL", nullptr, 1.0f },
            { MobId::Parrot, "PARROT", nullptr, 1.0f },
            { MobId::Allay, "ALLAY", nullptr, 1.0f },
            { MobId::Sniffer, "SNIFFER", nullptr, 1.0f },
            { MobId::Armadillo, "ARMADILLO", nullptr, 1.0f },
            { MobId::Phantom, "PHANTOM", nullptr, 1.0f },
            { MobId::Vex, "VEX", nullptr, 1.0f },
            { MobId::Wither, "WITHER", nullptr, 2.0f },
        };
        for (const Use& use : USES)
            useRig(table[static_cast<size_t>(use.id)], use.layer, use.overlay, use.scale);
    }

    std::vector<MobType> buildTable()
    {
        std::vector<MobType> table(static_cast<size_t>(MobId::Count));

        {
            MobType& t = table[static_cast<size_t>(MobId::Sheep)];
            t.id = MobId::Sheep;
            t.experience = 2;
            t.voice = Sound::MobSheepSay;
            t.hurtVoice = Sound::MobSheepHurt;
            t.deathVoice = Sound::MobSheepDeath;
            t.breedingFood = Items::Wheat;
            t.name = "Sheep";
            t.texture = "sheep";
            t.overlay = "sheep_fur";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 8;
            t.width = 0.9f;
            t.height = 1.3f;
            t.walkSpeed = 1.8f;
            t.drop = Items::RawMutton;
            t.dropCount = 1;
            t.secondDrop = Blocks::Wool;
            t.secondDropCount = 1;
            t.bodyColour = rgb(228, 228, 222);
            t.headColour = rgb(222, 212, 198);
            t.model.push_back(mc(Part::Head, 0, 0, 6, 6, 8, -3, -4, -6, 0, 6, -8));
            t.model.push_back(turned(mc(Part::Body, 28, 8, 8, 16, 6, -4, -10, -6, 0, 5, 2), HALF_PI));
            addLegs(t.model, 0, 16, 4, 12, 4, -2, 0, -2, 3, 7, -5);

            // The wool, which is the whole of what a sheep looks like.
            // It is a second sheet over the first, sitting just outside
            // the hide, exactly as Mojang draws it.
            t.model.push_back(over(mc(Part::Head, 0, 0, 6, 6, 6, -3, -4, -4, 0, 6, -8), 0.6f));
            t.model.push_back(over(turned(mc(Part::Body, 28, 8, 8, 16, 6, -4, -10, -6, 0, 5, 2),
                                          HALF_PI), 1.75f));
            std::vector<MobBox> woolLegs;
            addLegs(woolLegs, 0, 16, 4, 6, 4, -2, 0, -2, 3, 7, -5);
            for (MobBox& leg : woolLegs)
            {
                // The wool stops at the knee, so its legs are posed from
                // the hip of the longer ones underneath.
                leg.origin.y = 6;
                leg.pivot.y = 12.0f;
                t.model.push_back(over(leg, 0.5f));
            }
        }
        {
            MobType& t = table[static_cast<size_t>(MobId::Pig)];
            t.id = MobId::Pig;
            t.experience = 2;
            t.voice = Sound::MobPigSay;
            t.hurtVoice = Sound::MobPigHurt;
            t.deathVoice = Sound::MobPigDeath;
            t.breedingFood = Items::Wheat;
            t.name = "Pig";
            t.texture = "pig";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 10;
            t.width = 0.9f;
            t.height = 0.9f;
            t.walkSpeed = 2.0f;
            t.voicePitch = 1.25f;
            t.drop = Items::RawPorkchop;
            t.dropCount = 2;
            t.rideable = true;
            t.saddleRide = true;
            t.saddleHeight = 0.62f;
            t.bodyColour = rgb(238, 145, 145);
            t.headColour = rgb(238, 145, 145);
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -4, -8, 0, 12, -6));
            t.model.push_back(mc(Part::Head, 16, 16, 4, 3, 1, -2, 0, -9, 0, 12, -6));
            t.model.push_back(turned(mc(Part::Body, 28, 8, 10, 16, 8, -5, -10, -7, 0, 11, 2), HALF_PI));
            addLegs(t.model, 0, 16, 4, 6, 4, -2, 0, -2, 3, 7, -5);
        }
        {
            MobType& t = table[static_cast<size_t>(MobId::Cow)];
            t.id = MobId::Cow;
            t.experience = 2;
            t.voice = Sound::MobCowSay;
            t.hurtVoice = Sound::MobCowHurt;
            t.deathVoice = Sound::MobCowDeath;
            t.breedingFood = Items::Wheat;
            t.name = "Cow";
            t.texture = "cow";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 10;
            t.width = 0.9f;
            t.height = 1.4f;
            t.walkSpeed = 1.8f;
            t.voicePitch = 0.7f;
            t.drop = Items::RawBeef;
            t.dropCount = 2;
            t.secondDrop = Items::Leather;
            t.secondDropCount = 1;
            t.bodyColour = rgb(74, 54, 42);
            t.headColour = rgb(60, 44, 36);
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 6, -4, -4, -6, 0, 4, -8));
            t.model.push_back(mc(Part::Head, 22, 0, 1, 3, 1, -5, -5, -4, 0, 4, -8));
            t.model.push_back(mc(Part::Head, 22, 0, 1, 3, 1, 4, -5, -4, 0, 4, -8));
            t.model.push_back(turned(mc(Part::Body, 18, 4, 12, 18, 10, -6, -10, -7, 0, 5, 2), HALF_PI));
            t.model.push_back(turned(mc(Part::Body, 52, 0, 4, 6, 1, -2, 2, -8, 0, 5, 2), HALF_PI));
            addLegs(t.model, 0, 16, 4, 12, 4, -2, 0, -2, 3, 7, -5);
        }
        {
            MobType& t = table[static_cast<size_t>(MobId::Chicken)];
            t.id = MobId::Chicken;
            t.experience = 2;
            t.voice = Sound::MobChickenSay;
            t.hurtVoice = Sound::MobChickenHurt;
            t.deathVoice = Sound::MobChickenDeath;
            t.breedingFood = Items::Wheat;
            t.name = "Chicken";
            t.texture = "chicken";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 4;
            t.width = 0.4f;
            t.height = 0.7f;
            t.walkSpeed = 1.5f;
            t.drop = Items::RawChicken;
            t.dropCount = 1;
            t.secondDrop = Items::Feather;
            t.secondDropCount = 1;
            t.bodyColour = rgb(234, 234, 230);
            t.headColour = rgb(234, 234, 230);
            t.eyeColour = rgb(190, 60, 40);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(216, 136, 136);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(242, 240, 236);
            t.model.push_back(mc(Part::Head, 0, 0, 4, 6, 3, -2, -6, -2, 0, 15, -4));
            t.model.push_back(mc(Part::Head, 14, 0, 4, 2, 2, -2, -4, -4, 0, 15, -4));
            t.model.push_back(mc(Part::Head, 14, 4, 2, 2, 2, -1, -2, -3, 0, 15, -4));
            t.model.push_back(turned(mc(Part::Body, 0, 9, 6, 8, 6, -3, -4, -3, 0, 16, 0), HALF_PI));
            t.model.push_back(mc(Part::LegBackRight, 26, 0, 3, 5, 3, -1, 0, -3, -2, 19, 1));
            t.model.push_back(mirrored(mc(Part::LegBackLeft, 26, 0, 3, 5, 3, -1, 0, -3, 2, 19, 1)));
            t.model.push_back(mc(Part::WingRight, 24, 13, 1, 4, 6, 0, 0, -3, -4, 13, 0));
            t.model.push_back(mirrored(mc(Part::WingLeft, 24, 13, 1, 4, 6, -1, 0, -3, 4, 13, 0)));
        }
        {
            MobType& t = table[static_cast<size_t>(MobId::Zombie)];
            t.drop = Items::RottenFlesh;
            t.dropCount = 1;
            t.id = MobId::Zombie;
            t.experience = 5;
            t.voice = Sound::MobZombieSay;
            t.hurtVoice = Sound::MobZombieHurt;
            t.deathVoice = Sound::MobZombieDeath;
            t.name = "Zombie";
            t.texture = "zombie";
            // The file is twice as tall as it needs to be and the bottom
            // half is empty, which is how Mojang ships it.
            t.sheetHeight = 64;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.width = 0.6f;
            t.height = 1.95f;
            t.walkSpeed = 1.9f;
            t.burnsInSunlight = true;
            t.attackDamage = 3;
            t.bodyColour = rgb(58, 92, 132);
            t.headColour = rgb(88, 132, 72);
            t.eyeColour = rgb(24, 32, 24);
            // A biped: the arms are filed as the front pair of legs, so
            // they swing with the opposite leg the way an animal's do.
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(mirrored(mc(Part::LegFrontLeft, 40, 16, 4, 12, 4, -1, -2, -2, 5, 2, 0)));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mirrored(mc(Part::LegBackLeft, 0, 16, 4, 12, 4, -2, 0, -2, 2, 12, 0)));
        }
        {
            // A shell bolted to a wall. It does not walk, it does not
            // chase, and it shoots at whatever comes into the room --
            // which is what makes an End city a place you clear rather
            // than a place you walk through.
            MobType& t = table[static_cast<size_t>(MobId::Shulker)];
            t.id = MobId::Shulker;
            t.experience = 5;
            t.voice = Sound::MobShulkerSay;
            t.hurtVoice = Sound::MobShulkerHurt;
            t.deathVoice = Sound::MobShulkerDeath;
            t.name = "Shulker";
            t.texture = "shulker";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 1.0000f;
            t.height = 1.0000f;
            t.dimension = Dimension::End;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 30;
            t.walkSpeed = 0.0f;
            t.stationary = true;
            t.limbSwing = 0.0f;

            // Its bullet. Slow, and it comes at you across a room
            // rather than down a corridor.
            t.shootsBullet = true;
            t.arrowDamage = 4;
            t.arrowRange = 16.0f;
            t.arrowInterval = 2.4f;

            t.drop = Items::ShulkerShell;
            t.dropCount = 1;

            t.bodyColour = rgb(150, 110, 150);
            t.headColour = rgb(214, 190, 214);
            t.eyeColour = rgb(60, 40, 64);

            // A box with a lid on it. The lid is its own part: it is
            // the one thing on a shulker that moves, and it moves by
            // rising off the base rather than by swinging.
            t.model.push_back(mc(Part::Lid, 0, 0, 16, 12, 16, -8, -16, -8, 0, 24, 0));
            t.model.push_back(mc(Part::Body, 0, 28, 16, 8, 16, -8, -8, -8, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 0, 52, 6, 6, 6, -3, 0, -3, 0, 12, 0));

        }
        {
            // A zombie that went into the water and did not come out.
            // Everything about it is the zombie's but the colour and
            // what it is carrying.
            MobType& t = table[static_cast<size_t>(MobId::Drowned)];
            t.burnsInSunlight = true;
            t.drop = Items::RottenFlesh;
            t.dropCount = 1;
            t.id = MobId::Drowned;
            t.experience = 5;
            t.voice = Sound::MobDrownedSay;
            t.hurtVoice = Sound::MobDrownedHurt;
            t.deathVoice = Sound::MobDrownedDeath;
            t.name = "Drowned";
            t.texture = "drowned";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6154f;
            t.height = 2.0000f;
            t.modelScale = 0.9750f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.walkSpeed = 1.7f;
            t.aquatic = true;
            t.attackDamage = 3;

            // It does not burn: it is standing in water, and a mob
            // that caught fire in the sea would be the one thing in
            // the game nobody could take seriously.
            t.burnsInSunlight = false;

            t.bodyColour = rgb(44, 96, 104);
            t.headColour = rgb(62, 128, 118);
            t.eyeColour = rgb(140, 200, 190);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(44, 96, 86);

            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 0, 0));
            t.model.push_back(mc(Part::LegFrontRight, 0, 16, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 40, 16, 4, 12, 4, -1, -2, -2, 5, 2, 0));
            t.model.push_back(mc(Part::LegBackRight, 16, 48, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mc(Part::LegBackLeft, 32, 48, 4, 12, 4, -2, 0, -2, 2, 12, 0));

        }
        {
            // The frog. It does nothing to anybody and is only in the
            // game for one reason: it eats a magma cube, and a
            // froglight is what is left.
            MobType& t = table[static_cast<size_t>(MobId::Frog)];
            t.id = MobId::Frog;
            t.experience = 1;
            t.voice = Sound::MobFrogSay;
            t.hurtVoice = Sound::MobFrogHurt;
            t.deathVoice = Sound::MobFrogDeath;
            t.name = "Frog";
            t.texture = "frog";
            t.sheetWidth = 48;
            t.sheetHeight = 48;
            t.width = 0.5625f;
            t.height = 0.5625f;
            t.modelScale = 0.8889f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 10;
            t.walkSpeed = 1.6f;
            t.limbSwing = 0.6f;

            // Magma cream, which is what a magma cube leaves. A frog
            // following the thing its dinner is made of is as close
            // as this gets to Minecraft leading one on a slimeball.
            t.breedingFood = Items::Slimeball;

            t.bodyColour = rgb(140, 170, 92);
            t.headColour = rgb(164, 196, 108);
            t.eyeColour = rgb(226, 150, 60);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(96, 128, 60);

            // A body with a head on the front of it and four stubby
            // legs: eight pixels tall in all, which is half a block.

            t.model.push_back(mc(Part::Body, 3, 1, 7, 3, 9, -4, -2, -8, 0, 21, 4));
            t.model.push_back(mc(Part::Body, 23, 22, 7, 1, 9, -4, -1, -8, 0, 21, 4));
            t.model.push_back(mc(Part::Head, 23, 13, 7, 1, 9, -4, -1, -7, 0, 19, 3));
            t.model.push_back(mc(Part::Head, 0, 13, 7, 3, 9, -4, -2, -7, 0, 19, 3));
            t.model.push_back(mc(Part::Head, 0, 0, 3, 2, 3, -2, -1, -2, -2, 16, -2));
            t.model.push_back(mc(Part::Head, 0, 5, 3, 2, 3, -2, -1, -2, 2, 16, -2));
            t.model.push_back(inflated(mc(Part::Body, 26, 5, 7, 2, 3, -4, 0, -3, 0, 20, -1), -0.100f));
            t.model.push_back(mc(Part::Body, 17, 13, 4, 1, 7, -2, 0, -7, 0, 20, 5));
            t.model.push_back(mc(Part::LegFrontLeft, 0, 32, 2, 3, 3, -1, 0, -1, 4, 20, -2));
            t.model.push_back(mc(Part::LegFrontLeft, 18, 40, 8, 1, 8, -4, 3, -5, 4, 20, -2));
            t.model.push_back(mc(Part::LegFrontRight, 0, 38, 2, 3, 3, -1, 0, -1, -4, 20, -2));
            t.model.push_back(mc(Part::LegFrontRight, 2, 40, 8, 1, 8, -4, 3, -5, -4, 20, -2));
            t.model.push_back(mc(Part::LegBackLeft, 14, 25, 3, 3, 4, -1, 0, -2, 4, 20, 4));
            t.model.push_back(mc(Part::LegBackLeft, 2, 32, 8, 1, 8, -2, 3, -4, 4, 20, 4));
            t.model.push_back(mc(Part::LegBackRight, 0, 25, 3, 3, 4, -2, 0, -2, -4, 20, 4));
            t.model.push_back(mc(Part::LegBackRight, 18, 32, 8, 1, 8, -6, 3, -4, -4, 20, 4));

        }
        {
            // The squid. It swims about and does nothing at all, which
            // is the point: an ocean with nothing alive in it reads as
            // a texture rather than a place.
            MobType& t = table[static_cast<size_t>(MobId::Squid)];
            t.id = MobId::Squid;
            t.experience = 1;
            t.voice = Sound::MobSquidSay;
            t.hurtVoice = Sound::MobSquidHurt;
            t.deathVoice = Sound::MobSquidDeath;
            t.name = "Squid";
            t.texture = "squid";
            t.packSheet = "squid/squid.png";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 2.0625f;
            t.height = 2.0625f;
            t.modelScale = 0.3879f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 10;
            t.walkSpeed = 1.2f;
            t.limbSwing = 0.4f;
            t.aquatic = true;

            // It swims rather than bobs: held off the sea bed the way
            // a guardian is, not held at the waterline the way a boat
            // is. A squid lying on the surface is a dead squid.
            t.hoverHeight = 1.6f;

            t.drop = Items::InkSac;
            t.dropCount = 1;

            t.bodyColour = rgb(44, 70, 92);
            t.headColour = rgb(58, 88, 112);
            t.eyeColour = rgb(22, 30, 40);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(30, 50, 68);

            // A bell with four arms under it, which is the whole of
            // what a squid looks like from any angle.

            t.model.push_back(mc(Part::Body, 0, 0, 12, 16, 12, -6, -8, -6, 0, -1, 0));
            t.model.push_back(turned(mc(Part::LegFrontLeft, 48, 0, 2, 18, 2, -1, 0, -1, 5, 6, 0), 0.0000f, -1.5708f, 0.0000f));
            t.model.push_back(turned(mc(Part::LegBackLeft, 48, 0, 2, 18, 2, -1, 0, -1, 4, 6, 4), 0.0000f, -0.7854f, 0.0000f));
            t.model.push_back(mc(Part::LegBackRight, 48, 0, 2, 18, 2, -1, 0, -1, 0, 6, 5));
            t.model.push_back(turned(mc(Part::LegBackRight, 48, 0, 2, 18, 2, -1, 0, -1, -4, 6, 4), 0.0000f, 0.7854f, 0.0000f));
            t.model.push_back(turned(mc(Part::LegFrontRight, 48, 0, 2, 18, 2, -1, 0, -1, -5, 6, 0), 0.0000f, 1.5708f, 0.0000f));
            t.model.push_back(turned(mc(Part::LegFrontRight, 48, 0, 2, 18, 2, -1, 0, -1, -4, 6, -4), 0.0000f, 2.3562f, 0.0000f));
            t.model.push_back(turned(mc(Part::LegFrontRight, 48, 0, 2, 18, 2, -1, 0, -1, 0, 6, -5), 0.0000f, 3.1416f, 0.0000f));
            t.model.push_back(turned(mc(Part::LegFrontLeft, 48, 0, 2, 18, 2, -1, 0, -1, 4, 6, -4), 0.0000f, 3.9270f, 0.0000f));

        }
        {
            // The ghast. It hangs in the air, it is enormous, and it
            // shoots from further off than anything else in the game.
            // A Nether with nothing above the floor is a corridor.
            MobType& t = table[static_cast<size_t>(MobId::Ghast)];
            t.id = MobId::Ghast;
            t.experience = 5;
            t.voice = Sound::MobGhastSay;
            t.hurtVoice = Sound::MobGhastHurt;
            t.deathVoice = Sound::MobGhastDeath;
            t.name = "Ghast";
            t.texture = "ghast";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.dimension = Dimension::Nether;
            t.spawnClass = SpawnClass::Hostile;

            // Ten half-hearts and an enormous target: Minecraft's
            // ghast dies to almost anything that reaches it, and
            // reaching it is the whole of the fight.
            t.maxHealth = 10;
            t.width = 3.0f;
            t.height = 3.0f;
            t.walkSpeed = 1.4f;
            t.limbSwing = 0.3f;
            t.hoverHeight = 7.0f;
            t.fireproof = true;

            // Drawn twice the size the boxes say, like the dragon: a
            // ghast at box size is a balloon, and the whole of the
            // thing is that it fills the sky.
            t.modelScale = 2.0f;

            t.shootsFire = true;
            t.arrowDamage = 6;
            t.arrowRange = 28.0f;
            t.arrowInterval = 3.2f;

            t.drop = Items::GhastTear;
            t.dropCount = 1;
            t.secondDrop = Items::Gunpowder;
            t.secondDropCount = 1;

            t.bodyColour = rgb(228, 228, 228);
            t.headColour = rgb(240, 240, 240);
            t.eyeColour = rgb(40, 20, 30);

            // A box with tentacles under it. Nine in Minecraft; four
            // here, because the other five are behind the first four
            // from every angle anybody sees one from.
            t.model.push_back(mc(Part::Body, 0, 0, 16, 16, 16, -8, -8, -8, 0, 0, 0));
            t.model.push_back(mc(Part::LegFrontRight, 0, 34, 2, 16, 2, 4, 8, 4, 0, 0, 0));
            t.model.push_back(mirrored(mc(Part::LegFrontLeft, 0, 34, 2, 16, 2, -6, 8, 4, 0, 0, 0)));
            t.model.push_back(mc(Part::LegBackRight, 0, 34, 2, 16, 2, 4, 8, -6, 0, 0, 0));
            t.model.push_back(mirrored(mc(Part::LegBackLeft, 0, 34, 2, 16, 2, -6, 8, -6, 0, 0, 0)));
        }
        {
            MobType& t = table[static_cast<size_t>(MobId::Skeleton)];
            t.id = MobId::Skeleton;
            t.experience = 5;
            t.voice = Sound::MobSkeletonSay;
            t.hurtVoice = Sound::MobSkeletonHurt;
            t.deathVoice = Sound::MobSkeletonDeath;
            t.name = "Skeleton";
            t.texture = "skeleton";
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.width = 0.6f;
            t.height = 1.99f;
            t.walkSpeed = 2.1f;
            t.burnsInSunlight = true;
            // A skeleton shoots rather than swings, which is the whole
            // difference between meeting one and meeting a zombie.
            t.arrowDamage = 3;
            t.arrowRange = 16.0f;
            t.arrowInterval = 2.0f;
            t.attackDamage = 0;
            t.drop = Items::Bone;
            t.dropCount = 2;
            t.bodyColour = rgb(200, 200, 196);
            t.headColour = rgb(214, 214, 210);
            t.eyeColour = rgb(20, 20, 20);
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 2, 12, 2, -1, -2, -1, -5, 2, 0));
            t.model.push_back(mirrored(mc(Part::LegFrontLeft, 40, 16, 2, 12, 2, -1, -2, -1, 5, 2, 0)));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 2, 12, 2, -1, 0, -1, -2, 12, 0));
            t.model.push_back(mirrored(mc(Part::LegBackLeft, 0, 16, 2, 12, 2, -1, 0, -1, 2, 12, 0)));
        }
        {
            MobType& t = table[static_cast<size_t>(MobId::Creeper)];
            t.id = MobId::Creeper;
            t.experience = 5;
            t.voice = Sound::MobCreeperSay;
            t.hurtVoice = Sound::MobCreeperHurt;
            t.deathVoice = Sound::MobCreeperDeath;
            t.name = "Creeper";
            t.texture = "creeper";
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.width = 0.6f;
            t.height = 1.7f;
            t.walkSpeed = 2.0f;
            // It blows up, which is the only thing a creeper does. It
            // lights its fuse when it gets close and goes off whether or
            // not you are still there.
            t.fuseSeconds = 1.5f;
            t.blastRadius = Explosion::CREEPER_RADIUS;
            t.blastDamage = Explosion::CREEPER_DAMAGE;
            t.attackDamage = 0;
            t.drop = Items::Gunpowder;
            t.dropCount = 1;
            t.bodyColour = rgb(78, 158, 62);
            t.headColour = rgb(88, 172, 70);
            t.eyeColour = rgb(18, 24, 18);
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 6, 0));
            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 6, 0));
            addLegs(t.model, 0, 16, 4, 6, 4, -2, 0, -2, 2, 4, -4);
        }
        {
            MobType& t = table[static_cast<size_t>(MobId::Spider)];
            t.secondDrop = Items::SpiderEye;
            t.secondDropCount = 1;
            t.id = MobId::Spider;
            t.experience = 5;
            t.voice = Sound::MobSpiderSay;
            t.hurtVoice = Sound::MobSpiderHurt;
            t.deathVoice = Sound::MobSpiderDeath;
            t.name = "Spider";
            t.texture = "spider";
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 16;
            t.width = 1.4f;
            t.height = 0.9f;
            t.walkSpeed = 2.4f;
            // Eight legs that start out splayed cannot sweep as far as
            // four that hang straight down.
            t.limbSwing = 0.3f;
            t.voicePitch = 1.4f;
            t.attackDamage = 2;
            t.attackInterval = 0.8f;
            t.attackReach = 1.3f;
            t.drop = Items::StringItem;
            t.dropCount = 2;
            t.bodyColour = rgb(44, 38, 38);
            t.headColour = rgb(56, 48, 46);
            t.eyeColour = rgb(190, 40, 40);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(120, 30, 28);
            t.model.push_back(mc(Part::Head, 32, 4, 8, 8, 8, -4, -4, -8, 0, 15, -3));
            t.model.push_back(mc(Part::Body, 0, 0, 6, 6, 6, -3, -3, -3, 0, 15, 0));
            t.model.push_back(mc(Part::Body, 0, 12, 10, 8, 12, -5, -4, -6, 0, 15, 9));
            addSpiderLeg(t.model, Part::LegBackRight,   2, LEG_WIDE,   LEG_WIDE);
            addSpiderLeg(t.model, Part::LegBackLeft,    1, LEG_NARROW, LEG_TURN);
            addSpiderLeg(t.model, Part::LegFrontRight,  0, LEG_NARROW, -LEG_TURN);
            addSpiderLeg(t.model, Part::LegFrontLeft,  -1, LEG_WIDE,   -LEG_WIDE);
        }
        {
            // The Enderman: too tall to meet indoors, and it hits hard.
            // Minecraft's teleports and only turns on you when looked
            // at. The teleporting is still missing; the looking is not,
            // and it is the half that matters -- an End full of things
            // that attack on sight killed the player within seconds of
            // arriving.
            MobType& t = table[static_cast<size_t>(MobId::Enderman)];
            t.id = MobId::Enderman;
            t.experience = 5;
            t.voice = Sound::MobEndermanSay;
            t.hurtVoice = Sound::MobEndermanHurt;
            t.deathVoice = Sound::MobEndermanDeath;
            t.name = "Enderman";
            t.texture = "enderman";
            t.sheetHeight = 64;
            t.spawnClass = SpawnClass::Hostile;
            t.neutral = true;
            t.maxHealth = 40;
            t.width = 0.6f;
            t.height = 2.9f;
            t.walkSpeed = 2.6f;
            t.attackDamage = 7;
            t.attackInterval = 1.1f;
            // An ender pearl, which is what one is actually for.
            // Gunpowder was a stand-in from before there was a pearl,
            // and it is the creeper that drops gunpowder.
            t.drop = Items::EnderPearl;
            t.dropCount = 1;
            t.bodyColour = rgb(18, 18, 22);
            t.headColour = rgb(24, 24, 28);
            t.eyeColour = rgb(214, 108, 240);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(92, 48, 118);
            // The same biped as a zombie, stretched: long limbs, small
            // body, which is what makes the silhouette unmistakable.
            // Stacked so the feet land on zero: legs from 0 to 30, body
            // 30 to 42, head 42 to 50. mc() measures down from 24, so
            // each box's offsets are whatever puts it at that height.
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -26, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, -18, -2, 0, 0, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 2, 30, 2, -5, -6, -1, 0, 0, 0));
            t.model.push_back(mirrored(mc(Part::LegFrontLeft, 40, 16, 2, 30, 2, 3, -6, -1, 0, 0, 0)));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 2, 30, 2, -2, -6, -1, 0, 0, 0));
            t.model.push_back(mirrored(mc(Part::LegBackLeft, 0, 16, 2, 30, 2, 0, -6, -1, 0, 0, 0)));
        }
        {
            // The Nether's own. It looks like a zombie because it is
            // one, and it belongs down there rather than in a meadow.
            MobType& t = table[static_cast<size_t>(MobId::ZombiePigman)];
            t.id = MobId::ZombiePigman;
            t.experience = 5;
            t.voice = Sound::MobPigmanSay;
            t.hurtVoice = Sound::MobPigmanHurt;
            t.deathVoice = Sound::MobPigmanDeath;
            t.name = "Zombified Piglin";
            t.texture = "zombie_pigman";
            t.sheetHeight = 64;
            // Fire is nothing to it: it has stood in lava its whole
            // existence.
            t.fireproof = true;
            t.spawnClass = SpawnClass::Hostile;
            t.dimension = Dimension::Nether;
            t.maxHealth = 20;
            t.width = 0.6f;
            t.height = 1.95f;
            t.walkSpeed = 2.0f;
            // Already dead and already burning; the sun is nothing to it.
            t.burnsInSunlight = false;
            t.attackDamage = 5;
            t.drop = Items::RawPorkchop;
            t.dropCount = 1;
            t.bodyColour = rgb(78, 148, 140);
            t.headColour = rgb(226, 150, 148);
            t.eyeColour = rgb(24, 32, 24);
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(mirrored(mc(Part::LegFrontLeft, 40, 16, 4, 12, 4, -1, -2, -2, 5, 2, 0)));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mirrored(mc(Part::LegBackLeft, 0, 16, 4, 12, 4, -2, 0, -2, 2, 12, 0)));
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::Villager)];
            t.id = MobId::Villager;
            // Killing one is worth nothing. Minecraft gives no
            // experience for a villager, and it should not: the whole
            // point of one is that it is worth more alive.
            t.experience = 0;
            t.voice = Sound::MobVillagerSay;
            t.hurtVoice = Sound::MobVillagerHurt;
            t.deathVoice = Sound::MobVillagerDeath;
            t.name = "Villager";
            t.texture = "villager";
            t.sheetHeight = 64;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 20;
            t.width = 0.6f;
            t.height = 1.95f;
            t.walkSpeed = 1.4f;
            t.bodyColour = rgb(98, 70, 54);
            t.headColour = rgb(188, 146, 118);
            t.eyeColour = rgb(40, 50, 70);

            // The head is two pixels taller than a human's, and the
            // nose is its own box hung off the front of it. The nose is
            // filed as part of the head so it turns with it rather than
            // staying put while the face looks away.
            t.model.push_back(mc(Part::Head, 0, 0, 8, 10, 8, -4, -10, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 24, 0, 2, 4, 2, -1, -5, -6, 0, 0, 0));

            // The robe, which is what makes the shape read as a
            // villager rather than as a tall zombie: a body six deep
            // instead of four, and skirted below the waist.
            t.model.push_back(mc(Part::Body, 16, 20, 8, 12, 6, -4, 0, -3, 0, 0, 0));
            t.model.push_back(mc(Part::Body, 0, 38, 8, 6, 6, -4, 12, -3, 0, 0, 0));

            // Arms filed as the front pair of legs, the way every other
            // biped here is, so they swing against the back pair.
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 8, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(mirrored(mc(Part::LegFrontLeft, 44, 22, 4, 8, 4, -1, -2, -2, 5, 2, 0)));
            t.model.push_back(mc(Part::LegBackRight, 0, 22, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mirrored(mc(Part::LegBackLeft, 0, 22, 4, 12, 4, -2, 0, -2, 2, 12, 0)));
        }
        {
            // The wolf: wild until it is given a bone, and then it
            // follows you about. Neutral rather than hostile, so a
            // pack met in a forest is a thing to walk past rather than
            // a thing to run from -- until one of them is hit.
            MobType& t = table[static_cast<size_t>(MobId::Wolf)];
            t.id = MobId::Wolf;
            t.experience = 1;
            t.voice = Sound::MobWolfSay;
            t.hurtVoice = Sound::MobWolfHurt;
            t.deathVoice = Sound::MobWolfDeath;
            t.name = "Wolf";
            t.texture = "wolf";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 8;
            t.width = 0.6f;
            t.height = 0.85f;
            t.walkSpeed = 3.6f;      // it keeps up with you, which is the point
            t.voicePitch = 1.0f;
            t.bodyColour = rgb(214, 210, 203);
            t.headColour = rgb(226, 223, 216);

            // Head, snout, body, tail, four legs. A wolf is a small
            // long box on short legs with a big square head.
            t.model.push_back(mc(Part::Head, 0, 0, 6, 6, 4, -3, -3, -4, 0, 13, -7));
            t.model.push_back(mc(Part::Head, 0, 10, 3, 3, 4, -1, 0, -7, 0, 13, -7));
            t.model.push_back(turned(mc(Part::Body, 18, 14, 6, 9, 6, -3, -5, -4, 0, 12, 1), HALF_PI));
            t.model.push_back(mc(Part::Body, 9, 18, 2, 8, 2, -1, 0, 0, 0, 12, 8));
            addLegs(t.model, 0, 18, 2, 8, 2, -1, 0, -1, 2, 7, -4);
        }
        {
            // The horse: tamed with wheat, and then something to get on
            // the back of. Taller than anything else that walks, which
            // is most of why riding one feels different from walking.
            MobType& t = table[static_cast<size_t>(MobId::Horse)];
            t.id = MobId::Horse;
            t.experience = 3;
            t.voice = Sound::MobHorseSay;
            t.hurtVoice = Sound::MobHorseHurt;
            t.deathVoice = Sound::MobHorseDeath;
            t.breedingFood = Items::Wheat;
            t.name = "Horse";
            t.texture = "horse";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 22;
            t.width = 1.3f;
            t.height = 1.6f;
            t.walkSpeed = 6.4f;      // faster than you can run, which is the point
            t.voicePitch = 0.9f;
            t.rideable = true;
            t.saddleHeight = 1.5f;
            t.bodyColour = rgb(141, 103, 69);
            t.headColour = rgb(152, 114, 78);

            // A long body on tall legs, with the head carried out in
            // front and up, which is what reads as a horse rather than
            // as a very large cow.
            t.sheetHeight = 64;   // it does not fit on half a sheet

            t.model.push_back(mc(Part::Head, 0, 0, 6, 9, 7, -3, -7, -7, 0, 2, -10));
            t.model.push_back(mc(Part::Head, 26, 0, 4, 4, 4, -2, -2, -10, 0, 2, -10));
            t.model.push_back(turned(mc(Part::Body, 20, 20, 10, 22, 10, -5, -11, -8, 0, 3, 2), HALF_PI));
            t.model.push_back(mc(Part::Body, 44, 0, 2, 12, 2, -1, -1, 0, 0, 3, 10));
            addLegs(t.model, 0, 36, 4, 14, 4, -2, 0, -2, 4, 9, -8);
        }
        {
            // The boat, on Mojang's own layout. Every patch below was
            // read off oak.png rather than recalled: a hull of 28x16x3
            // at (0,0), two ends of 18x6x2 at (0,19) and (0,27), two
            // sides of 28x6x2 at (0,35) and (0,43). It is a mob because
            // being a mob is what gets a thing drawn, carried along and
            // sat on here; it has no wits and no voice of its own.
            MobType& t = table[static_cast<size_t>(MobId::Boat)];
            t.id = MobId::Boat;
            t.experience = 0;
            t.voice = Sound::DigWood;
            t.hurtVoice = Sound::DigWood;
            t.deathVoice = Sound::DigWood;
            t.name = "Boat";
            t.texture = "boat";
            t.sheetWidth = 128;
            t.sheetHeight = 64;
            // Without a sheet it wears the pack's own planks instead of
            // a colour picked to look like them.
            t.blockTexture = "oak_planks";
            t.blockTextureAlt = "planks_oak";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 4;
            t.width = 1.4f;
            t.height = 0.55f;
            t.walkSpeed = 5.2f;
            t.rideable = true;
            t.saddleHeight = 0.35f;
            t.inanimate = true;
            t.floats = true;
            t.modelYaw = HALF_PI;
            t.drop = Items::Boat;
            t.dropCount = 1;
            t.bodyColour = rgb(142, 106, 64);
            t.headColour = rgb(142, 106, 64);

            t.model.push_back(turned(mc(Part::Body, 0, 0, 28, 16, 3,
                                        -14, -9, -3, 0, 3, 1, BOAT_BASE), HALF_PI));
            t.model.push_back(turned(mc(Part::Body, 0, 19, 18, 6, 2,
                                        -9, -7, -1, -14, 4, 0, BOAT_BASE),
                                     0.0f, HALF_PI * 3.0f));
            t.model.push_back(turned(mc(Part::Body, 0, 27, 18, 6, 2,
                                        -9, -7, -1, 14, 4, 0, BOAT_BASE),
                                     0.0f, HALF_PI));
            t.model.push_back(turned(mc(Part::Body, 0, 35, 28, 6, 2,
                                        -14, -7, -1, 0, 4, -8, BOAT_BASE),
                                     0.0f, HALF_PI * 2.0f));
            t.model.push_back(mc(Part::Body, 0, 43, 28, 6, 2,
                                 -14, -7, -1, 0, 4, 8, BOAT_BASE));
        }
        {
            // The minecart, on Mojang's own layout: a floor with four
            // walls, every wall off the same patch of the sheet. It is
            // drawn from a lower plane than a mob is, which is what the
            // cart base is for.
            MobType& t = table[static_cast<size_t>(MobId::Minecart)];
            t.id = MobId::Minecart;
            t.experience = 0;
            t.voice = Sound::DigStone;
            t.hurtVoice = Sound::DigStone;
            t.deathVoice = Sound::DigStone;
            t.name = "Minecart";
            t.texture = "minecart";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 4;
            t.width = 0.98f;
            t.height = 0.7f;
            t.walkSpeed = 8.0f;
            t.rideable = true;
            t.saddleHeight = 0.3f;
            t.inanimate = true;
            t.ridesRails = true;
            t.modelYaw = HALF_PI;
            t.drop = Items::Minecart;
            t.dropCount = 1;
            t.bodyColour = rgb(120, 124, 132);
            t.headColour = rgb(120, 124, 132);

            t.model.push_back(turned(mc(Part::Body, 0, 10, 20, 16, 2,
                                        -10, -8, -1, 0, 4, 0, CART_BASE), HALF_PI));
            t.model.push_back(turned(mc(Part::Body, 0, 0, 16, 8, 2,
                                        -8, -9, -1, -9, 4, 0, CART_BASE), 0.0f, HALF_PI * 3.0f));
            t.model.push_back(turned(mc(Part::Body, 0, 0, 16, 8, 2,
                                        -8, -9, -1, 9, 4, 0, CART_BASE), 0.0f, HALF_PI));
            t.model.push_back(turned(mc(Part::Body, 0, 0, 16, 8, 2,
                                        -8, -9, -1, 0, 4, -7, CART_BASE), 0.0f, HALF_PI * 2.0f));
            t.model.push_back(mc(Part::Body, 0, 0, 16, 8, 2,
                                 -8, -9, -1, 0, 4, 7, CART_BASE));
        }
        {
            // The iron golem, on Mojang's own layout, read off its own
            // sheet: a head of 8x10x6 at (0,0) with a nose at (24,0), a
            // body of 18x12x11 at (0,40) with a skirt of 9x5x6 at
            // (0,70), two arms of 4x30x6 and two legs of 6x16x5.
            //
            // It is the village's own answer to what comes out at
            // night: slow, enormously tough, and worth nothing to kill.
            MobType& t = table[static_cast<size_t>(MobId::IronGolem)];
            t.id = MobId::IronGolem;
            t.experience = 0;
            t.voice = Sound::MobGolemSay;
            t.hurtVoice = Sound::MobGolemHurt;
            t.deathVoice = Sound::MobGolemDeath;
            t.name = "Iron Golem";
            t.texture = "iron_golem";
            t.sheetWidth = 128;
            t.sheetHeight = 128;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 100;
            t.width = 1.4f;
            t.height = 2.7f;
            t.walkSpeed = 1.5f;
            t.voicePitch = 0.6f;
            t.limbSwing = 0.6f;

            // It hits like a falling anvil, but only once it has been
            // given a reason: a golem that started fights would be a
            // village nobody could walk into.
            t.neutral = true;
            t.attackDamage = 15;
            t.attackReach = 1.4f;

            t.drop = Items::IronIngot;
            t.dropCount = 4;
            t.secondDrop = Blocks::FlowerRed;
            t.secondDropCount = 1;

            t.bodyColour = rgb(198, 198, 190);
            t.headColour = rgb(206, 206, 198);

            t.model.push_back(mc(Part::Head, 0, 0, 8, 10, 6, -4, -12, -6, 0, -7, -2));
            t.model.push_back(mc(Part::Head, 24, 0, 2, 4, 2, -1, -5, -8, 0, -7, -2));

            t.model.push_back(mc(Part::Body, 0, 40, 18, 12, 11, -9, -2, -6, 0, -7, 0));
            t.model.push_back(mc(Part::Body, 0, 70, 9, 5, 6, -4, 10, -3, 0, -7, 0));

            t.model.push_back(mc(Part::LegFrontRight, 60, 21, 4, 30, 6, -13, -2, -3, 0, -7, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 60, 58, 4, 30, 6, 9, -2, -3, 0, -7, 0));

            t.model.push_back(mc(Part::LegBackRight, 37, 0, 6, 16, 5, -3, -3, -3, -4, 11, 0));
            t.model.push_back(mc(Part::LegBackLeft, 60, 0, 6, 16, 5, -3, -3, -3, 5, 11, 0));
        }

        {
            // The blaze, on Mojang's layout: a head of 8x8x8 at (0,0)
            // and twelve rods of 2x8x2, all reading the one patch at
            // (0,16). The rods sit in three rings -- nine pixels out
            // near the head, seven below that, five at the bottom --
            // which is what gives it a wide top and a narrow waist.
            //
            // It hangs in the air rather than standing. Vanilla draws
            // the model floating inside its own box and that is why it
            // has no feet to put on the floor.
            MobType& t = table[static_cast<size_t>(MobId::Blaze)];
            t.id = MobId::Blaze;
            t.experience = 10;
            t.voice = Sound::MobBlazeSay;
            t.hurtVoice = Sound::MobBlazeHurt;
            t.deathVoice = Sound::MobBlazeDeath;
            t.name = "Blaze";
            t.texture = "blaze";
            t.dimension = Dimension::Nether;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.width = 0.6f;
            t.height = 1.8f;
            t.walkSpeed = 1.6f;
            t.hoverHeight = 1.2f;
            t.fireproof = true;

            // Three charges at a time in Minecraft, which comes out as
            // one every few seconds on average; it is the range that
            // makes it dangerous, not the rate.
            t.shootsFire = true;
            t.arrowDamage = 5;
            t.arrowRange = 18.0f;
            t.arrowInterval = 3.0f;

            t.drop = Items::BlazeRod;
            t.dropCount = 1;

            t.bodyColour = rgb(246, 180, 44);
            t.headColour = rgb(255, 198, 54);
            t.eyeColour = 0xFFFFF4C0;
            t.pattern = MobType::Pattern::Patches;
            t.pattern = MobType::Pattern::Belly;

            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -4, -4, 0, 0, 0));

            const int ringX[12] = { 9, 5, -4, -9,  5, -1, -7, -6,  4, 0, -4, -5 };
            const int ringZ[12] = { 0, 8,  8,  1,  5,  7,  2, -4,  2, 5,  3, -2 };
            const int ringY[12] = { -2, -2, -2, -2,  2, 2, 2, 2,  11, 11, 11, 11 };
            for (int i = 0; i < 12; ++i)
                t.model.push_back(mc(Part::Body, 0, 16, 2, 8, 2, 0, 0, 0,
                                     ringX[i], ringY[i], ringZ[i]));
        }
        {
            // The wither skeleton is the skeleton's own model at 1.2,
            // which is Mojang's: same boxes, same patches, a fifth
            // bigger. Scaling the figure rather than the boxes is what
            // keeps every texture patch the size the sheet says.
            MobType& t = table[static_cast<size_t>(MobId::WitherSkeleton)];
            t.id = MobId::WitherSkeleton;
            t.experience = 5;
            t.voice = Sound::MobWitherSkeletonSay;
            t.hurtVoice = Sound::MobWitherSkeletonHurt;
            t.deathVoice = Sound::MobWitherSkeletonDeath;
            t.name = "Wither Skeleton";
            t.texture = "wither_skeleton";
            t.dimension = Dimension::Nether;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.width = 0.6f;
            t.height = 1.99f;
            t.modelScale = 1.2f;
            t.walkSpeed = 2.1f;
            t.voicePitch = 0.8f;
            t.fireproof = true;

            // It swings a sword instead of shooting, which is the whole
            // difference in a fight: there is no keeping away from it.
            t.attackDamage = 4;
            t.attackReach = 1.3f;

            t.drop = Items::Coal;
            t.dropCount = 1;

            // The skull, which is the only way to get one and the
            // only reason to hunt these rather than avoid them.
            // Minecraft drops it rarely; the drop here is the second
            // one, which every kill gives, so three kills is three
            // skulls rather than a grind.
            t.secondDrop = Blocks::WitherSkull;
            t.secondDropCount = 1;

            t.bodyColour = rgb(52, 56, 52);
            t.headColour = rgb(58, 62, 58);

            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 2, 12, 2, -1, -2, -1, -5, 2, 0));
            t.model.push_back(mirrored(mc(Part::LegFrontLeft, 40, 16, 2, 12, 2, -1, -2, -1, 5, 2, 0)));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 2, 12, 2, -1, 0, -1, -2, 12, 0));
            t.model.push_back(mirrored(mc(Part::LegBackLeft, 0, 16, 2, 12, 2, -1, 0, -1, 2, 12, 0)));
        }
        {
            // The magma cube: one box, which is what a slime is. Mojang
            // draws it as eight stacked slices that come apart when it
            // jumps, and they all read the same strip of the sheet --
            // so a single cube over that strip comes out the same
            // creature standing still.
            MobType& t = table[static_cast<size_t>(MobId::MagmaCube)];
            t.id = MobId::MagmaCube;
            t.experience = 4;
            t.voice = Sound::MobMagmaCubeSay;
            t.hurtVoice = Sound::MobMagmaCubeHurt;
            t.deathVoice = Sound::MobMagmaCubeDeath;
            t.name = "Magma Cube";
            t.texture = "magmacube";
            t.dimension = Dimension::Nether;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 16;
            t.width = 0.52f;
            t.height = 0.52f;
            t.modelScale = 2.0f;
            t.walkSpeed = 2.6f;
            t.limbSwing = 0.0f;
            t.voicePitch = 0.9f;
            t.fireproof = true;

            t.attackDamage = 4;
            t.attackReach = 1.0f;

            t.drop = Items::MagmaCream;
            t.dropCount = 1;

            t.bodyColour = rgb(52, 24, 16);
            t.headColour = rgb(52, 24, 16);

            t.model.push_back(mc(Part::Body, 0, 0, 8, 8, 8, -4, 16, -4, 0, 0, 0));
        }

        {
            // The breeze, off its own sheet: a head of 8x8x8 at (0,0)
            // and two rods of 2x8x2 at (0,16), which is the whole of
            // what the file has room for -- it is a 32x32 sheet, the
            // smallest in the game.
            //
            // Vanilla draws a body of moving air between the head and
            // the legs from a second sheet. There is no second sheet
            // here, so there is a gap where the wind would be, which
            // is closer to right than filling it in with something
            // solid would be.
            MobType& t = table[static_cast<size_t>(MobId::Breeze)];
            t.id = MobId::Breeze;
            t.experience = 10;
            t.voice = Sound::MobBreezeSay;
            t.hurtVoice = Sound::MobBreezeHurt;
            t.deathVoice = Sound::MobBreezeDeath;
            t.name = "Breeze";
            t.texture = "breeze";
            t.sheetWidth = 32;
            t.sheetHeight = 32;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 30;
            t.width = 0.6f;
            t.height = 1.77f;
            t.walkSpeed = 3.2f;
            t.limbSwing = 0.4f;

            // It never comes to you: it keeps its distance and throws
            // wind charges, and the charges do almost no damage. What
            // they do is move you, which is how it kills you.
            t.shootsWind = true;
            t.arrowDamage = 1;
            t.arrowRange = 20.0f;
            t.arrowInterval = 2.4f;

            t.drop = Items::BreezeRod;
            t.dropCount = 1;
            t.secondDrop = Items::WindCharge;
            t.secondDropCount = 2;

            t.bodyColour = rgb(166, 206, 222);
            t.headColour = rgb(196, 228, 240);
            t.eyeColour = 0xFF20C0E0;

            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -4, -4, 0, 0, 0));

            // Four rods in two pairs, one above the other and turned a
            // quarter between them, so the body is a column rather than
            // two legs with a hole where the wind should be. The first
            // one had the head floating a block clear of its own feet
            // and read as two separate things.
            t.model.push_back(mc(Part::LegFrontRight, 0, 16, 2, 8, 2, 0, 0, 0, 1, 16, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 0, 16, 2, 8, 2, 0, 0, 0, -3, 16, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 2, 8, 2, 0, 0, 0, -1, 8, 1));
            t.model.push_back(mc(Part::LegBackLeft, 0, 16, 2, 8, 2, 0, 0, 0, -1, 8, -3));
        }

        {
            // The thing in the monument. A cube with one eye and a
            // tail, which hovers rather than walks: it has no legs to
            // walk on, and a guardian sitting on the floor of the sea
            // reads as a dropped block.
            MobType& t = table[static_cast<size_t>(MobId::Guardian)];
            t.id = MobId::Guardian;
            t.experience = 10;
            t.voice = Sound::MobGuardianSay;
            t.hurtVoice = Sound::MobGuardianHurt;
            t.deathVoice = Sound::MobGuardianDeath;
            t.name = "Guardian";
            t.texture = "guardian";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 1.7500f;
            t.height = 1.7500f;
            t.modelScale = 0.4857f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 30;
            t.walkSpeed = 2.4f;
            t.aquatic = true;
            t.limbSwing = 0.0f;
            t.hoverHeight = 1.4f;

            // The laser. It is not a projectile in Minecraft either --
            // it is a beam that takes a few seconds to charge and then
            // hits whatever it was pointed at -- but the slow interval
            // and the long reach are what make it feel like one.
            t.laser = true;
            t.arrowDamage = 6;
            t.arrowRange = 15.0f;
            t.arrowInterval = 3.0f;

            t.drop = Items::PrismarineShard;
            t.dropCount = 2;

            t.bodyColour = rgb(92, 148, 140);
            t.headColour = rgb(106, 170, 158);
            t.eyeColour = 0xFFE8D070;
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(60, 104, 100);

            // One body cube and the eye on the front of it, then the
            // tail behind. The eye is a Head so it tracks the player,
            // which is the whole of a guardian's menace.

            // The spikes, which are what makes it dangerous to hit.

            t.model.push_back(mc(Part::Head, 0, 0, 12, 12, 16, -6, -14, -8, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 0, 28, 2, 12, 12, -8, -14, -6, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 0, 28, 2, 12, 12, 6, -14, -6, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 16, 40, 12, 2, 12, -6, -16, -6, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 16, 40, 12, 2, 12, -6, -2, -6, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 8, 0, 2, 2, 1, -1, 16, 0, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 40, 0, 4, 4, 8, -2, 14, 7, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 54, 3, 3, 7, 0, 14, 0, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 41, 32, 2, 2, 6, 0, 14, 0, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 25, 19, 1, 9, 9, 1, 10, 3, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));

        }

        {
            // The warden. Blind, enormous, and the only thing in the
            // game you are meant to run from rather than fight.
            MobType& t = table[static_cast<size_t>(MobId::Warden)];
            t.id = MobId::Warden;
            t.experience = 5;
            t.voice = Sound::MobWardenSay;
            t.hurtVoice = Sound::MobWardenHurt;
            t.deathVoice = Sound::MobWardenDeath;
            t.name = "Warden";
            t.texture = "warden";
            t.sheetWidth = 128;
            t.sheetHeight = 128;
            t.width = 1.1444f;
            t.height = 3.6875f;
            t.modelScale = 0.7864f;
            // Minecraft draws a warden on 64x64. These boxes are not
            // Minecraft's layout, and at 64 the arms ran off the edge
            // of the sheet -- which the model test caught.
            t.spawnClass = SpawnClass::Hostile;

            // Minecraft's has 500 health and hits for 30. Those are its
            // numbers, and they are the point of it: a warden is not a
            // fight you win, it is a fight you leave.
            t.maxHealth = 500;
            t.attackDamage = 30;
            t.walkSpeed = 2.0f;
            t.limbSwing = 0.5f;

            t.drop = Items::Emerald;
            t.dropCount = 1;

            t.bodyColour = rgb(14, 54, 58);
            t.headColour = rgb(18, 64, 68);
            t.eyeColour = 0xFF20D8D0;

            // Stacked legs, body, head, with the arms hanging from
            // the shoulder down past the hip. The first version had
            // the arms standing up over the head, because the box
            // offsets were read the wrong way round: origin.y here is
            // the bottom of a box in pixels off the floor, not its
            // top.

            t.model.push_back(mc(Part::Body, 0, 0, 18, 21, 11, -9, -13, -4, 0, 3, 0));
            t.model.push_back(mc(Part::Body, 90, 11, 9, 21, 1, -2, -11, 0, -7, 1, -4));
            t.model.push_back(mc(Part::Body, 90, 11, 9, 21, 1, -7, -11, 0, 7, 1, -4));
            t.model.push_back(mc(Part::Head, 0, 32, 16, 16, 10, -8, -16, -5, 0, -10, 0));
            t.model.push_back(mc(Part::Head, 52, 32, 16, 16, 1, -16, -13, 0, -8, -22, 0));
            t.model.push_back(mc(Part::Head, 58, 0, 16, 16, 1, 0, -13, 0, 8, -22, 0));
            t.model.push_back(mc(Part::LegFrontRight, 44, 50, 8, 28, 8, -4, 0, -4, -13, -10, 1));
            t.model.push_back(mc(Part::LegFrontLeft, 0, 58, 8, 28, 8, -4, 0, -4, 13, -10, 1));
            t.model.push_back(mc(Part::LegBackRight, 76, 48, 6, 13, 6, -3, 0, -3, -6, 11, 0));
            t.model.push_back(mc(Part::LegBackLeft, 76, 76, 6, 13, 6, -3, 0, -3, 6, 11, 0));

        }

        {
            // The witch. Villager-shaped, because that is what she is
            // under the hat, with the hat and the nose on top of it.
            MobType& t = table[static_cast<size_t>(MobId::Witch)];
            t.id = MobId::Witch;
            t.experience = 5;
            t.voice = Sound::MobWitchSay;
            t.hurtVoice = Sound::MobWitchHurt;
            t.deathVoice = Sound::MobWitchDeath;
            t.name = "Witch";
            t.texture = "witch";
            t.sheetWidth = 64;
            t.sheetHeight = 128;
            t.width = 0.6538f;
            t.height = 2.1250f;
            t.modelScale = 0.9176f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 26;
            t.walkSpeed = 2.4f;
            t.limbSwing = 0.5f;

            // She throws rather than closes, which is the whole of how
            // a witch fights: splash potions from a distance. The
            // damage is small on purpose -- what lands on you is.
            t.throwsPotions = true;
            t.arrowDamage = 3;
            t.arrowRange = 12.0f;
            t.arrowInterval = 2.6f;

            t.drop = Items::GlassBottle;
            t.dropCount = 1;
            t.secondDrop = Items::Sugar;
            t.secondDropCount = 1;

            t.bodyColour = rgb(60, 48, 80);
            t.headColour = rgb(142, 118, 96);
            t.eyeColour = 0xFF203040;

            // The nose, which is the one thing everybody draws a witch
            // by, and the brim and point of the hat over it.
            // One pixel lower than it looks like it wants to be: the
            // brim at -12 put the model's top at exactly the height
            // the model test allows, which is no margin at all.

            t.model.push_back(mc(Part::Head, 0, 0, 8, 10, 8, -4, -10, -4, 0, 0, 0));
            t.model.push_back(inflated(mc(Part::Head, 0, 0, 1, 1, 1, 0, -26, -7, 0, 24, 0), -0.250f));
            t.model.push_back(mc(Part::Body, 16, 20, 8, 12, 6, -4, -24, -3, 0, 24, 0));
            t.model.push_back(inflated(mc(Part::Body, 0, 38, 8, 18, 6, -4, -24, -3, 0, 24, 0), 0.500f));
            t.model.push_back(mc(Part::LegFrontRight, 40, 38, 8, 4, 4, -4, 2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 8, 4, -8, -2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 8, 4, 4, -2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 22, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mc(Part::LegBackLeft, 0, 22, 4, 12, 4, -2, 0, -2, 2, 12, 0));

        }

        {
            // The dragon. The one boss in the game, and the reason the
            // End exists at all: the strongholds, the eyes and the
            // portal all lead here and used to arrive at an empty
            // island.
            MobType& t = table[static_cast<size_t>(MobId::EnderDragon)];
            t.id = MobId::EnderDragon;
            t.experience = 500;
            t.voice = Sound::MobDragonSay;
            t.hurtVoice = Sound::MobDragonHurt;
            t.deathVoice = Sound::MobDragonDeath;
            t.name = "Ender Dragon";
            t.texture = "enderdragon";
            t.sheetWidth = 256;
            t.sheetHeight = 256;
            t.width = 9.2500f;
            t.height = 4.6250f;
            t.modelScale = 1.7297f;
            t.spawnClass = SpawnClass::Hostile;
            t.boss = true;

            // Minecraft's numbers. The health is the whole shape of
            // the fight: you cannot out-damage the crystals healing
            // it, so the crystals are what you go for first.
            t.maxHealth = 200;
            t.attackDamage = 10;
            t.walkSpeed = 7.0f;
            t.limbSwing = 0.6f;

            // It never lands. Everything about fighting one is that it
            // is in the air and you are not.
            t.hoverHeight = 9.0f;
            t.fireproof = true;

            // Drawn three times the size the boxes say. The hitbox
            // stays what it is -- a dragon you could never hit would
            // not be a fight -- but a dragon drawn at box size is a
            // bird, and the whole of the thing is that it is enormous.

            t.bodyColour = rgb(26, 20, 32);
            t.headColour = rgb(34, 26, 42);
            t.eyeColour = 0xFFD050F0;

            // Head and jaw out front, a long body, and wings that
            // reach well past it either side -- the silhouette is the
            // whole of how you recognise one coming.
            // Laid out along Z: head out front, body, then a tail
            // that is most of its length. The first version was a
            // compact blob with wings and read as a bat -- a dragon
            // is recognised by being long.
            //
            // bz is what puts a box in front of or behind the middle,
            // because origin.z = -(bz + pz + depth).

            // The tail rides on Body rather than on a leg. Put on
            // LegBack* it was animated as a limb and swung back and
            // forth across the body, so the dragon came apart at close
            // range: a wing adrift on one side and the tail out at an
            // angle on the other.

            // Wings reaching well past the body either side, which is
            // the whole of the silhouette. Pivoted at the shoulder
            // rather than at the middle of the mob: swung about the
            // centre, a wing this long travels half the island.

            t.model.push_back(mc(Part::Head, 176, 44, 12, 5, 16, -6, -1, -24, 0, -38, 0));
            t.model.push_back(mc(Part::Head, 112, 30, 16, 16, 16, -8, -8, -10, 0, -38, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 4, 6, -5, -12, -4, 0, -38, 0));
            t.model.push_back(mc(Part::Head, 112, 0, 2, 2, 4, -5, -3, -22, 0, -38, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 4, 6, 3, -12, -4, 0, -38, 0));
            t.model.push_back(mc(Part::Head, 112, 0, 2, 2, 4, 3, -3, -22, 0, -38, 0));
            t.model.push_back(mc(Part::Head, 176, 65, 12, 4, 16, -6, 0, -16, 0, -34, -8));
            t.model.push_back(mc(Part::Head, 192, 104, 10, 10, 10, -5, -5, -5, 0, -38, 0));
            t.model.push_back(mc(Part::Head, 48, 0, 2, 4, 6, -1, -9, -3, 0, -38, 0));
            t.model.push_back(mc(Part::Body, 0, 0, 24, 24, 64, -12, 0, -16, 0, -34, 8));
            t.model.push_back(mc(Part::Body, 220, 53, 2, 6, 12, -1, -6, -10, 0, -34, 8));
            t.model.push_back(mc(Part::Body, 220, 53, 2, 6, 12, -1, -6, 10, 0, -34, 8));
            t.model.push_back(mc(Part::Body, 220, 53, 2, 6, 12, -1, -6, 30, 0, -34, 8));
            t.model.push_back(mc(Part::WingRight, 112, 88, 56, 8, 8, -56, -4, -4, -12, -33, 2));
            t.model.push_back(mirrored(mc(Part::WingRight, 56, 88, 56, 1, 56, -56, 0, 2, -12, -33, 2)));
            t.model.push_back(mc(Part::WingRight, 112, 136, 56, 4, 4, -56, -2, -2, -56, -38, 0));
            t.model.push_back(mirrored(mc(Part::WingRight, 56, 144, 56, 1, 56, -56, 0, 2, -56, -38, 0)));
            t.model.push_back(mc(Part::WingLeft, 112, 88, 56, 8, 8, -56, -4, -4, 12, -33, 2));
            t.model.push_back(mirrored(mc(Part::WingLeft, 56, 88, 56, 1, 56, -56, 0, 2, 12, -33, 2)));
            t.model.push_back(mc(Part::WingRight, 112, 136, 56, 4, 4, -56, -2, -2, -56, -38, 0));
            t.model.push_back(mirrored(mc(Part::WingRight, 56, 144, 56, 1, 56, -56, 0, 2, -56, -38, 0)));
            t.model.push_back(mc(Part::Head, 0, 0, 16, 32, 16, -8, -4, -8, -16, -22, 42));
            t.model.push_back(mc(Part::Head, 0, 0, 16, 32, 16, -8, -4, -8, 16, -22, 42));
            t.model.push_back(mc(Part::LegBackRight, 112, 104, 8, 24, 8, -4, -4, -4, -12, -18, 2));
            t.model.push_back(mc(Part::LegBackLeft, 112, 104, 8, 24, 8, -4, -4, -4, 12, -18, 2));
            t.model.push_back(mc(Part::Head, 196, 0, 12, 32, 12, -6, -2, 0, 0, -6, -4));
            t.model.push_back(mc(Part::Head, 196, 0, 12, 32, 12, -6, -2, 0, 0, -6, -4));
            t.model.push_back(mc(Part::LegFrontRight, 226, 138, 6, 24, 6, -3, -1, -3, 0, -18, -1));
            t.model.push_back(mc(Part::LegFrontRight, 226, 138, 6, 24, 6, -3, -1, -3, 0, -18, -1));
            t.model.push_back(mc(Part::Head, 112, 0, 18, 6, 24, -9, 0, -20, 0, -7, 4));
            t.model.push_back(mc(Part::Head, 112, 0, 18, 6, 24, -9, 0, -20, 0, -7, 4));
            t.model.push_back(mc(Part::LegBackRight, 144, 104, 8, 4, 16, -4, 0, -12, 0, -15, 0));
            t.model.push_back(mc(Part::LegBackRight, 144, 104, 8, 4, 16, -4, 0, -12, 0, -15, 0));

        }

        {
            // The wither: the boss you build rather than the one you
            // find. Three heads, which is the whole of its look, and
            // a rattle instead of a roar.
            MobType& t = table[static_cast<size_t>(MobId::Wither)];
            t.id = MobId::Wither;
            t.experience = 50;
            t.voice = Sound::MobWitherSay;
            t.hurtVoice = Sound::MobWitherHurt;
            t.deathVoice = Sound::MobWitherDeath;
            t.name = "Wither";
            t.texture = "wither";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.3375f;
            t.height = 1.3125f;
            t.modelScale = 2.6667f;
            // Minecraft fits one on 64 square with its own layout.
            // These ribs are eighteen wide, which needs 66 across, so
            // the sheet is the wider of the two allowed shapes.
            t.spawnClass = SpawnClass::Hostile;
            t.boss = true;

            // Minecraft's numbers. Less health than the dragon and
            // more dangerous, because nothing heals it and it shoots
            // from wherever it likes.
            t.maxHealth = 300;

            // It throws and does not swing. Every mob in this game is
            // one or the other -- a test has said so since before any
            // of this -- and a wither that closed to melee would not
            // be a wither anyway: the whole of fighting one is that it
            // stays out of reach.
            t.attackDamage = 0;
            t.walkSpeed = 4.0f;
            t.limbSwing = 0.0f;
            t.hoverHeight = 4.0f;
            t.fireproof = true;

            // It never closes: it throws skulls. Fast and often, which
            // is what makes a wither a fight you take cover from.
            t.arrowDamage = 5;
            t.arrowRange = 24.0f;
            t.arrowInterval = 1.1f;
            t.shootsSkull = true;

            t.drop = Items::NetherStar;
            t.dropCount = 1;

            t.bodyColour = rgb(38, 38, 40);
            t.headColour = rgb(52, 52, 54);
            t.eyeColour = 0xFF404040;

            // A ribcage hanging under three heads. The side heads are
            // on the wing parts because those are the ones that do not
            // swing like a limb -- the dragon's tail taught that.

            // The spine, and four ribs tapering down it.

            t.model.push_back(mc(Part::Body, 0, 16, 20, 3, 3, -10, -20, 0, 0, 31, 0));
            t.model.push_back(mc(Part::Body, 0, 22, 3, 10, 3, 0, 0, 0, -2, 14, 0));
            t.model.push_back(mc(Part::Body, 24, 22, 11, 2, 2, -4, 2, 0, -2, 14, 0));
            t.model.push_back(mc(Part::Body, 24, 22, 11, 2, 2, -4, 4, 0, -2, 14, 0));
            t.model.push_back(mc(Part::Body, 24, 22, 11, 2, 2, -4, 7, 0, -2, 14, 0));
            t.model.push_back(mc(Part::Body, 12, 22, 3, 6, 3, 0, 0, 0, 0, 7, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 11, 0));
            t.model.push_back(mc(Part::Head, 32, 0, 6, 6, 6, -3, -6, -3, -9, 13, -1));
            t.model.push_back(mc(Part::Head, 32, 0, 6, 6, 6, -3, -6, -3, 9, 13, -1));

        }

        {
            // The pillager: the one that shoots. A crossbow keeps it
            // across the yard from you, which is what makes an outpost
            // a place you approach rather than walk into.
            MobType& t = table[static_cast<size_t>(MobId::Pillager)];
            t.id = MobId::Pillager;
            t.experience = 5;
            t.voice = Sound::MobPillagerSay;
            t.hurtVoice = Sound::MobPillagerHurt;
            t.deathVoice = Sound::MobPillagerDeath;
            t.name = "Pillager";
            t.texture = "pillager";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6538f;
            t.height = 2.1250f;
            t.modelScale = 0.9176f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 24;
            t.walkSpeed = 2.2f;
            t.limbSwing = 0.5f;

            // A crossbow hits harder than a bow and reloads slower,
            // which is the whole difference between the two.
            t.arrowDamage = 5;
            t.arrowRange = 16.0f;
            t.arrowInterval = 2.8f;

            t.drop = Items::Arrow;
            t.dropCount = 2;
            t.secondDrop = Items::Emerald;
            t.secondDropCount = 1;

            t.bodyColour = rgb(72, 76, 80);
            t.headColour = rgb(150, 156, 152);
            t.eyeColour = rgb(60, 70, 86);

            // The villager's own frame, which is what Mojang draws an
            // illager on too: the same robe and the same long head,
            // and only the colours say which one you are looking at.

            t.model.push_back(mc(Part::Head, 0, 0, 8, 10, 8, -4, -10, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 24, 0, 2, 4, 2, -1, -1, -6, 0, -2, 0));
            t.model.push_back(mc(Part::Body, 16, 20, 8, 12, 6, -4, -24, -3, 0, 24, 0));
            t.model.push_back(inflated(mc(Part::Body, 0, 38, 8, 18, 6, -4, -24, -3, 0, 24, 0), 0.500f));
            t.model.push_back(mc(Part::LegBackLeft, 0, 22, 4, 12, 4, -2, 0, -2, 2, 12, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 22, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 46, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 40, 46, 4, 12, 4, -1, -2, -2, 5, 2, 0));

        }

        {
            // The vindicator: the one that closes. It carries an axe
            // and it is the reason a mansion corridor is frightening
            // rather than merely dark.
            MobType& t = table[static_cast<size_t>(MobId::Vindicator)];
            t.id = MobId::Vindicator;
            t.experience = 5;
            t.voice = Sound::MobVindicatorSay;
            t.hurtVoice = Sound::MobVindicatorHurt;
            t.deathVoice = Sound::MobVindicatorDeath;
            t.name = "Vindicator";
            t.texture = "vindicator";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6538f;
            t.height = 2.1250f;
            t.modelScale = 0.9176f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 24;
            t.walkSpeed = 2.6f;
            t.limbSwing = 0.6f;

            // The hardest hand in the game short of a ravager: an axe
            // in Minecraft's hands does thirteen, and that is a death
            // in two swings to anybody in iron.
            t.attackDamage = 5;
            t.attackInterval = 1.1f;

            t.drop = Items::Emerald;
            t.dropCount = 1;
            t.secondDrop = Items::IronAxe;
            t.secondDropCount = 1;

            t.bodyColour = rgb(60, 80, 78);
            t.headColour = rgb(150, 156, 152);
            t.eyeColour = rgb(60, 70, 86);

            // The villager's own frame, which is what Mojang draws an
            // illager on too: the same robe and the same long head,
            // and only the colours say which one you are looking at.

            t.model.push_back(mc(Part::Head, 0, 0, 8, 10, 8, -4, -10, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 24, 0, 2, 4, 2, -1, -1, -6, 0, -2, 0));
            t.model.push_back(mc(Part::Body, 16, 20, 8, 12, 6, -4, 0, -3, 0, 0, 0));
            t.model.push_back(inflated(mc(Part::Body, 0, 38, 8, 18, 6, -4, 0, -3, 0, 0, 0), 0.500f));
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 8, 4, -8, -2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 8, 4, 4, -2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 38, 8, 4, 4, -4, 2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 22, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mc(Part::LegBackLeft, 0, 22, 4, 12, 4, -2, 0, -2, 2, 12, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 46, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 40, 46, 4, 12, 4, -1, -2, -2, 5, 2, 0));

        }

        {
            // The evoker: what a mansion is actually for. It is the
            // only thing in the game that leaves a totem, and a totem
            // is the only second chance there is.
            MobType& t = table[static_cast<size_t>(MobId::Evoker)];
            t.id = MobId::Evoker;
            t.experience = 10;
            t.voice = Sound::MobEvokerSay;
            t.hurtVoice = Sound::MobEvokerHurt;
            t.deathVoice = Sound::MobEvokerDeath;
            t.name = "Evoker";
            t.texture = "evoker";
            t.packSheet = "illager/evoker.png";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6538f;
            t.height = 2.1250f;
            t.modelScale = 0.9176f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 24;
            t.walkSpeed = 1.8f;
            t.limbSwing = 0.4f;

            t.conjuresFangs = true;
            t.arrowDamage = 6;
            t.arrowRange = 12.0f;
            t.arrowInterval = 5.0f;

            t.drop = Items::TotemOfUndying;
            t.dropCount = 1;
            t.secondDrop = Items::Emerald;
            t.secondDropCount = 2;

            t.bodyColour = rgb(226, 226, 220);
            t.headColour = rgb(150, 156, 152);
            t.eyeColour = rgb(60, 70, 86);

            // The villager's own frame, which is what Mojang draws an
            // illager on too: the same robe and the same long head,
            // and only the colours say which one you are looking at.

            t.model.push_back(mc(Part::Head, 0, 0, 8, 10, 8, -4, -10, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 24, 0, 2, 4, 2, -1, -1, -6, 0, -2, 0));
            t.model.push_back(mc(Part::Body, 16, 20, 8, 12, 6, -4, 0, -3, 0, 0, 0));
            t.model.push_back(inflated(mc(Part::Body, 0, 38, 8, 18, 6, -4, 0, -3, 0, 0, 0), 0.500f));
            t.model.push_back(mc(Part::LegBackLeft, 0, 22, 4, 12, 4, -2, 0, -2, 2, 12, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 22, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 8, 4, -8, -2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 8, 4, 4, -2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 38, 8, 4, 4, -4, 2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 46, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 40, 46, 4, 12, 4, -1, -2, -2, 5, 2, 0));

        }

        {
            // The ravager: the thing the illagers bring with them. It
            // is slow, it is enormous, and nothing else in the
            // Overworld hits as hard.
            MobType& t = table[static_cast<size_t>(MobId::Ravager)];
            t.id = MobId::Ravager;
            t.experience = 20;
            t.voice = Sound::MobRavagerSay;
            t.hurtVoice = Sound::MobRavagerHurt;
            t.deathVoice = Sound::MobRavagerDeath;
            t.name = "Ravager";
            t.texture = "ravager";
            t.sheetWidth = 128;
            t.sheetHeight = 128;
            t.width = 2.0497f;
            t.height = 2.3125f;
            t.modelScale = 0.9514f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 100;
            t.walkSpeed = 2.0f;
            t.limbSwing = 0.5f;

            t.attackDamage = 12;
            t.attackReach = 1.6f;
            t.attackInterval = 1.6f;

            // Minecraft gives up a saddle, which this engine has no
            // use for: nothing here needs one to be ridden. Hide and
            // the emeralds it was carrying instead.
            t.drop = Items::Leather;
            t.dropCount = 3;
            t.secondDrop = Items::Emerald;
            t.secondDropCount = 2;

            t.bodyColour = rgb(76, 72, 66);
            t.headColour = rgb(92, 86, 78);
            t.eyeColour = rgb(200, 60, 40);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(54, 50, 46);

            // A barrel on four legs with a head slung off the front of
            // it, horns included. Thirty-five pixels tall at the back,
            // which is the two and a bit blocks it collides at.

            t.model.push_back(turned(mc(Part::Body, 0, 55, 14, 16, 20, -7, -7, -4, 0, 5, 2), 1.5708f, -0.0000f, -0.0000f));
            t.model.push_back(turned(mc(Part::Body, 0, 91, 12, 13, 18, -6, 9, -4, 0, 5, 2), 1.5708f, -0.0000f, -0.0000f));
            t.model.push_back(mc(Part::Head, 0, 36, 16, 3, 16, -8, -1, -14, 0, 9, -10));
            t.model.push_back(mc(Part::Head, 68, 73, 10, 10, 18, -5, -11, 10, 0, 4, -20));
            t.model.push_back(mc(Part::Head, 0, 0, 16, 20, 16, -8, -6, -14, 0, -4, -10));
            t.model.push_back(mc(Part::Head, 0, 0, 4, 8, 4, -2, 8, -18, 0, -4, -10));
            t.model.push_back(mc(Part::LegBackRight, 96, 0, 8, 37, 8, 0, -7, -5, -12, -6, 22));
            t.model.push_back(mc(Part::LegBackLeft, 96, 0, 8, 37, 8, 0, -7, -5, 4, -6, 22));
            t.model.push_back(mc(Part::LegFrontRight, 64, 0, 8, 37, 8, -8, -11, -4, -4, -2, -4));
            t.model.push_back(mc(Part::LegFrontRight, 64, 0, 8, 37, 8, 8, -11, -4, -4, -2, -4));
            t.model.push_back(turned(mc(Part::Head, 74, 55, 2, 14, 4, -5, -14, -1, -5, -3, -19), 1.0472f, -0.0000f, -0.0000f));
            t.model.push_back(turned(mc(Part::Head, 74, 55, 2, 14, 4, 13, -14, -1, -5, -3, -19), 1.0472f, -0.0000f, -0.0000f));

        }

        {
            // The slime. Minecraft's is a cube with a face in it, and
            // so is this: there is nothing else to a slime.
            MobType& t = table[static_cast<size_t>(MobId::Slime)];
            t.id = MobId::Slime;
            t.experience = 4;
            t.voice = Sound::MobSlimeSay;
            t.hurtVoice = Sound::MobSlimeHurt;
            t.deathVoice = Sound::MobSlimeDeath;
            t.name = "Slime";
            t.texture = "slime";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 0.3750f;
            t.height = 0.3750f;
            t.modelScale = 2.7733f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 16;
            t.walkSpeed = 1.4f;
            t.limbSwing = 0.0f;
            t.attackDamage = 4;
            t.attackInterval = 1.0f;

            // Nothing: a big slime splits into small ones, and it is
            // the small ones that leave the slimeballs. Killing the
            // big one and getting nothing is the point of the split.
            t.bodyColour = rgb(104, 182, 90);
            t.headColour = rgb(124, 198, 108);
            t.eyeColour = rgb(40, 60, 36);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(74, 150, 64);

            t.model.push_back(mc(Part::Body, 0, 16, 6, 6, 6, -3, 17, -3, 0, 1, 0));
            t.model.push_back(mc(Part::Head, 32, 0, 2, 2, 2, -3, 18, -4, 0, 1, 0));
            t.model.push_back(mc(Part::Head, 32, 4, 2, 2, 2, 1, 18, -4, 0, 1, 0));
            t.model.push_back(mc(Part::Head, 32, 8, 1, 1, 1, 0, 21, -4, 0, 1, 0));

        }

        {
            // What a slime splits into, and where the slimeballs come
            // from. Half the size and a quarter of the trouble.
            MobType& t = table[static_cast<size_t>(MobId::SlimeSmall)];
            t.id = MobId::SlimeSmall;
            t.experience = 1;
            t.voice = Sound::MobSlimeSmallSay;
            t.hurtVoice = Sound::MobSlimeSmallHurt;
            t.deathVoice = Sound::MobSlimeSmallDeath;
            t.name = "Small Slime";
            t.texture = "slime";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 0.3750f;
            t.height = 0.3750f;
            t.modelScale = 1.3867f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 4;
            t.walkSpeed = 1.8f;
            t.limbSwing = 0.0f;
            t.voicePitch = 1.5f;
            t.attackDamage = 2;
            t.attackInterval = 0.9f;

            t.drop = Items::Slimeball;
            t.dropCount = 1;

            t.bodyColour = rgb(104, 182, 90);
            t.headColour = rgb(124, 198, 108);
            t.eyeColour = rgb(40, 60, 36);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(74, 150, 64);

            t.model.push_back(mc(Part::Body, 0, 16, 6, 6, 6, -3, 17, -3, 0, 1, 0));
            t.model.push_back(mc(Part::Head, 32, 0, 2, 2, 2, -3, 18, -4, 0, 1, 0));
            t.model.push_back(mc(Part::Head, 32, 4, 2, 2, 2, 1, 18, -4, 0, 1, 0));
            t.model.push_back(mc(Part::Head, 32, 8, 1, 1, 1, 0, 21, -4, 0, 1, 0));

        }

        {
            // The bat. It does nothing, it is worth nothing, and a cave
            // without one is a cave nothing lives in.
            MobType& t = table[static_cast<size_t>(MobId::Bat)];
            t.id = MobId::Bat;
            t.experience = 0;
            t.voice = Sound::MobBatSay;
            t.hurtVoice = Sound::MobBatHurt;
            t.deathVoice = Sound::MobBatDeath;
            t.name = "Bat";
            t.texture = "bat";
            t.sheetWidth = 32;
            t.sheetHeight = 32;
            t.width = 0.4514f;
            t.height = 0.8125f;
            t.modelScale = 1.1077f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 6;
            t.walkSpeed = 2.0f;
            t.limbSwing = 0.0f;
            t.voicePitch = 1.3f;

            // It flies: held off whatever is under it rather than
            // walking on it, the way a blaze is.
            t.hoverHeight = 2.4f;

            t.ambientMinSeconds = 10.0f;
            t.ambientMaxSeconds = 30.0f;

            t.bodyColour = rgb(68, 54, 44);
            t.headColour = rgb(84, 66, 52);
            t.eyeColour = rgb(190, 60, 50);
            t.pattern = MobType::Pattern::Belly;

            t.model.push_back(mc(Part::Head, 0, 7, 4, 3, 2, -2, -3, -1, 0, 17, 0));
            t.model.push_back(mc(Part::Head, 1, 15, 3, 5, 1, -2, -4, 0, -2, 15, 0));
            t.model.push_back(mc(Part::Head, 8, 15, 3, 5, 1, 0, -3, 0, 1, 14, 0));
            t.model.push_back(mc(Part::Body, 0, 0, 3, 5, 2, -2, 0, -1, 0, 17, 0));
            t.model.push_back(mc(Part::LegBackRight, 16, 16, 3, 2, 1, -2, 0, 0, 0, 22, 0));
            t.model.push_back(mc(Part::WingRight, 12, 0, 2, 7, 1, -2, -2, 0, -2, 17, 0));
            t.model.push_back(mc(Part::WingRight, 16, 0, 6, 8, 1, -6, -2, 0, -4, 17, 0));
            t.model.push_back(mc(Part::WingLeft, 12, 7, 2, 7, 1, 0, -2, 0, 2, 17, 0));
            t.model.push_back(mc(Part::WingLeft, 16, 8, 6, 8, 1, 0, -2, 0, 4, 17, 0));

        }

        {
            // The cave spider: a spider at half the size with poison in
            // it. The mineshafts have been empty since they were dug.
            MobType& t = table[static_cast<size_t>(MobId::CaveSpider)];
            t.secondDrop = Items::SpiderEye;
            t.secondDropCount = 1;
            t.id = MobId::CaveSpider;
            t.experience = 5;
            t.voice = Sound::MobCaveSpiderSay;
            t.hurtVoice = Sound::MobCaveSpiderHurt;
            t.deathVoice = Sound::MobCaveSpiderDeath;
            t.name = "Cave Spider";
            t.texture = "cave_spider";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 0.7000f;
            t.height = 0.5000f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 12;
            // Half again smaller than a spider, which is what lets one
            // through a gap you thought was safe.
            t.walkSpeed = 2.8f;
            t.limbSwing = 0.3f;
            t.voicePitch = 1.7f;
            t.attackDamage = 2;
            t.attackInterval = 0.8f;
            t.attackReach = 1.0f;

            t.drop = Items::StringItem;
            t.dropCount = 2;

            t.bodyColour = rgb(22, 60, 72);
            t.headColour = rgb(30, 74, 88);
            t.eyeColour = rgb(200, 60, 50);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(14, 40, 50);

            addSpiderLeg(t.model, Part::LegBackRight,   2, LEG_WIDE,   LEG_WIDE);
            addSpiderLeg(t.model, Part::LegBackLeft,    1, LEG_NARROW, LEG_TURN);
            addSpiderLeg(t.model, Part::LegFrontRight,  0, LEG_NARROW, -LEG_TURN);
            addSpiderLeg(t.model, Part::LegFrontLeft,  -1, LEG_WIDE,   -LEG_WIDE);

            t.model.push_back(mc(Part::Body, 0, 0, 6, 6, 6, -3, -3, -3, 0, 20, 0));
            t.model.push_back(mc(Part::Head, 32, 4, 8, 8, 8, -4, -4, -8, 0, 20, -3));
            t.model.push_back(mc(Part::Body, 0, 12, 10, 8, 12, -5, -4, -6, 0, 20, 9));
            t.model.push_back(mc(Part::LegBackRight, 18, 0, 16, 2, 2, -15, -1, -1, -4, 20, 2));
            t.model.push_back(mc(Part::LegBackLeft, 18, 0, 16, 2, 2, -1, -1, -1, 4, 20, 2));
            t.model.push_back(mc(Part::LegBackRight, 18, 0, 16, 2, 2, -15, -1, -1, -4, 20, 1));
            t.model.push_back(mc(Part::LegBackLeft, 18, 0, 16, 2, 2, -1, -1, -1, 4, 20, 1));
            t.model.push_back(mc(Part::LegBackRight, 18, 0, 16, 2, 2, -15, -1, -1, -4, 20, 0));
            t.model.push_back(mc(Part::LegBackLeft, 18, 0, 16, 2, 2, -1, -1, -1, 4, 20, 0));
            t.model.push_back(mc(Part::LegFrontRight, 18, 0, 16, 2, 2, -15, -1, -1, -4, 20, -1));
            t.model.push_back(mc(Part::LegFrontLeft, 18, 0, 16, 2, 2, -1, -1, -1, 4, 20, -1));

        }

        {
            // The silverfish: the small thing in the walls of a
            // stronghold. It is barely worth killing and it is the
            // reason the walls of a stronghold are frightening.
            MobType& t = table[static_cast<size_t>(MobId::Silverfish)];
            t.id = MobId::Silverfish;
            t.experience = 5;
            t.voice = Sound::MobSilverfishSay;
            t.hurtVoice = Sound::MobSilverfishHurt;
            t.deathVoice = Sound::MobSilverfishDeath;
            t.name = "Silverfish";
            t.texture = "silverfish";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 0.6667f;
            t.height = 0.5000f;
            t.modelScale = 0.6000f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 8;
            t.walkSpeed = 2.6f;
            t.limbSwing = 0.2f;
            t.voicePitch = 1.6f;
            t.attackDamage = 1;
            t.attackInterval = 0.7f;
            t.attackReach = 0.8f;

            t.bodyColour = rgb(112, 112, 116);
            t.headColour = rgb(140, 140, 146);
            t.eyeColour = rgb(40, 40, 44);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(76, 76, 80);

            // Three segments on the floor, the middle one tallest, so
            // it reads as a thing rather than as a brick.

            t.model.push_back(mc(Part::Body, 0, 0, 3, 2, 2, -2, 0, -1, 0, 22, -4));
            t.model.push_back(mc(Part::Body, 0, 4, 4, 3, 2, -2, 0, -1, 0, 21, -2));
            t.model.push_back(mc(Part::Body, 0, 9, 6, 4, 3, -3, 0, -2, 0, 20, 1));
            t.model.push_back(mc(Part::Body, 0, 16, 3, 3, 3, -2, 0, -2, 0, 21, 4));
            t.model.push_back(mc(Part::Body, 0, 22, 2, 2, 3, -1, 0, -2, 0, 22, 7));
            t.model.push_back(mc(Part::Body, 11, 0, 2, 1, 2, -1, 0, -1, 0, 23, 10));
            t.model.push_back(mc(Part::Body, 13, 4, 1, 1, 2, 0, 0, -1, 0, 23, 12));
            t.model.push_back(mc(Part::Body, 20, 0, 10, 8, 3, -5, 0, -2, 0, 16, 1));
            t.model.push_back(mc(Part::Body, 20, 11, 6, 4, 3, -3, 0, -2, 0, 20, 7));
            t.model.push_back(mc(Part::Body, 20, 18, 6, 5, 2, -3, 0, -2, 0, 19, -2));

        }

        {
            // The piglin: what a zombified one used to be. Neutral,
            // like Minecraft's -- it minds its own business until you
            // give it a reason not to, which is what makes a bastion
            // somewhere you can walk through if you are careful.
            MobType& t = table[static_cast<size_t>(MobId::Piglin)];
            t.id = MobId::Piglin;
            t.experience = 5;
            t.voice = Sound::MobPiglinSay;
            t.hurtVoice = Sound::MobPiglinHurt;
            t.deathVoice = Sound::MobPiglinDeath;
            t.name = "Piglin";
            t.texture = "piglin";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6150f;
            t.height = 1.9988f;
            t.modelScale = 0.9756f;
            t.spawnClass = SpawnClass::Hostile;
            t.neutral = true;
            t.dimension = Dimension::Nether;
            // Minecraft's piglins and hoglins burn like anything else.
            // Here nothing teaches a mob to walk round a lava lake, so
            // one that was not fireproof would be one that walked into
            // the nearest lake and died before you ever met it.
            t.fireproof = true;
            t.maxHealth = 16;
            t.walkSpeed = 2.3f;
            t.limbSwing = 0.5f;
            t.attackDamage = 5;

            t.drop = Items::GoldNugget;
            t.dropCount = 2;

            t.bodyColour = rgb(96, 70, 56);
            t.headColour = rgb(234, 168, 160);
            t.eyeColour = rgb(40, 32, 28);

            // The snout, which is what tells a piglin from a man at
            // any distance worth looking from.

            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(inflated(mc(Part::Body, 16, 32, 8, 12, 4, -4, 0, -2, 0, 0, 0), 0.250f));
            t.model.push_back(inflated(mc(Part::Head, 0, 0, 10, 8, 8, -5, -8, -4, 0, 0, 0), -0.020f));
            t.model.push_back(mc(Part::Head, 31, 1, 4, 4, 1, -2, -4, -5, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 2, 4, 1, 2, 1, 2, -2, -5, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 2, 0, 1, 2, 1, -3, -2, -5, 0, 0, 0));
            t.model.push_back(turned(mc(Part::Head, 51, 6, 1, 5, 4, -1, 0, -2, 5, -6, 0), 0.0000f, 0.0000f, 0.5236f));
            t.model.push_back(turned(mc(Part::Head, 39, 6, 1, 5, 4, 0, 0, -2, -5, -6, 0), 0.0000f, 0.0000f, -0.5236f));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(inflated(mc(Part::LegFrontRight, 40, 32, 4, 12, 4, -3, -2, -2, -5, 2, 0), 0.250f));
            t.model.push_back(mc(Part::LegFrontLeft, 32, 48, 4, 12, 4, -1, -2, -2, 5, 2, 0));
            t.model.push_back(inflated(mc(Part::LegFrontLeft, 48, 48, 4, 12, 4, -1, -2, -2, 5, 2, 0), 0.250f));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(inflated(mc(Part::LegBackRight, 0, 32, 4, 12, 4, -2, 0, -2, -2, 12, 0), 0.250f));
            t.model.push_back(mc(Part::LegBackLeft, 16, 48, 4, 12, 4, -2, 0, -2, 2, 12, 0));
            t.model.push_back(inflated(mc(Part::LegBackLeft, 0, 48, 4, 12, 4, -2, 0, -2, 2, 12, 0), 0.250f));

        }

        {
            // The brute, which is not neutral about anything. It
            // guards a bastion and it does not care what you are
            // wearing.
            MobType& t = table[static_cast<size_t>(MobId::PiglinBrute)];
            t.id = MobId::PiglinBrute;
            t.experience = 20;
            t.voice = Sound::MobPiglinBruteSay;
            t.hurtVoice = Sound::MobPiglinBruteHurt;
            t.deathVoice = Sound::MobPiglinBruteDeath;
            t.name = "Piglin Brute";
            t.texture = "piglin_brute";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6150f;
            t.height = 1.9988f;
            t.modelScale = 0.9756f;
            t.spawnClass = SpawnClass::Hostile;
            t.dimension = Dimension::Nether;
            // Minecraft's piglins and hoglins burn like anything else.
            // Here nothing teaches a mob to walk round a lava lake, so
            // one that was not fireproof would be one that walked into
            // the nearest lake and died before you ever met it.
            t.fireproof = true;
            t.maxHealth = 50;
            t.walkSpeed = 2.4f;
            t.limbSwing = 0.5f;
            t.attackDamage = 7;
            t.attackInterval = 1.1f;

            t.drop = Items::GoldNugget;
            t.dropCount = 4;

            t.bodyColour = rgb(66, 50, 44);
            t.headColour = rgb(214, 150, 142);
            t.eyeColour = rgb(40, 32, 28);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(44, 32, 28);

            // The snout, which is what tells a piglin from a man at
            // any distance worth looking from.

            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(inflated(mc(Part::Body, 16, 32, 8, 12, 4, -4, 0, -2, 0, 0, 0), 0.250f));
            t.model.push_back(inflated(mc(Part::Head, 0, 0, 10, 8, 8, -5, -8, -4, 0, 0, 0), -0.020f));
            t.model.push_back(mc(Part::Head, 31, 1, 4, 4, 1, -2, -4, -5, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 2, 4, 1, 2, 1, 2, -2, -5, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 2, 0, 1, 2, 1, -3, -2, -5, 0, 0, 0));
            t.model.push_back(turned(mc(Part::Head, 51, 6, 1, 5, 4, -1, 0, -2, 5, -6, 0), 0.0000f, 0.0000f, 0.5236f));
            t.model.push_back(turned(mc(Part::Head, 39, 6, 1, 5, 4, 0, 0, -2, -5, -6, 0), 0.0000f, 0.0000f, -0.5236f));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(inflated(mc(Part::LegFrontRight, 40, 32, 4, 12, 4, -3, -2, -2, -5, 2, 0), 0.250f));
            t.model.push_back(mc(Part::LegFrontLeft, 32, 48, 4, 12, 4, -1, -2, -2, 5, 2, 0));
            t.model.push_back(inflated(mc(Part::LegFrontLeft, 48, 48, 4, 12, 4, -1, -2, -2, 5, 2, 0), 0.250f));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(inflated(mc(Part::LegBackRight, 0, 32, 4, 12, 4, -2, 0, -2, -2, 12, 0), 0.250f));
            t.model.push_back(mc(Part::LegBackLeft, 16, 48, 4, 12, 4, -2, 0, -2, 2, 12, 0));
            t.model.push_back(inflated(mc(Part::LegBackLeft, 0, 48, 4, 12, 4, -2, 0, -2, 2, 12, 0), 0.250f));

        }

        {
            // The hoglin: the Nether's own livestock, in the sense
            // that it is made of meat and would rather you were.
            MobType& t = table[static_cast<size_t>(MobId::Hoglin)];
            t.id = MobId::Hoglin;
            t.experience = 5;
            t.voice = Sound::MobHoglinSay;
            t.hurtVoice = Sound::MobHoglinHurt;
            t.deathVoice = Sound::MobHoglinDeath;
            t.name = "Hoglin";
            t.texture = "hoglin";
            t.packSheet = "hoglin/hoglin.png";
            t.sheetWidth = 128;
            t.sheetHeight = 64;
            t.width = 1.9961f;
            t.height = 2.0013f;
            t.modelScale = 0.6996f;
            t.spawnClass = SpawnClass::Hostile;
            t.dimension = Dimension::Nether;
            // Minecraft's piglins and hoglins burn like anything else.
            // Here nothing teaches a mob to walk round a lava lake, so
            // one that was not fireproof would be one that walked into
            // the nearest lake and died before you ever met it.
            t.fireproof = true;
            t.maxHealth = 40;
            t.walkSpeed = 2.4f;
            t.limbSwing = 0.5f;
            t.attackDamage = 6;
            t.attackReach = 1.4f;

            t.drop = Items::RawPorkchop;
            t.dropCount = 3;
            t.secondDrop = Items::Leather;
            t.secondDropCount = 1;

            t.bodyColour = rgb(142, 86, 70);
            t.headColour = rgb(156, 96, 78);
            t.eyeColour = rgb(40, 28, 24);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(106, 60, 48);

            // The tusks, which are the whole of why you run.

            t.model.push_back(inflated(mc(Part::Body, 1, 1, 16, 14, 26, -8, -6, -4, 0, 5, -3), 0.020f));
            t.model.push_back(inflated(mc(Part::Body, 90, 33, 1, 10, 19, 0, -13, -7, 0, 5, -3), 0.020f));
            t.model.push_back(turned(mc(Part::Head, 61, 1, 14, 6, 19, -7, -5, -19, 0, 2, -5), 0.8727f, 0.0000f, 0.0000f));
            t.model.push_back(turned(mc(Part::Head, 1, 13, 2, 11, 2, -8, -11, -14, 0, 2, -5), 0.8727f, 0.0000f, 0.0000f));
            t.model.push_back(turned(mc(Part::Head, 1, 13, 2, 11, 2, 6, -11, -14, 0, 2, -5), 0.8727f, 0.0000f, 0.0000f));
            t.model.push_back(turned(mc(Part::Head, 1, 1, 6, 1, 4, -6, 0, -3, -7, -3, -7), 0.0000f, 0.0000f, 0.8727f));
            t.model.push_back(turned(mc(Part::Head, 1, 6, 6, 1, 4, 0, 0, -3, 7, -3, -7), 0.0000f, 0.0000f, -0.8727f));
            t.model.push_back(mc(Part::LegBackLeft, 21, 45, 5, 11, 5, -14, -3, -4, 6, 16, 17));
            t.model.push_back(mc(Part::LegBackRight, 0, 45, 5, 11, 5, 9, -3, -4, -6, 16, 17));
            t.model.push_back(mc(Part::LegFrontRight, 66, 42, 6, 14, 6, -2, -2, -3, -6, 12, -3));
            t.model.push_back(mc(Part::LegFrontLeft, 41, 42, 6, 14, 6, -4, -2, -3, 6, 12, -3));

        }

        {
            // The strider: the one way across a lava sea. It attacks
            // nobody, nothing in the Nether attacks it, and it walks
            // on the surface of the lava the way a boat sits on water.
            MobType& t = table[static_cast<size_t>(MobId::Strider)];
            t.id = MobId::Strider;
            t.experience = 1;
            t.voice = Sound::MobStriderSay;
            t.hurtVoice = Sound::MobStriderHurt;
            t.deathVoice = Sound::MobStriderDeath;
            t.name = "Strider";
            t.texture = "strider";
            t.sheetWidth = 64;
            t.sheetHeight = 128;
            t.width = 0.9265f;
            t.height = 1.7500f;
            t.modelScale = 0.9714f;
            t.spawnClass = SpawnClass::Passive;
            t.dimension = Dimension::Nether;
            t.fireproof = true;
            t.lavaWalker = true;
            t.maxHealth = 20;
            t.walkSpeed = 1.6f;
            t.limbSwing = 0.7f;

            t.rideable = true;
            t.saddleRide = true;
            t.saddleHeight = 1.6f;

            t.drop = Items::StringItem;
            t.dropCount = 2;

            t.bodyColour = rgb(148, 48, 54);
            t.headColour = rgb(170, 60, 64);
            t.eyeColour = rgb(226, 214, 200);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(102, 30, 36);

            // A tall slab on two legs, which is the whole of it.

            t.model.push_back(mc(Part::LegBackRight, 0, 32, 4, 16, 4, -2, 0, -2, -4, 8, 0));
            t.model.push_back(mc(Part::LegBackLeft, 0, 55, 4, 16, 4, -2, 0, -2, 4, 8, 0));
            t.model.push_back(mc(Part::Body, 0, 0, 16, 14, 16, -8, -12, -8, 0, 8, 0));
            t.model.push_back(mc(Part::Body, 16, 65, 12, 1, 16, 0, 0, -8, 8, 5, 0));
            t.model.push_back(mc(Part::Body, 16, 49, 12, 1, 16, 0, 0, -8, 8, 0, 0));
            t.model.push_back(mc(Part::Body, 16, 33, 12, 1, 16, 0, 0, -8, 8, -4, 0));
            t.model.push_back(mc(Part::Body, 16, 33, 12, 1, 16, -12, 0, -8, -8, -4, 0));
            t.model.push_back(mc(Part::Body, 16, 49, 12, 1, 16, -12, 0, -8, -8, 0, 0));
            t.model.push_back(mc(Part::Body, 16, 65, 12, 1, 16, -12, 0, -8, -8, 5, 0));

        }

        // The six in the sea. All of them live in the water the way a
        // squid does, and none of them can be put anywhere else.
        {
            // The cod: the ordinary fish, and the one you eat.
            MobType& t = table[static_cast<size_t>(MobId::Cod)];
            t.id = MobId::Cod;
            t.experience = 1;
            t.voice = Sound::MobCodSay;
            t.hurtVoice = Sound::MobCodHurt;
            t.deathVoice = Sound::MobCodDeath;
            t.name = "Cod";
            t.texture = "cod";
            t.sheetWidth = 32;
            t.sheetHeight = 32;
            t.width = 0.6250f;
            t.height = 0.3750f;
            t.modelScale = 0.8000f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 3;
            t.walkSpeed = 2.2f;
            t.limbSwing = 0.0f;
            t.voicePitch = 1.6f;
            t.aquatic = true;
            t.hoverHeight = 1.8f;

            t.drop = Items::RawCod;
            t.dropCount = 1;

            t.bodyColour = rgb(186, 160, 118);
            t.headColour = rgb(206, 182, 140);
            t.eyeColour = rgb(30, 30, 36);
            t.pattern = MobType::Pattern::Belly;
            t.markColour = rgb(238, 226, 198);

            // A body, a tail and a fin: at half a block long there is
            // nothing else to put on one. Long along z, because that
            // is the way everything here faces -- the first pair of
            // fish were built across their own direction of travel
            // and swam through the sea sideways.

            t.model.push_back(mc(Part::Body, 0, 0, 2, 4, 7, -1, -4, 1, 0, 23, 0));
            t.model.push_back(mirrored(mc(Part::Body, 20, 6, 1, 1, 6, 0, -5, 0, 0, 23, 0)));
            t.model.push_back(mirrored(mc(Part::Body, 22, 1, 1, 1, 2, 0, 0, 3, 0, 23, 0)));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 3, 1, -1, -2, -3, 0, 21, 0));
            t.model.push_back(mc(Part::Head, 11, 0, 2, 4, 3, -1, -2, -2, 0, 21, 0));
            t.model.push_back(turned(mc(Part::WingLeft, 24, 4, 2, 1, 2, 0, 0, 0, 1, 22, 0), 0.0000f, -0.0000f, -0.6109f));
            t.model.push_back(turned(mc(Part::WingRight, 24, 1, 2, 1, 2, -2, 0, 0, -1, 22, 0), 0.0000f, -0.0000f, 0.6109f));
            t.model.push_back(mc(Part::WingRight, 20, 1, 1, 4, 6, 0, -4, 0, 0, 23, 8));

        }

        {
            // The salmon: bigger, redder, and worth more cooked.
            MobType& t = table[static_cast<size_t>(MobId::Salmon)];
            t.id = MobId::Salmon;
            t.experience = 1;
            t.voice = Sound::MobSalmonSay;
            t.hurtVoice = Sound::MobSalmonHurt;
            t.deathVoice = Sound::MobSalmonDeath;
            t.name = "Salmon";
            t.texture = "salmon";
            t.sheetWidth = 32;
            t.sheetHeight = 32;
            t.width = 1.0938f;
            t.height = 0.6250f;
            t.modelScale = 0.6400f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 3;
            t.walkSpeed = 2.4f;
            t.limbSwing = 0.0f;
            t.voicePitch = 1.4f;
            t.aquatic = true;
            t.hoverHeight = 2.0f;

            t.drop = Items::RawSalmon;
            t.dropCount = 1;

            t.bodyColour = rgb(168, 78, 62);
            t.headColour = rgb(188, 104, 86);
            t.eyeColour = rgb(30, 30, 36);
            t.pattern = MobType::Pattern::Belly;
            t.markColour = rgb(226, 182, 162);

            t.model.push_back(mc(Part::Body, 0, 0, 3, 5, 8, -2, -8, 0, 0, 25, -4));
            t.model.push_back(mc(Part::Body, 0, 13, 3, 5, 8, -2, -8, 0, 0, 25, 4));
            t.model.push_back(mc(Part::Body, 4, 2, 1, 2, 2, 0, -6, 0, 0, 20, 2));
            t.model.push_back(mc(Part::Body, 2, 3, 1, 2, 3, 0, -6, 0, 0, 20, 4));
            t.model.push_back(mc(Part::WingRight, 20, 10, 1, 5, 6, 0, -8, 0, 0, 25, 12));
            t.model.push_back(mc(Part::Head, 22, 0, 2, 4, 3, -1, -6, -3, 0, 22, -4));
            t.model.push_back(turned(mc(Part::WingLeft, 2, 0, 2, 1, 2, -2, -3, 0, 2, 24, -4), 0.0000f, -0.0000f, -0.6109f));
            t.model.push_back(turned(mirrored(mc(Part::WingRight, 2, 0, 2, 1, 2, 0, -3, 0, -2, 24, -4)), 0.0000f, -0.0000f, 0.6109f));

        }

        {
            // The pufferfish: the one thing in the sea you should not
            // eat, and the only food in the game that is a mistake.
            MobType& t = table[static_cast<size_t>(MobId::Pufferfish)];
            t.id = MobId::Pufferfish;
            t.experience = 1;
            t.voice = Sound::MobPufferfishSay;
            t.hurtVoice = Sound::MobPufferfishHurt;
            t.deathVoice = Sound::MobPufferfishDeath;
            t.name = "Pufferfish";
            t.texture = "pufferfish";
            t.sheetWidth = 32;
            t.sheetHeight = 32;
            t.width = 0.1875f;
            t.height = 0.1875f;
            t.modelScale = 3.7333f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 3;
            t.walkSpeed = 1.4f;
            t.limbSwing = 0.0f;
            t.voicePitch = 1.8f;
            t.aquatic = true;
            t.hoverHeight = 1.6f;

            t.drop = Items::Pufferfish;
            t.dropCount = 1;

            t.bodyColour = rgb(220, 180, 60);
            t.headColour = rgb(234, 200, 96);
            t.eyeColour = rgb(30, 30, 36);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(150, 120, 36);

            t.model.push_back(mc(Part::Body, 0, 27, 3, 2, 3, -2, -2, -2, 0, 24, 0));
            t.model.push_back(mc(Part::Body, 24, 6, 1, 1, 1, 0, -3, -2, 0, 24, 0));
            t.model.push_back(mc(Part::Body, 28, 6, 1, 1, 1, -2, -3, -2, 0, 24, 0));
            t.model.push_back(mirrored(mc(Part::WingRight, 3, 0, 3, 1, 3, -2, -1, 2, 0, 24, 0)));
            t.model.push_back(mc(Part::WingLeft, 25, 0, 1, 1, 2, -5, 4, -2, 6, 19, 0));
            t.model.push_back(mc(Part::WingRight, 25, 0, 1, 1, 2, 4, 4, -2, -6, 19, 0));

        }

        {
            // The dolphin: the one thing in the sea that plays. It is
            // not food and it is not a fight; it is the reason an
            // ocean is worth crossing on the surface.
            MobType& t = table[static_cast<size_t>(MobId::Dolphin)];
            t.id = MobId::Dolphin;
            t.experience = 3;
            t.voice = Sound::MobDolphinSay;
            t.hurtVoice = Sound::MobDolphinHurt;
            t.deathVoice = Sound::MobDolphinDeath;
            t.name = "Dolphin";
            t.texture = "dolphin";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 1.1216f;
            t.height = 0.7478f;
            t.modelScale = 0.8024f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 10;
            t.walkSpeed = 3.6f;
            t.limbSwing = 0.0f;
            t.aquatic = true;
            t.hoverHeight = 2.6f;

            t.drop = Items::RawCod;
            t.dropCount = 1;

            t.bodyColour = rgb(96, 128, 150);
            t.headColour = rgb(116, 148, 170);
            t.eyeColour = rgb(24, 26, 32);
            t.pattern = MobType::Pattern::Belly;
            t.markColour = rgb(226, 236, 240);

            t.model.push_back(mc(Part::Body, 0, 13, 8, 7, 13, -4, -7, 0, 0, 23, -3));
            t.model.push_back(mc(Part::Head, 0, 0, 8, 7, 6, -4, -7, -6, 0, 23, -3));
            t.model.push_back(mc(Part::Head, 0, 13, 2, 2, 4, -1, -2, 0, 0, 23, -13));
            t.model.push_back(mc(Part::Body, 0, 33, 4, 5, 11, -2, -2, -1, 0, 21, 11));
            t.model.push_back(mc(Part::WingRight, 0, 49, 10, 1, 6, -5, 0, -1, 0, 21, 20));
            t.model.push_back(turned(mc(Part::WingRight, 29, 0, 1, 5, 4, 0, -4, -1, 0, 16, 2), -0.5236f, 0.0000f, 0.0000f));
            t.model.push_back(turned(mc(Part::WingLeft, 40, 0, 8, 1, 4, 0, -1, -2, 3, 22, -1), 0.0000f, 0.4363f, -0.3491f));
            t.model.push_back(turned(mc(Part::WingRight, 40, 6, 8, 1, 4, -8, -1, -2, -3, 22, -1), 0.0000f, -0.4363f, 0.3491f));

        }

        {
            // The turtle: it swims, it comes ashore, and it is the one
            // thing in the sea that is not in a hurry.
            MobType& t = table[static_cast<size_t>(MobId::Turtle)];
            t.id = MobId::Turtle;
            t.experience = 1;
            t.voice = Sound::MobTurtleSay;
            t.hurtVoice = Sound::MobTurtleHurt;
            t.deathVoice = Sound::MobTurtleDeath;
            t.name = "Turtle";
            t.texture = "turtle";
            t.sheetWidth = 128;
            t.sheetHeight = 64;
            t.width = 3.7500f;
            t.height = 1.2500f;
            t.modelScale = 0.3200f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 30;
            t.walkSpeed = 0.8f;
            t.limbSwing = 0.5f;
            t.voicePitch = 0.8f;
            // It swims, but it walks on the bottom and on the beach
            // rather than hanging in the water the way a fish does.
            t.aquatic = true;

            t.breedingFood = Blocks::Seagrass;

            t.drop = Blocks::Seagrass;
            t.dropCount = 1;

            t.bodyColour = rgb(72, 108, 66);
            t.headColour = rgb(118, 158, 96);
            t.eyeColour = rgb(30, 30, 36);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(44, 78, 44);

            t.model.push_back(mc(Part::Head, 2, 0, 6, 5, 6, -3, -1, -3, 0, 9, -10));
            t.model.push_back(mc(Part::Body, 69, 33, 9, 18, 1, -4, 3, -14, 0, 1, -10));
            t.model.push_back(mc(Part::Body, 6, 37, 19, 20, 6, -10, 3, -10, 0, 1, -10));
            t.model.push_back(mc(Part::Body, 30, 1, 11, 18, 3, -6, 3, -13, 0, 1, -10));
            t.model.push_back(mc(Part::LegBackRight, 0, 23, 4, 1, 10, -2, 0, 0, -4, 12, 11));
            t.model.push_back(mc(Part::LegBackLeft, 0, 12, 4, 1, 10, -2, 0, 0, 4, 12, 11));
            t.model.push_back(mc(Part::LegFrontRight, 26, 30, 13, 1, 5, -13, 0, -2, -5, 11, -4));
            t.model.push_back(mc(Part::LegFrontLeft, 26, 24, 13, 1, 5, 0, 0, -2, 5, 11, -4));

        }

        {
            // The axolotl: it does nothing useful and it is the best
            // thing in the lush caves.
            MobType& t = table[static_cast<size_t>(MobId::Axolotl)];
            t.id = MobId::Axolotl;
            t.experience = 1;
            t.voice = Sound::MobAxolotlSay;
            t.hurtVoice = Sound::MobAxolotlHurt;
            t.deathVoice = Sound::MobAxolotlDeath;
            t.name = "Axolotl";
            t.texture = "axolotl";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 1.3393f;
            t.height = 0.7500f;
            t.modelScale = 0.5600f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 14;
            t.walkSpeed = 1.6f;
            t.limbSwing = 0.4f;
            t.voicePitch = 1.4f;
            t.aquatic = true;
            t.hoverHeight = 1.4f;

            t.breedingFood = Items::RawCod;

            t.bodyColour = rgb(236, 174, 196);
            t.headColour = rgb(244, 192, 210);
            t.eyeColour = rgb(40, 32, 40);
            t.pattern = MobType::Pattern::Belly;
            t.markColour = rgb(252, 226, 236);

            // The frills, which are the whole of why anybody wants one.

            t.model.push_back(mc(Part::Body, 0, 11, 8, 4, 10, -4, -1, -9, 0, 17, 4));
            t.model.push_back(mc(Part::Body, 2, 17, 1, 5, 9, 0, -2, -9, 0, 17, 4));
            t.model.push_back(turned(mc(Part::LegFrontRight, 2, 13, 3, 5, 1, -2, 0, 0, -4, 19, -4), 0.0000f, 1.5708f, 0.0000f));
            t.model.push_back(turned(mc(Part::LegBackRight, 2, 13, 3, 5, 1, -1, 0, 0, -4, 19, 4), 0.0000f, -1.5708f, 0.0000f));
            t.model.push_back(turned(mc(Part::LegFrontLeft, 2, 13, 3, 5, 1, -1, 0, 0, 4, 19, -4), 0.0000f, -1.5708f, 0.0000f));
            t.model.push_back(turned(mc(Part::LegBackLeft, 2, 13, 3, 5, 1, -2, 0, 0, 4, 19, 4), 0.0000f, 1.5708f, 0.0000f));
            t.model.push_back(mc(Part::Body, 2, 19, 1, 5, 12, 0, -3, 0, 0, 18, 4));
            t.model.push_back(mc(Part::Head, 0, 1, 8, 5, 5, -4, -3, -5, 0, 18, -5));
            t.model.push_back(mc(Part::Head, 11, 40, 3, 7, 1, 0, -5, 0, 4, 18, -6));
            t.model.push_back(mc(Part::Head, 0, 40, 3, 7, 1, -3, -5, 0, -4, 18, -6));
            t.model.push_back(mc(Part::Head, 3, 37, 8, 3, 1, -4, -3, 0, 0, 15, -6));

        }

        // The country animals. Four species covered the whole of the
        // overworld before these: a sheep, a pig, a cow and a chicken,
        // in every biome whatever the ground was made of.
        {
            // The rabbit: the small thing that runs away, and the one
            // animal in a desert worth eating.
            MobType& t = table[static_cast<size_t>(MobId::Rabbit)];
            t.id = MobId::Rabbit;
            t.experience = 1;
            t.voice = Sound::MobRabbitSay;
            t.hurtVoice = Sound::MobRabbitHurt;
            t.deathVoice = Sound::MobRabbitDeath;
            t.name = "Rabbit";
            t.texture = "rabbit";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 0.8000f;
            t.height = 1.0000f;
            t.modelScale = 0.5000f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 3;
            t.walkSpeed = 3.0f;
            t.limbSwing = 0.8f;
            t.voicePitch = 1.4f;
            t.breedingFood = Items::Carrot;

            t.drop = Items::RawRabbit;
            t.dropCount = 1;
            t.secondDrop = Items::RabbitHide;
            t.secondDropCount = 1;

            t.bodyColour = rgb(166, 140, 112);
            t.headColour = rgb(186, 162, 134);
            t.eyeColour = rgb(180, 70, 70);
            t.pattern = MobType::Pattern::Belly;
            t.markColour = rgb(226, 212, 190);

            // The ears, which are the whole of what reads as a rabbit.

            t.model.push_back(turned(mc(Part::Body, 0, 0, 8, 6, 10, -4, -6, -9, 0, 21, 4), -0.3927f, 0.0000f, 0.0000f));
            t.model.push_back(mc(Part::Body, 20, 16, 4, 4, 4, -2, -3, -1, 0, 16, 4));
            t.model.push_back(turned(mc(Part::Head, 0, 16, 5, 5, 5, -2, -3, -4, 0, 16, -4), 0.3927f, 0.0000f, 0.0000f));
            t.model.push_back(mc(Part::Head, 32, 0, 2, 5, 1, -1, -4, 0, 2, 12, -5));
            t.model.push_back(mc(Part::Head, 26, 0, 2, 5, 1, -1, -4, 0, -2, 12, -5));
            t.model.push_back(turned(mc(Part::LegFrontRight, 36, 18, 2, 4, 2, -1, -1, -1, -2, 21, -2), 0.3927f, 0.0000f, 0.0000f));
            t.model.push_back(turned(mc(Part::LegFrontLeft, 44, 18, 2, 4, 2, -1, -1, -1, 2, 21, -2), 0.3927f, 0.0000f, 0.0000f));
            t.model.push_back(mc(Part::LegBackRight, 20, 24, 2, 1, 6, -1, 0, -5, -3, 22, 4));
            t.model.push_back(mc(Part::LegBackLeft, 36, 24, 2, 1, 6, -1, 0, -5, 3, 22, 4));

        }

        {
            // The fox: the thing in the trees that is not a wolf.
            MobType& t = table[static_cast<size_t>(MobId::Fox)];
            t.id = MobId::Fox;
            t.experience = 1;
            t.voice = Sound::MobFoxSay;
            t.hurtVoice = Sound::MobFoxHurt;
            t.deathVoice = Sound::MobFoxDeath;
            t.name = "Fox";
            t.texture = "fox";
            t.sheetWidth = 48;
            t.sheetHeight = 32;
            t.width = 0.7500f;
            t.height = 0.8750f;
            t.modelScale = 0.8000f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 10;
            t.walkSpeed = 3.2f;
            t.limbSwing = 0.7f;
            t.voicePitch = 1.2f;
            t.breedingFood = Items::GlowBerries;

            t.bodyColour = rgb(212, 124, 50);
            t.headColour = rgb(226, 150, 76);
            t.eyeColour = rgb(40, 32, 28);
            t.pattern = MobType::Pattern::Belly;
            t.markColour = rgb(238, 232, 222);

            // The snout and the brush, which is all a fox is.

            t.model.push_back(mc(Part::Body, 24, 15, 6, 11, 6, -3, -3, -3, 0, 14, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 8, 6, 6, -4, -2, -6, 0, 14, -3));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 2, 1, -4, -4, -5, 0, 14, -3));
            t.model.push_back(mc(Part::Head, 22, 0, 2, 2, 1, 2, -4, -5, 0, 14, -3));
            t.model.push_back(mc(Part::Head, 0, 24, 4, 2, 3, -2, 2, -9, 0, 14, -3));
            t.model.push_back(mc(Part::LegBackRight, 14, 24, 2, 6, 2, 0, 0, -1, -3, 16, 6));
            t.model.push_back(mc(Part::LegBackLeft, 22, 24, 2, 6, 2, 0, 0, -1, 1, 16, 6));
            t.model.push_back(mc(Part::LegFrontRight, 14, 24, 2, 6, 2, 0, 0, -1, -3, 16, -1));
            t.model.push_back(mc(Part::LegFrontLeft, 22, 24, 2, 6, 2, 0, 0, -1, 1, 16, -1));
            t.model.push_back(mc(Part::Body, 28, 0, 4, 9, 5, -2, 1, -2, 0, 14, 7));

        }

        {
            // The goat: what a mountain is missing. It is the only
            // animal in the game that would rather be somewhere steep.
            MobType& t = table[static_cast<size_t>(MobId::Goat)];
            t.id = MobId::Goat;
            t.experience = 1;
            t.voice = Sound::MobGoatSay;
            t.hurtVoice = Sound::MobGoatHurt;
            t.deathVoice = Sound::MobGoatDeath;
            t.name = "Goat";
            t.texture = "goat";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 1.1250f;
            t.height = 1.6250f;
            t.modelScale = 0.8000f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 10;
            t.walkSpeed = 2.6f;
            t.limbSwing = 0.6f;
            t.breedingFood = Items::Wheat;

            t.drop = Items::RawMutton;
            t.dropCount = 1;

            t.bodyColour = rgb(226, 220, 210);
            t.headColour = rgb(236, 232, 224);
            t.eyeColour = rgb(50, 44, 40);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(190, 180, 166);

            // The horns, swept back the way a goat's are.

            t.model.push_back(mc(Part::LegBackLeft, 36, 29, 3, 6, 3, 0, 4, 0, 1, 14, 4));
            t.model.push_back(mc(Part::LegBackRight, 49, 29, 3, 6, 3, 0, 4, 0, -3, 14, 4));
            t.model.push_back(mc(Part::LegFrontRight, 49, 2, 3, 10, 3, 0, 0, 0, -3, 14, -6));
            t.model.push_back(mc(Part::LegFrontLeft, 35, 2, 3, 10, 3, 0, 0, 0, 1, 14, -6));
            t.model.push_back(mc(Part::Body, 1, 1, 9, 11, 16, -4, -17, -7, 0, 24, 0));
            t.model.push_back(mc(Part::Body, 0, 28, 11, 14, 11, -5, -18, -8, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 34, 46, 5, 7, 10, -2, -5, -8, 0, 7, -8));
            t.model.push_back(mc(Part::Head, 2, 61, 3, 2, 1, 2, -4, -2, 0, 7, -8));
            t.model.push_back(mc(Part::Head, 2, 61, 3, 2, 1, -6, -4, -2, 0, 7, -8));
            t.model.push_back(mc(Part::Head, 23, 52, 1, 7, 5, 0, 4, -6, 0, 7, -8));
            t.model.push_back(mc(Part::Head, 12, 55, 2, 7, 2, -3, -8, -2, 1, 6, -8));
            t.model.push_back(mc(Part::Head, 12, 55, 2, 7, 2, 0, -8, -2, 1, 6, -8));

        }

        {
            // The panda: the one thing a jungle has that nowhere else
            // does, and the only reason to go into one on purpose.
            MobType& t = table[static_cast<size_t>(MobId::Panda)];
            t.id = MobId::Panda;
            t.experience = 1;
            t.voice = Sound::MobPandaSay;
            t.hurtVoice = Sound::MobPandaHurt;
            t.deathVoice = Sound::MobPandaDeath;
            t.name = "Panda";
            t.texture = "panda";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 1.7550f;
            t.height = 1.6875f;
            t.modelScale = 0.7407f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 20;
            t.walkSpeed = 1.6f;
            t.limbSwing = 0.5f;
            t.voicePitch = 0.8f;
            t.breedingFood = Blocks::Bamboo;

            t.bodyColour = rgb(226, 222, 214);
            t.headColour = rgb(234, 232, 226);
            t.eyeColour = rgb(36, 32, 32);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(36, 34, 34);

            t.model.push_back(mc(Part::Head, 0, 6, 13, 10, 9, -6, -5, -4, 0, 12, -17));
            t.model.push_back(mc(Part::Head, 45, 16, 7, 5, 2, -4, 0, -6, 0, 12, -17));
            t.model.push_back(mc(Part::Head, 52, 25, 5, 4, 1, -8, -8, -1, 0, 12, -17));
            t.model.push_back(mc(Part::Head, 52, 25, 5, 4, 1, 4, -8, -1, 0, 12, -17));
            t.model.push_back(mc(Part::Body, 0, 25, 19, 26, 13, -10, -13, -6, 0, 10, 0));
            t.model.push_back(mc(Part::LegBackRight, 40, 0, 6, 9, 6, -3, 0, -3, -6, 15, 9));
            t.model.push_back(mc(Part::LegBackLeft, 40, 0, 6, 9, 6, -3, 0, -3, 6, 15, 9));
            t.model.push_back(mc(Part::LegFrontRight, 40, 0, 6, 9, 6, -3, 0, -3, -6, 15, -9));
            t.model.push_back(mc(Part::LegFrontLeft, 40, 0, 6, 9, 6, -3, 0, -3, 6, 15, -9));

        }

        {
            // The bee. It flies, it minds its own business until you
            // hit it, and the wax it leaves is what a candle is made
            // of -- which used to be wool, for want of a bee.
            MobType& t = table[static_cast<size_t>(MobId::Bee)];
            t.id = MobId::Bee;
            t.experience = 1;
            t.voice = Sound::MobBeeSay;
            t.hurtVoice = Sound::MobBeeHurt;
            t.deathVoice = Sound::MobBeeDeath;
            t.name = "Bee";
            t.texture = "bee";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.7695f;
            t.height = 0.6596f;
            t.modelScale = 0.9097f;
            // Passive is how it is spawned, not how it behaves:
            // the daylight rule that lets an animal be put down at
            // all asks the spawn class, and a bee put down only in
            // the dark is a bee nobody ever meets. What it does when
            // you hit it is the neutral flag below, which is how the
            // iron golem works too.
            t.spawnClass = SpawnClass::Passive;
            t.neutral = true;
            t.maxHealth = 10;
            t.walkSpeed = 2.2f;
            t.limbSwing = 0.0f;
            t.voicePitch = 1.2f;
            t.attackDamage = 2;
            t.hoverHeight = 2.0f;

            t.ambientMinSeconds = 3.0f;
            t.ambientMaxSeconds = 9.0f;

            t.drop = Items::Honeycomb;
            t.dropCount = 1;

            t.bodyColour = rgb(228, 186, 60);
            t.headColour = rgb(76, 62, 44);
            t.eyeColour = rgb(30, 26, 24);
            t.pattern = MobType::Pattern::Stripes;
            t.markColour = rgb(60, 48, 32);

            t.model.push_back(mc(Part::Body, 0, 0, 7, 7, 10, -4, -4, -5, 0, 19, 0));
            t.model.push_back(mc(Part::Body, 2, 0, 1, 2, 3, 2, -4, -8, 0, 19, 0));
            t.model.push_back(mc(Part::Body, 2, 3, 1, 2, 3, -2, -4, -8, 0, 19, 0));
            t.model.push_back(mc(Part::Body, 26, 7, 1, 1, 2, 0, 0, 4, 0, 18, 1));
            t.model.push_back(turned(mc(Part::WingRight, 0, 18, 9, 1, 6, -9, 0, 0, -1, 15, -3), 0.2618f, 0.2618f, 0.0000f));
            t.model.push_back(turned(mc(Part::WingLeft, 9, 24, 9, 1, 6, 0, 0, 0, 2, 15, -3), 0.2618f, -0.2618f, 0.0000f));
            t.model.push_back(mc(Part::LegFrontLeft, 26, 1, 7, 2, 1, -5, 0, 0, 2, 22, -2));
            t.model.push_back(mc(Part::LegBackLeft, 26, 3, 7, 2, 1, -5, 0, 0, 2, 22, 0));
            t.model.push_back(mc(Part::LegBackLeft, 26, 5, 7, 2, 1, -5, 0, 0, 2, 22, 2));

        }

        {
            // The cat: it follows you about and it does nothing at
            // all, which is the whole of what a cat is for.
            MobType& t = table[static_cast<size_t>(MobId::Cat)];
            t.id = MobId::Cat;
            t.experience = 1;
            t.voice = Sound::MobCatSay;
            t.hurtVoice = Sound::MobCatHurt;
            t.deathVoice = Sound::MobCatDeath;
            t.name = "Cat";
            t.texture = "cat";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 0.8571f;
            t.height = 1.0000f;
            t.modelScale = 0.7000f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 10;
            t.walkSpeed = 3.0f;
            t.limbSwing = 0.6f;
            t.voicePitch = 1.3f;
            t.breedingFood = Items::RawCod;

            t.bodyColour = rgb(150, 126, 102);
            t.headColour = rgb(168, 146, 120);
            t.eyeColour = rgb(200, 190, 70);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(96, 78, 60);

            t.model.push_back(mc(Part::Body, 20, 0, 4, 16, 6, -2, -8, -3, 0, 16, 1));
            t.model.push_back(mc(Part::Head, 0, 0, 5, 4, 5, -2, -2, -3, 0, 14, -9));
            t.model.push_back(mc(Part::Head, 0, 24, 3, 2, 2, -2, 0, -4, 0, 14, -9));
            t.model.push_back(mc(Part::Head, 0, 10, 1, 1, 2, -2, -3, 0, 0, 14, -9));
            t.model.push_back(mc(Part::Head, 6, 10, 1, 1, 2, 1, -3, 0, 0, 14, -9));
            t.model.push_back(mc(Part::Body, 0, 15, 1, 8, 1, 0, 0, 0, 0, 14, 8));
            t.model.push_back(mc(Part::Body, 4, 15, 1, 8, 1, 0, 0, 0, 0, 14, 16));
            t.model.push_back(mc(Part::LegBackLeft, 8, 13, 2, 6, 2, -1, 0, -1, 1, 17, 7));
            t.model.push_back(mc(Part::LegBackRight, 8, 13, 2, 6, 2, -1, 0, -1, -1, 17, 7));
            t.model.push_back(mc(Part::LegFrontLeft, 40, 0, 2, 10, 2, -1, 0, -1, 1, 13, -4));
            t.model.push_back(mc(Part::LegFrontRight, 40, 0, 2, 10, 2, -1, 0, -1, -1, 13, -4));

        }

        {
            // The llama: what a savanna is missing, and the only
            // animal in the game that is taller than it is long.
            MobType& t = table[static_cast<size_t>(MobId::Llama)];
            t.id = MobId::Llama;
            t.experience = 1;
            t.voice = Sound::MobLlamaSay;
            t.hurtVoice = Sound::MobLlamaHurt;
            t.deathVoice = Sound::MobLlamaDeath;
            t.name = "Llama";
            t.texture = "llama";
            t.sheetWidth = 128;
            t.sheetHeight = 64;
            t.width = 1.0829f;
            t.height = 2.2500f;
            t.modelScale = 0.8311f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 20;
            t.walkSpeed = 2.2f;
            t.limbSwing = 0.5f;
            t.breedingFood = Items::Wheat;
            t.rideable = true;
            t.saddleHeight = 1.6f;
            t.neutral = true;
            t.spits = true;
            t.arrowDamage = 1;
            t.arrowRange = 20.0f;
            t.arrowInterval = 2.0f;

            t.drop = Items::Leather;
            t.dropCount = 1;

            t.bodyColour = rgb(196, 176, 148);
            t.headColour = rgb(214, 196, 170);
            t.eyeColour = rgb(40, 34, 30);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(146, 126, 102);

            t.model.push_back(mc(Part::Head, 0, 0, 4, 4, 9, -2, -14, -10, 0, 7, -6));
            t.model.push_back(mc(Part::Head, 0, 14, 8, 18, 6, -4, -16, -6, 0, 7, -6));
            t.model.push_back(mc(Part::Head, 17, 0, 3, 3, 2, -4, -19, -4, 0, 7, -6));
            t.model.push_back(mc(Part::Head, 17, 0, 3, 3, 2, 1, -19, -4, 0, 7, -6));
            t.model.push_back(turned(mc(Part::Body, 45, 28, 8, 8, 3, -3, 0, 0, -8, 3, 3), 0.0000f, -1.5708f, -0.0000f));
            t.model.push_back(turned(mc(Part::Body, 45, 41, 8, 8, 3, -3, 0, 0, 6, 3, 3), 0.0000f, -1.5708f, -0.0000f));
            t.model.push_back(mc(Part::Body, 29, 0, 12, 18, 10, -6, -10, -7, 0, 5, 2));
            t.model.push_back(mc(Part::LegBackRight, 29, 29, 4, 14, 4, -2, 0, -2, -4, 10, 6));
            t.model.push_back(mc(Part::LegBackLeft, 29, 29, 4, 14, 4, -2, 0, -2, 4, 10, 6));
            t.model.push_back(mc(Part::LegFrontRight, 29, 29, 4, 14, 4, -2, 0, -2, -4, 10, -5));
            t.model.push_back(mc(Part::LegFrontLeft, 29, 29, 4, 14, 4, -2, 0, -2, 4, 10, -5));

        }

        {
            // The polar bear: the only thing in the snow that is not
            // either a sheep or a skeleton, and the only animal in the
            // game you should walk away from.
            MobType& t = table[static_cast<size_t>(MobId::PolarBear)];
            t.id = MobId::PolarBear;
            t.experience = 5;
            t.voice = Sound::MobPolarBearSay;
            t.hurtVoice = Sound::MobPolarBearHurt;
            t.deathVoice = Sound::MobPolarBearDeath;
            t.name = "Polar Bear";
            t.texture = "polar_bear";
            t.sheetWidth = 128;
            t.sheetHeight = 64;
            t.width = 2.5000f;
            t.height = 2.5000f;
            t.modelScale = 0.5600f;
            t.spawnClass = SpawnClass::Passive;
            t.neutral = true;
            t.maxHealth = 30;
            t.walkSpeed = 2.4f;
            t.limbSwing = 0.5f;
            t.voicePitch = 0.8f;
            t.attackDamage = 6;
            t.attackReach = 1.4f;

            t.bodyColour = rgb(238, 240, 240);
            t.headColour = rgb(244, 246, 246);
            t.eyeColour = rgb(36, 32, 32);

            t.model.push_back(mc(Part::Head, 0, 0, 7, 7, 7, -4, -3, -3, 0, 10, -16));
            t.model.push_back(mc(Part::Head, 0, 44, 5, 3, 3, -2, 1, -6, 0, 10, -16));
            t.model.push_back(mc(Part::Head, 26, 0, 2, 2, 1, -4, -4, -1, 0, 10, -16));
            t.model.push_back(mc(Part::Head, 26, 0, 2, 2, 1, 2, -4, -1, 0, 10, -16));
            t.model.push_back(mc(Part::Body, 0, 19, 14, 14, 11, -5, -13, -7, -2, 9, 12));
            t.model.push_back(mc(Part::Body, 39, 0, 12, 12, 10, -4, -25, -7, -2, 9, 12));
            t.model.push_back(mc(Part::LegBackRight, 50, 22, 4, 10, 8, -2, 0, -2, -4, 14, 6));
            t.model.push_back(mc(Part::LegBackLeft, 50, 22, 4, 10, 8, -2, 0, -2, 4, 14, 6));
            t.model.push_back(mc(Part::LegFrontRight, 50, 40, 4, 10, 6, -2, 0, -2, -4, 14, -8));
            t.model.push_back(mc(Part::LegFrontLeft, 50, 40, 4, 10, 6, -2, 0, -2, 4, 14, -8));

        }

        // What a particular night has. The same five monsters turned
        // up everywhere before these, whatever the ground was made of
        // and whatever the weather had been doing.
        {
            // The stray: a skeleton that has been out in the cold. It
            // keeps to the snow and it shoots harder than its cousin.
            MobType& t = table[static_cast<size_t>(MobId::Stray)];
            t.id = MobId::Stray;
            t.experience = 5;
            t.voice = Sound::MobStraySay;
            t.hurtVoice = Sound::MobStrayHurt;
            t.deathVoice = Sound::MobStrayDeath;
            t.name = "Stray";
            t.texture = "stray";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 0.6154f;
            t.height = 2.0000f;
            t.modelScale = 0.9750f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.walkSpeed = 2.0f;
            t.burnsInSunlight = true;
            t.voicePitch = 0.9f;

            t.arrowDamage = 3;
            t.arrowRange = 17.0f;
            t.arrowInterval = 2.0f;

            t.drop = Items::Bone;
            t.dropCount = 2;
            t.secondDrop = Items::Arrow;
            t.secondDropCount = 1;

            t.bodyColour = rgb(172, 194, 196);
            t.headColour = rgb(196, 214, 216);
            t.eyeColour = rgb(20, 20, 20);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(140, 182, 196);

            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 0, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 2, 12, 2, -1, -2, -1, -5, 2, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 40, 16, 2, 12, 2, -1, -2, -1, 5, 2, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 2, 12, 2, -1, 0, -1, -2, 12, 0));
            t.model.push_back(mc(Part::LegBackLeft, 0, 16, 2, 12, 2, -1, 0, -1, 2, 12, 0));

        }

        {
            // The husk: a zombie dried out. The sun is nothing to it,
            // which is the whole of what makes a desert dangerous by
            // day as well as by night.
            MobType& t = table[static_cast<size_t>(MobId::Husk)];
            t.drop = Items::RottenFlesh;
            t.dropCount = 1;
            t.id = MobId::Husk;
            t.experience = 5;
            t.voice = Sound::MobHuskSay;
            t.hurtVoice = Sound::MobHuskHurt;
            t.deathVoice = Sound::MobHuskDeath;
            t.name = "Husk";
            t.texture = "husk";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6154f;
            t.height = 2.0000f;
            t.modelScale = 0.9750f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.walkSpeed = 1.9f;
            t.burnsInSunlight = false;
            t.voicePitch = 0.85f;
            t.attackDamage = 3;

            t.bodyColour = rgb(132, 116, 78);
            t.headColour = rgb(156, 138, 94);
            t.eyeColour = rgb(30, 26, 20);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(104, 90, 60);

            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 0, 0));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 40, 16, 4, 12, 4, -1, -2, -2, 5, 2, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mc(Part::LegBackLeft, 0, 16, 4, 12, 4, -2, 0, -2, 2, 12, 0));

        }

        {
            // The bogged: a skeleton that has been in the water, and
            // 1.21's own. It is softer than a skeleton and it shoots
            // more often, which is what makes a swamp at night a
            // place you leave rather than fight through.
            MobType& t = table[static_cast<size_t>(MobId::Bogged)];
            t.id = MobId::Bogged;
            t.experience = 5;
            t.voice = Sound::MobBoggedSay;
            t.hurtVoice = Sound::MobBoggedHurt;
            t.deathVoice = Sound::MobBoggedDeath;
            t.name = "Bogged";
            t.texture = "bogged";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 0.6923f;
            t.height = 2.2500f;
            t.modelScale = 0.8667f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 16;
            t.walkSpeed = 1.9f;
            t.burnsInSunlight = true;
            t.voicePitch = 1.1f;

            t.arrowDamage = 3;
            t.arrowRange = 15.0f;
            t.arrowInterval = 1.5f;

            t.drop = Items::Bone;
            t.dropCount = 2;

            t.bodyColour = rgb(118, 132, 96);
            t.headColour = rgb(140, 152, 112);
            t.eyeColour = rgb(20, 24, 18);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(74, 96, 58);

            t.model.push_back(mc(Part::Body, 16, 16, 8, 12, 4, -4, 0, -2, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 50, 22, 6, 4, 1, -9, -4, -6, 3, -8, 3));
            t.model.push_back(mc(Part::Head, 50, 22, 6, 4, 1, -9, -4, -6, 3, -8, 3));
            t.model.push_back(mc(Part::Head, 50, 16, 6, 4, 1, -3, -4, 0, 3, -8, 3));
            t.model.push_back(mc(Part::Head, 50, 16, 6, 4, 1, -3, -4, 0, 3, -8, 3));
            t.model.push_back(mc(Part::Head, 50, 27, 6, 5, 1, -8, 2, 0, 3, -8, 3));
            t.model.push_back(mc(Part::Head, 50, 27, 6, 5, 1, -8, 2, 0, 3, -8, 3));
            t.model.push_back(mc(Part::LegFrontRight, 40, 16, 2, 12, 2, -1, -2, -1, -5, 2, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 40, 16, 2, 12, 2, -1, -2, -1, 5, 2, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 16, 2, 12, 2, -1, 0, -1, -2, 12, 0));
            t.model.push_back(mc(Part::LegBackLeft, 0, 16, 2, 12, 2, -1, 0, -1, 2, 12, 0));

        }

        {
            // The phantom: the thing in the sky. It is the only
            // monster in the game that comes to you rather than
            // waiting to be found.
            MobType& t = table[static_cast<size_t>(MobId::Phantom)];
            t.id = MobId::Phantom;
            t.burnsInSunlight = true;
            t.experience = 5;
            t.voice = Sound::MobPhantomSay;
            t.hurtVoice = Sound::MobPhantomHurt;
            t.deathVoice = Sound::MobPhantomDeath;
            t.name = "Phantom";
            t.texture = "phantom";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.4500f;
            t.height = 0.2500f;
            t.modelScale = 2.0000f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.walkSpeed = 3.8f;
            t.limbSwing = 0.0f;
            t.attackDamage = 6;
            t.attackReach = 1.2f;

            // High up, which is where it comes from and the reason you
            // hear one before you see it.
            t.hoverHeight = 5.0f;

            t.ambientMinSeconds = 4.0f;
            t.ambientMaxSeconds = 12.0f;

            t.drop = Items::PhantomMembrane;
            t.dropCount = 1;

            t.bodyColour = rgb(68, 96, 108);
            t.headColour = rgb(84, 116, 128);
            t.eyeColour = rgb(140, 220, 90);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(140, 220, 90);

            t.model.push_back(mc(Part::Body, 0, 8, 5, 3, 9, -3, -2, -8, 0, 22, 0));
            t.model.push_back(mc(Part::WingLeft, 23, 12, 6, 2, 9, 0, 0, 0, 2, 20, -8));
            t.model.push_back(mc(Part::WingLeft, 16, 24, 13, 1, 9, 0, 0, 0, 8, 20, -8));
            t.model.push_back(mc(Part::WingRight, 23, 12, 6, 2, 9, -6, 0, 0, -3, 20, -8));
            t.model.push_back(mc(Part::WingRight, 16, 24, 13, 1, 9, -13, -2, 0, -9, 22, -8));
            t.model.push_back(mc(Part::Head, 0, 0, 7, 3, 5, -4, -2, -5, 0, 23, -7));
            t.model.push_back(mc(Part::Body, 3, 20, 3, 2, 6, -2, 0, 0, 0, 20, 1));
            t.model.push_back(mc(Part::Body, 4, 29, 1, 1, 6, -1, 0, 0, 0, 20, 7));

        }

        {
            // A villager that did not get away. It is worth nothing
            // and it is the one monster that is somebody.
            MobType& t = table[static_cast<size_t>(MobId::ZombieVillager)];
            t.drop = Items::RottenFlesh;
            t.dropCount = 1;
            t.id = MobId::ZombieVillager;
            t.experience = 5;
            t.voice = Sound::MobZombieVillagerSay;
            t.hurtVoice = Sound::MobZombieVillagerHurt;
            t.deathVoice = Sound::MobZombieVillagerDeath;
            t.name = "Zombie Villager";
            t.texture = "zombie_villager";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6587f;
            t.height = 2.1406f;
            t.modelScale = 0.9109f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 20;
            t.walkSpeed = 1.8f;
            t.burnsInSunlight = true;
            t.attackDamage = 3;

            t.bodyColour = rgb(78, 96, 76);
            t.headColour = rgb(96, 128, 76);
            t.eyeColour = rgb(24, 32, 24);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(56, 72, 54);

            // The villager's long head and nose on a zombie's body,
            // which is exactly what one is.

            t.model.push_back(inflated(mc(Part::Head, 0, 0, 8, 10, 8, -4, -10, -4, 0, 0, 0), 0.250f));
            t.model.push_back(inflated(mc(Part::Head, 24, 0, 2, 4, 2, -1, -3, -6, 0, 0, 0), 0.250f));
            t.model.push_back(mc(Part::Body, 16, 20, 8, 12, 6, -4, 0, -3, 0, 0, 0));
            t.model.push_back(inflated(mc(Part::Body, 0, 38, 8, 18, 6, -4, 0, -3, 0, 0, 0), 0.500f));
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 12, 4, -3, -2, -2, -5, 2, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 44, 22, 4, 12, 4, -1, -2, -2, 5, 2, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 22, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mc(Part::LegBackLeft, 0, 22, 4, 12, 4, -2, 0, -2, 2, 12, 0));

        }

        {
            // The endermite: what the End has in its walls, the way a
            // stronghold has silverfish in its.
            MobType& t = table[static_cast<size_t>(MobId::Endermite)];
            t.id = MobId::Endermite;
            t.experience = 3;
            t.voice = Sound::MobEndermiteSay;
            t.hurtVoice = Sound::MobEndermiteHurt;
            t.deathVoice = Sound::MobEndermiteDeath;
            t.name = "Endermite";
            t.texture = "endermite";
            t.sheetWidth = 64;
            t.sheetHeight = 32;
            t.width = 0.3333f;
            t.height = 0.2500f;
            t.modelScale = 1.2000f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 8;
            t.walkSpeed = 2.4f;
            t.limbSwing = 0.2f;
            t.voicePitch = 1.5f;
            t.attackDamage = 2;
            t.attackReach = 0.8f;

            t.bodyColour = rgb(52, 36, 64);
            t.headColour = rgb(72, 50, 88);
            t.eyeColour = rgb(200, 90, 230);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(140, 70, 170);

            t.model.push_back(mc(Part::Body, 0, 0, 4, 3, 2, -2, -3, -4, 0, 24, 0));
            t.model.push_back(mc(Part::Body, 0, 5, 6, 4, 5, -3, -4, -2, 0, 24, 0));
            t.model.push_back(mc(Part::Body, 0, 14, 3, 3, 1, -2, -3, 0, 0, 24, 2));
            t.model.push_back(mc(Part::Body, 0, 18, 1, 2, 1, 0, -2, 4, 0, 24, 0));

        }

        {
            // The vex: what an evoker sends at you. Small, fast and
            // through walls, and there is nothing to kill but the
            // thing that made it.
            MobType& t = table[static_cast<size_t>(MobId::Vex)];
            t.id = MobId::Vex;
            t.experience = 3;
            t.voice = Sound::MobVexSay;
            t.hurtVoice = Sound::MobVexHurt;
            t.deathVoice = Sound::MobVexDeath;
            t.name = "Vex";
            t.texture = "vex";
            t.sheetWidth = 32;
            t.sheetHeight = 32;
            t.width = 0.3437f;
            t.height = 0.6875f;
            t.modelScale = 1.1636f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 14;
            t.walkSpeed = 4.0f;
            t.limbSwing = 0.3f;
            t.voicePitch = 1.4f;
            t.attackDamage = 4;
            t.attackReach = 1.0f;
            t.hoverHeight = 2.2f;

            t.bodyColour = rgb(138, 156, 172);
            t.headColour = rgb(206, 218, 226);
            t.eyeColour = rgb(220, 60, 50);
            t.pattern = MobType::Pattern::Belly;
            t.markColour = rgb(226, 236, 244);

            // A small person with wings, at half a villager's scale.

            t.model.push_back(mc(Part::Body, 0, 10, 3, 4, 2, -2, -4, -1, 0, 22, 0));
            t.model.push_back(inflated(mc(Part::Body, 0, 16, 3, 5, 2, -2, -3, -1, 0, 22, 0), -0.200f));
            t.model.push_back(mc(Part::Head, 0, 0, 5, 5, 5, -2, -5, -2, 0, 18, 0));
            t.model.push_back(inflated(mc(Part::LegFrontRight, 23, 0, 2, 4, 2, -1, 0, -1, -2, 18, 0), -0.100f));
            t.model.push_back(inflated(mc(Part::LegFrontLeft, 23, 6, 2, 4, 2, -1, 0, -1, 2, 18, 0), -0.100f));
            t.model.push_back(mc(Part::WingLeft, 16, 22, 8, 5, 1, 0, 0, 0, 0, 19, 1));
            t.model.push_back(mc(Part::WingRight, 16, 22, 8, 5, 1, -8, 0, 0, 0, 19, 1));

        }

        {
            // The snow golem: the one mob in the game you build. Two
            // snow blocks and a pumpkin on top, which is Minecraft's
            // and the reason a pumpkin is worth keeping.
            MobType& t = table[static_cast<size_t>(MobId::SnowGolem)];
            t.id = MobId::SnowGolem;
            t.experience = 0;
            t.voice = Sound::MobSnowGolemSay;
            t.hurtVoice = Sound::MobSnowGolemHurt;
            t.deathVoice = Sound::MobSnowGolemDeath;
            t.name = "Snow Golem";
            t.texture = "snow_golem";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6332f;
            t.height = 1.7188f;
            t.modelScale = 1.1055f;
            t.spawnClass = SpawnClass::Passive;
            // Neutral like the iron golem: it is on your side and it
            // throws snow at what comes for you, and if you break it
            // up it will throw snow at you instead. Minecraft's never
            // turns on the player; this one does, which is one line
            // against a passive mob that can somehow fight.
            t.neutral = true;
            t.maxHealth = 4;
            t.walkSpeed = 2.0f;
            t.limbSwing = 0.0f;

            // It throws snow. In Minecraft that barely hurts anything
            // -- what it does is knock them back and keep them off
            // you, which is the whole of what one is for.
            t.arrowDamage = 1;
            t.arrowRange = 14.0f;
            t.arrowInterval = 1.2f;

            t.drop = Items::Snowball;
            t.dropCount = 4;

            t.bodyColour = rgb(242, 246, 250);
            t.headColour = rgb(224, 150, 44);
            t.eyeColour = rgb(40, 34, 30);

            // Two snowballs and a pumpkin, which is what it is made
            // of and what it looks like.

            t.model.push_back(inflated(mc(Part::Head, 0, 0, 8, 8, 8, -4, -8, -4, 0, 4, 0), -0.500f));
            t.model.push_back(inflated(mc(Part::LegFrontRight, 32, 0, 12, 2, 2, 1, -4, -1, 0, 6, 0), -0.500f));
            t.model.push_back(inflated(mc(Part::LegFrontRight, 32, 0, 12, 2, 2, 1, -4, -1, 0, 6, 0), -0.500f));
            t.model.push_back(inflated(mc(Part::Body, 0, 16, 10, 10, 10, -5, -10, -5, 0, 13, 0), -0.500f));
            t.model.push_back(inflated(mc(Part::Body, 0, 36, 12, 12, 12, -6, -12, -6, 0, 24, 0), -0.500f));

        }

        {
            // The elder guardian: what an ocean monument is for. A
            // guardian four times the size, and the only thing in the
            // sea worth drowning over.
            MobType& t = table[static_cast<size_t>(MobId::ElderGuardian)];
            t.id = MobId::ElderGuardian;
            t.experience = 10;
            t.voice = Sound::MobElderGuardianSay;
            t.hurtVoice = Sound::MobElderGuardianHurt;
            t.deathVoice = Sound::MobElderGuardianDeath;
            t.name = "Elder Guardian";
            t.texture = "elder_guardian";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 1.7500f;
            t.height = 1.7500f;
            t.modelScale = 1.1414f;
            t.spawnClass = SpawnClass::Hostile;
            t.maxHealth = 80;
            // A guardian at twice the size, which is both the drawing
            // and the box: the numbers here are the model's own.
            t.walkSpeed = 1.8f;
            t.limbSwing = 0.3f;
            t.voicePitch = 0.6f;
            t.aquatic = true;
            t.hoverHeight = 2.2f;

            t.laser = true;
            t.arrowDamage = 8;
            t.arrowRange = 18.0f;
            t.arrowInterval = 3.4f;

            t.drop = Items::PrismarineShard;
            t.dropCount = 2;
            t.secondDrop = Blocks::WetSponge;
            t.secondDropCount = 1;

            t.bodyColour = rgb(170, 168, 142);
            t.headColour = rgb(192, 190, 164);
            t.eyeColour = 0xFFE8D070;
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(120, 118, 96);

            t.model.push_back(mc(Part::Head, 0, 0, 12, 12, 16, -6, -14, -8, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 0, 28, 2, 12, 12, -8, -14, -6, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 0, 28, 2, 12, 12, 6, -14, -6, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 16, 40, 12, 2, 12, -6, -16, -6, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 16, 40, 12, 2, 12, -6, -2, -6, 0, 24, 0));
            t.model.push_back(mc(Part::Head, 8, 0, 2, 2, 1, -1, 16, 0, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 40, 0, 4, 4, 8, -2, 14, 7, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 54, 3, 3, 7, 0, 14, 0, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 41, 32, 2, 2, 6, 0, 14, 0, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 25, 19, 1, 9, 9, 1, 10, 3, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 0, 0, 2, 9, 2, -1, -4, -1, 0, 0, 0));

        }

        {
            // The wandering trader: a villager with no village, who
            // turns up where you are and sells what a village would.
            MobType& t = table[static_cast<size_t>(MobId::WanderingTrader)];
            t.id = MobId::WanderingTrader;
            t.experience = 0;
            t.voice = Sound::MobTraderSay;
            t.hurtVoice = Sound::MobTraderHurt;
            t.deathVoice = Sound::MobTraderDeath;
            t.name = "Wandering Trader";
            t.texture = "wandering_trader";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.6538f;
            t.height = 2.1250f;
            t.modelScale = 0.9176f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 20;
            t.walkSpeed = 1.6f;
            t.voicePitch = 1.1f;

            t.bodyColour = rgb(44, 76, 132);
            t.headColour = rgb(188, 146, 118);
            t.eyeColour = rgb(40, 50, 70);

            t.model.push_back(mc(Part::Head, 0, 0, 8, 10, 8, -4, -10, -4, 0, 0, 0));
            t.model.push_back(mc(Part::Head, 24, 0, 2, 4, 2, -1, -1, -6, 0, -2, 0));
            t.model.push_back(mc(Part::Body, 16, 20, 8, 12, 6, -4, -24, -3, 0, 24, 0));
            t.model.push_back(inflated(mc(Part::Body, 0, 38, 8, 18, 6, -4, -24, -3, 0, 24, 0), 0.500f));
            t.model.push_back(mc(Part::LegFrontRight, 40, 38, 8, 4, 4, -4, 2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 8, 4, -8, -2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegFrontRight, 44, 22, 4, 8, 4, 4, -2, -2, 0, 2, 0));
            t.model.push_back(mc(Part::LegBackRight, 0, 22, 4, 12, 4, -2, 0, -2, -2, 12, 0));
            t.model.push_back(mc(Part::LegBackLeft, 0, 22, 4, 12, 4, -2, 0, -2, 2, 12, 0));

        }

        {
            // The camel: the tallest thing you can sit on, and what a
            // desert has instead of a horse.
            MobType& t = table[static_cast<size_t>(MobId::Camel)];
            t.id = MobId::Camel;
            t.experience = 1;
            t.voice = Sound::MobCamelSay;
            t.hurtVoice = Sound::MobCamelHurt;
            t.deathVoice = Sound::MobCamelDeath;
            t.name = "Camel";
            t.texture = "camel";
            t.sheetWidth = 128;
            t.sheetHeight = 128;
            t.width = 1.9729f;
            t.height = 2.7563f;
            t.modelScale = 0.8617f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 32;
            t.walkSpeed = 2.4f;
            t.limbSwing = 0.5f;
            t.voicePitch = 0.9f;
            t.breedingFood = Blocks::Cactus;

            t.rideable = true;
            t.saddleRide = true;
            t.saddleHeight = 2.1f;

            t.bodyColour = rgb(222, 186, 124);
            t.headColour = rgb(232, 200, 142);
            t.eyeColour = rgb(50, 40, 32);
            t.pattern = MobType::Pattern::Belly;
            t.markColour = rgb(244, 220, 176);

            // The hump, which is the whole of what reads as a camel.

            t.model.push_back(mc(Part::Body, 0, 25, 15, 12, 27, -8, -12, -24, 0, 4, 10));
            t.model.push_back(inflated(mc(Part::Body, 74, 64, 9, 5, 11, -5, -17, -16, 0, 4, 10), 0.100f));
            t.model.push_back(inflated(mc(Part::Body, 92, 114, 7, 3, 11, -4, -20, -16, 0, 4, 10), 0.100f));
            t.model.push_back(inflated(mc(Part::Body, 0, 89, 15, 12, 27, -8, -12, -24, 0, 4, 10), 0.100f));
            t.model.push_back(mc(Part::Body, 122, 0, 3, 14, 1, -2, 0, 0, 0, -5, 13));
            t.model.push_back(mc(Part::Head, 60, 24, 7, 8, 19, -4, -5, -15, 0, -1, -10));
            t.model.push_back(mc(Part::Head, 21, 0, 7, 14, 7, -4, -19, -15, 0, -1, -10));
            t.model.push_back(mc(Part::Head, 50, 0, 5, 5, 6, -3, -19, -21, 0, -1, -10));
            t.model.push_back(inflated(mc(Part::Head, 60, 87, 7, 8, 19, -4, -5, -15, 0, -1, -10), 0.100f));
            t.model.push_back(inflated(mc(Part::Head, 21, 64, 7, 14, 7, -4, -19, -15, 0, -1, -10), 0.100f));
            t.model.push_back(inflated(mc(Part::Head, 50, 64, 5, 5, 6, -3, -19, -21, 0, -1, -10), 0.100f));
            t.model.push_back(mc(Part::Head, 74, 70, 1, 2, 2, 2, -17, -18, 0, -1, -10));
            t.model.push_back(mc(Part::Head, 74, 70, 1, 2, 2, -4, -17, -18, 0, -1, -10));
            t.model.push_back(mc(Part::Head, 45, 0, 3, 1, 2, 0, 0, -1, 3, -19, -20));
            t.model.push_back(mc(Part::Head, 67, 0, 3, 1, 2, -3, 0, -1, -3, -19, -20));
            t.model.push_back(mc(Part::Head, 98, 42, 1, 7, 15, 0, 0, 0, 4, -17, -27));
            t.model.push_back(mc(Part::Head, 84, 57, 7, 7, 1, -7, 0, 15, 4, -17, -27));
            t.model.push_back(mc(Part::Head, 98, 42, 1, 7, 15, -7, 0, 0, 4, -17, -27));
            t.model.push_back(mc(Part::Body, 74, 0, 9, 5, 11, -5, -5, -6, 0, -8, 0));
            t.model.push_back(mc(Part::LegFrontRight, 0, 26, 5, 21, 5, -2, 2, -2, -5, 1, -10));
            t.model.push_back(mc(Part::LegFrontLeft, 0, 0, 5, 21, 5, -3, 2, -2, 5, 1, -10));
            t.model.push_back(mc(Part::LegBackLeft, 58, 16, 5, 21, 5, -3, 2, -2, 5, 1, 10));
            t.model.push_back(mc(Part::LegBackRight, 94, 16, 5, 21, 5, -2, 2, -2, -5, 1, 10));

        }

        {
            // The parrot: the one thing in a jungle that is the right
            // colour for it.
            MobType& t = table[static_cast<size_t>(MobId::Parrot)];
            t.id = MobId::Parrot;
            t.experience = 1;
            t.voice = Sound::MobParrotSay;
            t.hurtVoice = Sound::MobParrotHurt;
            t.deathVoice = Sound::MobParrotDeath;
            t.name = "Parrot";
            t.texture = "parrot";
            t.sheetWidth = 32;
            t.sheetHeight = 32;
            t.width = 0.5208f;
            t.height = 0.9375f;
            t.modelScale = 0.9600f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 6;
            t.walkSpeed = 2.6f;
            t.limbSwing = 0.3f;
            t.voicePitch = 1.6f;
            t.breedingFood = Items::WheatSeeds;
            t.hoverHeight = 3.0f;

            t.drop = Items::Feather;
            t.dropCount = 1;

            t.bodyColour = rgb(206, 48, 44);
            t.headColour = rgb(60, 112, 196);
            t.eyeColour = rgb(30, 28, 26);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(242, 196, 56);

            t.model.push_back(mc(Part::Head, 2, 2, 2, 3, 2, -1, -1, -1, 0, 15, -3));
            t.model.push_back(mc(Part::Head, 10, 0, 2, 1, 4, -1, 15, -5, 0, -3, -1));
            t.model.push_back(mc(Part::Head, 11, 7, 1, 2, 1, 0, 15, -3, 0, -1, -2));
            t.model.push_back(mc(Part::Head, 16, 7, 1, 2, 1, 0, 16, -3, 0, -3, -2));
            t.model.push_back(mc(Part::Body, 2, 8, 3, 6, 3, -2, 0, -2, 0, 15, -3));
            t.model.push_back(mc(Part::Body, 22, 1, 3, 4, 1, -2, -1, -1, 0, 20, 1));
            t.model.push_back(mc(Part::WingLeft, 19, 8, 1, 5, 3, 0, 0, -2, 2, 16, -3));
            t.model.push_back(mc(Part::WingRight, 19, 8, 1, 5, 3, 0, 0, -2, -2, 16, -3));
            t.model.push_back(mc(Part::Head, 2, 18, 1, 5, 4, 0, -4, -5, 0, 13, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 14, 18, 1, 2, 1, -1, 0, -1, 2, 22, 0));
            t.model.push_back(mc(Part::LegFrontRight, 14, 18, 1, 2, 1, -1, 0, -1, 0, 22, 0));

        }

        {
            // The allay: a small blue thing that follows you about.
            // Minecraft's fetches what you show it; this one has no
            // hands for that yet and is simply alive.
            MobType& t = table[static_cast<size_t>(MobId::Allay)];
            t.id = MobId::Allay;
            t.experience = 0;
            t.voice = Sound::MobAllaySay;
            t.hurtVoice = Sound::MobAllayHurt;
            t.deathVoice = Sound::MobAllayDeath;
            t.name = "Allay";
            t.texture = "allay";
            t.sheetWidth = 32;
            t.sheetHeight = 32;
            t.width = 0.4010f;
            t.height = 0.6875f;
            t.modelScale = 0.8727f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 20;
            t.walkSpeed = 3.0f;
            t.limbSwing = 0.2f;
            t.voicePitch = 1.5f;
            t.hoverHeight = 1.8f;

            t.ambientMinSeconds = 5.0f;
            t.ambientMaxSeconds = 14.0f;

            t.bodyColour = rgb(74, 150, 226);
            t.headColour = rgb(140, 206, 246);
            t.eyeColour = rgb(226, 240, 252);
            t.pattern = MobType::Pattern::Belly;
            t.markColour = rgb(206, 240, 252);

            t.model.push_back(mc(Part::Head, 0, 0, 5, 5, 5, -2, -5, -3, 0, 18, 1));
            t.model.push_back(mc(Part::Body, 0, 10, 3, 4, 2, -2, 0, -1, 0, 18, 0));
            t.model.push_back(inflated(mc(Part::Body, 0, 16, 3, 5, 2, -2, 0, -1, 0, 18, 0), -0.200f));
            t.model.push_back(mc(Part::LegFrontRight, 23, 0, 1, 4, 2, -1, 0, -1, -2, 19, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 23, 6, 1, 4, 2, 0, 0, -1, 2, 19, 0));
            t.model.push_back(mc(Part::WingLeft, 16, 14, 1, 5, 8, 0, 0, 0, 0, 19, 1));
            t.model.push_back(mc(Part::WingRight, 16, 14, 1, 5, 8, 0, 0, 0, 0, 19, 1));

        }

        {
            // The sniffer: an ancient thing hatched from an egg found in
            // the warm sea, which noses up seeds nothing else can find.
            MobType& t = table[static_cast<size_t>(MobId::Sniffer)];
            t.id = MobId::Sniffer;
            t.experience = 1;
            t.voice = Sound::MobSnifferSay;
            t.hurtVoice = Sound::MobSnifferHurt;
            t.deathVoice = Sound::MobSnifferDeath;
            t.name = "Sniffer";
            t.texture = "sniffer";
            t.sheetWidth = 192;
            t.sheetHeight = 192;
            t.width = 1.9f;
            t.height = 1.8f;
            t.modelScale = 1.0f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 14;
            t.walkSpeed = 1.1f;
            t.limbSwing = 0.4f;
            t.voicePitch = 0.6f;
            t.breedingFood = Items::TorchflowerSeeds;

            t.bodyColour = rgb(150, 54, 44);
            t.headColour = rgb(170, 70, 56);
            t.eyeColour = rgb(30, 24, 20);
            t.pattern = MobType::Pattern::Patches;
            t.markColour = rgb(90, 140, 70);

            t.model.push_back(mc(Part::Body, 62, 68, 25, 29, 40, -12, -14, -20, 0, 5, 0));
            t.model.push_back(inflated(mc(Part::Body, 62, 0, 25, 24, 40, -12, -14, -20, 0, 5, 0), 0.5f));
            t.model.push_back(mc(Part::Body, 87, 68, 25, 0, 40, -12, 12, -20, 0, 5, 0));
            t.model.push_back(mc(Part::LegFrontRight, 32, 87, 7, 10, 8, -3, -1, -4, -8, 15, -15));
            t.model.push_back(mc(Part::LegBackRight, 32, 105, 7, 10, 8, -3, -1, -4, -8, 15, 0));
            t.model.push_back(mc(Part::LegFrontRight, 32, 123, 7, 10, 8, -3, -1, -4, -8, 15, 15));
            t.model.push_back(mc(Part::LegFrontLeft, 0, 87, 7, 10, 8, -4, -1, -4, 8, 15, -15));
            t.model.push_back(mc(Part::LegBackLeft, 0, 105, 7, 10, 8, -4, -1, -4, 8, 15, 0));
            t.model.push_back(mc(Part::LegFrontLeft, 0, 123, 7, 10, 8, -4, -1, -4, 8, 15, 15));
            t.model.push_back(mc(Part::Head, 8, 15, 13, 18, 11, -6, -8, -12, 0, 12, -19));
            t.model.push_back(mc(Part::Head, 8, 4, 13, 0, 11, -6, 7, -12, 0, 12, -19));
            t.model.push_back(mc(Part::Head, 2, 0, 1, 19, 7, 0, 0, -3, 7, 4, -24));
            t.model.push_back(mc(Part::Head, 48, 0, 1, 19, 7, -1, 0, -3, -7, 4, -24));
            t.model.push_back(mc(Part::Head, 10, 45, 13, 2, 9, -6, -2, -9, 0, 7, -31));
            t.model.push_back(mc(Part::Head, 10, 57, 13, 12, 9, -6, -7, -8, 0, 14, -32));
        }

        for (const bool large : { false, true })
        {
            MobType& t = table[static_cast<size_t>(large ? MobId::TropicalFishLarge : MobId::TropicalFish)];
            t.id = large ? MobId::TropicalFishLarge : MobId::TropicalFish;
            t.experience = 1;
            t.voice = Sound::MobTropicalFishSay;
            t.hurtVoice = Sound::MobTropicalFishHurt;
            t.deathVoice = Sound::MobTropicalFishDeath;
            t.name = "Tropical Fish";
            t.texture = large ? "tropical_fish_b" : "tropical_fish_a";
            t.sheetWidth = 32;
            t.sheetHeight = 32;
            t.width = 0.5f;
            t.height = large ? 0.6f : 0.4f;
            t.modelScale = 1.0f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 3;
            t.walkSpeed = 2.4f;
            t.limbSwing = 0.0f;
            t.voicePitch = 1.9f;
            t.aquatic = true;
            t.hoverHeight = 1.6f;

            t.drop = Items::TropicalFish;
            t.dropCount = 1;

            t.bodyColour = large ? rgb(90, 140, 220) : rgb(240, 130, 40);
            t.headColour = large ? rgb(110, 160, 230) : rgb(250, 150, 60);
            t.eyeColour = rgb(20, 20, 24);
            t.pattern = MobType::Pattern::Stripes;
            t.markColour = rgb(240, 240, 236);

            constexpr float EIGHTH = 0.7853982f;
            if (!large)
            {
                t.model.push_back(mc(Part::Body, 0, 0, 2, 3, 6, -1, -1, -3, 0, 21, 0));
                t.model.push_back(mc(Part::Body, 22, -6, 0, 3, 6, 0, -1, 0, 0, 21, 3));
                t.model.push_back(turned(mc(Part::WingRight, 2, 16, 2, 2, 0, -2, -1, 0, -1, 22, 0), 0.0f, EIGHTH, 0.0f));
                t.model.push_back(turned(mc(Part::WingLeft, 2, 12, 2, 2, 0, 0, -1, 0, 1, 22, 0), 0.0f, -EIGHTH, 0.0f));
                t.model.push_back(mc(Part::Body, 10, -5, 0, 3, 6, 0, -3, 0, 0, 20, -3));
            }
            else
            {
                t.model.push_back(mc(Part::Body, 0, 20, 2, 6, 6, -1, -3, -3, 0, 17, 0));
                t.model.push_back(mc(Part::Body, 21, 16, 0, 6, 5, 0, -3, 0, 0, 17, 3));
                t.model.push_back(turned(mc(Part::WingRight, 2, 16, 2, 2, 0, -2, 0, 0, -1, 18, 0), 0.0f, EIGHTH, 0.0f));
                t.model.push_back(turned(mc(Part::WingLeft, 2, 12, 2, 2, 0, 0, 0, 0, 1, 18, 0), 0.0f, -EIGHTH, 0.0f));
                t.model.push_back(mc(Part::Body, 20, 11, 0, 4, 6, 0, -4, 0, 0, 14, -3));
                t.model.push_back(mc(Part::Body, 20, 21, 0, 4, 6, 0, 0, 0, 0, 20, -3));
            }
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::Armadillo)];
            t.id = MobId::Armadillo;
            t.experience = 1;
            t.voice = Sound::MobArmadilloSay;
            t.hurtVoice = Sound::MobArmadilloHurt;
            t.deathVoice = Sound::MobArmadilloDeath;
            t.name = "Armadillo";
            t.texture = "armadillo";
            t.sheetWidth = 64;
            t.sheetHeight = 64;
            t.width = 0.7f;
            t.height = 0.65f;
            t.modelScale = 1.0f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 12;
            t.walkSpeed = 1.4f;
            t.limbSwing = 0.9f;
            t.voicePitch = 1.0f;
            t.breedingFood = Items::SpiderEye;
            t.bodyColour = rgb(176, 112, 104);
            t.headColour = rgb(196, 140, 128);
            t.eyeColour = rgb(30, 20, 20);
            t.pattern = MobType::Pattern::Stripes;
            t.markColour = rgb(140, 84, 78);
            t.model.push_back(inflated(mc(Part::Body, 0, 20, 8, 8, 12, -4, -7, -10, 0, 21, 4), 0.3f));
            t.model.push_back(mc(Part::Body, 0, 40, 8, 8, 12, -4, -7, -10, 0, 21, 4));
            t.model.push_back(turned(mc(Part::Body, 44, 53, 1, 6, 1, -1, 0, 0, 0, 18, 5), 0.5061f));
            t.model.push_back(turned(mc(Part::Head, 43, 15, 3, 5, 2, -2, -1, -1, 0, 19, -7), -0.3927f));
            t.model.push_back(turned(mc(Part::Head, 43, 10, 2, 5, 1, -2, -3, 0, -2, 18, -8), 0.1886f, -0.3864f, -0.0718f));
            t.model.push_back(turned(mc(Part::Head, 47, 10, 2, 5, 1, 0, -3, 0, 2, 18, -8), 0.1886f, 0.3864f, 0.0718f));
            t.model.push_back(mc(Part::LegBackRight, 51, 31, 2, 3, 2, -1, 0, -1, -2, 21, 4));
            t.model.push_back(mc(Part::LegBackLeft, 42, 31, 2, 3, 2, -1, 0, -1, 2, 21, 4));
            t.model.push_back(mc(Part::LegFrontRight, 51, 43, 2, 3, 2, -1, 0, -1, -2, 21, -4));
            t.model.push_back(mc(Part::LegFrontLeft, 42, 43, 2, 3, 2, -1, 0, -1, 2, 21, -4));
            t.model.push_back(mc(Part::Shell, 0, 0, 10, 10, 10, -5, -10, -6, 0, 24, 0));
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::Zoglin)];
            t = table[static_cast<size_t>(MobId::Hoglin)];
            t.id = MobId::Zoglin;
            t.voice = Sound::MobZoglinSay;
            t.hurtVoice = Sound::MobZoglinHurt;
            t.deathVoice = Sound::MobZoglinDeath;
            t.name = "Zoglin";
            t.texture = "zoglin";
            t.packSheet = "hoglin/zoglin.png";
            t.dimension = Dimension::Overworld;
            t.fireproof = false;
            t.drop = Items::RottenFlesh;
            t.dropCount = 2;
            t.secondDrop = Blocks::Air;
            t.secondDropCount = 0;
            t.bodyColour = rgb(198, 110, 98);
            t.headColour = rgb(214, 130, 116);
            t.eyeColour = rgb(230, 230, 230);
            t.markColour = rgb(120, 150, 110);
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::Illusioner)];
            t = table[static_cast<size_t>(MobId::Evoker)];
            t.id = MobId::Illusioner;
            t.experience = 5;
            t.voice = Sound::MobIllusionerSay;
            t.hurtVoice = Sound::MobIllusionerHurt;
            t.deathVoice = Sound::MobIllusionerDeath;
            t.name = "Illusioner";
            t.texture = "illusioner";
            t.packSheet = "illager/illusioner.png";
            t.maxHealth = 32;
            t.walkSpeed = 1.8f;
            t.conjuresFangs = false;
            t.castsIllusions = true;
            t.arrowDamage = 4;
            t.arrowRange = 15.0f;
            t.arrowInterval = 2.0f;
            t.drop = Blocks::Air;
            t.dropCount = 0;
            t.secondDrop = Blocks::Air;
            t.secondDropCount = 0;
            t.bodyColour = rgb(56, 84, 140);
            t.headColour = rgb(150, 156, 152);
            t.eyeColour = rgb(60, 70, 86);
            t.model.push_back(inflated(mc(Part::Head, 32, 0, 8, 12, 8, -4, -10, -4, 0, 0, 0), 0.450f));
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::TraderLlama)];
            t = table[static_cast<size_t>(MobId::Llama)];
            t.id = MobId::TraderLlama;
            t.name = "Trader Llama";
            t.texture = "trader_llama";
            t.breedingFood = Blocks::Air;
            t.bodyColour = rgb(214, 196, 170);
            t.markColour = rgb(60, 90, 160);
        }

        for (const MobId kind : { MobId::Donkey, MobId::Mule, MobId::SkeletonHorse, MobId::ZombieHorse })
        {
            MobType& t = table[static_cast<size_t>(kind)];
            t = table[static_cast<size_t>(MobId::Horse)];
            t.id = kind;
            t.voice = kind == MobId::Donkey ? Sound::MobDonkeySay : kind == MobId::Mule ? Sound::MobMuleSay
                    : kind == MobId::SkeletonHorse ? Sound::MobSkeletonHorseSay : Sound::MobZombieHorseSay;
            t.hurtVoice = static_cast<Sound>(static_cast<int>(t.voice) + 1);
            t.deathVoice = static_cast<Sound>(static_cast<int>(t.voice) + 2);
            switch (kind)
            {
                case MobId::Donkey:
                    t.name = "Donkey"; t.texture = "donkey"; t.packSheet = "horse/donkey.png";
                    t.walkSpeed = 4.4f; t.bodyColour = rgb(122, 108, 96); t.headColour = rgb(134, 118, 104);
                    t.modelScale = 0.87f;
                    break;
                case MobId::Mule:
                    t.name = "Mule"; t.texture = "mule"; t.packSheet = "horse/mule.png"; t.breedingFood = Blocks::Air;
                    t.walkSpeed = 4.4f; t.bodyColour = rgb(76, 46, 28); t.headColour = rgb(88, 56, 34);
                    t.modelScale = 0.92f;
                    break;
                case MobId::SkeletonHorse:
                    t.name = "Skeleton Horse"; t.texture = "skeleton_horse"; t.packSheet = "horse/horse_skeleton.png";
                    t.breedingFood = Blocks::Air; t.maxHealth = 15; t.drop = Items::Bone; t.dropCount = 1;
                    t.bodyColour = rgb(214, 214, 200); t.headColour = rgb(226, 226, 212);
                    break;
                default:
                    t.name = "Zombie Horse"; t.texture = "zombie_horse"; t.packSheet = "horse/horse_zombie.png";
                    t.breedingFood = Blocks::Air; t.maxHealth = 15; t.drop = Items::RottenFlesh; t.dropCount = 1;
                    t.bodyColour = rgb(66, 104, 64); t.headColour = rgb(80, 120, 76);
                    break;
            }
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::Mooshroom)];
            t = table[static_cast<size_t>(MobId::Cow)];
            t.id = MobId::Mooshroom;
            t.name = "Mooshroom";
            t.texture = "mooshroom";
            t.packSheet = "cow/red_mooshroom.png";
            t.bodyColour = rgb(160, 22, 24);
            t.headColour = rgb(170, 30, 30);
            t.markColour = rgb(200, 200, 200);
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::Ocelot)];
            t = table[static_cast<size_t>(MobId::Cat)];
            t.id = MobId::Ocelot;
            t.voice = Sound::MobOcelotSay;
            t.hurtVoice = Sound::MobOcelotHurt;
            t.deathVoice = Sound::MobOcelotDeath;
            t.name = "Ocelot";
            t.texture = "ocelot";
            t.packSheet = "cat/ocelot.png";
            t.walkSpeed = 4.2f;
            t.breedingFood = Items::RawCod;
            t.bodyColour = rgb(226, 196, 110);
            t.headColour = rgb(234, 206, 124);
            t.markColour = rgb(96, 70, 40);
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::Giant)];
            t = table[static_cast<size_t>(MobId::Zombie)];
            t.id = MobId::Giant;
            t.name = "Giant";
            t.texture = "giant";
            t.packSheet = "zombie/zombie.png";
            t.maxHealth = 100;
            t.attackDamage = 50;
            t.modelScale = 6.0f;
            t.walkSpeed = 1.0f;
            t.burnsInSunlight = false;
            t.experience = 0;
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::GlowSquid)];
            t = table[static_cast<size_t>(MobId::Squid)];
            t.id = MobId::GlowSquid;
            t.voice = Sound::MobGlowSquidSay;
            t.hurtVoice = Sound::MobGlowSquidHurt;
            t.deathVoice = Sound::MobGlowSquidDeath;
            t.name = "Glow Squid";
            t.texture = "glow_squid";
            t.packSheet = "squid/glow_squid.png";
            t.drop = Items::GlowInkSac;
            t.dropCount = 1;
            t.bodyColour = rgb(24, 110, 112);
            t.headColour = rgb(44, 150, 146);
            t.eyeColour = rgb(200, 255, 236);
            t.markColour = rgb(96, 226, 200);
        }

        for (const MobId kind : { MobId::ChestBoat, MobId::Raft, MobId::ChestRaft })
        {
            MobType& t = table[static_cast<size_t>(kind)];
            const bool chest = kind != MobId::Raft;
            const bool raft = kind != MobId::ChestBoat;
            t.id = kind;
            t.experience = 0;
            t.voice = Sound::DigWood;
            t.hurtVoice = Sound::DigWood;
            t.deathVoice = Sound::DigWood;
            t.name = kind == MobId::ChestBoat ? "Boat with Chest" : kind == MobId::Raft ? "Raft" : "Raft with Chest";
            t.texture = kind == MobId::ChestBoat ? "chest_boat" : kind == MobId::Raft ? "raft" : "chest_raft";
            t.sheetWidth = 128;
            t.sheetHeight = chest ? 128 : 64;
            t.blockTexture = raft ? "bamboo_planks" : "oak_planks";
            t.blockTextureAlt = raft ? "planks_bamboo" : "planks_oak";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 4;
            t.width = 1.4f;
            t.height = kind == MobId::ChestRaft ? 0.98f : kind == MobId::ChestBoat ? 0.68f : 0.55f;
            t.walkSpeed = 5.2f;
            t.rideable = true;
            t.saddleHeight = raft ? 0.45f : 0.35f;
            t.inanimate = true;
            t.floats = true;
            t.modelYaw = HALF_PI;
            t.drop = kind == MobId::ChestBoat ? Items::OakChestBoat : kind == MobId::Raft ? Items::BambooRaft : Items::BambooChestRaft;
            t.dropCount = 1;
            t.bodyColour = raft ? rgb(194, 173, 80) : rgb(142, 106, 64);
            t.headColour = t.bodyColour;

            if (!raft)
            {
                t.model.push_back(turned(mc(Part::Body, 0, 0, 28, 16, 3,
                                            -14, -9, -3, 0, 3, 1, BOAT_BASE), HALF_PI));
                t.model.push_back(turned(mc(Part::Body, 0, 19, 18, 6, 2,
                                            -9, -7, -1, -14, 4, 0, BOAT_BASE),
                                         0.0f, HALF_PI * 3.0f));
                t.model.push_back(turned(mc(Part::Body, 0, 27, 18, 6, 2,
                                            -9, -7, -1, 14, 4, 0, BOAT_BASE),
                                         0.0f, HALF_PI));
                t.model.push_back(turned(mc(Part::Body, 0, 35, 28, 6, 2,
                                            -14, -7, -1, 0, 4, -8, BOAT_BASE),
                                         0.0f, HALF_PI * 2.0f));
                t.model.push_back(mc(Part::Body, 0, 43, 28, 6, 2,
                                     -14, -7, -1, 0, 4, 8, BOAT_BASE));
            }
            else
            {
                t.model.push_back(turned(mc(Part::Body, 0, 0, 28, 20, 4,
                                            -14, -11, -4, 0, -2, 1, BOAT_BASE), HALF_PI));
                t.model.push_back(turned(mc(Part::Body, 0, 0, 28, 16, 4,
                                            -14, -9, -8, 0, -2, 1, BOAT_BASE), HALF_PI));
            }
            if (chest)
            {
                const int lift = raft ? -5 : 0;
                t.model.push_back(turned(mc(Part::Body, 0, 76, 12, 8, 12, 0, 0, 0, -2, -5 + lift, -6, BOAT_BASE), 0.0f, -HALF_PI));
                t.model.push_back(turned(mc(Part::Body, 0, 59, 12, 4, 12, 0, 0, 0, -2, -9 + lift, -6, BOAT_BASE), 0.0f, -HALF_PI));
                t.model.push_back(turned(mc(Part::Body, 0, 59, 2, 4, 1, 0, 0, 0, -1, -6 + lift, -1, BOAT_BASE), 0.0f, -HALF_PI));
            }
        }

        {
            MobType& t = table[static_cast<size_t>(MobId::Tadpole)];
            t.id = MobId::Tadpole;
            t.experience = 0;
            t.voice = Sound::MobTadpoleSay;
            t.hurtVoice = Sound::MobTadpoleHurt;
            t.deathVoice = Sound::MobTadpoleDeath;
            t.name = "Tadpole";
            t.texture = "tadpole";
            t.sheetWidth = 16;
            t.sheetHeight = 16;
            t.width = 0.4f;
            t.height = 0.3f;
            t.modelScale = 1.0f;
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 6;
            t.walkSpeed = 1.6f;
            t.limbSwing = 0.0f;
            t.voicePitch = 1.8f;
            t.aquatic = true;
            t.hoverHeight = 0.6f;

            t.bodyColour = rgb(60, 48, 40);
            t.headColour = rgb(74, 60, 50);
            t.eyeColour = rgb(20, 20, 20);
            t.pattern = MobType::Pattern::Speckled;
            t.markColour = rgb(40, 32, 26);

            t.model.push_back(mc(Part::Body, 0, 0, 3, 2, 3, -2, -1, 0, 0, 22, -3));
            t.model.push_back(mc(Part::Body, 0, 0, 0, 2, 7, 0, -1, 0, 0, 22, 0));
        }

        for (const MobId kind : { MobId::BlockDisplay, MobId::ItemDisplay, MobId::TextDisplay, MobId::Interaction, MobId::Marker })
        {
            MobType& t = table[static_cast<size_t>(kind)];
            t.id = kind;
            t.experience = 0;
            t.voice = Sound::Click;
            t.hurtVoice = Sound::Click;
            t.deathVoice = Sound::Click;
            t.name = kind == MobId::BlockDisplay ? "Block Display" : kind == MobId::ItemDisplay ? "Item Display"
                   : kind == MobId::TextDisplay ? "Text Display" : kind == MobId::Interaction ? "Interaction" : "Marker";
            t.texture = "";
            t.spawnClass = SpawnClass::Passive;
            t.maxHealth = 1;
            t.width = kind == MobId::Interaction ? 1.0f : 0.0f;
            t.height = kind == MobId::Interaction ? 1.0f : 0.0f;
            t.walkSpeed = 0.0f;
            t.inanimate = true;
            t.drop = Blocks::Air;
            t.dropCount = 0;
        }

        struct Sheet { MobId id; const char* path; };
        static const Sheet SHEETS[] = {
            { MobId::Sheep, "sheep/sheep.png" }, { MobId::Pig, "pig/pig.png" }, { MobId::Cow, "cow/cow.png" },
            { MobId::Chicken, "chicken.png" }, { MobId::Zombie, "zombie/zombie.png" }, { MobId::Skeleton, "skeleton/skeleton.png" },
            { MobId::Creeper, "creeper/creeper.png" }, { MobId::Spider, "spider/spider.png" }, { MobId::Enderman, "enderman/enderman.png" },
            { MobId::ZombiePigman, "piglin/zombified_piglin.png" }, { MobId::Villager, "villager/villager.png" }, { MobId::Wolf, "wolf/wolf.png" },
            { MobId::Horse, "horse/horse_brown.png" }, { MobId::Boat, "boat/oak.png" }, { MobId::Minecart, "minecart.png" },
            { MobId::IronGolem, "iron_golem/iron_golem.png" }, { MobId::Blaze, "blaze.png" }, { MobId::WitherSkeleton, "skeleton/wither_skeleton.png" },
            { MobId::MagmaCube, "slime/magmacube.png" }, { MobId::Breeze, "breeze/breeze.png" }, { MobId::Guardian, "guardian.png" },
            { MobId::Warden, "warden/warden.png" }, { MobId::Witch, "witch.png" }, { MobId::EnderDragon, "enderdragon/dragon.png" },
            { MobId::Wither, "wither/wither.png" }, { MobId::Shulker, "shulker/shulker.png" }, { MobId::Drowned, "zombie/drowned.png" },
            { MobId::Ghast, "ghast/ghast.png" }, { MobId::Frog, "frog/temperate_frog.png" }, { MobId::Pillager, "illager/pillager.png" },
            { MobId::Vindicator, "illager/vindicator.png" }, { MobId::Ravager, "illager/ravager.png" }, { MobId::Slime, "slime/slime.png" },
            { MobId::SlimeSmall, "slime/slime.png" }, { MobId::Bat, "bat.png" }, { MobId::CaveSpider, "spider/cave_spider.png" },
            { MobId::Silverfish, "silverfish.png" }, { MobId::Piglin, "piglin/piglin.png" }, { MobId::PiglinBrute, "piglin/piglin_brute.png" },
            { MobId::Strider, "strider/strider.png" }, { MobId::Cod, "fish/cod.png" }, { MobId::Salmon, "fish/salmon.png" },
            { MobId::Pufferfish, "fish/pufferfish.png" }, { MobId::Dolphin, "dolphin.png" }, { MobId::Turtle, "turtle/big_sea_turtle.png" },
            { MobId::Axolotl, "axolotl/axolotl_lucy.png" }, { MobId::Rabbit, "rabbit/brown.png" }, { MobId::Fox, "fox/fox.png" },
            { MobId::Goat, "goat/goat.png" }, { MobId::Panda, "panda/panda.png" }, { MobId::Bee, "bee/bee.png" },
            { MobId::Cat, "cat/tabby.png" }, { MobId::Llama, "llama/creamy.png" }, { MobId::PolarBear, "bear/polarbear.png" },
            { MobId::Stray, "skeleton/stray.png" }, { MobId::Husk, "zombie/husk.png" }, { MobId::Bogged, "skeleton/bogged.png" },
            { MobId::Phantom, "phantom.png" }, { MobId::ZombieVillager, "zombie_villager/zombie_villager.png" }, { MobId::Endermite, "endermite.png" },
            { MobId::Vex, "illager/vex.png" }, { MobId::SnowGolem, "snow_golem.png" }, { MobId::ElderGuardian, "guardian_elder.png" },
            { MobId::WanderingTrader, "wandering_trader.png" }, { MobId::Camel, "camel/camel.png" }, { MobId::Parrot, "parrot/parrot_red_blue.png" },
            { MobId::Allay, "allay/allay.png" }, { MobId::Sniffer, "sniffer/sniffer.png" }, { MobId::TropicalFish, "fish/tropical_a.png" },
            { MobId::TropicalFishLarge, "fish/tropical_b.png" }, { MobId::Tadpole, "tadpole/tadpole.png" }, { MobId::ChestBoat, "chest_boat/oak.png" },
            { MobId::Raft, "boat/bamboo.png" }, { MobId::ChestRaft, "chest_boat/bamboo.png" }, { MobId::Armadillo, "armadillo.png" },
            { MobId::TraderLlama, "llama/creamy.png" },
        };
        for (const Sheet& sheet : SHEETS)
            if (!*table[static_cast<size_t>(sheet.id)].packSheet) table[static_cast<size_t>(sheet.id)].packSheet = sheet.path;

        attachRigs(table);
        return table;
    }
}

MobId cageSpecies(Dimension where)
{
    switch (where)
    {
        case Dimension::Nether: return MobId::Blaze;
        case Dimension::End:    return MobId::Enderman;
        default:                return MobId::Spider;
    }
}

const MobType& mobType(MobId id)
{
    static const std::vector<MobType> table = buildTable();
    const size_t index = static_cast<size_t>(id);
    return table[index < table.size() ? index : 0];
}

int mobTypeCount() { return static_cast<int>(MobId::Count); }

bool spawnEggColours(MobId id, unsigned int& base, unsigned int& spots)
{
    switch (id)
    {
        case MobId::Sheep: base = 0xE7E7E7u; spots = 0xFFB5B5u; return true;
        case MobId::Pig: base = 0xF0A5A2u; spots = 0xDB635Fu; return true;
        case MobId::Cow: base = 0x443626u; spots = 0xA1A1A1u; return true;
        case MobId::Chicken: base = 0xA1A1A1u; spots = 0xFF0000u; return true;
        case MobId::Zombie: base = 0x00AFAFu; spots = 0x799C65u; return true;
        case MobId::Skeleton: base = 0xC1C1C1u; spots = 0x494949u; return true;
        case MobId::Creeper: base = 0x0DA70Bu; spots = 0x000000u; return true;
        case MobId::Spider: base = 0x342D27u; spots = 0xA80E0Eu; return true;
        case MobId::Enderman: base = 0x161616u; spots = 0x000000u; return true;
        case MobId::ZombiePigman: base = 0xEA9393u; spots = 0x4C7129u; return true;
        case MobId::Villager: base = 0x563C33u; spots = 0xBD8B72u; return true;
        case MobId::Wolf: base = 0xD7D3D3u; spots = 0xCEAF96u; return true;
        case MobId::Horse: base = 0xC09E7Du; spots = 0xEEE500u; return true;
        case MobId::IronGolem: base = 0xDBCDC2u; spots = 0x74A332u; return true;
        case MobId::Blaze: base = 0xF6B201u; spots = 0xFFF87Eu; return true;
        case MobId::WitherSkeleton: base = 0x141414u; spots = 0x474D4Du; return true;
        case MobId::MagmaCube: base = 0x340000u; spots = 0xFCFC00u; return true;
        case MobId::Breeze: base = 0xAF94DFu; spots = 0x9166DFu; return true;
        case MobId::Guardian: base = 0x5A8272u; spots = 0xF17D30u; return true;
        case MobId::Warden: base = 0x0F4649u; spots = 0x39D6E0u; return true;
        case MobId::Witch: base = 0x340000u; spots = 0x51A03Eu; return true;
        case MobId::EnderDragon: base = 0x1C1C1Cu; spots = 0xE079FAu; return true;
        case MobId::Wither: base = 0x141414u; spots = 0x4D72A0u; return true;
        case MobId::Shulker: base = 0x946794u; spots = 0x4D3852u; return true;
        case MobId::Drowned: base = 0x8FF1D7u; spots = 0x799C65u; return true;
        case MobId::Squid: base = 0x223B4Du; spots = 0x708899u; return true;
        case MobId::GlowSquid: base = 0x095656u; spots = 0x85F1BCu; return true;
        case MobId::Zoglin: base = 0xC66E55u; spots = 0xE6E6E6u; return true;
        case MobId::Ghast: base = 0xF9F9F9u; spots = 0xBCBCBCu; return true;
        case MobId::Frog: base = 0xD07444u; spots = 0xFFC77Cu; return true;
        case MobId::Pillager: base = 0x532F36u; spots = 0x959B9Bu; return true;
        case MobId::Vindicator: base = 0x959B9Bu; spots = 0x275E61u; return true;
        case MobId::Evoker: base = 0x959B9Bu; spots = 0x1E1C1Au; return true;
        case MobId::Ravager: base = 0x757470u; spots = 0x5B5049u; return true;
        case MobId::Slime: base = 0x51A03Eu; spots = 0x7EBF6Eu; return true;
        case MobId::Bat: base = 0x4C3E30u; spots = 0x0F0F0Fu; return true;
        case MobId::CaveSpider: base = 0x0C424Eu; spots = 0xA80E0Eu; return true;
        case MobId::Silverfish: base = 0x6E6E6Eu; spots = 0x303030u; return true;
        case MobId::Piglin: base = 0x995F40u; spots = 0xF9F3A4u; return true;
        case MobId::PiglinBrute: base = 0x592A10u; spots = 0xF9F3A4u; return true;
        case MobId::Hoglin: base = 0xC66E55u; spots = 0x5F6464u; return true;
        case MobId::Strider: base = 0x9C3436u; spots = 0x4D494Du; return true;
        case MobId::Cod: base = 0xC1A76Au; spots = 0xE5C48Bu; return true;
        case MobId::Salmon: base = 0xA00F10u; spots = 0x0E8474u; return true;
        case MobId::Pufferfish: base = 0xF6B201u; spots = 0x37C3F2u; return true;
        case MobId::Dolphin: base = 0x223B4Du; spots = 0xF9F9F9u; return true;
        case MobId::Turtle: base = 0xE7E7E7u; spots = 0x00AFAFu; return true;
        case MobId::Axolotl: base = 0xFBC1E3u; spots = 0xA62D74u; return true;
        case MobId::Rabbit: base = 0x995F40u; spots = 0x734831u; return true;
        case MobId::Fox: base = 0xD5B69Fu; spots = 0xCC6920u; return true;
        case MobId::Goat: base = 0xA5947Cu; spots = 0x55493Eu; return true;
        case MobId::Panda: base = 0xE7E7E7u; spots = 0x1B1B22u; return true;
        case MobId::Bee: base = 0xEDC343u; spots = 0x43241Bu; return true;
        case MobId::Cat: base = 0xEFC88Eu; spots = 0x957256u; return true;
        case MobId::Llama: base = 0xC09E7Du; spots = 0x995F40u; return true;
        case MobId::TraderLlama: base = 0xEAA430u; spots = 0x456296u; return true;
        case MobId::Donkey: base = 0x534538u; spots = 0x867566u; return true;
        case MobId::Mule: base = 0x1B0200u; spots = 0x51331Du; return true;
        case MobId::Mooshroom: base = 0xA00F10u; spots = 0xB7B7B7u; return true;
        case MobId::Ocelot: base = 0xEFDE7Du; spots = 0x564434u; return true;
        case MobId::SkeletonHorse: base = 0x68684Fu; spots = 0xE5E5D8u; return true;
        case MobId::ZombieHorse: base = 0x315234u; spots = 0x97C284u; return true;
        case MobId::PolarBear: base = 0xEEEEDEu; spots = 0xD5D6CDu; return true;
        case MobId::Stray: base = 0x617677u; spots = 0xDDEAEAu; return true;
        case MobId::Husk: base = 0x797061u; spots = 0xE6CC94u; return true;
        case MobId::Bogged: base = 0x8A9C72u; spots = 0x314D1Bu; return true;
        case MobId::Phantom: base = 0x43518Au; spots = 0x88FF00u; return true;
        case MobId::ZombieVillager: base = 0x563C33u; spots = 0x799C65u; return true;
        case MobId::Endermite: base = 0x161616u; spots = 0x6E6E6Eu; return true;
        case MobId::Vex: base = 0x7A90A4u; spots = 0xE8EDF1u; return true;
        case MobId::SnowGolem: base = 0xD9F2F2u; spots = 0x81A4A4u; return true;
        case MobId::ElderGuardian: base = 0xCECCBAu; spots = 0x747693u; return true;
        case MobId::WanderingTrader: base = 0x456296u; spots = 0xEAA430u; return true;
        case MobId::Camel: base = 0xFCC369u; spots = 0xCB9337u; return true;
        case MobId::Parrot: base = 0x0DA70Bu; spots = 0xFF0000u; return true;
        case MobId::Allay: base = 0x00DAFFu; spots = 0x00ADFFu; return true;
        case MobId::Sniffer: base = 0x871E09u; spots = 0x25AB70u; return true;
        case MobId::TropicalFish: base = 0xEF6915u; spots = 0xFFF9EFu; return true;
        case MobId::Tadpole: base = 0x6D533Du; spots = 0x160A00u; return true;
        case MobId::Armadillo: base = 0xAD716Du; spots = 0x824848u; return true;
        default: break;
    }
    return false;
}

bool isBoatMob(MobId id)
{
    return id == MobId::Boat || id == MobId::ChestBoat || id == MobId::Raft || id == MobId::ChestRaft;
}

bool hasVehicleChest(MobId id, int variant)
{
    return id == MobId::ChestBoat || id == MobId::ChestRaft || (id == MobId::Minecart && (variant == 1 || variant == 3));
}

StackId vehicleItemFor(MobId id, int variant)
{
    switch (id)
    {
        case MobId::Boat: return boatOfWood(std::clamp(variant, 0, 7), false);
        case MobId::ChestBoat: return boatOfWood(std::clamp(variant, 0, 7), true);
        case MobId::Raft: return Items::BambooRaft;
        case MobId::ChestRaft: return Items::BambooChestRaft;
        case MobId::Minecart: return variant <= 0 || variant > 5 ? static_cast<StackId>(Items::Minecart)
                                                                  : static_cast<StackId>(Items::ChestMinecart + variant - 1);
        default: return Blocks::Air;
    }
}

const char* boatWoodName(int wood)
{
    static const char* NAMES[BOAT_WOODS] = { "oak", "spruce", "birch", "jungle", "acacia", "dark_oak", "cherry", "mangrove", "bamboo" };
    return NAMES[std::clamp(wood, 0, BOAT_WOODS - 1)];
}

StackId bucketFor(MobId id)
{
    switch (id)
    {
        case MobId::Cod: return Items::CodBucket;
        case MobId::Salmon: return Items::SalmonBucket;
        case MobId::Pufferfish: return Items::PufferfishBucket;
        case MobId::Axolotl: return Items::AxolotlBucket;
        case MobId::TropicalFish:
        case MobId::TropicalFishLarge: return Items::TropicalFishBucket;
        case MobId::Tadpole: return Items::TadpoleBucket;
        default: return Blocks::Air;
    }
}

namespace
{
    struct CommonLook
    {
        int variety, base, pattern;
        const char* name;
    };

    const CommonLook COMMON[22] = {
        { 7, 1, 7, "Anemone" },
        { 6, 7, 7, "Black Tang" },
        { 6, 7, 11, "Blue Tang" },
        { 11, 0, 7, "Butterflyfish" },
        { 1, 11, 7, "Cichlid" },
        { 0, 1, 0, "Clownfish" },
        { 5, 6, 3, "Cotton Candy Betta" },
        { 9, 10, 4, "Dottyback" },
        { 11, 0, 14, "Emperor Red Snapper" },
        { 5, 0, 4, "Goatfish" },
        { 8, 0, 7, "Moorish Idol" },
        { 11, 0, 1, "Ornate Butterflyfish" },
        { 3, 9, 6, "Parrotfish" },
        { 4, 5, 3, "Queen Angelfish" },
        { 10, 14, 0, "Red Cichlid" },
        { 2, 7, 14, "Red Lipped Blenny" },
        { 9, 14, 0, "Red Snapper" },
        { 6, 0, 4, "Threadfin" },
        { 0, 14, 0, "Tomato Clownfish" },
        { 1, 7, 0, "Triggerfish" },
        { 3, 9, 4, "Yellowtail Parrotfish" },
        { 6, 4, 4, "Yellow Tang" },
    };
}

int frogKindOf(uint32_t seed)
{
    return static_cast<int>(((seed * 2654435761u) >> 8) % 1000u % 3u);
}

int axolotlVariantOf(uint32_t seed)
{
    const uint32_t pick = ((seed * 2654435761u) >> 8) % 1000u;
    return pick == 0u ? 4 : static_cast<int>(pick % 4u);
}

uint16_t bucketSeed(MobId id, uint32_t seed)
{
    if (id == MobId::Axolotl)
    {
        const int want = axolotlVariantOf(seed);
        for (uint32_t s = 1; s <= 0xFFFFu; ++s)
            if (axolotlVariantOf(s) == want) return static_cast<uint16_t>(s);
    }
    const uint16_t low = static_cast<uint16_t>(seed & 0xFFFFu);
    return low == 0 ? 1 : low;
}

uint32_t frogSeedOfKind(int kind, uint32_t from)
{
    uint32_t seed = from == 0u ? 1u : from;
    while (frogKindOf(seed) != kind) ++seed;
    return seed;
}

bool TropicalFish::large(int variety) { return variety >= 6; }

const char* TropicalFish::varietyName(int variety)
{
    static const char* NAMES[12] = { "Kob", "Sunstreak", "Snooper", "Dasher", "Brinely", "Spotty",
                                     "Flopper", "Stripey", "Glitter", "Blockfish", "Betty", "Clayfish" };
    return NAMES[std::clamp(variety, 0, 11)];
}

const char* TropicalFish::commonName(const Look& look)
{
    for (const CommonLook& c : COMMON)
        if (c.variety == look.variety && c.base == look.base && c.pattern == look.pattern) return c.name;
    return "";
}

TropicalFish::Look TropicalFish::lookFor(uint32_t seed, bool wantLarge)
{
    uint32_t h = (seed & 0xFFFFu) * 2654435761u ^ 0x5bd1e995u;
    h ^= h >> 15;
    h *= 0x27d4eb2du;
    h ^= h >> 13;
    Look look;
    if (h % 10u != 0u)
    {
        int matching[22];
        int count = 0;
        for (int i = 0; i < 22; ++i)
            if (large(COMMON[i].variety) == wantLarge) matching[count++] = i;
        const CommonLook& c = COMMON[matching[(h >> 4) % static_cast<uint32_t>(count)]];
        look.variety = c.variety;
        look.base = c.base;
        look.pattern = c.pattern;
        return look;
    }
    look.variety = static_cast<int>((h >> 4) % 6u) + (wantLarge ? 6 : 0);
    look.base = static_cast<int>((h >> 8) % 16u);
    look.pattern = static_cast<int>((h >> 12) % 16u);
    return look;
}

MobId mobInBucket(StackId bucket)
{
    for (int i = 0; i < mobTypeCount(); ++i)
        if (bucketFor(static_cast<MobId>(i)) == bucket) return static_cast<MobId>(i);
    return MobId::Count;
}

void modelBounds(const MobType& type, float& bottom, float& top)
{
    if (!type.rig.empty())
    {
        RigMesh::bounds(type.rig, bottom, top);
        return;
    }
    float low = 0.0f, high = 0.0f;
    bool any = false;

    for (const MobBox& b : type.model)
    {
        const glm::vec3 lo = glm::vec3(b.origin) - glm::vec3(b.inflate);
        const glm::vec3 hi = glm::vec3(b.origin + b.size) + glm::vec3(b.inflate);

        for (int corner = 0; corner < 8; ++corner)
        {
            glm::vec3 p((corner & 1) ? hi.x : lo.x,
                        (corner & 2) ? hi.y : lo.y,
                        (corner & 4) ? hi.z : lo.z);
            p -= b.pivot;

            const float cp = std::cos(b.pitch), sp = std::sin(b.pitch);
            p = glm::vec3(p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp);
            const float cy = std::cos(b.yaw), sy = std::sin(b.yaw);
            p = glm::vec3(p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy);
            const float cr = std::cos(b.roll), sr = std::sin(b.roll);
            p = glm::vec3(p.x * cr - p.y * sr, p.x * sr + p.y * cr, p.z);

            const float y = p.y + b.pivot.y;
            low = any ? std::min(low, y) : y;
            high = any ? std::max(high, y) : y;
            any = true;
        }
    }

    bottom = low / 16.0f;
    top = high / 16.0f;
}

float modelTop(const MobType& type)
{
    float bottom = 0.0f, top = 0.0f;
    modelBounds(type, bottom, top);
    return top;
}

namespace Shulker
{
    glm::vec3 onGrid(glm::vec3 feet)
    {
        feet.x = std::floor(feet.x) + 0.5f;
        feet.y = std::floor(feet.y + 0.0001f);
        feet.z = std::floor(feet.z) + 0.5f;
        return feet;
    }

    float peekTowards(float peek, bool wantsOpen, float deltaTime)
    {
        const float want = wantsOpen ? 1.0f : 0.0f;
        const float step = PEEK_RATE * std::max(0.0f, deltaTime);
        return std::clamp(peek + std::clamp(want - peek, -step, step), 0.0f, 1.0f);
    }

    float lidLift(float peek)
    {
        const float turn = (0.5f + std::clamp(peek, 0.0f, 1.0f)) * 2.0f * HALF_PI;
        return 8.0f - std::sin(turn) * 8.0f;
    }

    float lidTwist(float peek)
    {
        if (peek <= 0.3f) return 0.0f;
        const float turn = (0.5f + std::clamp(peek, 0.0f, 1.0f)) * 2.0f * HALF_PI;
        const float swing = -1.0f + std::sin(turn);
        const float fourth = swing * swing * swing * swing;
        return fourth * 2.0f * HALF_PI * 0.125f;
    }
}

bool isUndead(MobId id)
{
    switch (id)
    {
        case MobId::Zombie: case MobId::Skeleton: case MobId::ZombiePigman: case MobId::WitherSkeleton:
        case MobId::Wither: case MobId::Drowned: case MobId::Stray: case MobId::Husk: case MobId::Bogged:
        case MobId::Phantom: case MobId::ZombieVillager: case MobId::Zoglin:
            return true;
        default:
            return false;
    }
}
