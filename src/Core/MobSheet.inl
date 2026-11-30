// A dev aid, not a game mode: stands one mob at a time on a clean stage
// and photographs it in a handful of poses, so every model in the game
// can be looked at side by side rather than hunted for in a world.
//
// The poses are the ones that go wrong: standing still, the two ends of
// a stride, a head turned hard to one side, and whatever that species
// does that nothing else does -- a sitting wolf, a sheep at the grass,
// a shulker with its lid up.

void Application::tickMobSheet()
{
    if (!m_worldReady || m_mobSheetDir.empty()) return;

    if (!m_mobSheetReady)
    {
        m_mobSheetReady = true;
        std::error_code made;
        std::filesystem::create_directories("screenshots/" + m_mobSheetDir, made);
        m_freezeMobs = true;
        m_hudHidden = true;
        m_timeOfDay = 0.25f;
        m_weather = Weather::State();

        // A stone floor with nothing on it and nothing behind it. The
        // stage is cleared high enough for the giant, which is six
        // times a player and the reason the old line-up shot was
        // mostly giant.
        const int baseY = static_cast<int>(std::floor(m_player.position.y));
        const int cx = static_cast<int>(std::floor(m_player.position.x));
        const int cz = static_cast<int>(std::floor(m_player.position.z));
        m_mobSheetOrigin = glm::ivec3(cx, baseY, cz);
        for (int x = cx - 40; x <= cx + 40; ++x)
            for (int z = cz - 40; z <= cz + 40; ++z)
            {
                m_world->setBlock(x, baseY - 1, z, Blocks::Stone);
                for (int y = baseY; y < baseY + 80; ++y) m_world->setBlock(x, y, z, Blocks::Air);
            }
        m_player.position = glm::vec3(cx + 0.5f, static_cast<float>(baseY), cz + 0.5f);
        m_player.velocity = glm::vec3(0.0f);
        m_entities.mobs().clear();
    }

    // One frame is spent setting the shot up and the next taking it, so
    // the mob is meshed and lit before the shutter goes.
    if (m_pendingScreenshot) return;
    if (m_mobSheetSettle > 0)
    {
        --m_mobSheetSettle;
        return;
    }

    static const char* POSE_NAMES[] = { "stand", "walk1", "walk2", "look", "special" };
    constexpr int POSE_COUNT = 5;

    if (m_mobSheetShot > 0)
    {
        const MobId id = static_cast<MobId>(m_mobSheetIndex);
        char name[160];
        // Named relative to the screenshots folder, which is where the
        // shot is renamed to once it is taken.
        std::snprintf(name, sizeof(name), "%s/%03d_%s_%s", m_mobSheetDir.c_str(), m_mobSheetIndex,
                      mobType(id).name, POSE_NAMES[m_mobSheetPose]);
        for (char* c = name; *c; ++c)
            if (*c == ' ') *c = '_';
        m_lanShotName = name;
        m_pendingScreenshot = true;
        m_mobSheetShot = 0;
        if (++m_mobSheetPose >= POSE_COUNT)
        {
            m_mobSheetPose = 0;
            ++m_mobSheetIndex;
        }
        return;
    }

    if (m_mobSheetIndex >= mobTypeCount())
    {
        std::printf("[mobsheet] done\n");
        std::fflush(stdout);
        m_running = false;
        return;
    }

    const MobId id = static_cast<MobId>(m_mobSheetIndex);
    if (isTechnicalMob(id))
    {
        m_mobSheetIndex += 1;
        m_mobSheetPose = 0;
        return;
    }

    m_entities.mobs().clear();
    const glm::vec3 feet(m_mobSheetOrigin.x + 0.5f, static_cast<float>(m_mobSheetOrigin.y), m_mobSheetOrigin.z + 0.5f);
    if (!m_entities.spawnAt(id, feet, *m_world))
    {
        m_mobSheetIndex += 1;
        m_mobSheetPose = 0;
        return;
    }

    Mob& mob = m_entities.mobs().back();
    mob.setYaw(0.0f);
    mob.poseForSheet(m_mobSheetPose, m_elapsedSeconds);

    // Far enough back to hold the whole animal, from a silverfish to
    // the dragon, and a little above its middle looking down -- the
    // angle a mob is usually seen from.
    const MobType& type = mobType(id);
    float low = 0.0f, high = 0.0f;
    modelBounds(type, low, high);
    const float scale = mob.renderScale();
    const float tall = std::max(0.6f, (high - low) * scale);
    const float wide = std::max(0.6f, type.width * scale);
    const float reach = std::max(tall, wide) * 1.9f + 1.4f;
    const float middle = feet.y + tall * 0.5f;

    const float angle = glm::radians(215.0f);
    m_camera.position = glm::vec3(feet.x + std::cos(angle) * reach, middle + tall * 0.35f,
                                  feet.z + std::sin(angle) * reach);
    const glm::vec3 toward = glm::normalize(glm::vec3(feet.x, middle, feet.z) - m_camera.position);
    m_camera.yaw = glm::degrees(std::atan2(toward.z, toward.x));
    m_camera.pitch = glm::degrees(std::asin(std::clamp(toward.y, -1.0f, 1.0f)));
    m_player.position = m_camera.position - glm::vec3(0.0f, Player::EYE_HEIGHT, 0.0f);
    m_player.velocity = glm::vec3(0.0f);

    m_mobSheetShot = 1;
    m_mobSheetSettle = 2;
}
