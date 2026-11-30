#include "Mob.h"
#include "PlayerAnimation.h"
#include "World/World.h"
#include "Game/Items.h"
#include "Game/Armour.h"
#include "Game/Tools.h"
#include "Game/Food.h"
#include <algorithm>
#include <initializer_list>

namespace
{
    int g_gearDifficulty = 2;
    bool g_playerGold = false;
    StackId g_playerHolding = 0;
    int g_gearDifficultyFor() { return g_gearDifficulty; }
}
#include <cmath>

namespace
{
    constexpr float GRAVITY = -26.0f;
    constexpr float TERMINAL_VELOCITY = -60.0f;
    constexpr float COLLISION_STEP = 0.05f;
    constexpr float STEP_SOUND_DISTANCE = 1.9f;
    constexpr float NOTICE_RANGE = 16.0f;   // hostiles start chasing here
    constexpr float FLEE_RANGE = 5.0f;      // animals back off here
}

Mob::Mob(MobId type, glm::vec3 feetPosition, uint32_t seed, bool baby)
    : m_type(type)
    , m_position(feetPosition)
    , m_rng(seed ? seed : 1u)
    , m_birthSeed(seed ? seed : 1u)
{
    static uint32_t nextSerial = 1;
    m_serial = nextSerial++;
    if (baby) m_babyTimer = BABY_SECONDS;
    m_removeTimer = deathSeconds();
    const MobType& t = mobType(type);
    m_health = maxHealth();
    m_yaw = random01() * 360.0f;

    // A shulker is a block that happens to be alive. It goes in the
    // middle of the one it was put in and it faces the way every other
    // block does, which is to say it does not face at all.
    if (t.stationary)
    {
        m_position = Shulker::onGrid(m_position);
        m_yaw = 0.0f;
    }
    m_goalYaw = m_yaw;
    m_ambientTimer = t.ambientMinSeconds + random01() * (t.ambientMaxSeconds - t.ambientMinSeconds);

    if (type == MobId::Sheep)
    {
        const uint32_t roll = (m_birthSeed * 2654435761u >> 8) % 100000u;
        const int colour = roll < 5000u ? 15 : roll < 10000u ? 7 : roll < 15000u ? 8 : roll < 18000u ? 12 : roll < 18164u ? 6 : 0;
        setWool(colour, false);
    }
    if (type == MobId::Wither)
    {
        m_spawnPhase = WITHER_SPAWN_SECONDS;
        m_health = std::max(1, maxHealth() / 3);
    }
}

float Mob::random01()
{
    // xorshift32: small, deterministic, and good enough for picking headings.
    m_rng ^= m_rng << 13;
    m_rng ^= m_rng >> 17;
    m_rng ^= m_rng << 5;
    return static_cast<float>(m_rng & 0xFFFFFF) / static_cast<float>(0x1000000);
}

bool Mob::wantsPath() const
{
    // Only something that is hunting asks. A wandering animal steers
    // round what is in front of it instead, which costs nothing.
    return alive() && m_chasing && m_repathTimer <= 0.0f;
}

void Mob::setPath(std::vector<glm::ivec3> path, const glm::ivec3& goal)
{
    m_path = std::move(path);
    m_pathIndex = 0;
    m_pathGoal = goal;
    m_repathTimer = REPATH_INTERVAL;
}

bool Mob::followPath()
{
    while (m_pathIndex < m_path.size())
    {
        const glm::vec3 waypoint(m_path[m_pathIndex].x + 0.5f,
                                 static_cast<float>(m_path[m_pathIndex].y),
                                 m_path[m_pathIndex].z + 0.5f);

        const glm::vec3 toward = waypoint - m_position;
        const float flat = glm::length(glm::vec3(toward.x, 0.0f, toward.z));

        // Close enough to call it reached, and on to the next.
        if (flat < 0.55f) { ++m_pathIndex; continue; }

        m_goalYaw = glm::degrees(std::atan2(toward.z, toward.x));
        m_moving = true;
        return true;
    }

    m_path.clear();
    m_pathIndex = 0;
    return false;
}

// Blocked. Rather than re-rolling a heading at random and walking into
// the same wall again, try turning by steps until something is clear.
// Held at the waterline. Pulled towards the surface in proportion to how
// far off it is and damped on the way, which settles rather than bobbing;
// returns whether there was any water under it to float on at all.
bool Mob::floatTowardsSurface(const World& world, float deltaTime)
{
    const int x = static_cast<int>(std::floor(m_position.x));
    const int z = static_cast<int>(std::floor(m_position.z));
    const int feet = static_cast<int>(std::floor(m_position.y + 0.05f));

    // What this one rides on. A strider stands on lava exactly the
    // way a boat sits on water, so it is the same arithmetic over a
    // different block rather than a second copy of it.
    const BlockId liquid = type().lavaWalker ? Blocks::Lava : Blocks::Water;

    if (fluidBase(world.getBlock(x, feet, z)) != liquid) return false;

    // The top of the liquid it is sitting in, so a hull dropped into a
    // deep lake rises to the surface instead of resting on the bed.
    int surface = feet;
    while (surface < feet + FLOAT_RISE && fluidBase(world.getBlock(x, surface + 1, z)) == liquid)
        ++surface;

    const float waterline = static_cast<float>(surface + 1) - FLOAT_DRAFT;

    m_velocity.y = verticalStep(m_velocity.y, m_position.y, waterline, true, deltaTime);
    return true;
}

float Mob::verticalStep(float velocityY, float positionY, float target,
                        bool held, float pull, float damping, float deltaTime)
{
    // Held at a height -- the waterline for a hull, the air for a blaze
    // -- gravity has no part in it. The first try added the spring on
    // top of the fall, which settles wherever the two cancel: a whole
    // block under, as it turned out, with the hull showing through the
    // surface as a blue smudge.
    if (held)
    {
        velocityY += (target - positionY) * pull * deltaTime;
        return velocityY * std::max(0.0f, 1.0f - damping * deltaTime);
    }

    return std::max(velocityY + GRAVITY * deltaTime, TERMINAL_VELOCITY);
}

// Held in the air above whatever it is over. The same spring as the
// waterline and for the same reason: there is a height it wants and
// nothing else decides where it sits. Returns false over a bottomless
// drop, which is the one case where it should simply fall.
bool Mob::hoverAboveGround(const World& world, float deltaTime)
{
    const int x = static_cast<int>(std::floor(m_position.x));
    const int z = static_cast<int>(std::floor(m_position.z));
    const int feet = static_cast<int>(std::floor(m_position.y));

    int ground = feet;
    while (ground > feet - HOVER_DROP && !isSolid(world.getBlock(x, ground - 1, z)))
        --ground;

    if (!isSolid(world.getBlock(x, ground - 1, z))) return false;

    const float wanted = static_cast<float>(ground) + type().hoverHeight;
    m_velocity.y = verticalStep(m_velocity.y, m_position.y, wanted, true,
                                HOVER_PULL, HOVER_DAMPING, deltaTime);
    return true;
}

float Mob::railSpeedStep(float speed, bool pushing, float maxSpeed, float deltaTime)
{
    speed += (pushing ? RAIL_PUSH : -RAIL_DRAG) * deltaTime;
    return std::clamp(speed, 0.0f, maxSpeed);
}

glm::vec3 Mob::railDirection(int facing)
{
    switch (facing & 3)
    {
        case 0:  return glm::vec3(0.0f, 0.0f, -1.0f);   // north
        case 1:  return glm::vec3(1.0f, 0.0f, 0.0f);    // east
        case 2:  return glm::vec3(0.0f, 0.0f, 1.0f);    // south
        default: return glm::vec3(-1.0f, 0.0f, 0.0f);   // west
    }
}

float Mob::railYaw(int facing)
{
    switch (facing & 3)
    {
        case 0:  return -90.0f;
        case 1:  return 0.0f;
        case 2:  return 90.0f;
        default: return 180.0f;
    }
}

bool Mob::railGuide(BlockId rail, const glm::ivec3& cell, const glm::vec3& position,
                    float yawDegrees, glm::vec3& snapped, float& exitYaw)
{
    if (!isRail(rail)) return false;

    int ends[2] = { 0, 0 };
    int found = 0;
    for (int d = 0; d < 4 && found < 2; ++d)
        if (railLinks(rail, d)) ends[found++] = d;
    if (found < 2) return false;

    const float radians = glm::radians(yawDegrees);
    const glm::vec3 heading(std::cos(radians), 0.0f, std::sin(radians));

    // Out by whichever end it is already pointed at. A cart reversed
    // into a bend leaves the way it came, which is what a cart does.
    int best = ends[0];
    float bestDot = -2.0f;
    for (int i = 0; i < 2; ++i)
    {
        const float dot = glm::dot(railDirection(ends[i]), heading);
        if (dot > bestDot) { bestDot = dot; best = ends[i]; }
    }

    exitYaw = railYaw(best);

    // Held on the track: whatever of its position lies across the rail
    // is pulled back to the middle of the cell, and what lies along it
    // is left alone so the cart can actually travel.
    const glm::vec3 along = railDirection(best);
    snapped = position;
    if (std::fabs(along.x) > 0.5f) snapped.z = static_cast<float>(cell.z) + 0.5f;
    else                           snapped.x = static_cast<float>(cell.x) + 0.5f;
    snapped.y = static_cast<float>(cell.y) + RAIL_LIFT;
    const int high = railSlopeDir(rail);
    if (high >= 0)
    {
        const float fx = std::clamp(snapped.x - static_cast<float>(cell.x), 0.0f, 1.0f);
        const float fz = std::clamp(snapped.z - static_cast<float>(cell.z), 0.0f, 1.0f);
        const float rise = high == 0 ? 1.0f - fz : high == 1 ? fx : high == 2 ? fz : 1.0f - fx;
        snapped.y += rise;
    }

    return true;
}

void Mob::steerAroundObstacle(const World& world)
{
    const float reach = std::max(0.6f, width());

    for (int turn = 1; turn <= 4; ++turn)
    {
        for (int side = 0; side < 2; ++side)
        {
            const float candidate = m_yaw + (side == 0 ? 1.0f : -1.0f) * turn * 35.0f;
            const float radians = glm::radians(candidate);
            const glm::vec3 ahead = m_position + glm::vec3(std::cos(radians), 0.0f,
                                                           std::sin(radians)) * reach;

            if (collidesAt(world, ahead)) continue;

            m_goalYaw = PlayerAnimation::wrapDegrees(candidate);
            m_goalTimer = 1.5f;
            m_moving = true;
            return;
        }
    }

    // Hemmed in on every side: turn round and hope.
    m_goalYaw = PlayerAnimation::wrapDegrees(m_yaw + 180.0f);
    m_goalTimer = 1.0f;
}

StackId Mob::tamingFood(MobId type)
{
    switch (type)
    {
        case MobId::Wolf:  return Items::Bone;
        case MobId::SkeletonHorse: case MobId::ZombieHorse: return Items::Apple;
        case MobId::Cat: return Items::RawCod;
        case MobId::Parrot: return Items::WheatSeeds;
        default:           return Blocks::Air;
    }
}

void Mob::setRidden(bool on)
{
    m_ridden = on;
    if (!on)
    {
        m_steerForward = false;
        m_steerJump = false;
    }
    // Whatever it was doing before, it is not doing it now.
    m_path.clear();
    m_pathIndex = 0;
    m_huntTimer = 0.0f;
}

void Mob::steer(float yawDegrees, bool forward, bool jump, float jumpPower)
{
    m_goalYaw = yawDegrees;
    m_steerForward = forward;
    m_steerJump = jump;
    m_jumpPower = jumpPower;
}

void Mob::huntTowards(const glm::vec3& at)
{
    const glm::vec3 toward = at - m_position;
    const float away = glm::length(glm::vec2(toward.x, toward.z));
    if (away < 0.001f) return;

    m_goalYaw = glm::degrees(std::atan2(toward.z, toward.x));
    m_moving = away > BITE_REACH * 0.6f;
    m_goalTimer = 0.4f;

    // Held briefly, so the wolf keeps going at it between the passes
    // that pick its quarry rather than stopping to wander in between.
    m_huntTimer = 1.0f;
}

bool Mob::tryBite(float deltaTime)
{
    if (m_biteTimer > 0.0f)
    {
        m_biteTimer = std::max(0.0f, m_biteTimer - deltaTime);
        return false;
    }

    m_biteTimer = BITE_INTERVAL;
    emit(type().voice, 0.8f, 1.1f);
    return true;
}

bool Mob::tameWith(StackId food)
{
    const StackId wants = tamingFood(m_type);
    const bool seed = food == Items::WheatSeeds || food == Items::MelonSeeds || food == Items::PumpkinSeeds || food == Items::BeetrootSeeds ||
                      food == Items::TorchflowerSeeds || food == Items::PitcherPod;
    const bool alternative = (m_type == MobId::Cat && food == Items::RawSalmon) || (m_type == MobId::Parrot && seed);
    if (wants == Blocks::Air || (food != wants && !alternative)) return false;
    if (!alive() || m_tamed) return false;

    m_tameTried = true;
    const int odds = m_type == MobId::Parrot ? 10 : (m_type == MobId::Wolf || m_type == MobId::Cat) ? 3 : 1;
    if (odds > 1 && static_cast<int>(random01() * static_cast<float>(odds)) != 0)
    {
        m_tameFailed = true;
        return true;
    }
    m_tamed = true;
    m_tameFailed = false;
    m_panicTimer = 0.0f;
    if (m_type == MobId::Wolf) m_health = maxHealth();
    emit(type().voice, 0.8f, 1.3f);
    return true;
}

bool Mob::feed(StackId food)
{
    const MobType& t = type();
    if (t.id == MobId::Tadpole)
    {
        if (!alive() || food != Items::Slimeball) return false;
        m_growthBoost += TADPOLE_SECONDS * 0.1f;
        return true;
    }
    if ((isHorseKind(t.id) || t.id == MobId::Llama || t.id == MobId::TraderLlama) && alive())
    {
        const bool llama = t.id == MobId::Llama || t.id == MobId::TraderLlama;
        const bool golden = food == Items::GoldenApple || food == Items::EnchantedGoldenApple;
        int heal = 0;
        int calm = 0;
        if (llama)
        {
            if (food == Items::Wheat) { heal = 2; calm = 3; }
            else if (food == static_cast<StackId>(Blocks::HayBale)) { heal = 10; calm = 6; }
        }
        else if (food == Items::Wheat) { heal = 2; calm = 3; }
        else if (food == Items::Sugar) { heal = 1; calm = 3; }
        else if (food == static_cast<StackId>(Blocks::HayBale)) heal = 20;
        else if (food == Items::Apple) { heal = 3; calm = 3; }
        else if (food == Items::GoldenCarrot) { heal = 4; calm = 5; }
        else if (golden) { heal = 10; calm = 10; }
        bool ate = false;
        if (heal > 0 && m_health < maxHealth())
        {
            m_health = std::min(maxHealth(), m_health + heal);
            ate = true;
        }
        if (calm > 0 && (ate || !m_tamed) && m_temper < 100 && t.id != MobId::SkeletonHorse && t.id != MobId::ZombieHorse)
        {
            addTemper(calm);
            ate = true;
        }
        if (ate)
        {
            emit(t.voice, 0.6f, 1.2f);
            if (!m_tamed || (food != Items::GoldenCarrot && !golden)) return true;
        }
        if (!m_tamed) return false;
    }
    if ((t.id == MobId::Wolf || t.id == MobId::Cat) && m_tamed && alive() && m_health < maxHealth() && acceptsFood(t.id, food, t.breedingFood))
    {
        const int nutrition = std::max(1, Food::valueOf(food).hunger);
        m_health = std::min(maxHealth(), m_health + (t.id == MobId::Wolf ? 2 * nutrition : nutrition));
        emit(t.voice, 0.6f, 1.2f);
        return true;
    }
    if ((t.id == MobId::Wolf || t.id == MobId::Cat) && !m_tamed) return false;
    if (!alive() || t.breedingFood == Blocks::Air || !acceptsFood(t.id, food, t.breedingFood)) return false;

    // Feeding a calf hurries it along instead; that is what Minecraft
    // does, and it stops you breeding something that is still a baby.
    if (baby())
    {
        m_babyTimer = std::max(0.0f, m_babyTimer - std::floor(m_babyTimer * 0.1f));
        if (m_babyTimer <= 0.0f) m_grewUp = true;
        return true;
    }

    if (m_breedTimer > 0.0f || inLove()) return false;

    m_loveTimer = LOVE_SECONDS;
    emit(t.voice, 0.7f, 1.15f);
    return true;
}

void Mob::setHome(const glm::vec3& where, float radius)
{
    m_home = where;
    m_homeRadius = std::max(0.0f, radius);
}

bool Mob::wouldTurnBack(const glm::vec3& at, const glm::vec3& home, float radius)
{
    if (radius <= 0.0f) return false;
    const glm::vec3 away = home - at;
    return glm::length(glm::vec2(away.x, away.z)) > radius;
}

void Mob::makeWilling()
{
    if (m_breedTimer > 0.0f || inLove() || baby() || !alive()) return;
    m_loveTimer = LOVE_SECONDS;
}

void Mob::onBred()
{
    m_loveTimer = 0.0f;
    m_breedTimer = BREEDING_COOLDOWN;
}

bool Mob::takeDeathReport()
{
    if (alive() || m_deathReported) return false;
    m_deathReported = true;
    return true;
}

bool Mob::takeGrowthReport()
{
    if (!m_grewUp) return false;
    m_grewUp = false;
    return true;
}

bool Mob::takeEggReport()
{
    if (!m_eggReady) return false;
    m_eggReady = false;
    return true;
}

float Mob::fuse() const
{
    const MobType& t = type();
    if (!m_lit || t.fuseSeconds <= 0.0f) return 0.0f;
    return std::clamp(1.0f - m_fuseTimer / t.fuseSeconds, 0.0f, 1.0f);
}

void Mob::puppet(int health, bool tamed, bool sitting, bool hurt, bool burning)
{
    if (hurt && m_hurtFlash <= 0.0f && health > 0) m_hurtFlash = 0.5f;
    m_burnTimer = burning ? 1.0f : 0.0f;
    if (health <= 0 && m_health > 0) m_removeTimer = deathSeconds();
    m_health = health;
    m_tamed = tamed;
    m_sitting = sitting;
    m_dressed = true;
}

void Mob::follow(const glm::vec3& at, float yaw, float deltaTime)
{
    const glm::vec3 before = m_position;
    const float far = glm::length(at - m_position);
    m_position = far > 8.0f ? at : glm::mix(m_position, at, std::clamp(deltaTime * 12.0f, 0.0f, 1.0f));
    float turn = std::fmod(yaw - m_yaw + 540.0f, 360.0f) - 180.0f;
    m_yaw += turn * std::clamp(deltaTime * 12.0f, 0.0f, 1.0f);
    m_goalYaw = m_yaw;
    m_age += deltaTime;
    if (m_hurtFlash > 0.0f) m_hurtFlash = std::max(0.0f, m_hurtFlash - deltaTime);
    if (m_strikeGuard > 0.0f) m_strikeGuard = std::max(0.0f, m_strikeGuard - deltaTime);
    if (!alive()) m_removeTimer = std::max(0.0f, m_removeTimer - deltaTime);
    const glm::vec3 delta = m_position - before;
    const float travelled = far > 8.0f ? 0.0f : glm::length(glm::vec3(delta.x, 0.0f, delta.z));
    const float speed = deltaTime > 0.0001f ? travelled / deltaTime : 0.0f;
    m_velocity = deltaTime > 0.0001f && far <= 8.0f ? delta / deltaTime : glm::vec3(0.0f);
    (void)speed;
    stepLimbs(far > 8.0f ? glm::vec3(0.0f) : delta, deltaTime);
    stepLook(deltaTime, m_position + glm::vec3(std::cos(glm::radians(m_yaw)), 0.0f, std::sin(glm::radians(m_yaw))) * 4.0f);
}

float Mob::deathTilt() const
{
    if (alive()) return 0.0f;
    const float ticks = (deathSeconds() - m_removeTimer) * 20.0f;
    return std::min(1.0f, std::sqrt(std::max(0.0f, ticks / 20.0f * 1.6f)));
}

float Mob::deathFade() const
{
    if (alive()) return 1.0f;
    return std::clamp(m_removeTimer / deathSeconds(), 0.0f, 1.0f);
}

void Mob::emit(Sound id, float volume, float pitch)
{
    if (m_silent) return;
    MobSound sound;
    sound.id = id;
    sound.position = m_position;
    sound.volume = volume;
    sound.pitch = pitch * type().voicePitch;
    sound.mob = m_type;
    m_sounds.push_back(sound);
}

void Mob::emitNamed(const char* stem, Sound fallback, float volume, float pitch)
{
    if (m_silent) return;
    emit(fallback, volume, pitch);
    m_sounds.back().named = stem;
}

bool Mob::collidesAt(const World& world, const glm::vec3& feet) const
{
    const float half = width() * 0.5f;
    constexpr float EPS = 0.0001f;

    const int minX = static_cast<int>(std::floor(feet.x - half));
    const int maxX = static_cast<int>(std::floor(feet.x + half - EPS));
    const int minY = static_cast<int>(std::floor(feet.y));
    const int maxY = static_cast<int>(std::floor(feet.y + height() - EPS));
    const int minZ = static_cast<int>(std::floor(feet.z - half));
    const int maxZ = static_cast<int>(std::floor(feet.z + half - EPS));

    for (int x = minX; x <= maxX; ++x)
        for (int y = minY; y <= maxY; ++y)
            for (int z = minZ; z <= maxZ; ++z)
                if (isSolid(world.getBlock(x, y, z)))
                    return true;

    return false;
}

void Mob::moveAxis(const World& world, float delta, int axis)
{
    if (delta == 0.0f) return;

    float remaining = delta;
    const float step = (delta > 0.0f) ? COLLISION_STEP : -COLLISION_STEP;

    while (std::fabs(remaining) > 0.00001f)
    {
        const float move = (std::fabs(remaining) < std::fabs(step)) ? remaining : step;

        glm::vec3 next = m_position;
        next[axis] += move;

        if (collidesAt(world, next))
        {
            // Walking into a one-block step: hop up rather than stall,
            // which is what keeps mobs from piling against every lip of
            // terrain.
            if (axis != 1 && m_onGround)
            {
                glm::vec3 stepUp = next;
                stepUp.y += 1.0f;
                if (!collidesAt(world, stepUp))
                {
                    m_position = stepUp;
                    remaining -= move;
                    continue;
                }
            }

            if (axis == 1 && move < 0.0f) m_onGround = true;
            m_velocity[axis] = 0.0f;
            return;
        }

        m_position = next;
        remaining -= move;
    }
}

int Mob::maxHealth() const
{
    const uint32_t seed = birthSeed() * 2246822519u;
    switch (m_type)
    {
        case MobId::Horse: case MobId::Donkey: case MobId::Mule: case MobId::Llama: case MobId::TraderLlama:
            if (m_healthSet > 0) return m_healthSet;
            return 15 + static_cast<int>((seed >> 8) % 8u) + static_cast<int>((seed >> 16) % 9u);
        case MobId::Wolf:
            return m_tamed ? 40 : type().maxHealth;
        default:
            return type().maxHealth;
    }
}

float Mob::horseSpeedAttribute() const
{
    if (m_speedSet > 0.0f) return m_speedSet;
    switch (m_type)
    {
        case MobId::Horse:
        {
            const uint32_t seed = birthSeed() * 3266489917u;
            float sum = 0.0f;
            for (int k = 0; k < 3; ++k) sum += static_cast<float>((seed >> (k * 10)) & 1023u) / 1024.0f;
            return (0.45f + 0.3f * sum) * 0.25f;
        }
        case MobId::SkeletonHorse: case MobId::ZombieHorse: return 0.2f;
        default: return 0.175f;
    }
}

float Mob::horseJumpAttribute() const
{
    if (m_jumpSet > 0.0f) return m_jumpSet;
    switch (m_type)
    {
        case MobId::Horse: case MobId::SkeletonHorse: case MobId::ZombieHorse:
        {
            const uint32_t seed = birthSeed() * 668265263u;
            float sum = 0.0f;
            for (int k = 0; k < 3; ++k) sum += static_cast<float>((seed >> (k * 10)) & 1023u) / 1024.0f;
            return 0.4f + 0.2f * sum;
        }
        default: return 0.5f;
    }
}

float Mob::currentSpeed() const
{
    float speed = type().walkSpeed * (panicking() ? PANIC_SPEED : 1.0f) * (m_slowTimer > 0.0f ? 0.6f : 1.0f);
    if (isHorseKind(m_type))
        speed = m_ridden ? 43.17f * horseSpeedAttribute() * (m_slowTimer > 0.0f ? 0.6f : 1.0f)
                         : speed * horseSpeedAttribute() / 0.225f;
    if (m_ridden && type().saddleRide)
    {
        speed *= 1.15f;
        if (m_rideBoost > 0.0f && m_rideBoostLength > 0.0f)
            speed *= 1.0f + 1.15f * std::sin(3.14159265f * m_rideBoost / m_rideBoostLength);
    }
    return speed;
}

void Mob::chooseNewGoal(const glm::vec3& playerPosition)
{
    const MobType& t = type();
    const glm::vec3 toPlayer = playerPosition - m_position;
    const float distance = glm::length(glm::vec3(toPlayer.x, 0.0f, toPlayer.z));

    // Running from whatever just hit it beats anything else it might do.
    if (panicking() && distance > 0.001f)
    {
        m_goalYaw = glm::degrees(std::atan2(-toPlayer.z, -toPlayer.x));
        m_moving = true;
        m_goalTimer = 0.4f;
        m_chasing = false;
        return;
    }

    if (m_type == MobId::Zoglin && hunting())
    {
        m_chasing = false;
        return;
    }

    // Yaw is degrees about +y with 0 looking down +x, matching the
    // camera, so a heading is atan2(z, x).
    if (hostileNow() && distance < NOTICE_RANGE * noticeScale() && distance > 0.001f)
    {
        m_goalYaw = glm::degrees(std::atan2(toPlayer.z, toPlayer.x));
        m_moving = true;
        m_goalTimer = 0.5f;
        m_chasing = true;
        return;
    }

    m_chasing = false;

    if (!m_tamed && t.spawnClass == SpawnClass::Passive &&
        distance < FLEE_RANGE && distance > 0.001f)
    {
        m_goalYaw = glm::degrees(std::atan2(-toPlayer.z, -toPlayer.x));
        m_moving = true;
        m_goalTimer = 1.0f + random01();
        return;
    }

    // Set on something: whoever keeps the mobs has pointed it at a
    // quarry, and that beats heeling. Without this the wolf would turn
    // back to its owner between every bite.
    if (hunting()) return;

    // A tamed one keeps up -- but only one you walk beside. A horse
    // follows nobody: you leave it where you got off it, and finding
    // it there again is the whole arrangement. One that trailed after
    // you on foot would never be anywhere you left it.
    if (m_tamed && !t.rideable && distance > 3.0f && distance < 64.0f)
    {
        m_goalYaw = glm::degrees(std::atan2(toPlayer.z, toPlayer.x));
        m_moving = distance > 2.5f;
        m_goalTimer = 0.5f;
        return;
    }

    // Strayed too far from where it belongs: head back. This comes
    // before the idle wander, which is what used to walk villagers out
    // of their village a step at a time and never bring them home.
    if (wouldTurnBack(m_position, m_home, m_homeRadius))
    {
        const glm::vec3 back = m_home - m_position;
        m_goalYaw = glm::degrees(std::atan2(back.z, back.x));
        m_moving = true;
        m_goalTimer = 1.5f + random01() * 2.0f;
        return;
    }

    // Idle: stand still about a third of the time, otherwise amble off.
    m_moving = random01() > 0.34f;
    m_goalYaw = random01() * 360.0f;
    m_goalTimer = 2.0f + random01() * 4.0f;
}

bool Mob::burnsNow(const MobType& type, float daylight, int skyLight, bool inLiquid)
{
    if (!type.burnsInSunlight) return false;
    if (daylight < SUNLIGHT_DAYLIGHT) return false;
    if (inLiquid) return false;
    return skyLight >= 15;
}

void Mob::burnInSunlight(float deltaTime, const World& world, float daylight)
{
    const int x = static_cast<int>(std::floor(m_position.x));
    const int z = static_cast<int>(std::floor(m_position.z));
    const int head = static_cast<int>(std::floor(m_position.y + height() * 0.9f));

    const bool inLiquid = isLiquid(world.fluidAt(x, head, z));

    if (!burnsNow(type(), daylight, world.skyLight(x, head, z), inLiquid))
    {
        m_burnTimer = 0.0f;
        m_burnTick = 0.0f;
        return;
    }

    m_burnTimer += deltaTime;
    m_burnTick += deltaTime;
    if (m_burnTick >= SUNLIGHT_BURN_INTERVAL)
    {
        m_burnTick = 0.0f;
        damage(1, glm::vec3(0.0f));
    }
}

void Mob::update(float deltaTime, const World& world, const glm::vec3& playerPosition,
                 float daylight)
{
    if (isTechnicalMob(m_type))
    {
        m_velocity = glm::vec3(0.0f);
        return;
    }
    if (!m_dressed) dress(g_gearDifficultyFor());
    if (m_noAI)
    {
        if (m_hurtFlash > 0.0f) m_hurtFlash = std::max(0.0f, m_hurtFlash - deltaTime);
        if (m_strikeGuard > 0.0f) m_strikeGuard = std::max(0.0f, m_strikeGuard - deltaTime);
        if (!alive()) m_removeTimer -= deltaTime;
        m_velocity = glm::vec3(0.0f);
        m_moving = false;
        return;
    }

    m_daylight = daylight;
    if (m_type == MobId::Guardian || m_type == MobId::ElderGuardian || m_type == MobId::Wolf)
    {
        const bool wasWet = m_wet;
        m_wet = isLiquid(world.fluidAt(static_cast<int>(std::floor(m_position.x)), static_cast<int>(std::floor(m_position.y + 0.4f)),
                                        static_cast<int>(std::floor(m_position.z))));
        if (m_type == MobId::Wolf && wasWet && !m_wet && alive())
            emitNamed("mob/wolf/shake", Sound::MobWolfSay, 0.4f, 0.9f + random01() * 0.2f);
    }
    if (m_burrow != 0.0f)
    {
        if (m_burrow > 0.0f) m_burrow = std::max(0.0f, m_burrow - deltaTime);
        else
        {
            m_burrow -= deltaTime;
            if (m_burrow <= -BURROW_SECONDS) vanish();
        }
        m_velocity = glm::vec3(0.0f);
        m_moving = false;
        return;
    }
    if (m_type == MobId::Warden && alive())
    {
        const float apart = glm::length(playerPosition - m_position);
        m_lonely = apart > 24.0f ? m_lonely + deltaTime : 0.0f;
        if (m_lonely > 60.0f)
        {
            startDigging();
            emit(Sound::MobWardenSay, 0.7f, 0.5f);
            return;
        }
        m_sniffTimer -= deltaTime;
        if (m_sniffTimer <= 0.0f)
        {
            m_sniffTimer = 6.0f + random01() * 4.0f;
            if (apart < 20.0f)
            {
                m_goalYaw = glm::degrees(std::atan2(playerPosition.z - m_position.z, playerPosition.x - m_position.x));
                emit(Sound::MobWardenSay, 0.5f, 1.4f);
            }
        }
    }
    if (m_strikeGuard > 0.0f) m_strikeGuard = std::max(0.0f, m_strikeGuard - deltaTime);
    if (m_playerHitAge < 1.0e8f) m_playerHitAge += deltaTime;
    const MobType& t = type();

    if (m_hurtFlash > 0.0f) m_hurtFlash = std::max(0.0f, m_hurtFlash - deltaTime);
    if (m_darkTime > 0.0f) m_darkTime = std::max(0.0f, m_darkTime - deltaTime);
    if (m_mirrorBlend > 0.0f) m_mirrorBlend = std::max(0.0f, m_mirrorBlend - deltaTime);
    if (m_mirrorCollapse > 0.0f)
    {
        m_mirrorCollapse -= deltaTime;
        if (m_mirrorCollapse <= 0.0f && illusioned()) shuffleMirrors();
    }
    if (t.castsIllusions && alive())
    {
        if (m_illusionCooldown > 0.0f) m_illusionCooldown = std::max(0.0f, m_illusionCooldown - deltaTime);
        if (m_illusionTime > 0.0f) m_illusionTime = std::max(0.0f, m_illusionTime - deltaTime);
        const glm::vec3 eye = m_position + glm::vec3(0.0f, height() * 0.85f, 0.0f);
        const glm::vec3 aim = playerPosition + glm::vec3(0.0f, 0.9f, 0.0f);
        const bool engaged = glm::length(aim - eye) < 18.0f && world.hasLineOfSight(eye, aim);
        if (engaged && m_illusionTime <= 0.0f && m_illusionCooldown <= 0.0f)
        {
            m_illusionTime = 60.0f;
            m_illusionCooldown = 17.0f;
            for (glm::vec3& offset : m_mirrors[1]) offset = glm::vec3(0.0f);
            shuffleMirrors();
            emit(Sound::IllusionerCast, 0.9f, 1.0f);
        }
        if (engaged && !m_blindedPlayer)
        {
            m_blindDelay -= deltaTime;
            if (m_blindDelay <= 0.0f)
            {
                m_blindedPlayer = true;
                MobStrike curse;
                curse.from = m_position;
                curse.blindSeconds = 20;
                m_strikes.push_back(curse);
                emitNamed("mob/illusion_illager/prepare_blind", Sound::IllusionerCast, 0.9f, 1.0f);
            }
        }
    }
    if (m_hurtVoiceTimer > 0.0f) m_hurtVoiceTimer = std::max(0.0f, m_hurtVoiceTimer - deltaTime);
    if (m_panicTimer > 0.0f) m_panicTimer = std::max(0.0f, m_panicTimer - deltaTime);
    if (m_loveTimer > 0.0f) m_loveTimer = std::max(0.0f, m_loveTimer - deltaTime);
    if (m_breedTimer > 0.0f) m_breedTimer = std::max(0.0f, m_breedTimer - deltaTime);
    if (m_huntTimer > 0.0f) m_huntTimer = std::max(0.0f, m_huntTimer - deltaTime);
    if (m_biteTimer > 0.0f) m_biteTimer = std::max(0.0f, m_biteTimer - deltaTime);
    const bool foreverYoung = m_type == MobId::Zombie || m_type == MobId::ZombieVillager || m_type == MobId::Husk ||
                              m_type == MobId::Drowned || m_type == MobId::Piglin || m_type == MobId::ZombiePigman || m_type == MobId::Zoglin;
    if (m_babyTimer > 0.0f && !foreverYoung)
    {
        m_babyTimer = std::max(0.0f, m_babyTimer - deltaTime);
        if (m_babyTimer <= 0.0f) m_grewUp = true;
    }
    if (m_holdTimer > 0.0f) m_holdTimer = std::max(0.0f, m_holdTimer - deltaTime);
    m_age += deltaTime;
    m_lastRange = glm::length(playerPosition - m_position);

    if (m_spawnPhase > 0.0f && alive())
    {
        m_spawnPhase = std::max(0.0f, m_spawnPhase - deltaTime);
        const float grown = 1.0f - m_spawnPhase / WITHER_SPAWN_SECONDS;
        const int target = maxHealth() / 3 + static_cast<int>(grown * (maxHealth() - maxHealth() / 3));
        m_health = std::max(m_health, std::min(maxHealth(), target));
        m_holdTimer = std::max(m_holdTimer, 0.1f);
        m_shootTimer = std::max(m_shootTimer, 1.0f);
        if (m_spawnPhase <= 0.0f)
        {
            m_health = maxHealth();
            MobBlast blast;
            blast.at = m_position + glm::vec3(0.0f, height() * 0.5f, 0.0f);
            blast.radius = WITHER_SPAWN_BLAST;
            blast.damage = 30;
            m_blasts.push_back(blast);
        }
    }

    // The lid. It opens when there is something to shoot at and shuts
    // again when there is not, and a shut shulker is a block: it does
    // not fire, and there is nothing of it showing to hit.
    if (t.stationary && alive())
    {
        const glm::vec3 toPlayer = playerPosition - m_position;
        const float was = m_peek;
        m_peek = Shulker::peekTowards(m_peek, glm::length(toPlayer) < t.arrowRange,
                                      deltaTime);
        if (was <= 0.01f && m_peek > 0.01f) emitNamed("entity/shulker/open", Sound::Click, 0.8f, 0.9f + random01() * 0.2f);
        else if (was >= 0.01f && m_peek < 0.01f) emitNamed("entity/shulker/close", Sound::Click, 0.8f, 0.9f + random01() * 0.2f);
    }

    // A grown chicken lays an egg every few minutes. The clock runs
    // whether anybody is watching or not, which is why a flock left
    // alone is worth coming back to.
    if ((m_type == MobId::Chicken || m_type == MobId::Armadillo) && alive() && !baby())
    {
        m_eggTimer -= deltaTime;
        if (m_eggTimer <= 0.0f)
        {
            m_eggTimer = 300.0f + static_cast<float>((m_birthSeed * 2654435761u + static_cast<uint32_t>(m_age * 20.0f)) % 6000u) / 20.0f;
            m_eggReady = true;
        }
    }

    if (alive() && (m_type == MobId::Enderman || m_type == MobId::Shulker))
    {
        if (m_type == MobId::Enderman)
        {
            const int wx = static_cast<int>(std::floor(m_position.x)), wz = static_cast<int>(std::floor(m_position.z));
            if (isWater(world.getBlock(wx, static_cast<int>(std::floor(m_position.y + 0.2f)), wz)) ||
                isWater(world.getBlock(wx, static_cast<int>(std::floor(m_position.y + 2.0f)), wz)))
            {
                m_wantsTeleport = true;
                m_health = std::max(0, m_health - (random01() < deltaTime ? 1 : 0));
            }
        }
        if (m_wantsTeleport)
        {
            m_wantsTeleport = false;
            teleportRandom(world, m_type == MobId::Enderman ? 32.0f : 8.0f);
        }
    }

    if (m_eatTime > 0.0f) m_eatTime = std::max(0.0f, m_eatTime - deltaTime);
    if (m_type == MobId::Sheep && alive() && !sheared() && m_eatTime <= 0.0f && !m_moving &&
        random01() < deltaTime * 20.0f / (baby() ? 50.0f : 1000.0f))
    {
        const BlockId under = world.getBlock(static_cast<int>(std::floor(m_position.x)), static_cast<int>(std::floor(m_position.y - 0.1f)),
                                             static_cast<int>(std::floor(m_position.z)));
        if (under == Blocks::Grass) m_eatTime = 2.0f;
    }
    if (m_type == MobId::Sheep && alive() && sheared())
    {
        m_grazeTimer -= deltaTime;
        if (m_grazeTimer <= 0.0f)
        {
            m_grazeTimer = 20.0f + random01() * 40.0f;
            const int gx = static_cast<int>(std::floor(m_position.x)), gy = static_cast<int>(std::floor(m_position.y - 0.1f));
            const int gz = static_cast<int>(std::floor(m_position.z));
            const BlockId under = world.getBlock(gx, gy, gz);
            if (under == Blocks::Grass || under == Blocks::SnowGrass || world.getBlock(gx, gy + 1, gz) == Blocks::TallGrass)
            {
                setWool(woolColour(), false);
                m_grazed = true;
                m_eatTime = 2.0f;
            }
        }
    }

    if (!alive())
    {
        m_removeTimer -= deltaTime;
        return;
    }

    burnInSunlight(deltaTime, world, daylight);
    if (!alive()) return;

    if (m_repathTimer > 0.0f) m_repathTimer = std::max(0.0f, m_repathTimer - deltaTime);

    // Villagers turn in when the light goes. Asleep they stand where
    // they are rather than walking to a bed -- the bed is what the
    // village counts, not what they lie on -- but a village standing
    // still at night is what makes it read as asleep.
    // Anything that has just been hurt is awake, whatever the hour: a
    // villager that stood still while a zombie ate it would be worse
    // than one that never slept.
    m_asleep = sleepsAt(m_type, daylight, m_panicTimer > 0.0f);
    if (m_asleep)
    {
        m_moving = false;
        m_path.clear();
    }

    if (m_rideBoost > 0.0f) m_rideBoost = std::max(0.0f, m_rideBoost - deltaTime);
    if (m_glowTimer > 0.0f) m_glowTimer = std::max(0.0f, m_glowTimer - deltaTime);
    if (m_slowTimer > 0.0f) m_slowTimer = std::max(0.0f, m_slowTimer - deltaTime);
    if (m_poisonTimer > 0.0f)
    {
        m_poisonTimer = std::max(0.0f, m_poisonTimer - deltaTime);
        m_poisonClock += deltaTime;
        if (m_poisonClock >= 1.25f)
        {
            m_poisonClock = 0.0f;
            if (m_health > 1 && !type().burnsInSunlight) damage(1, glm::vec3(0.0f));
        }
    }
    if (m_effects.any())
    {
        const Effects::Tick fx = Effects::step(m_effects, deltaTime);
        if (alive())
        {
            const bool undead = isUndead(m_type);
            const int mend = undead ? fx.instantHarm : fx.instantHeal;
            const int hurt = undead ? fx.instantHeal : fx.instantHarm;
            if (mend > 0) heal(mend);
            if (hurt > 0) damage(hurt, glm::vec3(0.0f));
            if (fx.healPulses > 0) heal(fx.healPulses);
            if (fx.witherPulses > 0 && m_type != MobId::Wither && m_type != MobId::WitherSkeleton)
                damage(fx.witherPulses, glm::vec3(0.0f));
        }
    }
    if (m_ridden)
    {
        // Ridden: it goes where it is pointed and nowhere else. No
        // goal of its own, and no route -- a mob that kept pathing
        // while being ridden fought the reins.
        m_moving = m_steerForward;

        // A boat has no legs to push off with, so it does not jump.
        if (m_steerJump && m_onGround && !t.inanimate)
        {
            if (isHorseKind(m_type))
            {
                const float j = horseJumpAttribute() * m_jumpPower;
                const float top = std::max(0.3f, ((-0.1817584952f * j + 3.689713992f) * j + 2.128599134f) * j - 0.343930367f);
                m_velocity.y = std::sqrt(2.0f * -GRAVITY * top);
            }
            else
            {
                m_velocity.y = RIDDEN_JUMP * m_jumpPower;
            }
        }
        m_steerJump = false;
    }
    else if (t.inanimate || t.stationary || m_sitting || m_holdTimer > 0.0f)
    {
        // Left alone it stays where it was put. A boat has nothing to
        // want; a sitting wolf has been told; a shulker is bolted on.
        m_moving = false;
        m_path.clear();
    }
    else
    {
        m_goalTimer -= deltaTime;
        if (!m_asleep && m_goalTimer <= 0.0f) chooseNewGoal(playerPosition);

        // A route, where there is one, overrules the heading just chosen.
        followPath();
    }

    // On rails the track does the steering: the rider only chooses
    // whether the cart rolls, never where it goes.
    bool onRail = false;
    bool railSloped = false;
    if (t.ridesRails)
    {
        const int cx = static_cast<int>(std::floor(m_position.x));
        const int cz = static_cast<int>(std::floor(m_position.z));

        // The cell the wheels are in, and failing that the one under
        // it: a cart sits a sixteenth proud of its rail, so which of
        // the two it rounds into depends on where in the step it is.
        int cy = static_cast<int>(std::floor(m_position.y + 0.1f));
        BlockId rail = world.getBlock(cx, cy, cz);
        if (!isRail(rail)) { --cy; rail = world.getBlock(cx, cy, cz); }

        glm::vec3 snapped(0.0f);
        float exitYaw = m_yaw;
        if (railGuide(rail, glm::ivec3(cx, cy, cz), m_position, m_yaw, snapped, exitYaw))
        {
            m_position = snapped;
            m_velocity.y = 0.0f;

            // Set rather than turned towards: a cart takes a bend at
            // the bend, not over the second after it.
            m_goalYaw = exitYaw;
            m_yaw = exitYaw;
            onRail = true;

            // Rolling is the cart's own business: the rider decides
            // whether to push, and the track decides where that goes.
            m_railSpeed = railSpeedStep(m_railSpeed, (m_ridden && m_steerForward) || m_selfPush,
                                        currentSpeed() * (m_selfPush && !m_ridden ? 0.5f : 1.0f), deltaTime);
            if (specialRailFamily(rail) == 1)
            {
                if (specialRailPowered(rail)) m_railSpeed = std::min(currentSpeed() * 1.6f, m_railSpeed + 9.0f * deltaTime);
                else m_railSpeed = std::max(0.0f, m_railSpeed - 12.0f * deltaTime);
            }
            const int high = railSlopeDir(rail);
            railSloped = high >= 0;
            if (high >= 0)
            {
                m_onGround = true;
                const bool uphill = std::fabs(PlayerAnimation::wrapDegrees(exitYaw - railYaw(high))) < 45.0f;
                if (uphill)
                {
                    m_railSpeed -= RAIL_SLOPE * deltaTime;
                    if (m_railSpeed <= 0.0f)
                    {
                        m_yaw = m_goalYaw = railYaw((high + 2) & 3);
                        m_railSpeed = 0.2f;
                    }
                }
                else m_railSpeed = std::min(8.0f, m_railSpeed + RAIL_SLOPE * deltaTime);
            }
            m_moving = m_railSpeed > 0.01f;
        }
    }

    // Turn towards the goal heading the short way round. A shulker
    // never does: it is fixed to the block the way a chest is, and one
    // that swivelled to watch you would read as a creature.
    if (m_rolled)
    {
        m_rollHold -= deltaTime;
        if (m_rollHold <= 0.0f) m_rolled = false;
        m_goalYaw = m_yaw;
        m_moving = false;
        m_velocity.x = 0.0f;
        m_velocity.z = 0.0f;
    }
    else if (t.stationary)
    {
        m_goalYaw = m_yaw;
        m_velocity.x = 0.0f;
        m_velocity.z = 0.0f;
        const glm::vec3 grid = Shulker::onGrid(m_position);
        m_position.x = grid.x;
        m_position.z = grid.z;
    }
    else
    {
        m_yaw = PlayerAnimation::wrapDegrees(
            m_yaw + PlayerAnimation::wrapDegrees(m_goalYaw - m_yaw) *
                        std::min(1.0f, 6.0f * deltaTime));
    }

    const float radians = glm::radians(m_yaw);
    const glm::vec3 forward(std::cos(radians), 0.0f, std::sin(radians));
    const glm::vec3 target = m_moving ? forward * currentSpeed() : glm::vec3(0.0f);

    const float blend = std::min(1.0f, 10.0f * deltaTime);
    m_velocity.x += (target.x - m_velocity.x) * blend;
    m_velocity.z += (target.z - m_velocity.z) * blend;

    // A cart is not eased towards a speed, it simply has one: the rail
    // carries it and nothing else is pushing it sideways.
    if (onRail)
    {
        m_velocity.x = forward.x * m_railSpeed;
        m_velocity.z = forward.z * m_railSpeed;
    }
    else if (t.ridesRails)
    {
        m_railSpeed = 0.0f;   // off the track it keeps nothing
    }

    // What floats is held at the waterline rather than swum: pulled
    // towards the surface and damped, so it settles instead of bobbing
    // for ever. Out of the water gravity has it like anything else, and
    // that is the only branch that applies the fall.
    const bool afloat = (t.floats || t.lavaWalker) && floatTowardsSurface(world, deltaTime);
    const bool hovering = !afloat && t.hoverHeight > 0.0f &&
                          hoverAboveGround(world, deltaTime);
    if (onRail) m_velocity.y = 0.0f;
    else if (!afloat && !hovering)
    {
        const float rise = Effects::levitationSpeed(m_effects);
        if (rise > 0.0f)
            m_velocity.y += (rise - m_velocity.y) * (1.0f - std::pow(0.8f, deltaTime * 20.0f));
        else if (Effects::fallsSlowly(m_effects) && m_velocity.y <= 0.0f)
            m_velocity.y = std::max(m_velocity.y + GRAVITY * 0.125f * deltaTime, -9.8f);
        else
            m_velocity.y = verticalStep(m_velocity.y, m_position.y, 0.0f, false, deltaTime);
    }

    const bool wasOnGround = m_onGround;
    m_onGround = false;

    const glm::vec3 before = m_position;
    if (onRail)
    {
        const glm::vec3 flat(m_velocity.x, 0.0f, m_velocity.z);
        const float speed = glm::length(flat);
        if (speed > 0.0001f)
        {
            const glm::vec3 next = m_position + flat * deltaTime;
            const glm::vec3 lead = railSloped ? next : next + flat / speed * (width() * 0.5f);
            const BlockId into = world.getBlock(static_cast<int>(std::floor(lead.x)), static_cast<int>(std::floor(next.y + 0.3f)),
                                                static_cast<int>(std::floor(lead.z)));
            if (isSolid(into))
            {
                m_velocity.x = 0.0f;
                m_velocity.z = 0.0f;
                m_railSpeed = 0.0f;
            }
            else
            {
                m_position.x = next.x;
                m_position.z = next.z;
            }
        }
        moveAxis(world, m_velocity.y * deltaTime, 1);
    }
    else
    {
        moveAxis(world, m_velocity.x * deltaTime, 0);
        moveAxis(world, m_velocity.y * deltaTime, 1);
        moveAxis(world, m_velocity.z * deltaTime, 2);
    }

    // Neither water nor a rail is a floor, so moveAxis never reports
    // standing on either. Something riding on one is as settled as it
    // is going to get.
    if (afloat || onRail || hovering) m_onGround = true;

    if (!t.inanimate && alive())
    {
        const MobId k = m_type;
        const bool flier = t.hoverHeight > 0.0f || hovering || k == MobId::Bat || k == MobId::Bee || k == MobId::Parrot ||
                           k == MobId::Phantom || k == MobId::Ghast || k == MobId::Blaze || k == MobId::Vex || k == MobId::Allay ||
                           k == MobId::Wither || k == MobId::EnderDragon;
        const bool lands = !(k == MobId::Chicken || k == MobId::Cat || k == MobId::Ocelot || k == MobId::IronGolem ||
                             k == MobId::Slime || k == MobId::SlimeSmall || k == MobId::MagmaCube || k == MobId::Shulker || k == MobId::Giant);
        if (!m_fallTracked || afloat || onRail || flier || t.aquatic) m_fallTopY = m_position.y;
        m_fallTracked = true;
        if (!wasOnGround && m_onGround && lands && !flier && !t.aquatic)
        {
            const float fell = m_fallTopY - m_position.y;
            if (fell > 3.0f) damage(static_cast<int>(fell - 3.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        }
        if (m_onGround) m_fallTopY = m_position.y;
        else m_fallTopY = std::max(m_fallTopY, m_position.y);

        const int bx = static_cast<int>(std::floor(m_position.x)), bz = static_cast<int>(std::floor(m_position.z));
        const BlockId feet = world.getBlock(bx, static_cast<int>(std::floor(m_position.y + 0.1f)), bz);
        const BlockId eye = world.getBlock(bx, static_cast<int>(std::floor(m_position.y + height() * 0.85f)), bz);
        const bool undead = k == MobId::Zombie || k == MobId::Husk || k == MobId::Drowned || k == MobId::ZombieVillager ||
                            k == MobId::ZombiePigman || k == MobId::Skeleton || k == MobId::Stray || k == MobId::WitherSkeleton ||
                            k == MobId::Bogged || k == MobId::Zoglin || k == MobId::SkeletonHorse || k == MobId::ZombieHorse ||
                            k == MobId::Giant || k == MobId::IronGolem || k == MobId::Turtle || k == MobId::Frog ||
                            k == MobId::Axolotl || k == MobId::Tadpole || flier;
        const bool driesOut = (t.aquatic && k != MobId::Guardian && k != MobId::ElderGuardian && k != MobId::Drowned && k != MobId::Turtle) ||
                              k == MobId::Axolotl;
        if (driesOut)
        {
            const float lungs = k == MobId::Axolotl ? 300.0f : k == MobId::Dolphin ? 120.0f : 15.0f;
            if (isWater(feet) || isWater(eye)) m_air = lungs;
            else
            {
                m_air = std::min(m_air, lungs);
                m_air -= deltaTime;
            }
        }
        else if (!t.aquatic && !undead && isWater(eye)) m_air -= deltaTime;
        else m_air = 15.0f;
        m_hazardTimer += deltaTime;
        if (m_hazardTimer >= 0.5f)
        {
            m_hazardTimer = 0.0f;
            if (m_air <= 0.0f) damage(1, glm::vec3(0.0f));
            if (isLava(feet) && !t.fireproof)
            {
                ignite(15.0f);
                damage(2, glm::vec3(0.0f, 0.5f, 0.0f));
            }
            if (isOpaque(eye) && isSolid(eye) && !flier) damage(1, glm::vec3(0.0f));
        }
    }

    // Blocked flat against something. Turning until the way is clear is
    // what stops a mob grinding into the same wall for as long as it can
    // see you; a random new heading only worked by accident.
    if (m_moving && (m_type == MobId::Spider || m_type == MobId::CaveSpider))
    {
        const glm::vec3 moved = m_position - before;
        if (glm::length(glm::vec3(moved.x, 0.0f, moved.z)) < 0.002f && hostileNow()) m_velocity.y = std::max(m_velocity.y, 3.0f);
    }
    if (m_moving && wasOnGround)
    {
        const glm::vec3 moved = m_position - before;
        if (glm::length(glm::vec3(moved.x, 0.0f, moved.z)) < 0.001f)
        {
            // Give up on a route that is walking us into something.
            m_path.clear();
            m_pathIndex = 0;
            steerAroundObstacle(world);
        }
    }

    // The walk cycle is driven by ground covered, so the legs stay in
    // step with the floor at any frame rate -- the same rule the player
    // model follows.
    const glm::vec3 delta = m_position - before;
    const float travelled = glm::length(glm::vec3(delta.x, 0.0f, delta.z));
    const float speed = deltaTime > 0.0001f ? travelled / deltaTime : 0.0f;

    (void)speed;
    stepLimbs(delta, deltaTime);
    stepLook(deltaTime, playerPosition);

    if (m_onGround && !t.inanimate)
    {
        m_stepDistance += travelled;
        if (m_stepDistance >= STEP_SOUND_DISTANCE)
        {
            m_stepDistance = 0.0f;
            emit(Sound::MobStep, 0.22f, 0.9f + random01() * 0.2f);
        }
    }

    // Close enough to swing at. Measured between the two boxes rather
    // than between their centres, so a spider's bulk counts for as much
    // as its reach does.
    if (m_attackTimer > 0.0f) m_attackTimer = std::max(0.0f, m_attackTimer - deltaTime);

    if (m_stingTimer > 0.0f)
    {
        m_stingTimer -= deltaTime;
        if (m_stingTimer <= 0.0f)
        {
            m_stingTimer = 0.0f;
            damage(std::max(1, m_health), glm::vec3(0.0f));
        }
    }
    if (m_type == MobId::Pufferfish)
    {
        m_puffTimer = std::max(0.0f, m_puffTimer - deltaTime);
        const glm::vec3 gap = playerPosition - m_position;
        if (glm::length(gap) < 1.8f && m_puffTimer <= 0.0f)
        {
            m_puffTimer = 1.0f;
            MobStrike sting;
            sting.damage = 1;
            sting.from = m_position;
            sting.effect = static_cast<int>(Effects::Kind::Poison);
            sting.effectSeconds = 6.0f;
            m_strikes.push_back(sting);
        }
    }
    int baseAttack = (m_type == MobId::Rabbit && m_variant == 99) ? 8 : t.attackDamage;
    if ((m_type == MobId::Slime || m_type == MobId::MagmaCube) && m_size > 0)
        baseAttack = m_type == MobId::Slime ? (m_size >= 4 ? 4 : 2) : (m_size >= 4 ? 6 : m_size <= 1 ? 3 : 4);
    if (baseAttack > 0 && m_attackTimer <= 0.0f)
    {
        const glm::vec3 toPlayer = playerPosition - m_position;
        const float flat = glm::length(glm::vec3(toPlayer.x, 0.0f, toPlayer.z));
        const float reach = t.attackReach + width() * 0.5f;
        const bool levelWith = std::fabs(toPlayer.y) < std::max(t.height, 1.8f);

        if (flat < reach && levelWith)
        {
            MobStrike strike;
            strike.damage = baseAttack;
            if (m_type == MobId::IronGolem) strike.damage = baseAttack / 2 + static_cast<int>(random01() * static_cast<float>(std::max(1, baseAttack)));
            if (m_gear[MainHand] != 0 && Tools::isTool(m_gear[MainHand]))
                strike.damage += std::max(0, Tools::attackDamage(m_gear[MainHand]) - 1);
            strike.from = m_position;
            if (m_type == MobId::WitherSkeleton)
            {
                strike.effect = static_cast<int>(Effects::Kind::Wither);
                strike.effectSeconds = 10.0f;
            }
            else if (m_type == MobId::Husk)
            {
                strike.effect = static_cast<int>(Effects::Kind::Hunger);
                strike.effectSeconds = 7.0f;
            }
            else if (m_type == MobId::CaveSpider)
            {
                strike.effect = static_cast<int>(Effects::Kind::Poison);
                strike.effectSeconds = 7.0f;
            }
            else if (m_type == MobId::Bee)
            {
                if (m_stingTimer >= 0.0f) strike.damage = 0;
                strike.effect = static_cast<int>(Effects::Kind::Poison);
                strike.effectSeconds = 10.0f;
                if (m_stingTimer < 0.0f) m_stingTimer = 30.0f;
                m_provoked = false;
            }
            m_strikes.push_back(strike);
            m_attackTimer = t.attackInterval;
            m_swingAge = 0.0f;
            const float swing = 0.9f + random01() * 0.2f;
            switch (m_type)
            {
                case MobId::IronGolem: emitNamed("mob/irongolem/throw", Sound::MobGolemSay, 1.0f, swing); break;
                case MobId::Slime: emitNamed("mob/slime/attack", Sound::MobSlimeSay, 0.8f, swing); break;
                case MobId::Rabbit: emitNamed("entity/rabbit/attack", Sound::MobRabbitSay, 0.8f, swing); break;
                case MobId::Vex: emitNamed("mob/vex/charge", Sound::MobVexSay, 0.8f, swing); break;
                case MobId::PolarBear: emitNamed("mob/polarbear/warning", Sound::MobPolarBearSay, 1.0f, swing); break;
                default: break;
            }
        }
    }

    // The fuse. A creeper lights it when it gets close enough and goes
    // off whether or not you are still there when it finishes -- that is
    // the whole trick of it, and backing away is the answer rather than
    // standing and trading blows.
    if (t.fuseSeconds > 0.0f)
    {
        const glm::vec3 toPlayer = playerPosition - m_position;
        const float flat = glm::length(glm::vec3(toPlayer.x, 0.0f, toPlayer.z));
        const float lightAt = t.blastRadius * 0.55f;

        if (!m_lit && flat < lightAt && std::fabs(toPlayer.y) < 3.0f)
        {
            m_lit = true;
            m_fuseTimer = t.fuseSeconds;
            emit(Sound::Click, 0.9f, 0.6f);
        }
        else if (m_lit && flat > lightAt * 2.0f)
        {
            // Got away. The fuse goes out and can be lit again.
            m_lit = false;
            m_fuseTimer = 0.0f;
        }

        if (m_lit)
        {
            m_fuseTimer -= deltaTime;
            if (m_fuseTimer <= 0.0f)
            {
                MobBlast blast;
                blast.at = m_position + glm::vec3(0.0f, height() * 0.5f, 0.0f);
                blast.radius = t.blastRadius * (m_charged ? 2.0f : 1.0f);
                blast.damage = t.blastDamage * (m_charged ? 2 : 1);
                blast.charged = m_charged;
                m_blasts.push_back(blast);

                // It goes with the blast. Nothing left to drop: the
                // gunpowder went up with it.
                m_health = 0;
                m_removeTimer = deathSeconds();
                return;
            }
        }
    }

    {
        const MobType& kind = type();
        const glm::vec3 toPlayer = playerPosition - m_position;
        const float apart = glm::length(glm::vec2(toPlayer.x, toPlayer.z));
        if (kind.spawnClass == SpawnClass::Passive && kind.breedingFood != Blocks::Air && !m_leashed && !m_sitting && !ridden() &&
            apart < 10.0f && std::fabs(toPlayer.y) < 4.0f && acceptsFood(m_type, g_playerHolding, kind.breedingFood))
        {
            m_goalYaw = glm::degrees(std::atan2(toPlayer.z, toPlayer.x));
            m_moving = apart > 2.5f;
            m_goalTimer = 0.4f;
        }
    }

    if (m_admire > 0.0f)
    {
        m_admire -= deltaTime;
        m_moving = false;
        if (m_admire <= 0.0f)
        {
            m_admire = 0.0f;
            if (m_gear[OffHand] == Items::GoldIngot)
            {
                m_gear[OffHand] = 0;
                m_bartered = true;
            }
        }
    }

    if (m_type == MobId::Drowned && m_gear[MainHand] == Items::Trident && hostileNow())
    {
        m_tridentTimer = std::max(0.0f, m_tridentTimer - deltaTime);
        const glm::vec3 eye = m_position + glm::vec3(0.0f, height() * 0.85f, 0.0f);
        const glm::vec3 aim = playerPosition + glm::vec3(0.0f, 0.9f, 0.0f);
        const float range = glm::length(aim - eye) / noticeScale();
        if (m_tridentTimer <= 0.0f && range > 3.0f && range < 16.0f && world.hasLineOfSight(eye, aim))
        {
            m_tridentTimer = 3.0f;
            const glm::vec3 heading = glm::normalize(glm::normalize(aim - eye) + glm::vec3(0.0f, std::clamp(range * 0.012f, 0.0f, 0.25f), 0.0f));
            MobShot shot;
            shot.from = eye + heading * 0.5f;
            shot.velocity = heading * 24.0f;
            shot.damage = 8;
            shot.kind = Arrows::Kind::Trident;
            shot.shooter = static_cast<int>(m_type);
            m_shots.push_back(shot);
            emit(Sound::Click, 0.6f, 0.7f);
        }
    }

    // Shooting. A bow wants a clear line and some distance; up close
    // the arrow is no use and the skeleton backs away instead.
    // A shulker shoots out of an open lid and no other way, so the
    // bullet waits on the animation rather than the other way round.
    if (t.arrowDamage > 0 && (!t.stationary || m_peek >= Shulker::PEEK_OPEN))
    {
        if (m_type == MobId::Ghast && m_shootTimer > 1.0f && m_shootTimer - deltaTime <= 1.0f &&
            glm::length(playerPosition - m_position) < t.arrowRange)
            emitNamed("mob/ghast/charge", Sound::MobGhastSay, 1.0f, 0.9f + random01() * 0.2f);
        if (m_shootTimer > 0.0f) m_shootTimer = std::max(0.0f, m_shootTimer - deltaTime);

        const glm::vec3 eye = m_position + glm::vec3(0.0f, height() * 0.85f, 0.0f);
        const glm::vec3 aim = playerPosition + glm::vec3(0.0f, 0.9f, 0.0f);
        const glm::vec3 toPlayer = aim - eye;
        const float range = glm::length(toPlayer) / noticeScale();

        if (t.laser)
        {
            const bool locked = range > 1.5f && range < t.arrowRange &&
                                (m_laserCharge > 0.0f || m_shootTimer <= 0.0f) &&
                                world.hasLineOfSight(eye, aim);
            if (locked)
            {
                if (m_laserCharge <= 0.0f) emitNamed("mob/guardian/attack_loop", Sound::MobGuardianSay, 1.0f, 1.0f);
                m_laserCharge += deltaTime;
                if (m_laserCharge >= laserSeconds())
                {
                    MobStrike strike;
                    strike.damage = t.arrowDamage;
                    strike.magic = m_type == MobId::ElderGuardian ? 3 : 1;
                    strike.from = m_position;
                    strike.attacker = static_cast<int>(m_type);
                    m_strikes.push_back(strike);
                    m_laserCharge = 0.0f;
                    m_shootTimer = t.arrowInterval;
                }
            }
            else
            {
                m_laserCharge = 0.0f;
            }
        }
        else if (t.conjuresFangs)
        {
            if (m_shootTimer <= 0.0f && range < t.arrowRange && world.hasLineOfSight(eye, aim))
            {
                m_shootTimer = t.arrowInterval;
                MobShot shot;
                shot.fangs = true;
                shot.from = m_position;
                shot.target = playerPosition;
                shot.damage = t.arrowDamage;
                m_shots.push_back(shot);
                emit(Sound::EvokerCast, 0.8f, 1.0f);
                emitNamed("mob/evocation_illager/cast", Sound::EvokerCast, 1.0f, 1.0f);
            }
        }
        else if (m_shootTimer <= 0.0f && range > 2.5f && range < t.arrowRange &&
            (!t.spits || hostileNow()) && world.hasLineOfSight(eye, aim))
        {
            m_shootTimer = t.arrowInterval;

            // Aimed a little high, so the arrow drops onto the target
            // rather than always falling short. A fire charge does not
            // drop, so it is aimed straight at what it is thrown at.
            const glm::vec3 flat = glm::normalize(toPlayer);
            const bool charge = t.shootsFire || t.shootsWind || t.shootsBullet || t.shootsBreath || t.shootsSkull;
            const float lift = charge ? 0.0f
                                      : std::clamp(range * 0.018f, 0.0f, 0.35f);
            const glm::vec3 heading = glm::normalize(flat + glm::vec3(0.0f, lift, 0.0f));

            MobShot shot;
            shot.from = eye + heading * 0.5f;
            shot.velocity = heading * (t.shootsBullet ? 7.0f : charge ? 16.0f : 28.0f);
            shot.damage = t.arrowDamage;
            if (t.throwsPotions) shot.effect = range >= 8.0f ? 1 : range <= 3.0f ? 2 : 0;
            shot.kind = t.shootsFire ? Arrows::Kind::Fire
                      : t.shootsWind ? Arrows::Kind::Wind
                      : t.shootsBullet ? Arrows::Kind::Bullet
                      : t.shootsBreath ? Arrows::Kind::Breath
                      : t.shootsSkull ? Arrows::Kind::Skull
                      : t.throwsPotions ? Arrows::Kind::Potion
                      : t.spits ? Arrows::Kind::Spit
                                     : Arrows::Kind::Shaft;
            if (shot.kind == Arrows::Kind::Shaft && (m_type == MobId::Stray || m_type == MobId::Bogged))
            {
                shot.kind = Arrows::Kind::Tipped;
                shot.effect = Arrows::MOB_TIP + static_cast<int>(m_type == MobId::Stray ? Effects::Kind::Slowness : Effects::Kind::Poison);
            }
            m_shots.push_back(shot);

            const float shotPitch = 0.8f + random01() * 0.4f;
            if (t.spits) emit(Sound::LlamaSpit, 0.8f, 0.9f + random01() * 0.2f);
            else if (t.shootsFire || t.shootsBreath) emitNamed("mob/ghast/fireball", Sound::Fire, 0.8f, shotPitch);
            else if (t.shootsBullet) emitNamed("entity/shulker/shoot", Sound::Click, 0.8f, shotPitch);
            else if (t.shootsSkull) emitNamed("mob/wither/shoot", Sound::Click, 0.6f, shotPitch);
            else if (t.throwsPotions) emitNamed("entity/witch/throw", Sound::Click, 0.6f, shotPitch);
            else if (t.shootsWind) emit(Sound::Click, 0.5f, 1.6f);
            else emitNamed("random/bow", Sound::Click, 0.6f, 1.0f / (0.8f + random01() * 0.4f));
        }
    }

    if (m_type == MobId::Bat && alive())
    {
        const int rx = static_cast<int>(std::floor(m_position.x)), rz = static_cast<int>(std::floor(m_position.z));
        if (m_roosting)
        {
            const BlockId above = world.getBlock(rx, static_cast<int>(std::floor(m_roostAt.y + height() + 0.05f)), rz);
            const bool close = glm::length(playerPosition - m_position) < 4.0f;
            if (!isOpaque(above) || close || m_panicTimer > 0.0f || random01() < deltaTime * 0.01f)
            {
                m_roosting = false;
                emitNamed("mob/bat/takeoff", Sound::MobBatSay, 0.3f, 0.8f + random01() * 0.4f);
            }
            else
            {
                m_position = m_roostAt;
                m_velocity = glm::vec3(0.0f);
                m_moving = false;
            }
        }
        else
        {
            const int top = static_cast<int>(std::floor(m_position.y + height() + 0.3f));
            if (random01() < deltaTime * 0.2f && isOpaque(world.getBlock(rx, top, rz)) &&
                glm::length(playerPosition - m_position) >= 4.0f)
            {
                m_roosting = true;
                m_roostAt = glm::vec3(m_position.x, static_cast<float>(top) - height(), m_position.z);
                m_position = m_roostAt;
                m_velocity = glm::vec3(0.0f);
            }
        }
    }

    if (alive() && (m_type == MobId::EnderDragon || (m_type == MobId::Parrot && !m_onGround)))
    {
        m_flapTimer -= deltaTime;
        if (m_flapTimer <= 0.0f)
        {
            if (m_type == MobId::EnderDragon)
            {
                emitNamed("mob/enderdragon/wings", Sound::MobDragonSay, 2.0f, 0.8f + random01() * 0.3f);
                m_flapTimer = 1.1f;
            }
            else
            {
                emitNamed("mob/parrot/fly", Sound::MobParrotSay, 0.4f, 1.0f);
                m_flapTimer = 0.5f + random01() * 0.6f;
            }
        }
    }

    m_ambientTimer -= deltaTime;
    if (m_ambientTimer <= 0.0f && !t.inanimate && !m_roosting)
    {
        m_ambientTimer = t.ambientMinSeconds + random01() * (t.ambientMaxSeconds - t.ambientMinSeconds);
        const float pitch = 0.9f + random01() * 0.2f;
        const bool hostile = m_provoked || m_chasing;
        const int bx = static_cast<int>(std::floor(m_position.x));
        const int by = static_cast<int>(std::floor(m_position.y + 0.4f));
        const int bz = static_cast<int>(std::floor(m_position.z));
        const bool wet = isLiquid(world.fluidAt(bx, by, bz));
        const char* stem = nullptr;
        switch (m_type)
        {
            case MobId::Wolf:
                if (hostile && !m_tamed) stem = "mob/wolf/growl";
                else if (random01() < 0.33f)
                    stem = m_tamed && m_health * 2 < maxHealth() ? "mob/wolf/whine" : "mob/wolf/panting";
                else if (!m_tamed && random01() < 0.05f) stem = "mob/wolf/howl";
                break;
            case MobId::Cat:
                if (m_tamed && inLove()) stem = "mob/cat/purr";
                else if (m_tamed && random01() < 0.25f) stem = "mob/cat/purreow";
                break;
            case MobId::ZombiePigman:
                if (hostile) stem = "mob/zombiepig/zpigangry";
                break;
            case MobId::PolarBear:
                if (baby()) stem = "mob/polarbear_baby/idle";
                break;
            case MobId::Guardian: case MobId::ElderGuardian:
                if (wet && m_type == MobId::Guardian) stem = "entity/guardian/ambient";
                else if (!wet) stem = m_onGround && random01() < 0.5f ? "mob/guardian/flop" : "mob/guardian/land_idle";
                break;
            case MobId::Ghast:
                if (random01() < 0.15f) stem = "mob/ghast/affectionate_scream";
                break;
            case MobId::Enderman:
                if (hostile) stem = "mob/endermen/scream";
                break;
            case MobId::Llama: case MobId::TraderLlama:
                if (hostile) stem = "mob/llama/angry";
                break;
            case MobId::Horse:
                if (random01() < 0.2f) stem = "mob/horse/breathe";
                break;
            case MobId::Bat:
                if (random01() < 0.3f) stem = "mob/bat/loop";
                break;
            default:
                break;
        }
        if (stem) emitNamed(stem, t.voice, 0.8f, pitch);
        else emit(t.voice, 0.8f, pitch);
    }
}

bool Stare::atHead(const glm::vec3& eye, const glm::vec3& look,
                  const glm::vec3& feet, float height,
                  float range, float headRadius)
{
    const float lookLength = glm::length(look);
    if (lookLength < 0.001f) return false;
    const glm::vec3 dir = look / lookLength;

    const glm::vec3 head = feet + glm::vec3(0.0f, height - headRadius, 0.0f);
    const glm::vec3 toHead = head - eye;

    const float along = glm::dot(toHead, dir);
    if (along <= 0.0f || along > range) return false;

    return glm::length(toHead - dir * along) <= headRadius;
}

bool Mob::canSit(MobId type, bool tamed)
{
    // Only something that can be tamed at all, and only once it has
    // been: a horse is tamed and will not sit, it is ridden instead.
    if (!tamed || tamingFood(type) == Blocks::Air) return false;
    return !mobType(type).rideable;
}

bool Mob::hostileNow(const MobType& t, bool provoked)
{
    // Anything with no way of hurting you is never hostile, whatever
    // is done to it: a cow that has been hit is a frightened cow.
    // Everything else is, unless it is neutral and has been left alone.
    //
    // This used to ask whether the species spawned as a monster, which
    // was the same question right up until the golem: it spawns in
    // daylight as part of its village and would never have fought back.
    if (t.attackDamage <= 0 && t.arrowDamage <= 0 && t.blastDamage <= 0) return false;
    return !t.neutral || provoked;
}

bool Mob::hostileNow() const
{
    if ((m_type == MobId::Piglin && (g_playerGold || m_admire > 0.0f)) && !m_provoked) return false;
    if (m_type == MobId::Rabbit && m_variant == 99) return true;
    if (m_type == MobId::Spider && m_daylight > 0.5f && !m_provoked) return false;
    return hostileNow(mobType(m_type), m_provoked);
}

bool Mob::strike(int amount, const glm::vec3& fromDirection)
{
    if (amount <= 0 || !alive() || isTechnicalMob(m_type)) return false;
    if (m_strikeGuard > 0.0f)
    {
        if (amount <= m_lastStrike) return false;
        const int extra = amount - m_lastStrike;
        m_lastStrike = amount;
        damage(extra, fromDirection);
        return true;
    }
    m_strikeGuard = 0.5f;
    m_lastStrike = amount;
    damage(amount, fromDirection);
    return true;
}

void Mob::shuffleMirrors()
{
    for (int j = 0; j < 4; ++j)
    {
        m_mirrors[0][j] = m_mirrors[1][j];
        m_mirrors[1][j] = glm::vec3((-6.0f + static_cast<float>(static_cast<int>(random01() * 13.0f) % 13)) * 0.5f,
                                    static_cast<float>(std::max(0, static_cast<int>(random01() * 6.0f) % 6 - 4)),
                                    (-6.0f + static_cast<float>(static_cast<int>(random01() * 13.0f) % 13)) * 0.5f);
    }
    m_mirrorBlend = 0.15f;
    emit(Sound::IllusionerMirror, 0.8f, 1.0f);
}

glm::vec3 Mob::mirrorOffset(int copy) const
{
    const int j = std::clamp(copy, 0, 3);
    if (m_mirrorBlend <= 0.0f) return m_mirrors[1][j];
    const float d = std::pow(m_mirrorBlend / 0.15f, 0.25f);
    return m_mirrors[1][j] * (1.0f - d) + m_mirrors[0][j] * d;
}

float Mob::glowLight() const
{
    if (m_type != MobId::GlowSquid) return 0.0f;
    return std::clamp(1.0f - m_darkTime / 0.5f, 0.0f, 1.0f);
}

bool Mob::teleportRandom(const World& world, float range)
{
    for (int tries = 0; tries < 24; ++tries)
    {
        const int x = static_cast<int>(std::floor(m_position.x + (random01() - 0.5f) * range * 2.0f));
        const int z = static_cast<int>(std::floor(m_position.z + (random01() - 0.5f) * range * 2.0f));
        int y = static_cast<int>(std::floor(m_position.y)) + static_cast<int>((random01() - 0.5f) * range);
        for (int down = 0; down < 24 && y > 1 && !isSolid(world.getBlock(x, y - 1, z)); ++down) --y;
        const BlockId floor = world.getBlock(x, y - 1, z);
        if (!isSolid(floor) || isLiquid(floor)) continue;
        bool clear = true;
        for (int h = 0; h < 3 && clear; ++h)
        {
            const BlockId cell = world.getBlock(x, y + h, z);
            if (isSolid(cell) || isLiquid(cell)) clear = false;
        }
        if (!clear) continue;
        m_position = glm::vec3(static_cast<float>(x) + 0.5f, static_cast<float>(y), static_cast<float>(z) + 0.5f);
        m_velocity = glm::vec3(0.0f);
        emit(type().voice, 1.0f, 1.5f);
        return true;
    }
    return false;
}

void Mob::damage(int amount, const glm::vec3& fromDirection)
{
    if (amount <= 0 || !alive() || m_spawnPhase > 0.0f || m_burrow != 0.0f || isTechnicalMob(m_type)) return;
    if (m_invulnerable && amount < 1000000) return;
    if ((m_type == MobId::Enderman && random01() < 0.6f) ||
        (m_type == MobId::Shulker && m_health * 2 < maxHealth() && random01() < 0.25f))
        m_wantsTeleport = true;

    // Hitting one is a reason, whatever it was doing before. Burning in
    // the sun is not, but that passes no direction and no attacker, and
    // a neutral mob that stands in daylight is not being attacked by
    // anyone it could go after.
    if (glm::length(glm::vec3(fromDirection.x, 0.0f, fromDirection.z)) > 0.001f)
        m_provoked = true;

    if (m_type == MobId::Wolf && m_horseArmour == Items::WolfArmor)
    {
        m_armourWear += amount;
        m_hurtFlash = 0.5f;
        if (m_armourWear >= 64)
        {
            m_horseArmour = 0;
            m_armourWear = 0;
            m_armourDye = -1;
            m_armourBroke = true;
        }
        return;
    }
    if (m_type == MobId::Armadillo)
    {
        if (m_rolled) amount = (amount - 1) / 2;
        scare(4.0f);
        if (amount <= 0)
        {
            m_hurtFlash = 0.2f;
            return;
        }
    }

    {
        float points = static_cast<float>(naturalArmour(m_type) + wornArmour());
        if (isHorseArmour(m_horseArmour)) points += static_cast<float>(horseArmourPoints(m_horseArmour));
        points *= std::max(0.0f, 1.0f - 0.15f * static_cast<float>(m_breach));
        m_breach = 0;
        if (points > 0.0f)
            amount = std::max(1, static_cast<int>(std::lround(amount * (1.0f - std::min(points, 20.0f) / 25.0f))));
    }
    m_health = std::max(0, m_health - amount);
    m_hurtFlash = 0.5f;
    if (m_type == MobId::GlowSquid) m_darkTime = 5.0f;
    if (m_effects.has(Effects::Kind::Infested) && random01() <= Effects::INFESTED_CHANCE)
        m_silverfish += random01() < 0.5f ? 1 : 2;
    if (illusioned() && m_mirrorCollapse <= 0.0f)
    {
        for (int j = 0; j < 4; ++j)
        {
            m_mirrors[0][j] = m_mirrors[1][j];
            m_mirrors[1][j] = glm::vec3(0.0f);
        }
        m_mirrorBlend = 0.15f;
        m_mirrorCollapse = 0.4f;
    }

    // Knocked back and off its feet a little, so a hit reads as a hit.
    // Only when something actually struck it from somewhere, though:
    // burning in the sun passes no direction, and lifting the mob for
    // that had the undead hopping on the spot once a second all dawn.
    const glm::vec3 flat(fromDirection.x, 0.0f, fromDirection.z);
    const float length = glm::length(flat);
    if (length > 0.001f && !type().stationary)
    {
        m_velocity += (flat / length) * 5.0f;
        m_velocity.y = std::max(m_velocity.y, 4.2f);
    }

    // Being hit is a good reason to stop ambling and react. What
    // cannot fight back runs; what can turns round, which is the
    // whole difference between a cow and a polar bear. m_provoked is
    // already set above, so hostileNow() knows which this is.
    m_goalTimer = 0.0f;
    if (type().spawnClass == SpawnClass::Passive && !hostileNow())
    {
        if (m_type == MobId::Cat && !m_tamed && m_panicTimer <= 0.0f && alive())
            emitNamed("mob/cat/hiss", Sound::MobCatSay, 0.8f, 0.9f + random01() * 0.2f);
        m_panicTimer = PANIC_SECONDS;
    }

    // A mob on fire takes a hit every second for as long as it lasts, and
    // a yelp for each one is a lot of yelping from a herd at dawn. Dying
    // is always worth hearing; being hurt is worth hearing now and then.
    const bool landed = (m_type == MobId::Guardian || m_type == MobId::ElderGuardian) && !m_wet;
    if (!alive())
    {
        if (landed) emitNamed("mob/guardian/land_death", type().deathVoice, 1.0f, 0.9f + random01() * 0.2f);
        else emit(type().deathVoice, 1.0f, 0.9f + random01() * 0.2f);
    }
    else if (m_hurtVoiceTimer <= 0.0f)
    {
        m_hurtVoiceTimer = HURT_VOICE_SECONDS;
        if (landed) emitNamed("mob/guardian/land_hit", type().hurtVoice, 0.9f, 0.9f + random01() * 0.2f);
        else if (m_type == MobId::Shulker && m_peek < 0.1f) emitNamed("entity/shulker/hurt_closed", type().hurtVoice, 0.9f, 0.9f + random01() * 0.2f);
        else emit(type().hurtVoice, 0.9f, 0.9f + random01() * 0.2f);
    }
}

void Mob::heal(int amount)
{
    if (amount <= 0 || m_health <= 0) return;
    m_health = std::min(m_health + amount, maxHealth());
}

void Mob::giveEffect(Effects::Kind kind, int amplifier, float seconds)
{
    if (!alive()) return;
    if ((kind == Effects::Kind::Wither && (m_type == MobId::Wither || m_type == MobId::WitherSkeleton)) ||
        ((kind == Effects::Kind::Poison || kind == Effects::Kind::Regeneration) && isUndead(m_type)))
        return;
    Effects::give(m_effects, kind, amplifier, seconds);
}

namespace
{
    float g_noticeScale = 1.0f;
}

void Mob::setGearDifficulty(int difficulty) { g_gearDifficulty = difficulty; }
void Mob::setPlayerHolding(StackId held) { g_playerHolding = held; }

void Mob::setSize(int size)
{
    m_size = size;
    m_sizeScale = size >= 4 ? 2.0f : size <= 1 ? 0.5f : 1.0f;
    const int most = m_type == MobId::MagmaCube ? (size >= 4 ? 16 : size <= 1 ? 1 : 4) : (size >= 4 ? 16 : 4);
    m_health = most;
    m_dressed = true;
}

bool Mob::acceptsFood(MobId id, StackId food, StackId usual)
{
    if (food == Blocks::Air) return false;
    auto any = [&](std::initializer_list<StackId> list) {
        for (StackId one : list) if (one == food) return true;
        return false;
    };
    switch (id)
    {
        case MobId::Pig: return any({ Items::Carrot, Items::Potato, Items::Beetroot });
        case MobId::Chicken:
            return any({ Items::WheatSeeds, Items::MelonSeeds, Items::PumpkinSeeds, Items::BeetrootSeeds, Items::TorchflowerSeeds, Items::PitcherPod });
        case MobId::Horse: case MobId::Donkey: return any({ Items::GoldenApple, Items::GoldenCarrot, Items::EnchantedGoldenApple });
        case MobId::Wolf:
            return any({ Items::RawBeef, Items::Steak, Items::RawPorkchop, Items::CookedPorkchop, Items::RawChicken, Items::CookedChicken,
                         Items::RawMutton, Items::CookedMutton, Items::RawRabbit, Items::CookedRabbit, Items::RottenFlesh });
        case MobId::Cat: case MobId::Ocelot: return any({ Items::RawCod, Items::RawSalmon });
        case MobId::Rabbit: return any({ Items::Carrot, Items::GoldenCarrot, static_cast<StackId>(Blocks::FlowerYellow) });
        case MobId::Fox: return any({ Items::SweetBerries, Items::GlowBerries });
        case MobId::Parrot: return false;
        default: return food == usual;
    }
}
void Mob::setPlayerWearsGold(bool gold) { g_playerGold = gold; }

bool Mob::humanoid(MobId id)
{
    switch (id)
    {
        case MobId::Zombie: case MobId::Husk: case MobId::Drowned: case MobId::ZombieVillager: case MobId::Skeleton:
        case MobId::Stray: case MobId::Bogged: case MobId::WitherSkeleton: case MobId::ZombiePigman: case MobId::Piglin:
        case MobId::PiglinBrute: case MobId::Giant:
            return true;
        default:
            return false;
    }
}

int Mob::wornArmour() const
{
    int points = 0;
    for (int slot = Head; slot <= Feet; ++slot)
        if (m_gear[static_cast<size_t>(slot)] != 0) points += Armour::defencePoints(m_gear[static_cast<size_t>(slot)]);
    return points;
}

void Mob::dress(int difficulty)
{
    m_dressed = true;
    if ((m_type == MobId::Slime || m_type == MobId::MagmaCube) && m_size == 0)
    {
        const uint32_t pick = (m_birthSeed >> 7) % 3u;
        setSize(m_type == MobId::Slime ? (pick == 0u ? 2 : 4) : (pick == 0u ? 1 : pick == 1u ? 2 : 4));
    }
    uint32_t roll = m_birthSeed * 747796405u + 2891336453u;
    auto next = [&roll]() {
        roll ^= roll << 13;
        roll ^= roll >> 17;
        roll ^= roll << 5;
        return static_cast<float>(roll % 100000u) / 100000.0f;
    };
    const float armourChance = difficulty <= 0 ? 0.0f : difficulty == 1 ? 0.02f : difficulty == 2 ? 0.06f : 0.12f;
    const float pickChance = difficulty <= 0 ? 0.0f : difficulty == 1 ? 0.05f : difficulty == 2 ? 0.2f : 0.4f;
    auto armour = [&](bool gold) {
        if (!gold && next() >= armourChance) return;
        const float tier = next();
        int base = Items::LeatherHelmet;
        bool chain = false;
        if (gold) base = Items::GoldHelmet;
        else if (tier < 0.3706f) base = Items::LeatherHelmet;
        else if (tier < 0.8579f) base = Items::GoldHelmet;
        else if (tier < 0.9876f) chain = true;
        else if (tier < 0.9996f) base = Items::IronHelmet;
        else base = Items::DiamondHelmet;
        const float stop = difficulty >= 3 ? 0.1f : 0.25f;
        for (int piece = 0; piece < 4; ++piece)
        {
            if (gold && next() >= 0.1f) continue;
            if (!gold && piece > 0 && next() < stop) break;
            const uint16_t id = static_cast<uint16_t>(chain ? Items::ChainmailHelmet + piece : base + piece);
            m_gear[static_cast<size_t>(Head + piece)] = id;
        }
    };
    switch (m_type)
    {
        case MobId::Skeleton: case MobId::Stray: case MobId::Bogged:
            m_gear[MainHand] = Items::Bow;
            armour(false);
            m_canPickUp = next() < pickChance;
            break;
        case MobId::WitherSkeleton:
            m_gear[MainHand] = Items::StoneSword;
            m_canPickUp = next() < pickChance;
            break;
        case MobId::Zombie: case MobId::Husk: case MobId::ZombieVillager:
            armour(false);
            if (next() < (difficulty >= 3 ? 0.05f : 0.01f)) m_gear[MainHand] = next() < 0.333f ? Items::IronSword : Items::IronShovel;
            m_canPickUp = next() < pickChance;
            break;
        case MobId::Drowned:
        {
            const float hand = next();
            if (hand < 0.0625f) m_gear[MainHand] = Items::Trident;
            else if (hand < 0.1f) m_gear[MainHand] = Items::FishingRod;
            if (next() < 0.03f) m_gear[OffHand] = Items::NautilusShell;
            m_canPickUp = next() < pickChance;
            break;
        }
        case MobId::ZombiePigman:
            m_gear[MainHand] = Items::GoldSword;
            break;
        case MobId::Piglin:
            m_gear[MainHand] = next() < 0.5f ? Items::Crossbow : Items::GoldSword;
            armour(true);
            m_canPickUp = true;
            break;
        case MobId::PiglinBrute:
            m_gear[MainHand] = Items::GoldAxe;
            break;
        case MobId::Pillager:
            m_gear[MainHand] = Items::Crossbow;
            break;
        case MobId::Vindicator:
            m_gear[MainHand] = Items::IronAxe;
            break;
        case MobId::Vex:
            m_gear[MainHand] = Items::IronSword;
            break;
        case MobId::Illusioner:
            m_gear[MainHand] = Items::Bow;
            break;
        default:
            break;
    }
}

void Mob::setNoticeScale(float scale) { g_noticeScale = std::clamp(scale, 0.05f, 1.0f); }
float Mob::noticeScale() { return g_noticeScale; }

float Mob::renderScale() const
{
    const MobType& t = type();
    if (t.rig.empty()) return scale();
    float s = (baby() ? BABY_SCALE : 1.0f) * t.rigScale;
    if (m_type == MobId::Slime || m_type == MobId::SlimeSmall || m_type == MobId::MagmaCube) s *= m_sizeScale * 0.999f;
    return s;
}

float Mob::headTurn() const
{
    return PlayerAnimation::wrapDegrees(m_headYaw - m_yaw);
}

void Mob::stepLimbs(const glm::vec3& moved, float deltaTime)
{
    if (deltaTime <= 0.0f) return;
    const bool flutter = m_type == MobId::Bee || m_type == MobId::Parrot || m_type == MobId::Allay;
    const float travelled = flutter ? glm::length(moved) : glm::length(glm::vec2(moved.x, moved.z));
    const float ticks = deltaTime * 20.0f;
    const float perTick = travelled / ticks;
    const float target = std::min(perTick * 4.0f, 1.0f);
    const float keep = std::pow(0.6f, ticks);
    m_limbSpeed = target + (m_limbSpeed - target) * keep;
    if (!alive()) m_limbSpeed = 0.0f;
    m_limbPos += m_limbSpeed * ticks;
    m_gait = m_limbPos * 0.6662f;
    m_gaitAmount = m_limbSpeed;
}

void Mob::stepLook(float deltaTime, const glm::vec3& playerPosition)
{
    auto changeAngle = [](float from, float to, float max) {
        const float d = std::clamp(PlayerAnimation::wrapDegrees(to - from), -max, max);
        return from + d;
    };
    m_swingAge += deltaTime;
    if (!m_headReady)
    {
        m_headYaw = m_yaw;
        m_lastHeadYaw = m_yaw;
        m_headReady = true;
    }
    const MobType& t = type();
    const bool moving = m_limbSpeed > 0.05f || glm::length(glm::vec2(m_velocity.x, m_velocity.z)) > 0.05f;
    const glm::vec3 eye = m_position + glm::vec3(0.0f, height() * 0.85f, 0.0f);
    const glm::vec3 playerEye = playerPosition + glm::vec3(0.0f, 1.62f, 0.0f);
    const float range = t.spawnClass == SpawnClass::Hostile ? 8.0f : 6.0f;
    const bool chasing = hostileNow() && glm::length(playerEye - eye) < 16.0f;

    m_lookTicks += deltaTime * 20.0f;
    int steps = 0;
    while (m_lookTicks >= 1.0f && steps < 4)
    {
        m_lookTicks -= 1.0f;
        ++steps;
        if (!alive() || t.stationary) continue;
        const float apart = glm::length(playerEye - eye);
        if (chasing)
        {
            m_lookMode = 1;
            m_lookTimer = 2;
        }
        else if (m_lookTimer <= 0)
        {
            m_lookMode = 0;
            if (apart < range && random01() < 0.02f)
            {
                m_lookMode = 1;
                m_lookTimer = 40 + static_cast<int>(random01() * 40.0f);
            }
            else if (!moving && random01() < 0.02f)
            {
                m_lookMode = 2;
                m_lookYaw = random01() * 360.0f;
                m_lookTimer = 20 + static_cast<int>(random01() * 20.0f);
            }
        }
        if (m_lookMode == 1 && apart > range && !chasing) m_lookTimer = 0;
        if (m_lookMode == 2 && moving) m_lookTimer = 0;

        if (m_lookTimer > 0)
        {
            --m_lookTimer;
            float targetYaw = m_lookYaw;
            float targetPitch = 0.0f;
            if (m_lookMode == 1)
            {
                const glm::vec3 to = playerEye - eye;
                targetYaw = glm::degrees(std::atan2(to.z, to.x));
                targetPitch = -glm::degrees(std::atan2(to.y, glm::length(glm::vec2(to.x, to.z))));
            }
            m_headYaw = changeAngle(m_headYaw, targetYaw, 10.0f);
            m_headPitch = std::clamp(targetPitch, -40.0f, 40.0f);
        }
        else
        {
            m_headYaw = changeAngle(m_headYaw, m_yaw, 10.0f);
            m_headPitch = 0.0f;
        }

        const float maxTurn = 75.0f;
        if (moving)
        {
            m_headYaw = m_yaw + std::clamp(PlayerAnimation::wrapDegrees(m_headYaw - m_yaw), -maxTurn, maxTurn);
            m_lastHeadYaw = m_headYaw;
            m_headStill = 0;
        }
        else if (std::abs(PlayerAnimation::wrapDegrees(m_headYaw - m_lastHeadYaw)) > 15.0f)
        {
            m_headStill = 0;
            m_lastHeadYaw = m_headYaw;
            const float off = PlayerAnimation::wrapDegrees(m_headYaw - m_yaw);
            if (std::abs(off) > maxTurn)
            {
                m_yaw = PlayerAnimation::wrapDegrees(m_headYaw - std::clamp(off, -maxTurn, maxTurn));
                m_goalYaw = m_yaw;
            }
        }
        else if (++m_headStill > 10)
        {
            const float allowed = std::max(1.0f - static_cast<float>(m_headStill - 10) / 10.0f, 0.0f) * maxTurn;
            const float off = PlayerAnimation::wrapDegrees(m_headYaw - m_yaw);
            if (std::abs(off) > allowed)
            {
                m_yaw = PlayerAnimation::wrapDegrees(m_headYaw - std::clamp(off, -allowed, allowed));
                m_goalYaw = m_yaw;
            }
        }
    }
    if (m_lookTicks > 4.0f) m_lookTicks = 0.0f;
}

void Mob::poseForSheet(int pose, float clock)
{
    m_age = clock;
    m_limbPos = 0.0f;
    m_limbSpeed = 0.0f;
    m_headYaw = m_yaw;
    m_headPitch = 0.0f;
    m_headReady = true;
    m_swingAge = 10.0f;
    m_eatTime = 0.0f;
    m_sitting = false;
    m_peek = 0.0f;

    switch (pose)
    {
        case 1:   // a stride, one leg forward
            m_limbSpeed = 1.0f;
            m_limbPos = 0.0f;
            break;
        case 2:   // the other half of the same stride
            m_limbSpeed = 1.0f;
            m_limbPos = PlayerAnimation::PI / 0.6662f;
            break;
        case 3:   // looking hard to one side and up
            m_headYaw = PlayerAnimation::wrapDegrees(m_yaw + 60.0f);
            m_headPitch = -25.0f;
            break;
        case 4:   // whatever this one does that nothing else does
            switch (m_type)
            {
                case MobId::Sheep: m_eatTime = 1.0f; break;
                case MobId::Wolf:
                case MobId::Cat:
                case MobId::Ocelot:
                case MobId::Fox: m_sitting = true; break;
                case MobId::Shulker: m_peek = 1.0f; break;
                case MobId::Armadillo: m_rolled = true; break;
                case MobId::Bat: m_roosting = true; break;
                case MobId::Parrot: m_dancing = true; break;
                case MobId::Creeper: m_lit = true; m_fuseTimer = 0.4f; break;
                default:
                    m_limbSpeed = 1.0f;
                    m_limbPos = PlayerAnimation::PI * 0.5f / 0.6662f;
                    m_swingAge = 0.12f;
                    break;
            }
            break;
        default: break;
    }
}

